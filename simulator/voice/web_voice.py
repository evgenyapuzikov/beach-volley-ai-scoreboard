# SPDX-License-Identifier: MIT
"""Voice control for the simulator page: POST /api/voice (simulator/server.py --voice).

The browser records a short clip (hold-to-talk), converts it to 16 kHz mono
16-bit WAV and uploads it. The server handles it the way the board will:

  1. local commands first (prompts/commands.json): Vosk stands in for ESP-SR
     MultiNet, the C++ CommandRouter in beachref_sim runs the command, and the
     reply is a list of pre-recorded clip ids (the page plays /clips/<id>.wav);
  2. anything else goes to the LLM referee (referee.py) with the tool
     contract; its reply text is spoken by the browser. The provider, model
     and key come from the admin page (Settings -> AI referee) when a key is
     set there, else from server.py --llm and the environment (providers.py);
     text-only providers get a Vosk transcript of the clip;
  3. without an LLM, an unknown request gets the "say again" clip.

Limits (a public demo must not run up an LLM bill): a global number of voice
requests per minute, a daily number of LLM turns, a maximum clip length, and
one request at a time (the board is shared, like the real one on a court).
"""

from __future__ import annotations

import io
import json
import re
import threading
import time
import wave
from collections import deque
from pathlib import Path

HERE = Path(__file__).resolve().parent
CLIP_DIR = HERE.parents[1] / "prompts" / "clips"  # the board's own clips
CLIP_ID = re.compile(r"^[a-z0-9_]{1,40}$")
RATE = 16000
MIN_SECONDS = 0.2
BUSY_WAIT_S = 30.0


class SimBoard:
    """The referee's board interface (see board.py), calling beachref_sim in-process."""

    def __init__(self, sim):
        self.sim = sim

    def status(self) -> dict:
        return self.sim.call({"cmd": "status"})["status"]

    def state(self) -> dict:
        return self.sim.call({"cmd": "state"})["state"]

    def tool(self, name: str, args: dict) -> dict:
        return self.sim.call({"cmd": "tool", "name": name, "args": args or {}})

    def local_command(self, command_id: str, confidence: float = 1.0) -> dict:
        return self.sim.call({"cmd": "local_command", "id": command_id, "confidence": confidence})


class RateLimiter:
    """Global sliding-window limit per minute plus a daily counter (UTC day)."""

    def __init__(self, per_minute: int, per_day: int, clock=time.monotonic, wall=time.time):
        self.per_minute = per_minute
        self.per_day = per_day
        self.clock = clock
        self.wall = wall
        self._recent: deque[float] = deque()
        self._day = None
        self._today = 0
        self._lock = threading.Lock()

    def _roll(self) -> None:
        day = time.strftime("%Y-%m-%d", time.gmtime(self.wall()))
        if day != self._day:
            self._day, self._today = day, 0
        now = self.clock()
        while self._recent and now - self._recent[0] >= 60.0:
            self._recent.popleft()

    def take_minute(self) -> float:
        """0 if allowed (and counted), else seconds to wait."""
        with self._lock:
            self._roll()
            if self.per_minute and len(self._recent) >= self.per_minute:
                return max(1.0, 60.0 - (self.clock() - self._recent[0]))
            self._recent.append(self.clock())
            return 0.0

    def take_day(self) -> bool:
        with self._lock:
            self._roll()
            if self.per_day and self._today >= self.per_day:
                return False
            self._today += 1
            return True

    def used_today(self) -> int:
        with self._lock:
            self._roll()
            return self._today


def read_wav(data: bytes, max_seconds: float) -> float:
    """Validates the upload; returns its length in seconds. Raises ValueError."""
    try:
        with wave.open(io.BytesIO(data), "rb") as w:
            if w.getframerate() != RATE or w.getnchannels() != 1 or w.getsampwidth() != 2:
                raise ValueError("expected 16 kHz mono 16-bit WAV")
            seconds = w.getnframes() / RATE
    except (wave.Error, EOFError) as e:
        raise ValueError("not a WAV file") from e
    if seconds < MIN_SECONDS:
        raise ValueError("clip too short")
    if seconds > max_seconds + 0.5:
        raise ValueError(f"clip too long (max {max_seconds:g} s)")
    return seconds


