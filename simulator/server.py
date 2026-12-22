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
    /admin/                the admin SPA (web_ui/), as served by the device at /
    /api/v1/...            admin REST API (docs/rest_api.md), answered by beachref_sim with
                           the board's own C++ code (firmware/components/admin_core)
    /api/v1/events         Server-Sent Events: the match status whenever it changes
    /watch                 watch protocol (docs/watch_protocol.md, admin_core)
    /api/voice             with --voice: GET = what is on, POST = a WAV clip to act on
                           (simulator/voice/web_voice.py); /clips/<id>.wav its replies
    /healthz               "ok" (for container health checks)
"""

from __future__ import annotations

import argparse
import json
import os
import re
import shlex
import shutil
import subprocess
import sys
import threading
import time
from http import HTTPStatus
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROOT = Path(__file__).resolve().parent
VOICE_DIR = ROOT / "voice"
WEB_DIR = ROOT / "web"
WEB_UI_DIR = ROOT.parent / "web_ui"
PERSONAS_DIR = ROOT.parent / "prompts" / "personas"
# The admin SPA, served by the board at / and here under /admin/.
ADMIN_FILES = {
    "/admin": None,  # redirect to /admin/
    "/admin/": ("index.html", "text/html; charset=utf-8"),
    "/admin/index.html": ("index.html", "text/html; charset=utf-8"),
    "/admin/app.js": ("app.js", "text/javascript; charset=utf-8"),
    "/admin/style.css": ("style.css", "text/css; charset=utf-8"),
}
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
    "query_status", "show_text", "tool", "set_commentary", "set_climate", "show_climate",
    "local_command", "change_settings", "start_timeout", "end_timeout", "show_address",
    "change_brightness", "start_timer", "stop_timer",
}
MAX_BODY = 16 * 1024
DISCARD_MAX = 4 * 1024 * 1024  # rejected bodies up to this size are read and dropped
STREAM_INTERVAL_S = 0.05  # 20 fps polling of the sim, sent only on change
EVENTS_INTERVAL_S = 0.25  # admin status stream
EVENTS_PING_S = 15  # keep-alive comment on a quiet stream
SIM_TIMEOUT_S = 10.0


def _readline_timeout(pipe, timeout: float) -> str:
    box: list[str] = []

    def _read() -> None:
        try:
            box.append(pipe.readline())
        except Exception:
            box.append("")

    t = threading.Thread(target=_read, daemon=True)
    t.start()
    t.join(timeout)
    if t.is_alive():
        raise TimeoutError("beachref_sim timed out")
    return box[0] if box else ""


class Sim:
    """Thread-safe line-protocol client for the beachref_sim child process."""

    def __init__(self, exe: str | list[str], args: list[str] | None = None,
                 timeout_s: float = SIM_TIMEOUT_S, auto_restart: bool = True):
        self._cmd = ([exe] if isinstance(exe, str) else list(exe)) + (args or [])
        self._timeout_s = timeout_s
        self.auto_restart = auto_restart
        self._closed = False
        self._lock = threading.RLock()
        # Called as fn(request, response) after every call, outside the lock.
        self.listeners: list = []
        # Called inside the lock right after auto-restarting a crashed child.
        self.on_restart: list = []
        self._spawn()

    def _spawn(self) -> None:
        self._proc = subprocess.Popen(
            self._cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            text=True,
            encoding="utf-8",
            bufsize=1,
        )

    def alive(self) -> bool:
        return not self._closed and self._proc.poll() is None

    def call(self, request: dict) -> dict:
        line = json.dumps(request, ensure_ascii=False)
        with self._lock:
            if self._proc.poll() is not None:
                if self._closed or not self.auto_restart:
                    raise RuntimeError(f"beachref_sim exited with code {self._proc.returncode}")
                self._spawn()
                for fn in self.on_restart:
                    fn()
            assert self._proc.stdin and self._proc.stdout
            self._proc.stdin.write(line + "\n")
            self._proc.stdin.flush()
            try:
                reply = _readline_timeout(self._proc.stdout, self._timeout_s)
            except TimeoutError as e:
                self._proc.kill()
                self._proc.wait()
                raise RuntimeError("beachref_sim timed out") from e
        if not reply:
            raise RuntimeError("beachref_sim closed its output")
        resp = json.loads(reply)
        for fn in self.listeners:
            fn(request, resp)
        return resp

    def close(self) -> None:
        self._closed = True
        try:
            self.call({"cmd": "quit"})
        except Exception:  # already gone
            pass
        # Hold the lock so no other thread (e.g. an SSE stream) writes while the
        # process exits; a write that raced the quit may still sit in the pipe
        # buffer, so closing a dead pipe can raise — that's harmless here.
        with self._lock:
            try:
                self._proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                self._proc.kill()
                self._proc.wait()
            for pipe in (self._proc.stdin, self._proc.stdout):
                if pipe:
                    try:
                        pipe.close()
                    except (OSError, ValueError):
                        pass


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


def sim_path(path: str, sim_cmd: str | list[str]) -> str:
    """A path as the beachref_sim process sees it: D:\\x -> /mnt/d/x when the
    simulator runs inside WSL (--sim-cmd "wsl ...")."""
    first = Path(sim_cmd if isinstance(sim_cmd, str) else sim_cmd[0]).name.lower()
    p = Path(path).resolve()
    if first in ("wsl", "wsl.exe") and p.drive.endswith(":"):
        return "/mnt/" + p.drive[0].lower() + p.as_posix()[2:]
    return str(p)


class AdminBridge:
    """Serves the admin SPA and the status event stream; every other admin
    request goes to admin_core inside beachref_sim (the "http" command)."""

    def __init__(self, sim: Sim, pin: str | None = None, watch_token: str | None = None):
        self.sim = sim
        self.pin = pin
        self.watch_token = watch_token
        self._configure()
        sim.on_restart.append(self._configure)

    def _configure(self) -> None:
        # Local voice commands (prompts/commands.json): the C++ router in beachref_sim.
        commands = ROOT.parent / "prompts" / "commands.json"
        if commands.is_file():
            r = self.sim.call({"cmd": "set_commands", "json": commands.read_text(encoding="utf-8")})
            if not r.get("ok"):
                raise SystemExit(f"prompts/commands.json: {r.get('error')}")
        names = sorted(p.stem for p in PERSONAS_DIR.glob("*.json")) if PERSONAS_DIR.is_dir() else []
        config = {"cmd": "admin_config", "personas": names or ["classic"]}
        if self.watch_token:  # memory-only secret in the simulator: set at every start
            config["watch_token"] = self.watch_token
        r = self.sim.call(config)
        if not r.get("ok"):
            raise SystemExit(f"--watch-token: {r.get('error')}")
        if self.pin and not self._call("GET", "/api/v1/auth")[2].get("pin_set"):
            status, _, body = self._call("PUT", "/api/v1/auth/pin", {"pin": self.pin})
            if status != 200:
                raise SystemExit(f"--pin: {body.get('error')}")

    def _call(self, method: str, target: str, data: dict | None = None):
        body = json.dumps(data) if data is not None else ""
        headers = [["Content-Type", "application/json"]] if (body or method in ("POST", "PUT", "DELETE")) else []
        r = self.sim.call({"cmd": "http", "method": method, "target": target, "headers": headers, "body": body})
        return r["status"], r["headers"], json.loads(r["body"])

    def handle(self, method: str, raw_path: str, headers, body: bytes, client: str = ""):
        """Returns (status, extra_headers, body_bytes, content_type), or
        ("stream", generator) for Server-Sent Events."""
        path = raw_path.split("?", 1)[0]
        if path in ADMIN_FILES and method == "GET":
            if ADMIN_FILES[path] is None:
                return (301, [("Location", "/admin/")], b"", "text/plain")
            name, ctype = ADMIN_FILES[path]
            return (200, [("Cache-Control", "no-store")], (WEB_UI_DIR / name).read_bytes(), ctype)
        if path == "/api/v1/events" and method == "GET":
            return ("stream", self._events())
        r = self.sim.call({
            "cmd": "http", "method": method, "target": raw_path,
            "headers": [[k, v] for k, v in headers.items()],
            # The simulator's JSON reader takes no NUL characters (binary bodies, e.g. a firmware image).
            "body": body.decode("utf-8", "replace").replace(chr(0), chr(0xFFFD)),
            "client": client,
        })
        if not r.get("ok"):
            msg = json.dumps({"ok": False, "error": r.get("error", "simulator error")}).encode("utf-8")
            return (500, [], msg, "application/json")
        return (r["status"], [tuple(h) for h in r["headers"]], r["body"].encode("utf-8"), r["content_type"])

    def _events(self):
        """Server-Sent Events: the status whenever it changes."""
        last = None
        sent = time.monotonic()
        while True:
            st = self.sim.call({"cmd": "status"})["status"]
            key = json.dumps(st, sort_keys=True)
            if key != last:
                last = key
                sent = time.monotonic()
                yield ("data: " + json.dumps({"status": st}) + "\n\n").encode("utf-8")
            elif time.monotonic() - sent >= EVENTS_PING_S:
                # A comment: the write fails when the browser is gone, which
                # ends this thread (a quiet board has nothing else to send).
                sent = time.monotonic()
                yield b": ping\n\n"
            time.sleep(EVENTS_INTERVAL_S)


WATCH_LOG_BODY = 1000  # characters of the request body kept in the log
WATCH_LOG_FIELD = 200  # and of the path and each header
WATCH_PATHS = ("/watch",)  # open watch endpoint, logged one line per request


def _redact_watch_path(path: str) -> str:
    return re.sub(r'([?&]token=)[^&]*', r'\1***', path, flags=re.IGNORECASE)


def watch_log_line(client: str, method: str, path: str, headers, body: bytes,
                   status: int, reply: bytes) -> str:
    """One log line per /watch request (what the watch sent and what it got).
    JSON keeps odd payloads on one line."""
    text = body.decode("utf-8", errors="replace")
    return "watch: " + json.dumps({
        "time": time.strftime("%Y-%m-%d %H:%M:%S"),
        "from": (headers.get("X-Forwarded-For") or client)[:WATCH_LOG_FIELD],
        "agent": headers.get("User-Agent", "")[:WATCH_LOG_FIELD],
        "method": method,
        "path": _redact_watch_path(path)[:WATCH_LOG_FIELD],
        "type": headers.get("Content-Type", "")[:WATCH_LOG_FIELD],
        "body": text[:WATCH_LOG_BODY] + ("..." if len(text) > WATCH_LOG_BODY else ""),
        "status": status,
        "reply": reply[:200].decode("utf-8", errors="replace"),
    })


def _parse_content_length(headers) -> int | None:
    raw = headers.get("Content-Length")
    if raw is None or raw == "":
        return 0
    raw = raw.strip()
    if not raw.isdigit():
        return None
    return int(raw)


def _client_ip(headers, direct_ip: str, trust_proxy: bool) -> str:
    if trust_proxy:
        xff = (headers.get("X-Forwarded-For") or "").strip()
        if xff:
            hop = xff.split(",")[-1].strip()
            if hop:
                return hop
    return direct_ip


def make_handler(sim: Sim, admin: AdminBridge, voice=None, log=print, trust_proxy: bool = False):
    class Handler(BaseHTTPRequestHandler):
        server_version = "BeachRefSim/1.0"
        # Seconds a client may stay silent mid-request (or not take a reply)
        # before its thread is freed.
        timeout = 30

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

        def _admin(self, method: str) -> bool:
            path = self.path.split("?", 1)[0]
            if not (path.startswith("/api/v1/") or path.startswith("/admin") or path in WATCH_PATHS):
                return False
            length = _parse_content_length(self.headers)
            if length is None:
                self.close_connection = True
                self._send_json({"ok": False, "error": "bad Content-Length"}, 400)
                return True
            if length > MAX_BODY:
                self._discard_body(length)
                self._send_json({"ok": False, "error": "body too large"}, 413)
                return True
            body = self.rfile.read(length) if length else b""
            client = _client_ip(self.headers, self.client_address[0], trust_proxy)
            result = admin.handle(method, self.path, self.headers, body, client)
            if result[0] == "stream":
                self._sse(result[1])
                return True
            status, extra, payload, ctype = result
            if path in WATCH_PATHS:
                log(watch_log_line(client, method, self.path, self.headers, body, status, payload))
            self.send_response(status)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(payload)))
            self.send_header("Cache-Control", "no-store")
            for k, v in extra:
                self.send_header(k, v)
            self.end_headers()
            self.wfile.write(payload)
            return True

        def _sse(self, gen):
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-store")
            self.end_headers()
            try:
                for chunk in gen:
                    self.wfile.write(chunk)
                    self.wfile.flush()
            except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError, RuntimeError):
                pass

        def do_PUT(self):
            if not self._admin("PUT"):
                self.send_error(HTTPStatus.NOT_FOUND)

        def do_DELETE(self):
            if not self._admin("DELETE"):
                self.send_error(HTTPStatus.NOT_FOUND)

        def _send_bytes(self, data: bytes, ctype: str, cache: str = "no-store") -> None:
            self.send_response(200)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Cache-Control", cache)
            self.end_headers()
            self.wfile.write(data)

        def _discard_body(self, length: int) -> None:
            """Reads and drops a rejected request body (up to DISCARD_MAX), so the
            client gets the error reply: answering while it is still sending makes
            Windows reset the connection before the client reads the reply."""
            if length > DISCARD_MAX:
                self.close_connection = True
                return
            while length > 0:
                chunk = self.rfile.read(min(length, 64 * 1024))
                if not chunk:
                    break
                length -= len(chunk)

        def _voice_post(self) -> None:
            length = _parse_content_length(self.headers)
            if length is None:
                self.close_connection = True
                self._send_json({"ok": False, "error": "bad Content-Length"}, 400)
                return
            if length <= 0 or length > voice.max_body:
                self._discard_body(length)
                self._send_json({"ok": False, "error": "bad audio size"}, 413 if length > 0 else 400)
                return
            status, body = voice.handle(self.rfile.read(length))
            self._send_json(body, status)

        def do_GET(self):
            if self._admin("GET"):
                return
            path = self.path.split("?", 1)[0]
            if path == "/healthz":
                if not sim.alive():
                    self._send_json({"ok": False, "error": "beachref_sim not running"}, 503)
                    return
                self._send_bytes(b"ok", "text/plain")
            elif path == "/api/voice":
                if voice is None:
                    self._send_json({"ok": False, "error": "voice control is off (server.py --voice)"}, 404)
                else:
                    self._send_json(voice.info())
            elif path.startswith("/clips/") and path.endswith(".wav") and voice is not None:
                clip = voice.clip(path[len("/clips/"):-len(".wav")])
                if clip:
                    self._send_bytes(clip.read_bytes(), "audio/wav", "public, max-age=3600")
                else:
                    self.send_error(HTTPStatus.NOT_FOUND)
            elif path in STATIC_FILES:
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
            if self._admin("POST"):
                return
            if self.path == "/api/voice" and voice is not None:
                self._voice_post()
                return
            if self.path != "/api/cmd":
                self.send_error(HTTPStatus.NOT_FOUND)
                return
            ctype = (self.headers.get("Content-Type") or "").split(";", 1)[0].strip().lower()
            length = _parse_content_length(self.headers)
            if length is None:
                self.close_connection = True
                self._send_json({"ok": False, "error": "bad Content-Length"}, 400)
                return
            if ctype != "application/json":
                if length > 0:
                    self._discard_body(length)
                self._send_json({"ok": False, "error": "Content-Type must be application/json"}, 415)
                return
            if length <= 0 or length > MAX_BODY:
                self._discard_body(length)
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


def serve(sim_exe: str | list[str], host: str, port: int, state_path: str | None = None,
          pin: str | None = None, voice_factory=None,
          log=lambda line: print(line, flush=True),
          watch_token: str | None = None,
          trust_proxy: bool | None = None) -> tuple[ThreadingHTTPServer, Sim]:
    """voice_factory(sim) -> web_voice.VoiceService turns on /api/voice.
    log(line) receives one line per /watch request."""
    if trust_proxy is None:
        trust_proxy = os.environ.get("BEACHREF_TRUST_PROXY") == "1"
    sim = Sim(sim_exe, ["--state", sim_path(state_path, sim_exe)] if state_path else None)
    admin = AdminBridge(sim, pin, watch_token)
    voice = voice_factory(sim) if voice_factory else None
    httpd = ThreadingHTTPServer((host, port), make_handler(sim, admin, voice, log, trust_proxy=trust_proxy))
    httpd.daemon_threads = True
    return httpd, sim


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sim", help="path to beachref_sim (default: search build/ or $BEACHREF_SIM)")
    ap.add_argument("--sim-cmd", help='command line that starts beachref_sim, e.g. on Windows with the '
                    'binary built in WSL: "wsl -d Ubuntu -- /home/me/build/simulator/beachref_sim"')
    ap.add_argument("--host", default="127.0.0.1",
                    help="bind address (default: this computer only; 0.0.0.0 = reachable on your network)")
    ap.add_argument("--port", type=int, default=8064)
    ap.add_argument("--state", default=str(ROOT / ".sim_state.json"),
                    help="admin settings/history/players file (git-ignored; never holds secrets)")
    ap.add_argument("--watch-token", default=os.environ.get("BEACHREF_WATCH_TOKEN") or None,
                    help="token /watch requires ($BEACHREF_WATCH_TOKEN)")
    ap.add_argument("--pin", default=os.environ.get("BEACHREF_ADMIN_PIN") or None,
                    help="set this admin PIN at startup if none is set yet ($BEACHREF_ADMIN_PIN)")
    ap.add_argument("--trust-proxy", action="store_true",
                    default=os.environ.get("BEACHREF_TRUST_PROXY") == "1",
                    help="use rightmost X-Forwarded-For IP for PIN lockout/logs ($BEACHREF_TRUST_PROXY=1)")
    v = ap.add_argument_group("voice control on the page (needs: pip install -r simulator/voice/requirements.txt)")
    v.add_argument("--voice", action="store_true", help="turn on /api/voice and the page's talk button")
    v.add_argument("--llm", choices=["gemini", "openrouter", "openrouter_audio", "openai", "anthropic", "groq", "fake", "none"],
                   default=os.environ.get("BEACHREF_LLM", "gemini"),
                   help="AI referee for anything that is not a local command, when no key is set on the admin "
                        "page; the key comes from GEMINI_API_KEY / OPENROUTER_API_KEY / OPENAI_API_KEY / "
                        "ANTHROPIC_API_KEY / GROQ_API_KEY or simulator/voice/.env (default: gemini)")
    v.add_argument("--llm-model", default=os.environ.get("BEACHREF_LLM_MODEL", ""),
                   help="model for --llm (default: the provider's)")
    v.add_argument("--no-local", action="store_true", help="skip local commands (Vosk)")
    v.add_argument("--vosk-model", default=os.environ.get("BEACHREF_VOSK_MODEL") or None,
                   help="Vosk model directory (default: download the small English one)")
    v.add_argument("--persona", default=os.environ.get("BEACHREF_PERSONA", "classic"))
    v.add_argument("--commentary", choices=["silent", "helpful", "trash_talk"],
                   default=os.environ.get("BEACHREF_COMMENTARY") or None)
    v.add_argument("--voice-per-minute", type=int, default=int(os.environ.get("BEACHREF_VOICE_PER_MINUTE", 20)),
                   help="voice requests per minute, all users together (0 = no limit)")
    v.add_argument("--llm-per-day", type=int, default=int(os.environ.get("BEACHREF_LLM_PER_DAY", 300)),
                   help="AI referee turns per UTC day (0 = no limit)")
    v.add_argument("--max-seconds", type=float, default=6.0, help="longest voice clip")
    args = ap.parse_args()

    voice_factory = None
    if args.voice:
        sys.path.insert(0, str(VOICE_DIR))
        from harness import load_dotenv
        import web_voice
        import providers
        load_dotenv(VOICE_DIR / ".env")
        key = providers.env_key(args.llm) if args.llm in providers.NAMES else None
        voice_factory = lambda s: web_voice.build(  # noqa: E731
            s, local=not args.no_local, llm=args.llm, vosk_model=args.vosk_model, persona=args.persona,
            commentary=args.commentary, per_minute=args.voice_per_minute, llm_per_day=args.llm_per_day,
            max_seconds=args.max_seconds, api_key=key, model=args.llm_model)

    sim = shlex.split(args.sim_cmd, posix=os.name != "nt") if args.sim_cmd else find_sim(args.sim)
    httpd, sim = serve(sim, args.host, args.port, args.state, args.pin, voice_factory,
                       watch_token=args.watch_token, trust_proxy=args.trust_proxy)
    port = httpd.server_address[1]
    print(f"BeachRef simulator on http://127.0.0.1:{port}/  - admin UI http://127.0.0.1:{port}/admin/")
    if args.host == "0.0.0.0":
        print("Reachable on your network as http://<this computer's IP>:%d/ - set an admin PIN!" % port)
    print("Ctrl+C to stop")
    try:
        httpd.serve_forever()
    except KeyboardInterrupt:
        pass
    finally:
        httpd.server_close()
        sim.close()


if __name__ == "__main__":
    main()
