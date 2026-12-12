#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Packs the board's pre-recorded clips into one blob (voice::ClipPack,
firmware/components/voice_core/include/voice_core/clip_pack.hpp).

    pack_clips.py prompts/clips.json prompts/clips out/clips.bin
    pack_clips.py prompts/clips.json prompts/clips --check

Every id in clips.json (spoken clips and tones) needs <id>.wav in the clip
directory: 16 kHz, mono, 16 bit (simulator/voice/make_clips.py makes them).
Each clip is normalized to the same peak, so words joined into a sentence are
equally loud and as loud as the speaker allows, and gets 5 ms fades (no
clicks between words).
"""

from __future__ import annotations

import argparse
import array
import json
import struct
import sys
import wave
from pathlib import Path

RATE = 16000
PEAK = 30000      # about -0.8 dBFS
FADE = RATE // 200  # 5 ms
ID_BYTES = 24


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


def shape(x: array.array) -> array.array:
    peak = max(abs(v) for v in x) or 1
    gain = PEAK / peak
    n = len(x)
    out = array.array("h", bytes(2 * n))
    for i, v in enumerate(x):
        env = min(1.0, (i + 1) / FADE, (n - i) / FADE)
        out[i] = max(-32768, min(32767, round(v * gain * env)))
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
    table, pcm, offset = bytearray(), array.array("h"), 0
    for cid in ids:
        x = shape(clips[cid])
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
