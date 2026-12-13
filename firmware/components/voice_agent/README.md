# voice_agent

The board's audio and voice (ESP-IDF only). Pure logic it relies on lives in
[`voice_core`](../voice_core) and is host-tested.

| Part | Status |
|---|---|
| `AudioIo` (`audio_io.hpp`): I2S 16 kHz duplex, ES8311 speaker codec + amplifier, ES7210 mic ADC, via `esp_codec_dev` | Phase 4C step 1 |
| `ClipPlayer` (`clip_player.hpp`): the reply clips (`prompts/clips/`, packed by `tools/pack_clips.py` and embedded in the app); score calls (`voice::announce`), whistle, startup and Wi-Fi messages | step 2 |
| `Listener` (`listener.hpp`): ESP-SR audio front end (echo cancellation with the speaker reference, VAD), wake word "Hey Beach Ref" (`MicroWake`) or "Hi ESP" (WakeNet 9) or the BOOT button, then MultiNet 7 (English) for one phrase of `prompts/commands.json` (embedded in the app) → `voice::CommandRouter` | step 3 |
| `MicroWake` (`micro_wake.hpp`): microWakeWord on the cleaned mic audio: micro speech frontend (40 features / 10 ms) → TensorFlow Lite Micro streaming model (`models/hey_beach_ref.tflite`, arena in PSRAM, ~3 ms per 30 ms) → `voice::WakeDetector`; `CONFIG_BEACHREF_MICRO_WAKE_WORD` | 2026-12-14 |
| `CloudVoice` (`cloud_voice.hpp`): speech that is no board phrase → `voice::Referee` turn (Gemini REST API over HTTPS, one connection per turn, tools from `prompts/tools.json` run on the board) → Gemini TTS reply; fallbacks: score clips + running text, "No internet" clip | step 4 |

Audio check from the admin page (Settings, Debug): play the whistle or a
tone, and record the microphones as a WAV file (`POST /api/v1/debug/sound`,
`GET /api/v1/debug/mic`, [docs/rest_api.md](../../../docs/rest_api.md)).

See [CLAUDE.md](../../../CLAUDE.md) for the specification and
[docs/hardware_voice.md](../../../docs/hardware_voice.md) for where speech runs.
