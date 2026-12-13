#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Records real "Hey Beach Ref" samples through the board's own microphones.

Walks through a list of prompts (wake word at several distances and styles,
look-alike phrases, normal talk). For each: press Enter, speak when it says
NOW; the board records 4 s (GET /api/v1/debug/mic, PIN needed) and both mics
are saved as 16 kHz mono WAVs:

  <out>/<speaker>/<kind>/<nn>_<style>_mic1.wav   (and _mic2)

kind: wake | lookalike | talk. Already recorded prompts are skipped, so a
session can be stopped (Ctrl+C) and continued. Type "r" + Enter to redo the
previous prompt, "s" + Enter to skip one.

Recordings are personal data: keep them out of the repository (the default
folder is outside it).

  py record.py --speaker evgeny [--board http://192.168.2.21] [--out D:\\OWS\\beachref-voice]
The PIN comes from BEACHREF_PIN or is asked for (not echoed).
"""
import argparse
import getpass
import http.cookiejar
import io
import json
import os
import sys
import time
import urllib.error
import urllib.request
import wave
from pathlib import Path

SECONDS = 4

# (kind, what to say, how)
PROMPTS = (
    [("wake", "Hey Beach Ref", h) for h in [
        "close (1 m), normal voice", "close, normal voice", "close, fast", "close, slow",
        "close, quiet", "close, loud", "close, as a question", "close, tired / bored",
        "close, excited", "close, normal voice",
    ]]
    + [("wake", "Hey Beach Ref", h) for h in [
        "3 m away, normal voice", "3 m, loud", "3 m, fast", "3 m, slow", "3 m, normal",
        "3 m, side-on to the board", "3 m, facing away", "3 m, loud", "3 m, normal", "3 m, quick",
    ]]
    + [("wake", "Hey Beach Ref", h) for h in [
        "6 m away, loud (as on court)", "6 m, shouting", "6 m, loud", "6 m, normal voice",
        "6 m, loud, facing away", "6 m, shouting", "6 m, loud", "6 m, loud and fast",
    ]]
    + [("wake", "Hey Beach Ref, " + c, "any distance, command right after") for c in [
        "point left", "undo", "score", "point right", "who serves", "time out left",
    ]]
    + [("wake", "Hey Beach Ref", "with music or a video playing on the phone, " + d)
       for d in ["close", "close", "3 m", "3 m", "6 m, loud", "6 m, loud"]]
    + [("lookalike", p, "normal voice, 1-3 m") for p in [
        "Hey beach", "Beach ref", "Hey ref", "Hey chef", "Hey Jeff", "Peach ref", "Hey reach",
        "Beach referee", "Hey teach", "The beach ref", "Hey peach", "Hey bitch", "Hey Siri",
        "Hey Google", "Okay Nabu", "Hey breath", "He is a beach ref", "Hey, nice beach",
    ]]
    + [("talk", "(talk normally: score, players, anything)", "near the board, 4 s each")] * 8
)


class Board:
    def __init__(self, base):
        self.base = base.rstrip("/") + "/api/v1"
        self.opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(http.cookiejar.CookieJar()))

    def _call(self, method, path, body=None, timeout=20):
        data = json.dumps(body).encode() if body is not None else None
        req = urllib.request.Request(self.base + path, data=data, method=method,
                                     headers={"Content-Type": "application/json"})
        try:
            with self.opener.open(req, timeout=timeout) as r:
                return r.status, r.read()
        except urllib.error.HTTPError as e:
            return e.code, e.read()

    def login(self):
        pin = os.environ.get("BEACHREF_PIN") or getpass.getpass("Board admin PIN: ")
        status, data = self._call("POST", "/auth/login", {"pin": pin})
        if status != 200:
            sys.exit(f"login failed: HTTP {status} {data[:200]!r}")

    def record(self, seconds):
        status, data = self._call("GET", f"/debug/mic?seconds={seconds}", timeout=seconds + 15)
        if status == 401:
            self.login()
            status, data = self._call("GET", f"/debug/mic?seconds={seconds}", timeout=seconds + 15)
        if status != 200:
            raise RuntimeError(f"HTTP {status} {data[:200]!r}")
        return data


def split_mics(wav_bytes):
    """The board's 4-slot TDM WAV -> (mic 1, mic 2) as 16-bit mono frames."""
    with wave.open(io.BytesIO(wav_bytes)) as w:
        ch, width, rate = w.getnchannels(), w.getsampwidth(), w.getframerate()
        frames = w.readframes(w.getnframes())
    if ch != 4 or width != 2 or rate != 16000:
        raise RuntimeError(f"unexpected WAV: {ch} ch, {width * 8} bit, {rate} Hz")
    import array
    a = array.array("h", frames)
    return a[0::4].tobytes(), a[2::4].tobytes()  # slot 0 = mic 1, slot 2 = mic 2


def save(path, pcm):
    path.parent.mkdir(parents=True, exist_ok=True)
    with wave.open(str(path), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(16000)
        w.writeframes(pcm)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--speaker", required=True, help="a short label for who is speaking, e.g. evgeny")
    ap.add_argument("--board", default="http://beachref.local")
    ap.add_argument("--out", default=r"D:\OWS\beachref-voice")
    args = ap.parse_args()

    board = Board(args.board)
    board.login()
    root = Path(args.out) / args.speaker
    counts = {}
    items = []
    for kind, text, how in PROMPTS:
        counts[kind] = counts.get(kind, 0) + 1
        style = "".join(c if c.isalnum() else "_" for c in how.split(",")[0].lower())[:20]
        items.append((kind, text, how, root / kind / f"{counts[kind]:02d}_{style}"))

    todo = [it for it in items if not Path(str(it[3]) + "_mic1.wav").exists()]
    print(f"{len(items) - len(todo)} of {len(items)} recorded; {len(todo)} to go. Ctrl+C stops (continue later).\n")
    i = 0
    while i < len(todo):
        kind, text, how, stem = todo[i]
        print(f"[{len(items) - len(todo) + i + 1}/{len(items)}] {kind.upper()}: say  \"{text}\"   ({how})")
        cmd = input("  Enter = record, r = redo previous, s = skip: ").strip().lower()
        if cmd == "r" and i > 0:
            i -= 1
            continue
        if cmd == "s":
            i += 1
            continue
        print("  NOW", flush=True)
        t0 = time.time()
        try:
            mic1, mic2 = split_mics(board.record(SECONDS))
        except Exception as e:  # network hiccup: try this prompt again
            print(f"  recording failed ({e}); again")
            continue
        save(Path(str(stem) + "_mic1.wav"), mic1)
        save(Path(str(stem) + "_mic2.wav"), mic2)
        print(f"  saved ({time.time() - t0:.1f} s)\n")
        i += 1
    print(f"Done: {root}")


if __name__ == "__main__":
    main()
