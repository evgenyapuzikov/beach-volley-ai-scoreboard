# SPDX-License-Identifier: MIT
"""Mock of the BeachRef admin REST API (/api/v1, /garmin-score).

Reference implementation of docs/rest_api.md for the web_ui/ SPA and tests;
the ESP32 firmware implements the same contract in Phase 4. Match actions go
through beachref_sim (real MatchEngine + voice_core ToolDispatcher).

Security model (CLAUDE.md invariant #3 and the agreed PIN scope):
  * Score controls, status, history/players reads and /garmin-score are open
    to anyone on the board's network.
  * Settings, LLM, Wi-Fi, Garmin mapping and deletions need a PIN session
    once a PIN is set. There is no default PIN: until one is set, everything
    is open and the UI asks for one.
  * The PIN is stored only as a salted PBKDF2 hash. The LLM API key and Wi-Fi
    passwords are write-only and kept in memory only — never written to the
    state file (the device stores them encrypted in NVS).
"""

from __future__ import annotations

import copy
import hashlib
import hmac
import json
import secrets
import threading
import time
from pathlib import Path
from urllib.parse import parse_qs, unquote

ROOT = Path(__file__).resolve().parent
REPO = ROOT.parent
WEB_UI_DIR = REPO / "web_ui"
PERSONAS_DIR = REPO / "prompts" / "personas"

SESSION_COOKIE = "beachref_session"
SESSION_TTL_S = 12 * 3600
MAX_FAILED_LOGINS = 5
LOCKOUT_S = 60
PBKDF2_ROUNDS = 100_000

PROVIDERS = ["gemini", "openai", "groq"]
LANGUAGES = ["en"]
COMMENTARY = ["silent", "helpful", "trash_talk"]
BRIGHTNESS_MODES = ["day", "sunset"]

STATIC = {
    "/admin": None,  # redirect to /admin/
    "/admin/": ("index.html", "text/html; charset=utf-8"),
    "/admin/index.html": ("index.html", "text/html; charset=utf-8"),
    "/admin/app.js": ("app.js", "text/javascript; charset=utf-8"),
    "/admin/style.css": ("style.css", "text/css; charset=utf-8"),
}

# /api/v1/match/<action> -> voice tool name
MATCH_ACTIONS = {
    "start": "start_match",
    "point": "add_point",
    "undo": "undo_last_point",
    "swap": "swap_sides",
    "sides": "set_sides",
    "reset": "reset_match",
    "text": "show_text",
}
# Engine-state errors (HTTP 409) as opposed to bad requests (HTTP 400).
STATE_ERRORS = {"match_over", "nothing_to_undo", "invalid_state"}

DEFAULT_STATE = {
    "version": 1,
    "pin": None,  # {"salt": hex, "hash": hex}
    "settings": {
        "persona": "classic",
        "language": "en",
        "commentary": "helpful",
        "speech_rate": 1.0,
        "volume": 70,
        "brightness_day": 100,
        "brightness_sunset": 40,
        "brightness_mode": "day",
    },
    "llm": {"provider": "gemini", "model": "gemini-2.5-flash"},
    "wifi": {"networks": []},  # [{"ssid", "priority"}] — passwords never stored here
    "garmin": {"team_field": "team", "home_field": "home", "away_field": "away", "home_team": "A"},
    "history": [],
    "players": None,  # PlayerRegistry JSON string
}
MAX_HISTORY = 50


class ApiError(Exception):
    def __init__(self, status: int, message: str):
        super().__init__(message)
        self.status = status
        self.message = message


def _json_body(body: bytes) -> dict:
    if not body:
        return {}
    try:
        data = json.loads(body)
    except (ValueError, UnicodeDecodeError):
        raise ApiError(400, "body must be JSON")
    if not isinstance(data, dict):
        raise ApiError(400, "body must be a JSON object")
    return data


def _int_in(data: dict, key: str, lo: int, hi: int):
    v = data[key]
    if not isinstance(v, int) or isinstance(v, bool) or not lo <= v <= hi:
        raise ApiError(400, f'"{key}" must be an integer {lo}..{hi}')
    return v


def _one_of(data: dict, key: str, allowed: list):
    v = data[key]
    if v not in allowed:
        raise ApiError(400, f'"{key}" must be one of {", ".join(map(str, allowed))}')
    return v


