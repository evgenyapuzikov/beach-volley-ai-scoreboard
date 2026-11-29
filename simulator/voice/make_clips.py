#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Renders prompts/clips.json to WAV files with an offline synthetic voice:
placeholder clips for offline spoken replies (ESP-SR has no English
text-to-speech, so the board will play pre-recorded words).

    python simulator/voice/make_clips.py            # -> simulator/voice/clips/<id>.wav
    python simulator/voice/make_clips.py --voice Zira --rate 1

16 kHz, mono, 16-bit, the format the board plays. Engines:
  * Windows: the built-in speech engine (System.Speech via PowerShell), no install
  * Linux:   espeak-ng (sudo apt install espeak-ng)
The output is git-ignored; real recordings can replace it later.
"""

from __future__ import annotations

import argparse
import json
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROMPTS = HERE.parents[1] / "prompts"
OUT = HERE / "clips"


def render_windows(clips: dict[str, str], out: Path, voice: str | None, rate: int) -> None:
    # One PowerShell run for all clips: System.Speech writes each WAV directly
    # in the board's format.
    lines = [
        "Add-Type -AssemblyName System.Speech",
        "$s = New-Object System.Speech.Synthesis.SpeechSynthesizer",
        f"$s.Rate = {rate}",
        "$fmt = New-Object System.Speech.AudioFormat.SpeechAudioFormatInfo(16000, "
        "[System.Speech.AudioFormat.AudioBitsPerSample]::Sixteen, [System.Speech.AudioFormat.AudioChannel]::Mono)",
    ]
    if voice:
        lines.append(f"$v = $s.GetInstalledVoices() | Where-Object {{ $_.VoiceInfo.Name -like '*{voice}*' }} "
                     "| Select-Object -First 1")
        lines.append("if ($v) { $s.SelectVoice($v.VoiceInfo.Name) }")
    for cid, text in clips.items():
        path = str(out / f"{cid}.wav").replace("'", "''")
        lines.append(f"$s.SetOutputToWaveFile('{path}', $fmt); $s.Speak('{text.replace(chr(39), chr(39) * 2)}')")
    lines.append("$s.SetOutputToNull(); $s.Dispose()")
    with tempfile.NamedTemporaryFile("w", suffix=".ps1", delete=False, encoding="utf-8-sig") as f:
        f.write("\n".join(lines))
        script = f.name
    try:
        subprocess.run(["powershell", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", script], check=True)
    finally:
        Path(script).unlink(missing_ok=True)


def render_espeak(clips: dict[str, str], out: Path, voice: str | None, rate: int) -> None:
    exe = shutil.which("espeak-ng") or shutil.which("espeak")
    if not exe:
        sys.exit("no speech engine: sudo apt install espeak-ng (or run on Windows)")
    sox = shutil.which("sox")
    for cid, text in clips.items():
        target = out / f"{cid}.wav"
        raw = target.with_suffix(".tmp.wav") if sox else target
        subprocess.run([exe, "-v", voice or "en-us", "-s", str(160 + 20 * rate), "-w", str(raw), text], check=True)
        if sox:  # espeak writes 22 kHz; resample to the board's 16 kHz
            subprocess.run([sox, str(raw), "-r", "16000", "-c", "1", "-b", "16", str(target)], check=True)
            raw.unlink()


def trim_silence(path: Path, threshold: int = 400, margin_ms: int = 40) -> None:
    """Cuts leading/trailing silence so joined clips flow ("twelve ten")."""
    import array
    import wave
    with wave.open(str(path), "rb") as w:
        params = w.getparams()
        samples = array.array("h", w.readframes(w.getnframes()))
    if sys.byteorder == "big":
        samples.byteswap()
    loud = [i for i, v in enumerate(samples) if abs(v) > threshold]
    if not loud:
        return
    margin = params.framerate * margin_ms // 1000
    cut = samples[max(0, loud[0] - margin):min(len(samples), loud[-1] + margin)]
    if sys.byteorder == "big":
        cut.byteswap()
    with wave.open(str(path), "wb") as w:
        w.setparams(params)
        w.writeframes(cut.tobytes())


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--voice", help="installed voice name part (Windows: e.g. Zira, David; espeak: e.g. en-gb)")
    ap.add_argument("--rate", type=int, default=1, help="speaking rate (Windows -10..10, default 1)")
    ap.add_argument("--out", default=str(OUT))
    args = ap.parse_args()
    clips = json.loads((PROMPTS / "clips.json").read_text(encoding="utf-8"))["clips"]
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    if sys.platform == "win32":
        render_windows(clips, out, args.voice, args.rate)
    else:
        render_espeak(clips, out, args.voice, args.rate)
    for c in clips:
        if (out / f"{c}.wav").is_file():
            trim_silence(out / f"{c}.wav")
    made = sum(1 for c in clips if (out / f"{c}.wav").is_file())
    print(f"{made}/{len(clips)} clips in {out}")
    return 0 if made == len(clips) else 1


if __name__ == "__main__":
    sys.exit(main())