def clip_path(clip_id: str) -> Path | None:
    """The WAV for a clip id, or None (unknown id or not generated)."""
    if not CLIP_ID.match(clip_id):
        return None
    p = CLIP_DIR / f"{clip_id}.wav"
    return p if p.is_file() else None


class VoiceService:
    clip = staticmethod(clip_path)

    def __init__(self, sim, recognizer=None, referee=None, per_minute: int = 20,
                 llm_per_day: int = 300, max_seconds: float = 6.0, clock=time.monotonic, wall=time.time,
                 log=print):
        import clips
        self.board = SimBoard(sim)
        self.recognizer = recognizer
        self.referee = referee
        self.max_seconds = max_seconds
        self.limits = RateLimiter(per_minute, llm_per_day, clock, wall)
        self.clip_words = clips.load_clips()
        self.clock = clock
        self.log = log
        self._turn = threading.Lock()

    @property
    def max_body(self) -> int:
        return int(self.max_seconds + 1) * RATE * 2 + 1024

    def current_referee(self):
        """The referee for this turn: a fixed one, or a selector's choice (admin settings)."""
        r = self.referee
        return r() if callable(r) and not hasattr(r, "turn") else r

    def info(self) -> dict:
        return {"ok": True, "local": self.recognizer is not None, "llm": self.current_referee() is not None,
                "max_seconds": self.max_seconds, "per_minute": self.limits.per_minute,
                "llm_per_day": self.limits.per_day, "llm_used_today": self.limits.used_today()}

    def _clips_reply(self, ids: list[str]) -> dict:
        return {"clips": ids, "text": " ".join(self.clip_words.get(i, "") for i in ids).strip(),
                "clips_available": all(clip_path(i) for i in ids)}

    def handle(self, wav: bytes) -> tuple[int, dict]:
        """(HTTP status, JSON body) for one uploaded clip."""
        try:
            seconds = read_wav(wav, self.max_seconds)
        except ValueError as e:
            return 400, {"ok": False, "error": str(e)}
        wait = self.limits.take_minute()
        if wait:
            return 429, {"ok": False, "error": "too many voice requests, try again shortly",
                         "retry_after": round(wait)}
        if not self._turn.acquire(timeout=BUSY_WAIT_S):
            return 503, {"ok": False, "error": "the referee is busy, try again"}
        t0 = self.clock()
        try:
            body = self._handle(wav)
        finally:
            self._turn.release()
        body.setdefault("ok", True)
        body["seconds"] = round(seconds, 1)
        body["ms"] = int((self.clock() - t0) * 1000)
        self.log("voice: " + json.dumps({k: body.get(k) for k in ("path", "heard", "command", "kind", "text",
                                                                    "error", "ms")}, ensure_ascii=False))
        return (200 if body["ok"] else 502), body

    def _handle(self, wav: bytes) -> dict:
        heard = ""
        if self.recognizer is not None:
            cid, conf, heard = self.recognizer.recognize(wav)
            heard = " ".join(w for w in heard.split() if w != "[unk]")  # Vosk's "not in the list"
            if cid:
                r = self.board.local_command(cid, conf)
                if not r.get("ok"):
                    return {"ok": False, "path": "local", "error": r.get("error", "command failed")}
                if r["kind"] != "rejected":  # unsure matches fall through to the LLM
                    return {"path": "local", "heard": heard, "command": cid, "confidence": round(conf, 2),
                            "kind": r["kind"], "tool": r.get("tool") or None,
                            **self._clips_reply(r.get("clips") or [])}
        referee = self.current_referee()
        if referee is None:
            return {"path": "none", "heard": heard, **self._clips_reply(["say_again"])}
        if not self.limits.take_day():
            return {"path": "none", "heard": heard, "limit": True,
                    **self._clips_reply(["say_again"]),
                    "note": "daily limit of AI referee requests reached: local commands still work"}
        try:
            result = referee.turn(audio_wav=wav)
        except Exception as e:  # network / provider errors: keep the server alive
            self.log(f"voice: referee failed: {type(e).__name__}: {e}")
            return {"ok": False, "path": "llm", "error": "the AI referee is not reachable right now"}
        if result.heard:
            heard = result.heard  # the free transcript a text-only provider got
        if not result.text and not result.tool_calls and not result.heard:
            return {"path": "llm", "heard": heard, **self._clips_reply(["say_again"])}  # nothing understood
        return {"path": "llm", "heard": heard, "text": result.text, "guarded": result.guarded,
                "tools": [{"name": c["name"], "args": c["args"], "ok": bool(c["result"].get("ok"))}
                          for c in result.tool_calls]}


