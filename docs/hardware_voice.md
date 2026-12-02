# Decision: where speech recognition and speech output run

Status: **decided for version 1** (2026-12-02); revisit after bring-up
measurements (below).

## Question

Can the scoreboard do speech-to-text (STT) and text-to-speech (TTS) on the
device, and which hardware would that need, while still meeting the
scoreboard's other requirements?

## Requirements that constrain the choice

From CLAUDE.md:

- **Power:** a standard USB-C powerbank, 5 V / 3 A. The LED panel alone draws
  about 1.5–2.5 A on scoreboard frames (estimate), so the controller gets
  roughly 0.5–1.5 A.
- **Sealed box in the sun:** IP65 enclosure, panel rated to +65 °C, overheat
  dimming from 55 °C. Little room for a hot processor.
- **Instant on, safe off:** players switch it on at the court and pull the
  power at the end. No boot wait, no corruption when the power is cut.
- **Panel:** 64×32 HUB75, 1/8 scan, driven at ~1,920 Hz.
- **Audio:** microphones with echo cancellation (the board talks while
  listening), a speaker.
- **Product:** may be sold. Nothing for the buyer to set up beyond Wi-Fi and
  an AI key; no server of ours ([watch_ble.md](watch_ble.md)).

## Options

Figures are rough estimates from general knowledge, not measurements;
check current specifications before buying.

| | ESP32-S3 (Waveshare, arriving) | ESP32-P4 (+ C6 radio) | Raspberry Pi 4 | Raspberry Pi 5 |
|---|---|---|---|---|
| Speech-to-text on the device | fixed commands only (ESP-SR MultiNet, ≤ 200 phrases) | the same; nothing ready for free English speech | yes: Vosk; whisper.cpp tiny/base is slow | yes: whisper.cpp base.en / Moonshine, about 1–2 s per clip |
| Text-to-speech on the device | no English (pre-recorded clips) | no ready English TTS | yes: Piper neural voices in real time | yes: Piper, faster |
| AI referee (LLM) | cloud | cloud | cloud (local models too weak for reliable tool calls) | cloud (tiny local models: possible but slow) |
| HUB75 64×32, 1/8 scan | yes (esp-hub75, firmware done) | yes | yes (`rpi-rgb-led-matrix` + HAT) | yes, with the newer library version (the Pi 5 changed the GPIO hardware) |
| Microphones with AEC, speaker | on the board (ES7210, ES8311) | add-on | USB mic array with AEC (e.g. ReSpeaker) + I2S amplifier | the same |
| Power, controller only | 0.5–1.5 W | ~1–2 W | ~3–6 W | ~4–12 W |
| With the panel on 5 V / 3 A | fits | fits | borderline | does not fit: a PD powerbank (e.g. 45 W) and a 5 V buck converter |
| Boot / power cut | instant, harmless | instant, harmless | 20–30 s; a cut can corrupt the SD card (needs a read-only system) | the same |
| Heat in the sealed box | low | low | moderate | high (heatsink or fan) |
| Work in this project | done (firmware, phase 4) | small port | panel `ICanvas` and audio; the C++ core and the simulator already run on Linux | the same |

## Measured so far (simulator, PC)

Two spoken test clips, 2026-12-02, through the simulator's voice endpoint:

| Path | "the gulls won that rally, give them the point" | "how many points do the sharks have" |
|---|---|---|
| Vosk transcript + OpenRouter free text model | Vosk heard "the **goals one** that rally…"; the model asked who won (25 s) | correct (2.4 s) |
| Gemini hears the clip | point to the Gulls, correct reply (2.9 s) | correct (1.3 s) |
| OpenRouter model that hears audio | refused: OpenRouter requires a $0.50 balance for audio input | refused |

A model that hears the clip understood better than a local free transcript
followed by a text model. On-device STT of Whisper quality would close that
gap, but needs Pi-class hardware.

## Decision

**Version 1 keeps the ESP32-S3 and does free speech in the cloud.**

1. **Offline, on the board:** wake word and the fixed command list (ESP-SR),
   executed through the same tool contract, with pre-recorded replies
   ([local_commands.md](local_commands.md)). No internet needed.
2. **Anything else:** the board sends the clip to a model that hears audio
   (Gemini by default; an OpenRouter audio model as the alternative, which
   needs a small balance). The model calls tools on the board's engine. The
   reply is spoken by the cloud model's TTS (Gemini) or falls back to the
   engine's announcement and the clips.
3. **Text-only models** (OpenRouter free text models, Claude, ChatGPT) are
   simulator-only: there they get a Vosk transcript. On the board they would
   need a separate cloud speech-to-text service.

Why: it meets every hard requirement (standard powerbank, instant on, safe
power cut, low heat), the hardware is already bought, the firmware exists,
and it is the cheaper and more robust product to sell. Free speech needs the
internet anyway for the AI referee, so on-device STT/TTS would add offline
wording flexibility, not an offline referee.

## Consequences

- The AI referee needs mobile data or Wi-Fi; offline, only the fixed phrases
  work (as designed).
- Only providers that hear audio can serve the board: Gemini, or OpenRouter
  audio models with credit. The admin page offers both
  ([rest_api.md](rest_api.md), "LLM").
- Spoken replies with free wording depend on the cloud (Gemini TTS); the
  offline replies stay pre-recorded clips.

## Measure at bring-up (phase 4C)

- Gemini round trip from the board over a phone hotspot: clip upload, tool
  call, reply audio. The simulator's 1.3–3 s was on a laptop's network.
- Mobile data per AI turn (clip upload plus reply audio).
- Recognition on the court: wind, distance to the board, the echo
  cancellation while the speaker talks.
- Panel and controller current together on the powerbank, and the box
  temperature in the sun.

## Revisit when

- Offline free speech becomes a must (no mobile data at the venues), or
- the measured cloud latency or data use is not acceptable, or
- a low-power chip with usable on-device English STT/TTS appears.

Then the candidate is a Pi-based variant: Raspberry Pi 4 or 5, a HUB75
bonnet, a USB mic array with echo cancellation, an I2S amplifier, a
read-only system, and a PD powerbank with a 5 V converter. The C++ core
(match engine, display, voice core, admin core) and the simulator already run
on Linux, so the port is mostly the panel driver and the audio.
