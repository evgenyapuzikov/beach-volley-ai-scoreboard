#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""BeachRef 64x32 LED simulator server (Python standard library only).

Runs the native ``beachref_sim`` (real MatchEngine + display_ui renderer) as a
child process and serves a browser page that draws its frames as LEDs.

    python simulator/server.py --sim build/simulator/beachref_sim
    # then open http://localhost:8064

Endpoints:
    GET  /                 the simulator page (web/)
    POST /api/cmd          JSON command forwarded to beachref_sim (see sim/session.hpp)
    GET  /api/frame        latest frame + status
    GET  /api/stream       Server-Sent Events: a frame whenever the picture or status changes
"""

from __future__ import annotations

import argparse
import json
import os
import shutil
import subprocess
import sys
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent
WEB_DIR = ROOT / "web"
STATIC_FILES = {
    "/": ("index.html", "text/html; charset=utf-8"),
    "/index.html": ("index.html", "text/html; charset=utf-8"),
    "/app.js": ("app.js", "text/javascript; charset=utf-8"),
    "/style.css": ("style.css", "text/css; charset=utf-8"),
}
# Commands the browser may send. "quit" is reserved for the server itself.
ALLOWED_COMMANDS = {
    "start_match", "add_point", "undo_last_point", "swap_sides", "set_sides",
    "reset_match", "set_device", "boot", "status", "state", "summary", "frame",
    "query_status", "show_text", "tool", "set_commentary",
}
MAX_BODY = 16 * 1024
STREAM_INTERVAL_S = 0.05  # 20 fps polling of the sim, sent only on change


class Sim:
    """Thread-safe line-protocol client for the beachref_sim child process."""

    def __init__(self, exe: str):
        self._proc = subprocess.Popen(
            [exe],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            bufsize=1,
        )
        self._lock = threading.Lock()

    def call(self, request: dict) -> dict:
        line = json.dumps(request, ensure_ascii=False)
        with self._lock:
            if self._proc.poll() is not None:
                raise RuntimeError(f"beachref_sim exited with code {self._proc.returncode}")
            assert self._proc.stdin and self._proc.stdout
            self._proc.stdin.write(line + "\n")
            self._proc.stdin.flush()
            reply = self._proc.stdout.readline()
        if not reply:
            raise RuntimeError("beachref_sim closed its output")
        return json.loads(reply)

    def close(self) -> None:
        try:
            self.call({"cmd": "quit"})
        except Exception:  # already gone
            pass
        try:
            self._proc.wait(timeout=2)
        except subprocess.TimeoutExpired:
            self._proc.kill()


def find_sim(explicit: str | None) -> str:
    candidates = [explicit, os.environ.get("BEACHREF_SIM")]
    repo = ROOT.parent
    for build in ["build", "build/gcc", "build/clang", "out/build"]:
        for sub in ["simulator", "simulator/Release", "simulator/Debug"]:
            for name in ["beachref_sim", "beachref_sim.exe"]:
                candidates.append(str(repo / build / sub / name))
    candidates.append(shutil.which("beachref_sim"))
    for c in candidates:
        if c and Path(c).is_file():
            return c
    sys.exit("beachref_sim not found: build it (cmake --build build) or pass --sim PATH")


def make_handler(sim: Sim):
    class Handler(BaseHTTPRequestHandler):
        server_version = "BeachRefSim/1.0"

        def log_message(self, fmt, *args):  # quieter console
            if os.environ.get("BEACHREF_SIM_VERBOSE"):
                super().log_message(fmt, *args)

        def _send_json(self, obj: dict, status: int = 200) -> None:
            body = json.dumps(obj).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            path = self.path.split("?", 1)[0]
            if path in STATIC_FILES:
                name, ctype = STATIC_FILES[path]
                data = (WEB_DIR / name).read_bytes()
                self.send_response(200)
                self.send_header("Content-Type", ctype)
                self.send_header("Content-Length", str(len(data)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(data)
            elif path == "/api/frame":
                self._send_json(sim.call({"cmd": "frame"}))
            elif path == "/api/stream":
                self._stream()
            else:
                self.send_error(HTTPStatus.NOT_FOUND)

        def do_POST(self):
            if self.path != "/api/cmd":
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            length = int(self.headers.get("Content-Length") or 0)
            if length <= 0 or length > MAX_BODY:
                self._send_json({"ok": False, "error": "bad request body size"}, 400)
                return
            try:
                req = json.loads(self.rfile.read(length))
            except (ValueError, UnicodeDecodeError):
                self._send_json({"ok": False, "error": "body must be JSON"}, 400)
                return
            if not isinstance(req, dict) or req.get("cmd") not in ALLOWED_COMMANDS:
                self._send_json({"ok": False, "error": "unknown or missing cmd"}, 400)
                return
            req.pop("now_ms", None)  # the browser runs on the sim's real clock
            self._send_json(sim.call(req))

        def _stream(self):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.send_header("Connection", "keep-alive")
            self.end_headers()
            last = None
            try:
                while True:
                    frame = sim.call({"cmd": "frame"})
                    key = (frame.get("rgb"), json.dumps(frame.get("status"), sort_keys=True))
                    if key != last:
                        last = key
                        self.wfile.write(b"data: " + json.dumps(frame).encode("utf-8") + b"\n\n")
                        self.wfile.flush()
                    time.sleep(STREAM_INTERVAL_S)
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
                pass  # browser went away
            except RuntimeError:
                pass  # beachref_sim stopped (server shutting down): end the stream

    return Handler


def serve(sim_exe: str, host: str, port: int) -> tuple[ThreadingHTTPServer, Sim]:
    sim = Sim(sim_exe)
    httpd = ThreadingHTTPServer((host, port), make_handler(sim))
    httpd.daemon_threads = True
    return httpd, sim


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sim", help="path to beachref_sim (default: search build/ or $BEACHREF_SIM)")
    ap.add_argument("--host", default="127.0.0.1", help="bind address (default: localhost only)")
    ap.add_argument("--port", type=int, default=8064)
    args = ap.parse_args()

    httpd, sim = serve(find_sim(args.sim), args.host, args.port)
    print(f"BeachRef simulator on http://{args.host}:{httpd.server_address[1]}  (Ctrl+C to stop)")
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()
        sim.close()


if __name__ == "__main__":
    main()
