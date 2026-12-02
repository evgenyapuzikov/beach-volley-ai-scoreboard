#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""BeachRef desktop voice harness: talk to the referee with your laptop.

Needs the simulator running (python3 simulator/server.py) and, for the real
LLM, a Gemini API key in GEMINI_API_KEY (or simulator/voice/.env, which is
git-ignored). Every action shows up live on the LED page.

    python simulator/voice/harness.py --text            # type what you'd say
    python simulator/voice/harness.py                   # push-to-talk (mic + speaker)
    python simulator/voice/harness.py --persona beach_buddy --commentary trash_talk
    python simulator/voice/harness.py --local           # local commands only: no LLM, no key, offline
    python simulator/voice/harness.py --hybrid          # local commands first, Gemini for the rest

Local commands (prompts/commands.json, docs/local_commands.md) are what the
board recognizes on its own (ESP-SR MultiNet); here Vosk stands in for it
(pip install vosk). Their replies are pre-recorded clips (make_clips.py).

Costs: each LLM turn is one or more Gemini requests, plus one TTS request when
speech output is on (--no-tts to skip). Local commands cost nothing.
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import time
from pathlib import Path
from types import SimpleNamespace

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

from board import Board, BoardError  # noqa: E402
from referee import Referee, load_persona  # noqa: E402


def load_dotenv(path: Path) -> None:
    """Minimal KEY=VALUE loader (no dependency); real env vars win."""
    if not path.is_file():
        return
    for line in path.read_text(encoding="utf-8").splitlines():
        line = line.strip()
        if not line or line.startswith("#") or "=" not in line:
            continue
        key, _, value = line.partition("=")
        os.environ.setdefault(key.strip(), value.strip().strip('"').strip("'"))


def make_provider(args):
    if args.fake:
        from provider_fake import FakeProvider
        from llm import Reply
        fake = FakeProvider()
        for _ in range(1000):
            fake.add(Reply(text="(fake provider) I heard you, but I am only a test double."))
        return fake
    import providers
    key = providers.env_key(args.llm)
    if not key:
        sys.exit(f"No {args.llm} API key: set {providers.ENV_KEYS[args.llm]} or put it in simulator/voice/.env "
                 "(see .env.example), or use --fake.")
    if args.llm != "gemini":
        return providers.make(args.llm, key, args.llm_model)
    from provider_gemini import Gemini
    split = lambda v: [m.strip() for m in v.split(",") if m.strip()]
    return Gemini(api_key=key, models=split(args.model), tts_models=split(args.tts_model),
                  timeout_s=args.timeout)


def local_turn(board, recognizer, said: str | None, wav: bytes | None, speak: bool) -> bool:
    """Tries the local command path; True if it handled the request."""
    import clips
    from local_asr import match_text
    if said is not None:
        cid, conf = match_text(said, recognizer and recognizer.spec)
        heard = said
    else:
        cid, conf, heard = recognizer.recognize(wav)
    if not cid:
        return False
    r = board.local_command(cid, conf)
    if not r.get("ok"):
        print(f"  ! {r.get('error')}")
        return True
    if r["kind"] == "rejected":
        return False  # unsure: let the LLM (hybrid) or "say again" handle it
    tool = f"{r['tool']}({json.dumps(r['args'])})" if r.get("tool") else ""
    print(f"  - local: \"{heard}\" -> {cid} [{conf:.2f}] {r['kind']} {tool}".rstrip())
    print(f"ref> {clips.words(r['clips'])}")
    if speak and not clips.play(r["clips"]):
        print("  (no clips yet: python simulator/voice/make_clips.py)")
    return True