def build(sim, *, local: bool = True, llm: str = "gemini", vosk_model: str | None = None,
          persona: str = "classic", commentary: str | None = None, per_minute: int = 20,
          llm_per_day: int = 300, max_seconds: float = 6.0, api_key: str | None = None,
          model: str = "", log=print) -> VoiceService:
    """VoiceService wired to Vosk and the referee as configured (server.py --voice).

    `llm` / `api_key` / `model` are the fallback; a key set on the admin page
    (its provider and model) wins, and a change there takes effect at the next
    turn."""
    import hashlib

    import providers
    from referee import Referee, load_persona
    persona_spec = load_persona(persona)
    level = commentary or persona_spec.get("default_commentary", "helpful")
    sim.call({"cmd": "set_commentary", "level": level})

    recognizer = None
    if local:
        from local_asr import Recognizer
        log("voice: loading Vosk (the first run downloads ~40 MB)...")
        recognizer = Recognizer(model_path=vosk_model)
    transcriber = recognizer.transcribe if recognizer else None

    if llm == "fake":
        from llm import Reply
        from provider_fake import FakeProvider
        fake = FakeProvider()
        for _ in range(1000):
            fake.add(Reply(text="I am a test referee: I heard you, but I only know local commands."))
        referee = Referee(SimBoard(sim), fake, persona_spec)
        log(f"voice: local commands {'on' if recognizer else 'off'}, AI referee fake")
        return VoiceService(sim, recognizer, referee, per_minute, llm_per_day, max_seconds, log=log)

    cache: dict = {"key": None, "referee": None}
    lock = threading.Lock()  # /voice and /voice/info ask from different threads

    def select():
        with lock:
            return select_locked()

    def select_locked():
        """The referee for the admin page's provider and key if one is set there, else the fallback."""
        cfg = sim.call({"cmd": "llm_config"})
        if cfg.get("ok") and cfg.get("api_key"):
            name, chosen_model, key = cfg.get("provider", "gemini"), cfg.get("model", ""), cfg["api_key"]
        elif llm in providers.NAMES and api_key:
            name, chosen_model, key = llm, model, api_key
        else:
            return None
        fingerprint = (name, chosen_model, hashlib.sha256(key.encode()).hexdigest())
        if cache["key"] != fingerprint:
            cache["key"] = fingerprint
            cache["referee"] = None
            try:
                provider = providers.make(name, key, chosen_model, log=log)
                if not getattr(provider, "hears_audio", True) and transcriber is None:
                    log(f"voice: {name} takes text and local speech recognition is off (--no-local): AI off")
                else:
                    cache["referee"] = Referee(SimBoard(sim), provider, persona_spec, transcriber=transcriber)
                    log(f"voice: AI referee {name}" + (f" ({chosen_model})" if chosen_model else ""))
            except Exception as e:  # missing SDK, bad name: local commands keep working
                log(f"voice: AI referee {name} unavailable: {e}")
        return cache["referee"]

    service = VoiceService(sim, recognizer, select, per_minute, llm_per_day, max_seconds, log=log)
    log(f"voice: local commands {'on' if recognizer else 'off'}, AI referee "
        f"{'on' if service.current_referee() else 'off (set a key on the admin page or in .env)'}, "
        f"persona {persona}, commentary {level}")
    return service
