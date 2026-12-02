# SPDX-License-Identifier: MIT
"""Local command recognition for the desktop harness: stands in for ESP-SR
MultiNet on the board. Only the phrases in prompts/commands.json are
recognized; anything else is "no command" (the harness then asks the LLM, or
says "say again").

    Phrases   prompts/commands.json  (UPPER CASE, letters and spaces)
    Typed     match_text("point left")          -> ("point_left", 1.0)
    Spoken    Recognizer().recognize(wav_bytes)  -> ("point_left", 0.93)   (Vosk)

Vosk (pip install vosk) restricts its search to the phrase list, like
MultiNet. The small English model (~40 MB) downloads on first use into
~/.cache/vosk.
"""

from __future__ import annotations

import io
import json
import re
import wave
from pathlib import Path

PROMPTS = Path(__file__).resolve().parents[2] / "prompts"


def load_commands(path: Path = PROMPTS / "commands.json") -> dict:
    return json.loads(path.read_text(encoding="utf-8"))


def phrase_map(spec: dict) -> dict[str, str]:
    """'POINT LEFT' -> 'point_left' for every phrase."""
    return {p: c["id"] for c in spec["commands"] for p in c["phrases"]}


def normalize(text: str) -> str:
    """Upper case, letters and single spaces only (the commands.json alphabet)."""
    return " ".join(re.sub(r"[^A-Z ]+", " ", text.upper()).split())


def match_text(text: str, spec: dict | None = None) -> tuple[str | None, float]:
    """Typed input: an exact phrase (case and punctuation ignored) or nothing."""
    phrases = phrase_map(spec or load_commands())
    cid = phrases.get(normalize(text))
    return (cid, 1.0) if cid else (None, 0.0)


class Recognizer:
    """Vosk restricted to the command phrases (MultiNet stand-in)."""

    RATE = 16000

    def __init__(self, spec: dict | None = None, model_path: str | None = None):
        try:
            import vosk
        except ImportError as e:  # pragma: no cover - optional dependency
            raise RuntimeError("Vosk is not installed: pip install vosk") from e
        vosk.SetLogLevel(-1)
        self.spec = spec or load_commands()
        self.phrases = phrase_map(self.spec)
        self.model = vosk.Model(model_path) if model_path else vosk.Model(lang="en-us")
        # "[unk]" lets anything outside the list come back as unknown instead
        # of being forced onto the nearest phrase.
        self.grammar = json.dumps([p.lower() for p in self.phrases] + ["[unk]"])
        self._vosk = vosk

    def transcribe(self, wav_bytes: bytes) -> str:
        """Free speech to text (no phrase list), for AI providers that take text."""
        with wave.open(io.BytesIO(wav_bytes), "rb") as w:
            if w.getframerate() != self.RATE or w.getnchannels() != 1 or w.getsampwidth() != 2:
                raise ValueError("expected 16 kHz mono 16-bit audio")
            pcm = w.readframes(w.getnframes())
        rec = self._vosk.KaldiRecognizer(self.model, self.RATE)
        rec.AcceptWaveform(pcm)
        return json.loads(rec.FinalResult()).get("text", "")

    def recognize(self, wav_bytes: bytes) -> tuple[str | None, float, str]:
        """(command id or None, confidence 0..1, heard text)."""
        with wave.open(io.BytesIO(wav_bytes), "rb") as w:
            if w.getframerate() != self.RATE or w.getnchannels() != 1 or w.getsampwidth() != 2:
                raise ValueError("expected 16 kHz mono 16-bit audio")
            pcm = w.readframes(w.getnframes())
        rec = self._vosk.KaldiRecognizer(self.model, self.RATE, self.grammar)
        rec.SetWords(True)
        rec.AcceptWaveform(pcm)
        result = json.loads(rec.FinalResult())
        heard = result.get("text", "")
        words = result.get("result", [])
        cid = self.phrases.get(normalize(heard))
        if not cid or not words or "[unk]" in heard:
            return None, 0.0, heard
        return cid, min(w.get("conf", 0.0) for w in words), heard