def main() -> None:
    from provider_gemini import DEFAULT_MODELS, DEFAULT_TIMEOUT_S, DEFAULT_TTS_MODELS
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    # 127.0.0.1, not localhost: on Windows "localhost" tries IPv6 first and
    # waits ~2 s per request before falling back (WSL forwards IPv4 only).
    ap.add_argument("--board", default="http://127.0.0.1:8064", help="simulator URL")
    ap.add_argument("--text", action="store_true", help="type requests instead of speaking")
    ap.add_argument("--persona", default="classic", help="prompts/personas/<name>.json")
    ap.add_argument("--commentary", choices=["silent", "helpful", "trash_talk"],
                    help="commentary level (default: the persona's)")
    ap.add_argument("--model", default=",".join(DEFAULT_MODELS),
                    help="Gemini model(s) for understanding + tools, comma-separated fallback order")
    ap.add_argument("--tts-model", default=",".join(DEFAULT_TTS_MODELS),
                    help="Gemini text-to-speech model(s), comma-separated fallback order")
    ap.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_S,
                    help="seconds before a Gemini request is abandoned (then retried / next model)")
    ap.add_argument("--no-tts", action="store_true", help="print replies instead of speaking them")
    ap.add_argument("--fake", action="store_true", help="offline test double instead of Gemini")
    ap.add_argument("--llm", choices=["gemini", "openrouter", "openrouter_audio", "openai", "anthropic", "groq"], default="gemini",
                    help="AI provider (key: GEMINI_API_KEY / OPENROUTER_API_KEY / OPENAI_API_KEY / "
                         "ANTHROPIC_API_KEY / GROQ_API_KEY, or simulator/voice/.env); all but gemini get a "
                         "Vosk transcript of the spoken request and no speech output")
    ap.add_argument("--llm-model", default="", help="model for --llm other than gemini (default: the provider's)")
    mode = ap.add_mutually_exclusive_group()
    mode.add_argument("--local", action="store_true",
                      help="local commands only (docs/local_commands.md): no LLM, no API key")
    mode.add_argument("--hybrid", action="store_true",
                      help="local commands first, the LLM for anything else")
    ap.add_argument("--vosk-model", help="path to a Vosk model (default: download the small English one)")
    ap.add_argument("--log", help="append each turn as a JSON line to this file (for tuning)")
    args = ap.parse_args()

    load_dotenv(HERE / ".env")
    persona = load_persona(args.persona)
    board = Board(args.board)
    try:
        board.set_commentary(args.commentary or persona.get("default_commentary", "helpful"))
        status = board.status()
    except BoardError as e:
        sys.exit(str(e) + "\nStart it with: python3 simulator/server.py")

    recognizer = None
    if args.local or args.hybrid:
        from local_asr import Recognizer, load_commands
        if args.text:
            recognizer = SimpleNamespace(spec=load_commands())  # typed phrases: exact match
        else:
            try:
                print("  loading Vosk (first run downloads ~40 MB)...", flush=True)
                recognizer = Recognizer(model_path=args.vosk_model)
            except RuntimeError as e:
                sys.exit(f"{e}. Or type commands: --text")
    provider = None if args.local else make_provider(args)
    transcriber = None
    if provider is not None and not getattr(provider, "hears_audio", True) and not args.text:
        # A text-only model hears the clip through a free Vosk transcript.
        from local_asr import Recognizer
        asr = recognizer if isinstance(recognizer, Recognizer) else Recognizer(model_path=args.vosk_model)
        transcriber = asr.transcribe
    referee = Referee(board, provider, persona, transcriber=transcriber) if provider else None
    speak = not (args.no_tts or args.fake)
    if not args.text or speak:
        import audio
        try:
            audio._sd()  # fail early if sounddevice / PortAudio is missing
        except RuntimeError as e:
            sys.exit(f"{e}. Or run text-only without speech: --text --no-tts")

    mode_name = "local commands only" if args.local else "local + LLM" if args.hybrid else "LLM"
    print(f"BeachRef voice harness | {mode_name} | persona {persona['display_name']} | "
          f"{status['teams']['A']} vs {status['teams']['B']} | Ctrl+C to quit")
    while True:
        try:
            if args.text:
                said = input("you> ").strip()
                if not said:
                    continue
                t0 = time.time()
                if recognizer and local_turn(board, recognizer, said, None, speak):
                    print(f"  [{time.time() - t0:.1f} s]")
                    continue
                if not referee:
                    import clips
                    print(f"ref> {clips.words(['say_again'])}  (not a local command: docs/local_commands.md)")
                    continue
                print("  ...thinking", flush=True)
                result = referee.turn(text=said)
            else:
                import audio
                wav = audio.record_push_to_talk()
                t0 = time.time()
                if recognizer and local_turn(board, recognizer, None, wav, speak):
                    print(f"  [{time.time() - t0:.1f} s]")
                    continue
                if not referee:
                    import clips
                    print(f"ref> {clips.words(['say_again'])}")
                    if speak:
                        clips.play(["say_again"])
                    continue
                print("  ...thinking", flush=True)
                result = referee.turn(audio_wav=wav)
        except (KeyboardInterrupt, EOFError):
            print()
            return
        except BoardError as e:
            print(f"  ! {e}")
            continue
        except Exception as e:  # LLM/network errors: keep the session alive
            print(f"  ! {type(e).__name__}: {e}")
            continue

        for c in result.tool_calls:
            ok = "ok" if c["result"].get("ok") else "ERROR " + str(c["result"].get("error"))
            print(f"  - {c['name']}({json.dumps(c['args'], ensure_ascii=False)}) -> {ok}")
        if result.guarded:
            print("  - score guard: the model's reply contradicted the engine; using the engine's announcement")
        print(f"ref> {result.text or '(silent)'}   [{time.time() - t0:.1f} s]")
        if speak and result.text:
            try:
                pcm = provider.speak(result.text, persona["voice"], persona.get("tts_style", ""))
                if pcm:
                    import audio
                    audio.play_pcm(*pcm)
            except Exception as e:
                print(f"  ! speech failed: {type(e).__name__}: {e}")
        if args.log:
            with open(args.log, "a", encoding="utf-8") as f:
                f.write(json.dumps({"time": time.time(), "text": result.text, "guarded": result.guarded,
                                    "tool_calls": result.tool_calls}, ensure_ascii=False) + "\n")


if __name__ == "__main__":
    main()