class AdminApi:
    def __init__(self, sim, state_path: Path | None = None, pin: str | None = None):
        self.sim = sim
        self.state_path = Path(state_path) if state_path else None
        self.lock = threading.RLock()
        self.state = copy.deepcopy(DEFAULT_STATE)
        if self.state_path and self.state_path.is_file():
            loaded = json.loads(self.state_path.read_text(encoding="utf-8"))
            for k in DEFAULT_STATE:
                if k in loaded:
                    self.state[k] = loaded[k]
        # Memory-only secrets.
        self.llm_api_key = ""
        self.wifi_passwords: dict[str, str] = {}
        self.sessions: dict[str, float] = {}
        self.failed_logins = 0
        self.locked_until = 0.0
        if pin and not self.state["pin"]:
            self._set_pin(pin)
        if self.state["players"]:
            self.sim.call({"cmd": "players_load", "json": self.state["players"]})
        self.sim.call({"cmd": "set_commentary", "level": self.state["settings"]["commentary"]})
        sim.listeners.append(self._on_sim_response)

    # ---- persistence ---------------------------------------------------------------

    def _save(self) -> None:
        if not self.state_path:
            return
        tmp = self.state_path.with_suffix(".tmp")
        tmp.write_text(json.dumps(self.state, indent=2), encoding="utf-8")
        tmp.replace(self.state_path)

    def _save_players(self) -> None:
        resp = self.sim.call({"cmd": "players"})
        with self.lock:
            self.state["players"] = json.dumps(resp["players"], separators=(",", ":"))
            self._save()

    def _on_sim_response(self, request: dict, resp: dict) -> None:
        """Record finished matches (whatever triggered the point) in history."""
        if not resp.get("ok") or not resp.get("events", {}).get("match_won"):
            return
        summary = self.sim.call({"cmd": "summary"})["summary"]
        summary["finished_at"] = int(time.time())
        with self.lock:
            self.state["history"].insert(0, summary)
            del self.state["history"][MAX_HISTORY:]
        self._save_players()  # also saves the state file

    # ---- PIN & sessions ---------------------------------------------------------------

    def _hash(self, pin: str, salt: bytes) -> str:
        return hashlib.pbkdf2_hmac("sha256", pin.encode(), salt, PBKDF2_ROUNDS).hex()

    def _set_pin(self, pin: str) -> None:
        if not (isinstance(pin, str) and pin.isdigit() and 4 <= len(pin) <= 8):
            raise ApiError(400, "PIN must be 4-8 digits")
        salt = secrets.token_bytes(16)
        self.state["pin"] = {"salt": salt.hex(), "hash": self._hash(pin, salt)}
        self.sessions.clear()  # log everyone out
        self._save()

    def _pin_ok(self, pin) -> bool:
        p = self.state["pin"]
        if not p or not isinstance(pin, str):
            return False
        return hmac.compare_digest(self._hash(pin, bytes.fromhex(p["salt"])), p["hash"])

    def _session(self, headers) -> str | None:
        cookie = headers.get("Cookie") or ""
        for part in cookie.split(";"):
            name, _, value = part.strip().partition("=")
            if name == SESSION_COOKIE and value in self.sessions:
                if self.sessions[value] > time.time():
                    return value
                del self.sessions[value]
        return None

    def _authorized(self, headers) -> bool:
        return self.state["pin"] is None or self._session(headers) is not None

    def _require_auth(self, headers) -> None:
        if not self._authorized(headers):
            raise ApiError(401, "PIN required")

    # ---- request entry point ------------------------------------------------------------

    def handle(self, method: str, raw_path: str, headers, body: bytes):
        """Returns (status, extra_headers, body_bytes, content_type), or
        ("stream", generator) for Server-Sent Events."""
        path, _, query = raw_path.partition("?")
        path = unquote(path)
        try:
            if method in ("POST", "PUT", "DELETE") and path != "/garmin-score" and body:
                ctype = (headers.get("Content-Type") or "").split(";")[0].strip()
                if ctype != "application/json":
                    raise ApiError(415, "Content-Type must be application/json")
            if path in STATIC:
                return self._static(path)
            if path == "/garmin-score":
                return self._ok(self._garmin(method, query, body))
            if path == "/api/v1/events" and method == "GET":
                return ("stream", self._events())
            if not path.startswith("/api/v1/"):
                raise ApiError(404, "not found")
            with self.lock:
                result = self._route(method, path[len("/api/v1/"):], headers, body)
            if isinstance(result, tuple):
                return result
            return self._ok(result)
        except ApiError as e:
            return self._json(e.status, {"ok": False, "error": e.message})

    def _json(self, status, obj, extra=None):
        return (status, extra or [], json.dumps(obj).encode("utf-8"), "application/json")

    def _ok(self, obj):
        return self._json(200, obj)

    def _static(self, path):
        if STATIC[path] is None:
            return (301, [("Location", "/admin/")], b"", "text/plain")
        name, ctype = STATIC[path]
        return (200, [("Cache-Control", "no-store")], (WEB_UI_DIR / name).read_bytes(), ctype)

    def _route(self, method, route, headers, body):
        parts = route.strip("/").split("/")
        head = parts[0]
        data = _json_body(body) if method in ("POST", "PUT") else {}

        # -- auth
        if head == "auth":
            sub = parts[1] if len(parts) > 1 else ""
            if method == "GET" and sub == "":
                return {"ok": True, "pin_set": self.state["pin"] is not None,
                        "authenticated": self._authorized(headers),
                        "locked_seconds": max(0, int(self.locked_until - time.time()))}
            if method == "POST" and sub == "login":
                return self._login(data)
            if method == "POST" and sub == "logout":
                token = self._session(headers)
                self.sessions.pop(token, None)
                return self._json(200, {"ok": True},
                                  [("Set-Cookie", f"{SESSION_COOKIE}=; Max-Age=0; Path=/; HttpOnly; SameSite=Strict")])
            if method == "PUT" and sub == "pin":
                if self.state["pin"] is not None:
                    self._require_auth(headers)
                    if not self._pin_ok(data.get("current_pin")):
                        raise ApiError(403, "current PIN is wrong")
                self._set_pin(data.get("pin"))
                return self._login({"pin": data.get("pin")})  # stay logged in
            raise ApiError(404, "not found")

        # -- open: status, options, match, history/players reads
        if head == "status" and method == "GET":
            st = self.sim.call({"cmd": "status"})["status"]
            frame = self.sim.call({"cmd": "frame"})
            return {"ok": True, "status": st, "screen": frame["screen"], "banner": frame["banner"]}
        if head == "options" and method == "GET":
            return {"ok": True, "personas": self._personas(), "languages": LANGUAGES,
                    "commentary": COMMENTARY, "providers": PROVIDERS,
                    "brightness_modes": BRIGHTNESS_MODES}
        if head == "match":
            return self._match(method, parts, data)
        if head == "history":
            if method == "GET":
                return {"ok": True, "history": self.state["history"]}
            if method == "DELETE":
                self._require_auth(headers)
                self.state["history"] = []
                self._save()
                return {"ok": True}
        if head == "players":
            return self._players(method, parts, data, headers)

        # -- protected configuration
        if head in ("settings", "llm", "wifi"):
            self._require_auth(headers)
            return getattr(self, "_" + head)(method, parts, data)
        if head == "garmin":  # mapping config; the score webhook itself is /garmin-score
            self._require_auth(headers)
            if len(parts) != 1 or method not in ("GET", "PUT"):
                raise ApiError(404, "not found")
            return self._garmin_cfg(method, data)
        raise ApiError(404, "not found")

    # ---- handlers -----------------------------------------------------------------------

    def _login(self, data):
        now = time.time()
        if now < self.locked_until:
            raise ApiError(429, f"too many attempts, retry in {int(self.locked_until - now) + 1} s")
        if self.state["pin"] is None:
            raise ApiError(409, "no PIN set")
        if not self._pin_ok(data.get("pin")):
            self.failed_logins += 1
            if self.failed_logins >= MAX_FAILED_LOGINS:
                self.failed_logins = 0
                self.locked_until = now + LOCKOUT_S
            raise ApiError(401, "wrong PIN")
        self.failed_logins = 0
        token = secrets.token_urlsafe(32)
        self.sessions[token] = now + SESSION_TTL_S
        cookie = f"{SESSION_COOKIE}={token}; Max-Age={SESSION_TTL_S}; Path=/; HttpOnly; SameSite=Strict"
        return self._json(200, {"ok": True}, [("Set-Cookie", cookie)])

    def _personas(self):
        names = sorted(p.stem for p in PERSONAS_DIR.glob("*.json")) if PERSONAS_DIR.is_dir() else []
        return names or ["classic"]

    def _match(self, method, parts, data):
        if method == "GET" and len(parts) == 1:
            return {"ok": True, "match": self.sim.call({"cmd": "state"})["state"]}
        if method == "GET" and parts[1:] == ["summary"]:
            return {"ok": True, "summary": self.sim.call({"cmd": "summary"})["summary"]}
        if method == "POST" and len(parts) == 2 and parts[1] in MATCH_ACTIONS:
            return self._tool(MATCH_ACTIONS[parts[1]], data)
        raise ApiError(404, "not found")

    def _players(self, method, parts, data, headers):
        if method == "GET" and len(parts) == 1:
            return {"ok": True, **self.sim.call({"cmd": "players"})["players"]}
        if method == "POST" and len(parts) == 1:
            resp = self.sim.call({"cmd": "player_add", "name": data.get("name")})
        elif method in ("PUT", "DELETE") and len(parts) == 2 and parts[1].isdigit():
            self._require_auth(headers)
            if method == "PUT":
                resp = self.sim.call({"cmd": "player_rename", "id": int(parts[1]), "name": data.get("name")})
            else:
                resp = self.sim.call({"cmd": "player_remove", "id": int(parts[1])})
        else:
            raise ApiError(404, "not found")
        if not resp.get("ok"):
            raise ApiError(404 if resp.get("error") == "not_found" else 400, resp.get("error", "failed"))
        self._save_players()
        return resp

    def _settings(self, method, parts, data):
        s = self.state["settings"]
        if method == "GET" and len(parts) == 1:
            return {"ok": True, "settings": s}
        if method != "PUT" or len(parts) != 1:
            raise ApiError(404, "not found")
        new = dict(s)
        for key in data:
            if key not in s:
                raise ApiError(400, f'unknown setting "{key}"')
        if "persona" in data:
            new["persona"] = _one_of(data, "persona", self._personas())
        if "language" in data:
            new["language"] = _one_of(data, "language", LANGUAGES)
        if "commentary" in data:
            new["commentary"] = _one_of(data, "commentary", COMMENTARY)
        if "speech_rate" in data:
            v = data["speech_rate"]
            if not isinstance(v, (int, float)) or isinstance(v, bool) or not 0.5 <= v <= 2.0:
                raise ApiError(400, '"speech_rate" must be a number 0.5..2.0')
            new["speech_rate"] = float(v)
        if "volume" in data:
            new["volume"] = _int_in(data, "volume", 0, 100)
        for key in ("brightness_day", "brightness_sunset"):
            if key in data:
                new[key] = _int_in(data, key, 5, 100)
        if "brightness_mode" in data:
            new["brightness_mode"] = _one_of(data, "brightness_mode", BRIGHTNESS_MODES)
        self.state["settings"] = new
        self.sim.call({"cmd": "set_commentary", "level": new["commentary"]})
        self._save()
        return {"ok": True, "settings": new}

    def _llm_view(self):
        return {"ok": True, "provider": self.state["llm"]["provider"],
                "model": self.state["llm"]["model"], "api_key_set": bool(self.llm_api_key)}

    def _llm(self, method, parts, data):
        if len(parts) != 1:
            raise ApiError(404, "not found")
        if method == "GET":
            return self._llm_view()
        if method != "PUT":
            raise ApiError(404, "not found")
        for key in data:
            if key not in ("provider", "model", "api_key"):
                raise ApiError(400, f'unknown field "{key}"')
        if "provider" in data:
            self.state["llm"]["provider"] = _one_of(data, "provider", PROVIDERS)
        if "model" in data:
            m = data["model"]
            if not isinstance(m, str) or not 1 <= len(m) <= 64:
                raise ApiError(400, '"model" must be a string of 1..64 characters')
            self.state["llm"]["model"] = m
        if "api_key" in data:
            k = data["api_key"]
            if not isinstance(k, str) or len(k) > 256:
                raise ApiError(400, '"api_key" must be a string ("" clears it)')
            self.llm_api_key = k.strip()  # memory only, never persisted or returned
        self._save()
        return self._llm_view()

    def _wifi(self, method, parts, data):
        nets = self.state["wifi"]["networks"]
        if method == "GET" and parts == ["wifi"]:
            return {"ok": True, "status": {"mode": "sta", "connected_ssid": nets[0]["ssid"] if nets else None,
                                           "ip": "192.168.4.1" if not nets else "192.168.1.50",
                                           "hostname": "beachref.local"},
                    "networks": [{"ssid": n["ssid"], "priority": n["priority"],
                                  "has_password": bool(self.wifi_passwords.get(n["ssid"]))} for n in nets]}
        if method == "GET" and parts == ["wifi", "scan"]:
            return {"ok": True, "networks": [
                {"ssid": "Phone hotspot", "rssi": -48, "secure": True},
                {"ssid": "BeachBar-Guest", "rssi": -67, "secure": False},
                {"ssid": "Kiosk-WiFi", "rssi": -81, "secure": True}]}
        if method == "POST" and parts == ["wifi", "networks"]:
            ssid = data.get("ssid")
            if not isinstance(ssid, str) or not 1 <= len(ssid) <= 32:
                raise ApiError(400, '"ssid" must be 1..32 characters')
            pw = data.get("password", "")
            if not isinstance(pw, str) or (pw and not 8 <= len(pw) <= 63):
                raise ApiError(400, '"password" must be empty (open network) or 8..63 characters')
            prio = data.get("priority", 0)
            if not isinstance(prio, int) or isinstance(prio, bool) or not 0 <= prio <= 9:
                raise ApiError(400, '"priority" must be an integer 0..9')
            nets[:] = [n for n in nets if n["ssid"] != ssid]
            nets.append({"ssid": ssid, "priority": prio})
            nets.sort(key=lambda n: -n["priority"])
            if len(nets) > 5:
                raise ApiError(400, "at most 5 saved networks")
            self.wifi_passwords[ssid] = pw  # memory only
            self._save()
            return {"ok": True}
        if method == "DELETE" and len(parts) == 3 and parts[1] == "networks":
            ssid = parts[2]
            if not any(n["ssid"] == ssid for n in nets):
                raise ApiError(404, "unknown network")
            nets[:] = [n for n in nets if n["ssid"] != ssid]
            self.wifi_passwords.pop(ssid, None)
            self._save()
            return {"ok": True}
        raise ApiError(404, "not found")

    def _garmin(self, method, query, body):
        if method == "GET" and not query:
            # Config read is protected; the score endpoint itself is open.
            raise ApiError(400, "send a point, e.g. /garmin-score?team=A")
        if method not in ("GET", "POST"):
            raise ApiError(405, "use GET or POST")
        cfg = self.state["garmin"]
        if method == "GET":
            payload = {k: v[0] for k, v in parse_qs(query).items()}
        else:
            try:
                payload = json.loads(body) if body else {}
            except (ValueError, UnicodeDecodeError):
                payload = {k: v[0] for k, v in parse_qs(body.decode("utf-8", "replace")).items()}
        if not isinstance(payload, dict):
            raise ApiError(400, "payload must be an object")
        home = cfg["home_team"]
        away = "B" if home == "A" else "A"

        if str(payload.get("undo", "")).lower() in ("1", "true"):
            return self._tool("undo_last_point", {})
        if cfg["team_field"] in payload:
            raw = str(payload[cfg["team_field"]]).strip().lower()
            team = {"a": "A", "b": "B", "1": home, "2": away, "home": home, "away": away}.get(raw)
            if not team:
                raise ApiError(400, f'unknown team "{payload[cfg["team_field"]]}"')
            return self._tool("add_point", {"team": team})
        if cfg["home_field"] in payload and cfg["away_field"] in payload:
            try:
                h, a = int(payload[cfg["home_field"]]), int(payload[cfg["away_field"]])
            except (TypeError, ValueError):
                raise ApiError(400, "home/away totals must be integers")
            score = self.sim.call({"cmd": "status"})["status"]["score"]
            dh, da = h - score[home], a - score[away]
            if (dh, da) == (0, 0):
                return {"ok": True, "changed": False}
            if (dh, da) == (1, 0):
                return self._tool("add_point", {"team": home})
            if (dh, da) == (0, 1):
                return self._tool("add_point", {"team": away})
            if (dh, da) in ((-1, 0), (0, -1)):
                return self._tool("undo_last_point", {})
            raise ApiError(409, f"watch {h}-{a} does not follow board {score[home]}-{score[away]}")
        raise ApiError(400, "unrecognized payload (see docs/garmin_payload.md)")

    def _garmin_cfg(self, method, data):
        cfg = self.state["garmin"]
        if method == "GET":
            return {"ok": True, "garmin": cfg}
        for key in data:
            if key not in cfg:
                raise ApiError(400, f'unknown field "{key}"')
        new = dict(cfg)
        for key in ("team_field", "home_field", "away_field"):
            if key in data:
                v = data[key]
                if not isinstance(v, str) or not 1 <= len(v) <= 32:
                    raise ApiError(400, f'"{key}" must be 1..32 characters')
                new[key] = v
        if "home_team" in data:
            new["home_team"] = _one_of(data, "home_team", ["A", "B"])
        self.state["garmin"] = new
        self._save()
        return {"ok": True, "garmin": new}

    def _tool(self, name, args):
        resp = self.sim.call({"cmd": "tool", "name": name, "args": args})
        if not resp.get("ok"):
            raise ApiError(409 if resp.get("error") in STATE_ERRORS else 400, resp.get("error", "failed"))
        return resp

    def _events(self):
        """Server-Sent Events: the status whenever it changes."""
        last = None
        while True:
            st = self.sim.call({"cmd": "status"})["status"]
            key = json.dumps(st, sort_keys=True)
            if key != last:
                last = key
                yield ("data: " + json.dumps({"status": st}) + "\n\n").encode("utf-8")
            time.sleep(0.25)
