# SPDX-License-Identifier: MIT
"""Offline spoken replies: play a list of clip ids (prompts/clips.json), the
way the board will without an LLM. WAV files: prompts/clips/<id>.wav (the
board's own clips, made by make_clips.py with Gemini TTS); without them the
words are printed instead.
"""

from __future__ import annotations

import json
import wave
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROMPTS = HERE.parents[1] / "prompts"
CLIP_DIR = PROMPTS / "clips"


def load_clips() -> dict[str, str]:
    return json.loads((PROMPTS / "clips.json").read_text(encoding="utf-8"))["clips"]


def words(ids: list[str], clips: dict[str, str] | None = None) -> str:
    """What the clips say, as text: ['n12', 'n10'] -> 'twelve ten'."""
    clips = clips or load_clips()
    return " ".join(clips.get(i, f"<{i}>") for i in ids)


def available(ids: list[str]) -> bool:
    return all((CLIP_DIR / f"{i}.wav").is_file() for i in ids)


def play(ids: list[str]) -> bool:
    """Plays the clips back to back; False if some WAV is missing."""
    if not ids or not available(ids):
        return False
    import audio
    for i in ids:
        with wave.open(str(CLIP_DIR / f"{i}.wav"), "rb") as w:
            if w.getnchannels() != 1 or w.getsampwidth() != 2:
                continue
            audio.play_pcm(w.readframes(w.getnframes()), w.getframerate())
    return True
