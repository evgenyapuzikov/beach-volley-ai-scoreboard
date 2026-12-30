#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Packs the board's pre-recorded clips into one blob (voice::ClipPack,
firmware/components/voice_core/include/voice_core/clip_pack.hpp).

    pack_clips.py prompts/clips.json prompts/clips out/clips.bin
    pack_clips.py prompts/clips.json prompts/clips --check

Every id in clips.json (spoken clips and tones) needs <id>.wav in the clip
directory: 16 kHz, mono, 16 bit (simulator/voice/make_clips.py makes them).
Spoken clips are made loud for a small speaker outdoors: bass it hardly plays
is cut, consonants are raised, and a look-ahead limiter holds down the few
loudest syllables so that everything else can come up towards TARGET_DB. Words
joined into a sentence are then about equally loud too. Tones are only normalized to the peak. Every clip gets 5 ms fades (no clicks between words).

The AI replies get the same on the board (voice_core/src/loudness.cpp): change
both together (a host test compares them).
"""

from __future__ import annotations

import argparse
import array
import json
import math
import struct
import sys
import wave
from collections import deque
from pathlib import Path

RATE = 16000
PEAK = 30000      # about -0.8 dBFS
FADE = RATE // 200  # 5 ms
ID_BYTES = 24
TARGET_DB = -10.0      # speech level (RMS of the frames with speech), dBFS
MAX_DRIVE_DB = 14.0    # at most this much above peak normalization (noise, distortion)
LOW_CUT_HZ = 250       # the small speaker hardly plays the bass, which only takes up headroom
PRESENCE_HZ, PRESENCE_DB = 1500, 4.0  # above this: consonants, carries in wind
LOOKAHEAD = RATE // 500  # 2 ms: the gain is down before the peak arrives
RELEASE = RATE // 20     # 50 ms: and comes back slowly


def load(path: Path) -> array.array:
    with wave.open(str(path), "rb") as w:
        if (w.getframerate(), w.getnchannels(), w.getsampwidth()) != (RATE, 1, 2):
            raise ValueError(f"{path.name}: needs 16 kHz mono 16 bit, has {w.getframerate()} Hz "
                             f"{w.getnchannels()} ch {8 * w.getsampwidth()} bit")
        x = array.array("h", w.readframes(w.getnframes()))
    if sys.byteorder == "big":
        x.byteswap()
    if not x:
        raise ValueError(f"{path.name}: empty")
    return x


def speech_db(x) -> float:
    """RMS level in dBFS of the 20 ms frames with speech (within 20 dB of the loudest)."""
    n = RATE // 50
    power = [sum(v * v for v in x[i:i + n]) / n for i in range(0, max(1, len(x) - n + 1), n)]
    active = [p for p in power if p >= max(power) / 100]
    return 10 * math.log10(max(sum(active) / len(active), 1.0) / 32768 ** 2)


def biquad(x, b0: float, b1: float, b2: float, a0: float, a1: float, a2: float) -> list[float]:
    out, x1, x2, y1, y2 = [], 0.0, 0.0, 0.0, 0.0
    for v in x:
        y = (b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2) / a0
        x1, x2, y1, y2 = v, x1, y, y1
        out.append(y)
    return out


def for_small_speaker(x) -> list[float]:
    """Low cut and high shelf (second order, Audio EQ Cookbook formulas)."""
    w = 2 * math.pi * LOW_CUT_HZ / RATE
    c, alpha = math.cos(w), math.sin(w) / math.sqrt(2)
    x = biquad(x, (1 + c) / 2, -(1 + c), (1 + c) / 2, 1 + alpha, -2 * c, 1 - alpha)
    w = 2 * math.pi * PRESENCE_HZ / RATE
    c, g = math.cos(w), 10 ** (PRESENCE_DB / 40)
    k = 2 * math.sqrt(g) * math.sin(w) / math.sqrt(2)
    return biquad(x, g * (g + 1 + (g - 1) * c + k), -2 * g * (g - 1 + (g + 1) * c), g * (g + 1 + (g - 1) * c - k),
                  g + 1 - (g - 1) * c + k, 2 * (g - 1 - (g + 1) * c), g + 1 - (g - 1) * c - k)


def limit(x, gain: float) -> list[float]:
    """x * gain with the peaks held at PEAK. The gain needed at each sample is
    held LOOKAHEAD samples ahead (sliding minimum), recovers over RELEASE and
    is averaged over the same window, so it never jumps and no peak passes."""
    n, w = len(x), LOOKAHEAD
    held, env, back = [], 1.0, 1.0 / RELEASE
    window: deque[tuple[int, float]] = deque()  # increasing gains, oldest first
    for i in range(n + w - 1):
        need = min(1.0, PEAK / max(abs(x[i]) * gain, 1.0)) if i < n else 1.0
        while window and window[-1][1] >= need:
            window.pop()
        window.append((i, need))
        if window[0][0] <= i - w:
            window.popleft()
        env = min(window[0][1], env + (1.0 - env) * back)
        held.append(env)
    out, total = [], sum(held[:w])
    for i in range(n):  # held[i .. i+w-1] all cover sample i
        out.append(x[i] * gain * total / w)
        if i + w < len(held):
            total += held[i + w] - held[i]
    return out


def shape(x: array.array, speech: bool = True) -> array.array:
    if speech:
        x = for_small_speaker(x)
    base = PEAK / (max(abs(v) for v in x) or 1)
    y = limit(x, base)
    if speech:
        drive = 0.0
        for _ in range(12):  # limiting takes some level away: approach the target
            step = TARGET_DB - speech_db(y)
            if step < 0.2 or drive >= MAX_DRIVE_DB:
                break
            drive = min(MAX_DRIVE_DB, drive + 1.5 * step)
            y = limit(x, base * 10 ** (drive / 20))
    n = len(y)
    out = array.array("h", bytes(2 * n))
    for i, v in enumerate(y):
        env = min(1.0, (i + 1) / FADE, (n - i) / FADE)
        out[i] = max(-PEAK, min(PEAK, round(v * env)))
    return out


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("clips_json")
    ap.add_argument("clip_dir")
    ap.add_argument("out", nargs="?")
    ap.add_argument("--check", action="store_true", help="only check that every clip is there and valid")
    args = ap.parse_args()
    spec = json.loads(Path(args.clips_json).read_text(encoding="utf-8"))
    ids = list(spec["clips"]) + [t for t in spec.get("tones", {}) if t not in spec["clips"]]
    clip_dir = Path(args.clip_dir)
    errors, clips = [], {}
    for cid in ids:
        if not cid or len(cid.encode()) >= ID_BYTES:
            errors.append(f"{cid!r}: id must be 1..{ID_BYTES - 1} bytes")
            continue
        path = clip_dir / f"{cid}.wav"
        if not path.is_file():
            errors.append(f"{cid}: {path} missing (simulator/voice/make_clips.py --engine gemini --out {clip_dir})")
            continue
        try:
            clips[cid] = load(path)
        except (ValueError, wave.Error, EOFError) as e:
            errors.append(str(e))
    if errors:
        print("pack_clips: " + "\n  ".join(["clips are not complete:"] + errors), file=sys.stderr)
        return 1
    if args.check:
        secs = sum(len(x) for x in clips.values()) / RATE
        print(f"{len(clips)} clips, {secs:.1f} s, {2 * secs * RATE / 1024:.0f} KB")
        return 0
    if not args.out:
        ap.error("out is required without --check")
    tones = spec.get("tones", {})
    table, pcm, offset = bytearray(), array.array("h"), 0
    for cid in ids:
        x = shape(clips[cid], speech=cid not in tones)
        table += cid.encode().ljust(ID_BYTES, b"\0") + struct.pack("<II", offset, len(x))
        pcm.extend(x)
        offset += len(x)
    if sys.byteorder == "big":
        pcm.byteswap()
    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(b"BRC1" + struct.pack("<II", len(ids), RATE) + bytes(table) + pcm.tobytes())
    return 0


if __name__ == "__main__":
    sys.exit(main())
