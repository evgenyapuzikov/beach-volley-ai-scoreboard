#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""BeachRef desktop voice harness: talk to the referee with your laptop.

Needs the simulator running (python3 simulator/server.py) and, for the real
LLM, a Gemini API key in GEMINI_API_KEY (or simulator/voice/.env, which is
git-ignored). Every action shows up live on the LED page.

    python simulator/voice/harness.py --text            # type what you'd say
    python simulator/voice/harness.py                   # push-to-talk (mic + speaker)
    python simulator/voice/harness.py --persona beach_buddy --commentary trash_talk

Costs: each turn is one or more Gemini requests, plus one TTS request when
speech output is on (--no-tts to skip).
"""

from __future__ import annotations

import argparse
import json
import os
import sys
import time
from pathlib import Path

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
    from provider_gemini import Gemini
    key = os.environ.get("GEMINI_API_KEY") or os.environ.get("GOOGLE_API_KEY")
    if not key or key == "your-gemini-api-key":
        sys.exit("No Gemini API key: set GEMINI_API_KEY or create simulator/voice/.env "
                 "(see .env.example), or use --fake.")
    split = lambda v: [m.strip() for m in v.split(",") if m.strip()]
    return Gemini(api_key=key, models=split(args.model), tts_models=split(args.tts_model),
                  timeout_s=args.timeout)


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

    provider = make_provider(args)
    referee = Referee(board, provider, persona)
    speak = not (args.no_tts or args.fake)
    if not args.text or speak:
        import audio
        try:
            audio._sd()  # fail early if sounddevice / PortAudio is missing
        except RuntimeError as e:
            sys.exit(f"{e}. Or run text-only without speech: --text --no-tts")

    print(f"BeachRef voice harness | persona {persona['display_name']} | "
          f"{status['teams']['A']} vs {status['teams']['B']} | Ctrl+C to quit")
    while True:
        try:
            if args.text:
                said = input("you> ").strip()
                if not said:
                    continue
                t0 = time.time()
                print("  ...thinking", flush=True)
                result = referee.turn(text=said)
            else:
                import audio
                wav = audio.record_push_to_talk()
                t0 = time.time()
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
