# SPDX-License-Identifier: MIT
"""Laptop microphone and speaker for the desktop harness (sounddevice).

Push-to-talk without extra libraries: press Enter to start talking, Enter
again to stop (or stop automatically after MAX_SECONDS). The board's own
device uses a wake word instead (ESP-SR, Phase 4).
"""

from __future__ import annotations

import io
import threading
import wave

RATE = 16000  # mono 16-bit, plenty for speech
MAX_SECONDS = 8


def _sd():
    try:
        import sounddevice as sd
    except (ImportError, OSError) as e:  # pragma: no cover - depends on the machine
        raise RuntimeError("sounddevice is not available: pip install -r simulator/voice/requirements.txt "
                           "(on Linux also: sudo apt install libportaudio2)") from e
    return sd


def to_wav(pcm: bytes, rate: int) -> bytes:
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(pcm)
    return buf.getvalue()


def record_push_to_talk(prompt=input) -> bytes:
    """Waits for Enter, records until Enter (or MAX_SECONDS), returns WAV bytes."""
    sd = _sd()
    prompt("  [Enter] to talk ")
    frames: list[bytes] = []
    stop = threading.Event()

    def on_audio(indata, _frames, _time, _status):
        frames.append(bytes(indata))
        if sum(len(f) for f in frames) >= RATE * 2 * MAX_SECONDS:
            stop.set()

    waiter = threading.Thread(target=lambda: (prompt("  * recording... [Enter] to stop "), stop.set()),
                              daemon=True)
    with sd.RawInputStream(samplerate=RATE, channels=1, dtype="int16", callback=on_audio):
        waiter.start()
        stop.wait(MAX_SECONDS + 1)
    if waiter.is_alive():  # stopped at MAX_SECONDS: consume the pending Enter here
        print(f"\n  (stopped after {MAX_SECONDS} s, press Enter)")
        waiter.join()
    return to_wav(b"".join(frames), RATE)


def play_pcm(pcm: bytes, rate: int) -> None:
    sd = _sd()
    with sd.RawOutputStream(samplerate=rate, channels=1, dtype="int16") as out:
        out.write(pcm)
