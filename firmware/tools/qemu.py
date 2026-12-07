#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the BeachRef firmware in Espressif QEMU (docs/firmware.md, "Run in QEMU").

    python tools/qemu.py            # build, open the LED window, serial log here,
                                    # admin page at http://localhost:8080/
    python tools/qemu.py --fresh    # same, with empty settings and history
    python tools/qemu.py smoke      # headless checks for CI (exit code 1 on failure)

Run inside an ESP-IDF v6.1.1 environment (". $IDF_PATH/export.sh") from
firmware/. The QEMU build (sdkconfig.qemu) draws the panel on QEMU's virtual
screen and uses emulated Ethernet instead of Wi-Fi; see firmware/main/panel.hpp.

idf.py qemu rebuilds its flash image on every run, which would wipe NVS and
LittleFS. This tool keeps its own image instead: the app is refreshed from the
build, the data partitions (NVS, LittleFS) are carried over from the last run.
"""

from __future__ import annotations

import argparse
import base64
import csv
import json
import os
import shutil
import signal
import subprocess
import sys
import time
import urllib.error
import urllib.request
from pathlib import Path

FIRMWARE = Path(__file__).resolve().parent.parent
FLASH_SIZE = 16 * 1024 * 1024  # Espressif QEMU emulates at most 16 MB
KEEP_SUBTYPES = {"nvs", "littlefs"}  # data partitions carried over between runs


def idf(build: Path, *args: str, **kw) -> subprocess.Popen | subprocess.CompletedProcess:
    cmd = ["idf.py", "-B", str(build), "-D", f"SDKCONFIG={build}/sdkconfig", *args]
    if kw.pop("background", False):
        return subprocess.Popen(cmd, cwd=FIRMWARE, start_new_session=True, **kw)
    return subprocess.run(cmd, cwd=FIRMWARE, check=True, **kw)


def build(build_dir: Path) -> None:
    idf(build_dir, "-D", "SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.qemu", "build")


def data_partitions() -> list[tuple[int, int]]:
    """(offset, size) of the partitions to keep, from partitions.csv."""
    out = []
    with open(FIRMWARE / "partitions.csv", newline="") as f:
        for row in csv.reader(line for line in f if not line.lstrip().startswith("#")):
            if len(row) >= 5 and row[1].strip() == "data" and row[2].strip() in KEEP_SUBTYPES:
                out.append((int(row[3].strip(), 0), int(row[4].strip(), 0)))
    return out


def make_flash(build_dir: Path, fresh: bool) -> Path:
    """Flash image with the current app; NVS/LittleFS from the previous image."""
    image = build_dir / "beachref_flash.bin"
    new = build_dir / "beachref_flash.new"
    subprocess.run(["esptool", "--chip", "esp32s3", "merge-bin", "--output", str(new),
                    "--pad-to-size", "16MB", "@flash_args"], cwd=build_dir, check=True,
                   stdout=subprocess.DEVNULL)
    if image.exists() and not fresh:
        old = image.read_bytes()
        data = bytearray(new.read_bytes())
        for off, size in data_partitions():
            data[off:off + size] = old[off:off + size]
        new.write_bytes(bytes(data))
    new.replace(image)
    return image


def qemu_args(port: int) -> str:
    # 16 MB PSRAM like the board (with QEMU's default 32 MB the PSRAM mapping
    # leaves no room to map the flash partitions); Ethernet with port 80
    # forwarded to localhost.
    return f"-m 16M -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:{port}-:80"


# ---- interactive run ---------------------------------------------------------------

def run(build_dir: Path, port: int, fresh: bool) -> int:
    build(build_dir)
    image = make_flash(build_dir, fresh)
    print(f"\nLED window: QEMU's screen. Admin page: http://localhost:{port}/  "
          "(quit: Ctrl+] in the monitor)\n", flush=True)
    return subprocess.call(["idf.py", "-B", str(build_dir), "-D", f"SDKCONFIG={build_dir}/sdkconfig",
                            "qemu", "--graphics", "--flash-file", str(image),
                            "--qemu-extra-args", qemu_args(port), "monitor"], cwd=FIRMWARE)


# ---- smoke test (CI) ----------------------------------------------------------------

class Board:
    def __init__(self, build_dir: Path, image: Path, port: int, log: Path):
        self.base = f"http://127.0.0.1:{port}"
        self.log = log
        env = dict(os.environ, SDL_VIDEODRIVER="dummy")  # the virtual screen needs a display backend
        self.proc = idf(build_dir, "qemu", "--graphics", "--flash-file", str(image),
                        "--qemu-extra-args", qemu_args(port), background=True,
                        stdout=open(log, "w"), stderr=subprocess.STDOUT, env=env)

    def wait_for(self, text: str, timeout: float = 120) -> None:
        end = time.time() + timeout
        while time.time() < end:
            body = self.log.read_text(errors="replace")
            if text in body:
                return
            for fatal in ("Guru Meditation", "abort() was called", "Rebooting..."):
                if fatal in body:
                    raise AssertionError(f"firmware crashed ({fatal})")
            time.sleep(0.5)
        raise AssertionError(f"timed out waiting for {text!r}")

    def http(self, method: str, path: str, body=None, cookie: str | None = None):
        data = json.dumps(body).encode() if body is not None else None
        req = urllib.request.Request(self.base + path, data=data, method=method)
        if data is not None or method in ("POST", "PUT", "DELETE"):
            req.add_header("Content-Type", "application/json")
        if cookie:
            req.add_header("Cookie", cookie)
        try:
            with urllib.request.urlopen(req, timeout=20) as r:
                return r.status, r.read(), r.headers
        except urllib.error.HTTPError as e:
            return e.code, e.read(), e.headers

    def json(self, method: str, path: str, body=None, cookie: str | None = None):
        status, raw, headers = self.http(method, path, body, cookie)
        return status, json.loads(raw), headers

    def stop(self) -> None:
        if self.proc.poll() is None:
            os.killpg(self.proc.pid, signal.SIGTERM)
            try:
                self.proc.wait(timeout=15)
            except subprocess.TimeoutExpired:
                os.killpg(self.proc.pid, signal.SIGKILL)


def check(cond: bool, what: str) -> None:
    print(("  ok    " if cond else "  FAIL  ") + what, flush=True)
    if not cond:
        raise AssertionError(what)


def smoke(build_dir: Path, port: int) -> int:
    build(build_dir)
    image = make_flash(build_dir, fresh=True)
    logs = [build_dir / "qemu_smoke_1.log", build_dir / "qemu_smoke_2.log"]
    board = None
    try:
        print("run 1: fresh flash", flush=True)
        board = Board(build_dir, image, port, logs[0])
        board.wait_for("HTTP server on port 80")
        board.wait_for("panel: QEMU virtual screen")
        board.wait_for("QEMU Ethernet up")
        status, s, _ = board.json("GET", "/api/v1/status")
        check(status == 200 and s["ok"], "GET /api/v1/status")
        status, raw, headers = board.http("GET", "/")
        check(status == 200 and headers.get("Content-Encoding") == "gzip", "admin page served gzipped")
        status, r, _ = board.json("POST", "/api/v1/match/start", {"team_a_name": "Sharks", "side_switch_interval": 0})
        check(status == 200 and r["ok"], "start a match")
        status, r, _ = board.json("POST", "/api/v1/match/point", {"team": "A"})
        check(status == 200 and r["status"]["score"]["A"] == 1, "score a point (1-0)")
        status, r, _ = board.json("GET", "/api/v1/status")
        check(r["status"]["points_until_side_switch"] is None, "no side switches in this match")
        board.json("GET", "/api/v1/frame")  # starts the display task's frame copies
        time.sleep(1.5)
        status, f, _ = board.json("GET", "/api/v1/frame")
        rgb = base64.b64decode(f.get("rgb", ""))
        check(status == 200 and f["seq"] > 0 and len(rgb) == 64 * 32 * 3 and any(rgb),
              "board view: GET /api/v1/frame returns the panel picture")
        status, r, _ = board.json("GET", "/api/v1/wifi")
        check(r["status"]["connected_ssid"] == "QEMU Ethernet", "network status from the QEMU link")
        status, r, headers = board.json("PUT", "/api/v1/auth/pin", {"pin": "2468"})
        check(status == 200 and "beachref_session=" in (headers.get("Set-Cookie") or ""), "set the admin PIN")
        status, r, _ = board.json("POST", "/api/v1/players", {"name": "Kirill"})
        check(status == 200, "add a player")
        board.stop()

        print("run 2: same flash (NVS and LittleFS must persist)", flush=True)
        board = Board(build_dir, image, port, logs[1])
        board.wait_for("HTTP server on port 80")
        board.wait_for("QEMU Ethernet up")
        status, r, _ = board.json("GET", "/api/v1/auth")
        check(r["pin_set"] and not r["authenticated"], "PIN survived the restart (NVS)")
        status, r, _ = board.json("POST", "/api/v1/auth/login", {"pin": "0000"})
        check(status == 401, "wrong PIN rejected")
        status, r, headers = board.json("POST", "/api/v1/auth/login", {"pin": "2468"})
        check(status == 200, "right PIN accepted")
        session = (headers.get("Set-Cookie") or "").split(";")[0]
        status, d, _ = board.json("GET", "/api/v1/debug", cookie=session)
        check(status == 200 and d["info"]["version"] and d["info"]["reset_reason"]
              and "BeachRef firmware starting" in d["log"], "Debug: version, restart reason and the boot log")
        status, r, _ = board.json("GET", "/api/v1/players")
        check(any(p["name"] == "Kirill" for p in r["players"]), "player list survived the restart (LittleFS)")
        print("QEMU smoke test passed", flush=True)
        return 0
    except AssertionError as e:
        print(f"\nQEMU smoke test FAILED: {e}\n--- last log lines ---", file=sys.stderr)
        for log in logs:
            if log.exists():
                print(f"[{log.name}]", file=sys.stderr)
                print("\n".join(log.read_text(errors="replace").splitlines()[-40:]), file=sys.stderr)
        return 1
    finally:
        if board:
            board.stop()


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("mode", nargs="?", choices=["run", "smoke"], default="run")
    ap.add_argument("--build-dir", default=str(FIRMWARE / "build-qemu"))
    ap.add_argument("--port", type=int, default=8080, help="host port for the board's HTTP server")
    ap.add_argument("--fresh", action="store_true", help="start with empty NVS and LittleFS")
    args = ap.parse_args()
    if not shutil.which("idf.py"):
        default = Path.home() / "esp" / "esp-idf" / "export.sh"
        hint = f". {default}" if default.exists() else ". <path to esp-idf>/export.sh"
        sys.exit(f"idf.py not found: set up ESP-IDF in this terminal first:\n    {hint}\n"
                 "then run this script again.")
    build_dir = Path(args.build_dir).resolve()
    if args.mode == "smoke":
        return smoke(build_dir, args.port)
    return run(build_dir, args.port, args.fresh)


if __name__ == "__main__":
    sys.exit(main())
