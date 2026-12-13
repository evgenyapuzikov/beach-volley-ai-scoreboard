#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Runs a trained wake word model on real recordings (record.py) as the board
would: streaming, 10 ms feature steps, sliding average of `window`
inferences. Prints per-clip peaks and, per threshold, how many wake words
were caught and how many other clips would have woken the board.

  python evaluate.py MODEL.tflite RECORDINGS_DIR [--window 5] [--cutoffs 0.5,0.7,0.87,0.95]

RECORDINGS_DIR holds <speaker>/{wake,lookalike,talk}/*.wav (16 kHz mono).
Run in the training venv (microwakeword installed).
"""
import argparse
import wave
from pathlib import Path

import numpy as np
from microwakeword.inference import Model


def load(path):
    with wave.open(str(path)) as w:
        assert w.getframerate() == 16000 and w.getsampwidth() == 2 and w.getnchannels() == 1, path
        return np.frombuffer(w.readframes(w.getnframes()), dtype=np.int16)


def peak(model_path, audio, window):
    # Fresh model per clip (its streaming state starts empty, as after the
    # board's cool-off); 1 s of silence first so the frontend settles.
    m = Model(str(model_path))
    probs = np.asarray(m.predict_clip(np.concatenate([np.zeros(16000, np.int16), audio]), step_ms=10))
    if len(probs) < window:
        return float(probs.max(initial=0.0))
    avg = np.convolve(probs, np.ones(window) / window, mode="valid")
    return float(avg.max())


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("model")
    ap.add_argument("recordings")
    ap.add_argument("--window", type=int, default=5)
    ap.add_argument("--cutoffs", default="0.5,0.7,0.8,0.87,0.9,0.95,0.97")
    ap.add_argument("--quiet", action="store_true", help="no per-clip lines")
    ap.add_argument("--normalize", type=float, default=0.0,
                    help="scale each clip to this peak in dBFS first (e.g. -6); 0 = as recorded")
    args = ap.parse_args()

    rows = []
    for path in sorted(Path(args.recordings).glob("*/*/*.wav")):
        kind = path.parent.name
        audio = load(path)
        if args.normalize:
            top = max(1, int(np.abs(audio.astype(np.int32)).max()))
            gain = 32767 * 10 ** (args.normalize / 20) / top
            audio = np.clip(audio.astype(np.float32) * gain, -32768, 32767).astype(np.int16)
        p = peak(args.model, audio, args.window)
        rows.append((kind, path, p))
        if not args.quiet:
            print(f"{p:5.2f}  {kind:9s} {path.parent.parent.name}/{path.name}")

    cutoffs = [float(c) for c in args.cutoffs.split(",")]
    kinds = sorted({k for k, _, _ in rows})
    print("\ncutoff  " + "  ".join(f"{k + (' caught' if k == 'wake' else ' woke'):>16s}" for k in kinds))
    for c in cutoffs:
        cells = []
        for k in kinds:
            ps = [p for kk, _, p in rows if kk == k]
            hit = sum(p >= c for p in ps)
            cells.append(f"{hit:4d}/{len(ps):<3d} ({100 * hit / len(ps):3.0f}%)")
        print(f"{c:5.2f}   " + "  ".join(f"{x:>16s}" for x in cells))
    print("\nNon-wake clips that would wake the board at the highest cutoff above 0.5:")
    for kind, path, p in sorted(rows, key=lambda r: -r[2]):
        if kind != "wake" and p >= 0.5:
            print(f"  {p:.2f} {kind}/{path.name}")
    print("\nWake clips missed at 0.87:")
    for kind, path, p in sorted(rows, key=lambda r: r[2]):
        if kind == "wake" and p < 0.87:
            print(f"  {p:.2f} {path.name}")


if __name__ == "__main__":
    main()
