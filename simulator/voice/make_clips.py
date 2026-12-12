#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Renders prompts/clips.json to WAV files: the board's pre-recorded clips
for spoken replies (ESP-SR has no English text-to-speech). The firmware
embeds prompts/clips/*.wav (voice_agent/tools/pack_clips.py) and the
simulator plays them.

    python simulator/voice/make_clips.py                 # missing clips -> prompts/clips (Gemini)
    python simulator/voice/make_clips.py --batch 12      # free tier: 12 phrases per request
    python simulator/voice/make_clips.py --only n80,all  # re-render these
    python simulator/voice/make_clips.py --engine windows --out /tmp/clips   # offline placeholders

16 kHz, mono, 16-bit, the format the board plays. Engines:
  * gemini (default): Gemini text-to-speech, voice "Puck" (GEMINI_API_KEY
             from the environment or simulator/voice/.env). Only missing
             clips are made unless --only names them. Free tier: 10 requests a
             day per model, so use --batch (phrases cut apart at the pauses,
             each checked with Vosk).
  * windows: the built-in speech engine (System.Speech via PowerShell)
  * espeak:  espeak-ng (sudo apt install espeak-ng)
windows / espeak are offline placeholders only: keep them out of
prompts/clips (--out elsewhere). Sounds listed under "tones" (the timeout
whistle) are synthesized here, not spoken.
"""

from __future__ import annotations

import argparse
import json
import math
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

HERE = Path(__file__).resolve().parent
PROMPTS = HERE.parents[1] / "prompts"
OUT = HERE.parents[1] / "prompts" / "clips"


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


GEMINI_TTS_MODEL = "gemini-3.1-flash-tts-preview"  # clearest in a test against 3.8 Lite and 2.5 Flash
GEMINI_VOICE = "Puck"  # upbeat, clear; any prebuilt Gemini voice name works
GEMINI_STYLE = "Say it like a friendly, energetic beach volleyball referee, clearly and briskly"


def gemini_key() -> str:
    import os
    key = os.environ.get("GEMINI_API_KEY", "")
    env = HERE / ".env"
    if not key and env.is_file():
        for line in env.read_text(encoding="utf-8").splitlines():
            if line.startswith("GEMINI_API_KEY="):
                key = line.split("=", 1)[1].strip().strip('"')
    if not key:
        sys.exit("GEMINI_API_KEY is not set (environment or simulator/voice/.env)")
    return key


def render_gemini(clips: dict[str, str], out: Path, voice: str | None, rate: int,
                  pause_s: float = 21.0, force: bool = False, model: str = GEMINI_TTS_MODEL) -> None:
    """Gemini TTS returns 24 kHz 16-bit mono audio; resampled here to 16 kHz."""
    import time
    import wave
    from google import genai
    from google.genai import types
    client = genai.Client(api_key=gemini_key())
    config = types.GenerateContentConfig(
        response_modalities=["AUDIO"],
        speech_config=types.SpeechConfig(voice_config=types.VoiceConfig(
            prebuilt_voice_config=types.PrebuiltVoiceConfig(voice_name=voice or GEMINI_VOICE))))
    first = True
    for cid, text in clips.items():
        target = out / f"{cid}.wav"
        if target.is_file() and not force:
            continue  # resume after a quota stop; --only re-renders
        if not first:
            time.sleep(pause_s)  # free tier: a few requests per minute
        first = False
        for attempt in range(4):
            try:
                r = client.models.generate_content(model=model, contents=text,
                                                   config=config)
                pcm, src_rate = tts_pcm(r.candidates[0].content.parts[0].inline_data)
                break
            except Exception as e:  # rate limits: back off and retry
                if attempt == 3:
                    sys.exit(f"{cid}: {e}")
                time.sleep(20 * (attempt + 1))
        with wave.open(str(target), "wb") as w:
            w.setnchannels(1)
            w.setsampwidth(2)
            w.setframerate(16000)
            w.writeframes(resample(pcm, src_rate, 16000))
        print(f"  {cid}: {text}")


def split_at_pauses(pcm: bytes, rate: int, parts: int) -> list[bytes]:
    """Cuts 16-bit mono speech into `parts` pieces at the parts-1 longest
    pauses (10 ms frames below a level relative to the loudest frame)."""
    import array
    x = array.array("h", pcm)
    if sys.byteorder == "big":
        x.byteswap()
    frame = rate // 100
    levels = [max((abs(v) for v in x[i:i + frame]), default=0) for i in range(0, len(x), frame)]
    quiet = max(levels, default=0) * 0.04
    gaps, start = [], None  # (length, first frame, end frame) of quiet runs inside the speech
    loud = [i for i, l in enumerate(levels) if l > quiet]
    if not loud:
        return []
    for i in range(loud[0], loud[-1] + 1):
        if levels[i] <= quiet and start is None:
            start = i
        elif levels[i] > quiet and start is not None:
            gaps.append((i - start, start, i))
            start = None
    cuts = sorted(sorted(gaps, reverse=True)[:parts - 1], key=lambda g: g[1])
    if len(cuts) != parts - 1:
        return []
    bounds = [loud[0]] + [(a + b) // 2 for _, a, b in cuts] + [loud[-1] + 1]
    out = []
    for a, b in zip(bounds, bounds[1:]):
        out.append(x[a * frame:b * frame].tobytes() if sys.byteorder == "little" else
                   (lambda y: (y.byteswap(), y.tobytes())[1])(x[a * frame:b * frame]))
    return out


def heard(pcm16k: bytes) -> str:
    """What the offline recognizer (Vosk, simulator/voice/local_asr.py) hears."""
    import vosk
    vosk.SetLogLevel(-1)
    global _VOSK
    if "_VOSK" not in globals():
        _VOSK = vosk.Model(lang="en-us")
    rec = vosk.KaldiRecognizer(_VOSK, 16000)
    rec.AcceptWaveform(pcm16k)
    return json.loads(rec.FinalResult()).get("text", "")


def words_match(text: str, got: str) -> float:
    import difflib
    import re
    norm = lambda t: " ".join(re.sub(r"[^a-z ]", " ", t.lower().replace("wi-fi", "wifi").replace("wi fi", "wifi")).split())
    return difflib.SequenceMatcher(None, norm(text), norm(got)).ratio()


def render_gemini_batched(clips: dict[str, str], out: Path, voice: str | None, size: int, pause_s: float,
                          model: str, verify: bool) -> None:
    """Free tier (10 requests a day): several phrases per request, one per
    line, cut apart at the longest pauses and checked with Vosk. A group whose
    pieces don't come out right is skipped; run again to retry it."""
    import time
    import wave
    from google import genai
    from google.genai import types
    client = genai.Client(api_key=gemini_key())
    config = types.GenerateContentConfig(
        response_modalities=["AUDIO"],
        speech_config=types.SpeechConfig(voice_config=types.VoiceConfig(
            prebuilt_voice_config=types.PrebuiltVoiceConfig(voice_name=voice or GEMINI_VOICE))))
    todo = [(c, t) for c, t in clips.items() if not (out / f"{c}.wav").is_file()]
    groups = [todo[i:i + size] for i in range(0, len(todo), size)]
    for n, group in enumerate(groups):
        if n:
            time.sleep(pause_s)
        text = "\n\n".join(t if t.rstrip()[-1:] in ".?!" else t + "." for _, t in group)
        try:
            r = client.models.generate_content(model=model, contents=text, config=config)
            pcm, rate = tts_pcm(r.candidates[0].content.parts[0].inline_data)
        except Exception as e:
            print(f"  group {n + 1}/{len(groups)}: {str(e)[:160]}")
            if "per day" in str(e):
                return
            continue
        pieces = split_at_pauses(pcm, rate, len(group))
        if not pieces:
            print(f"  group {n + 1}/{len(groups)}: could not cut into {len(group)} pieces, skipped")
            continue
        for (cid, t), piece in zip(group, pieces):
            pcm16 = resample(piece, rate, 16000)
            score = 1.0
            got = ""
            if verify:
                got = heard(pcm16)
                score = words_match(t, got)
            mark = "ok " if score >= 0.5 else "?? "
            print(f"  {mark}{cid}: {t!r} heard {got!r} ({score:.2f})")
            if score < 0.5:
                continue
            with wave.open(str(out / f"{cid}.wav"), "wb") as w:
                w.setnchannels(1)
                w.setsampwidth(2)
                w.setframerate(16000)
                w.writeframes(pcm16)


def tts_pcm(blob) -> tuple[bytes, int]:
    """(16-bit mono PCM, sample rate) from Gemini's inline audio: a WAV file
    (only the data chunk: it may end with a metadata chunk) or raw L16 PCM."""
    import io
    import re
    import wave
    data, mime = blob.data, (blob.mime_type or "").lower()
    if data[:4] == b"RIFF":
        with wave.open(io.BytesIO(data), "rb") as w:
            if w.getnchannels() != 1 or w.getsampwidth() != 2:
                sys.exit(f"unexpected TTS audio: {w.getnchannels()} ch, {8 * w.getsampwidth()} bit")
            return w.readframes(w.getnframes()), w.getframerate()
    m = re.search(r"rate=(\d+)", mime)
    return data, int(m.group(1)) if m else 24000


def resample(pcm: bytes, src: int, dst: int) -> bytes:
    """16-bit mono PCM, linear interpolation after a short low-pass (speech)."""
    import array
    x = array.array("h", pcm)
    if sys.byteorder == "big":
        x.byteswap()
    # 5-tap moving average: tames content above the new Nyquist (8 kHz).
    k = [1, 2, 3, 2, 1]
    sm = [sum(k[j] * x[min(max(i + j - 2, 0), len(x) - 1)] for j in range(5)) / 9 for i in range(len(x))] if x else []
    n = len(sm) * dst // src
    y = array.array("h")
    for i in range(n):
        pos = i * src / dst
        a = int(pos)
        b = min(a + 1, len(sm) - 1)
        v = sm[a] + (sm[b] - sm[a]) * (pos - a)
        y.append(max(-32768, min(32767, int(round(v)))))
    if sys.byteorder == "big":
        y.byteswap()
    return y.tobytes()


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


def render_tone(spec: dict, target: Path, rate: int = 16000) -> None:
    """A warbling referee-whistle tone: sine around frequency_hz, wobbled by
    warble_depth_hz at warble_hz, with 15 ms fades."""
    import wave
    n = int(rate * spec["ms"] / 1000)
    fade = int(rate * 0.015)
    f0, wf, depth = spec["frequency_hz"], spec.get("warble_hz", 0), spec.get("warble_depth_hz", 0)
    phase, frames = 0.0, bytearray()
    for i in range(n):
        t = i / rate
        phase += 2 * math.pi * (f0 + depth * math.sin(2 * math.pi * wf * t)) / rate
        env = min(1.0, i / fade, (n - 1 - i) / fade) if fade else 1.0
        frames += int(0.6 * 32767 * env * math.sin(phase)).to_bytes(2, "little", signed=True)
    with wave.open(str(target), "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(bytes(frames))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--engine", choices=["gemini", "windows", "espeak"],
                    default="gemini")
    ap.add_argument("--voice", help="voice (gemini: e.g. Puck, Kore; Windows: e.g. Zira, David; espeak: e.g. en-gb)")
    ap.add_argument("--pause", type=float, default=21.0, help="gemini: seconds between requests (free tier)")
    ap.add_argument("--batch", type=int, default=1,
                    help="gemini: phrases per request, cut apart at pauses (free tier: 10 requests a day)")
    ap.add_argument("--model", default=GEMINI_TTS_MODEL, help="gemini TTS model")
    ap.add_argument("--no-verify", action="store_true", help="gemini --batch: skip the Vosk check")
    ap.add_argument("--only", help="comma-separated clip ids to (re)render")
    ap.add_argument("--rate", type=int, default=1, help="speaking rate (Windows -10..10, default 1)")
    ap.add_argument("--out", default=str(OUT))
    args = ap.parse_args()
    spec = json.loads((PROMPTS / "clips.json").read_text(encoding="utf-8"))
    clips, tones = spec["clips"], spec.get("tones", {})
    spoken = {cid: text for cid, text in clips.items() if cid not in tones}
    if args.only:
        wanted = set(args.only.split(","))
        spoken = {c: t for c, t in spoken.items() if c in wanted}
        tones = {c: t for c, t in tones.items() if c in wanted}
    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    if args.engine == "gemini" and args.batch > 1:
        render_gemini_batched(spoken, out, args.voice, args.batch, args.pause, args.model, not args.no_verify)
    elif args.engine == "gemini":
        render_gemini(spoken, out, args.voice, args.rate, args.pause, force=bool(args.only), model=args.model)
    else:
        {"windows": render_windows, "espeak": render_espeak}[args.engine](spoken, out, args.voice, args.rate)
    for cid, tone in tones.items():
        render_tone(tone, out / f"{cid}.wav")
    for c in spoken:
        if (out / f"{c}.wav").is_file():
            trim_silence(out / f"{c}.wav")
    made = sum(1 for c in clips if (out / f"{c}.wav").is_file())
    print(f"{made}/{len(clips)} clips in {out}")
    return 0 if made == len(clips) else 1


if __name__ == "__main__":
    sys.exit(main())
