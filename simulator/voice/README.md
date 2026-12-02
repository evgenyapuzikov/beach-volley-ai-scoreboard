# Desktop voice harness

Talk to the BeachRef voice referee with your laptop's microphone and
speaker, using Google Gemini, to tune tool calling, personas and banter
before the hardware exists. Every action goes through the real engine via
the simulator, so the LED page (and the admin page) update live.

```
mic --> harness.py --(audio + status + tools.json)--> Gemini
            |  <---------- tool calls ---------------'
            |--- /api/cmd tool --> simulator (MatchEngine + voice_core) --> LED page
            '--- reply text --> score guard --> Gemini TTS --> speaker
```

## Setup

```sh
# 1. The simulator (e.g. in WSL), see simulator/README.md
python3 simulator/server.py

# 2. The harness, wherever your mic is (e.g. Windows):
pip install -r simulator/voice/requirements.txt     # google-genai, sounddevice
cp simulator/voice/.env.example simulator/voice/.env  # then put your key in it
```

The key is read from `GEMINI_API_KEY` (or `GOOGLE_API_KEY`), or from
`simulator/voice/.env`, which git ignores. Never commit a real key; only
`.env.example` is tracked.

## Run

```sh
python simulator/voice/harness.py --text --no-tts   # type, read replies (cheapest)
python simulator/voice/harness.py --text            # type, hear replies
python simulator/voice/harness.py                   # push-to-talk: Enter to talk, Enter to stop
python simulator/voice/harness.py --persona beach_buddy --commentary trash_talk
python simulator/voice/harness.py --fake --text     # no LLM at all (wiring check)
```

| Option | Default | |
|---|---|---|
| `--board` | `http://127.0.0.1:8064` | simulator URL (`127.0.0.1`, not `localhost`: on Windows `localhost` costs ~2 s per request) |
| `--persona` | `classic` | `prompts/personas/<name>.json` |
| `--commentary` | the persona's | `silent` / `helpful` / `trash_talk` |
| `--model` | `gemini-3.5-flash-lite,gemini-flash-lite-latest,gemini-3.8-flash` | understanding + tool calling (hears the audio directly); comma-separated fallback order |
| `--tts-model` | `gemini-3.8-flash-lite-tts,gemini-3.8-flash-tts` | speech output; voice from the persona |
| `--timeout` | `25` | seconds before a Gemini request is abandoned |
| `--log FILE` | | append every turn (text, tool calls, guard) as JSON lines for tuning |

Model names change often. If Google renames them, pass the current ones
(see the Gemini models page) rather than editing code.

## AI providers

Gemini is the default; the others work the same way through the tool contract:

| `--llm` | Key (environment or `.env`) | Default model(s) | Audio |
|---|---|---|---|
| `gemini` | `GEMINI_API_KEY` | as `--model` above | hears the clip itself; speech output (TTS) |
| `openrouter` | `OPENROUTER_API_KEY` | `openrouter/free`, then free tool-capable fallbacks (`provider_openai.py`) | transcript |
| `openrouter_audio` | `OPENROUTER_API_KEY` | `nvidia/nemotron-3-nano-omni-30b-a3b-reasoning:free` (the free audio + tools model) | hears the clip itself; **OpenRouter requires a balance of at least $0.50 for audio input**, free model or not (else HTTP 402) |
| `openai` | `OPENAI_API_KEY` | `gpt-6-luna` | transcript |
| `anthropic` | `ANTHROPIC_API_KEY` (needs `pip install anthropic`) | `claude-opus-5-5`, effort `low`, server-side refusal fallback on | transcript |
| `groq` | `GROQ_API_KEY` | `openai/gpt-oss-120b` | transcript |

`--llm-model` picks another model (the defaults stay as fallbacks). "Transcript"
means the player's clip goes through Vosk free speech recognition first
(on the PC only: Vosk does not run on the board, which has no free
speech-to-text, so the board needs a provider that hears the clip: Gemini or
`openrouter_audio`)
(`local_asr.Recognizer.transcribe`) and the model gets the text; the reply is
printed (harness) or spoken by the browser (page). Free OpenRouter models change
often and are rate-limited; a busy one is retried once, then the next is tried.

On the simulator page (`server.py --voice`), the admin page's **Settings → AI
referee** (provider, model, write-only key) wins over `--llm` and the
environment as soon as a key is set there, and a change takes effect at the next
request; the key never goes back to the browser.

**Busy models:** Gemini models are often overloaded (HTTP 503/504; the full
Flash models were unusable when this was written while Flash-Lite answered
in ~1 s). Each request times out after `--timeout` seconds, is retried once,
then the next model in the list is tried; the one that worked goes first
next time. A conversation stays on one model, since tool-call state doesn't
carry across models. Measured with Flash-Lite: ~2 s per turn with a tool
call, ~3 s for speech.

**Cost:** each turn is one or more Gemini requests (more when the model calls
tools), plus one TTS request unless `--no-tts`.

## Local commands (no LLM)

The phrases the board will recognize on its own are listed in
[docs/local_commands.md](../../docs/local_commands.md) (generated from
`prompts/commands.json`). Try them here:

```sh
pip install vosk                                    # once; the ~40 MB English model downloads on first use
python simulator/voice/make_clips.py                # once: the spoken replies (Windows voice, or espeak-ng)
python simulator/voice/harness.py --local           # push-to-talk, local commands only: no key, offline
python simulator/voice/harness.py --local --text    # type the phrases instead
python simulator/voice/harness.py --hybrid          # local commands first, Gemini for anything else
```

Vosk stands in for ESP-SR MultiNet: it only listens for the listed phrases
and returns "unknown" for anything else. A recognized phrase goes to the
simulator's `local_command` (the C++ `voice::CommandRouter`), the reply is a
sequence of pre-recorded clips (`clips/`, git-ignored). Synthetic test
phrases were recognized in 20-40 ms; real accuracy (accents, wind) is what
this mode is for.

After editing `prompts/commands.json`, run
`python3 simulator/voice/commands_doc.py` to regenerate the doc.

## How a turn works (referee.py)

1. Read the board status from the engine.
2. Start a **fresh** conversation: system prompt (`prompts/system_prompt.md`
   + persona), the status, the referee's last 2 replies, and the request
   (text, or the recorded WAV for the model to hear).
3. Run each tool call on the engine (`prompts/tools.json` via
   `voice::ToolDispatcher`) and send the results back. Results carry a fresh
   status, the engine's `announcement` and, after points, the commentary
   policy's instruction. At most 4 rounds.
4. **Score guard:** if the reply states a score the engine does not back
   ("12-10", "Sharks 12"), it is replaced by the engine's announcement.

The LLM never carries the score between turns (CLAUDE.md invariant #1).

## Tuning

- **Rules and tone:** `prompts/system_prompt.md` (shared by all personas).
- **Personas:** `prompts/personas/*.json` (`style`, TTS `voice` and
  `tts_style`, `default_commentary`). They also appear in the admin page's
  persona list.
- **When to joke:** the commentary policy in `voice_core` (C++, shared with
  the device). See [docs/voice_core.md](../../docs/voice_core.md).

## Tests

`tests/test_referee.py` runs the referee against the real simulator with a
scripted fake LLM (no network, no key), as ctest `voice_harness_python`. If
`google-genai` is installed, it also checks the Gemini request building with
a stub client.
