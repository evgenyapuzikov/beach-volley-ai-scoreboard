#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Generates docs/local_commands.md from prompts/commands.json.

    python3 simulator/voice/commands_doc.py          # rewrite the doc
    python3 simulator/voice/commands_doc.py --check  # exit 1 if the doc is stale (ctest)

The doc is never edited by hand: change prompts/commands.json, then run this.
"""

from __future__ import annotations

import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
COMMANDS = ROOT / "prompts" / "commands.json"
DOC = ROOT / "docs" / "local_commands.md"
MAX_PHRASES = 200  # MultiNet limit on the ESP32-S3 (voice::CommandSet::kMaxPhrases)


def render(spec: dict) -> str:
    cmds = spec["commands"]
    phrases = sum(len(c["phrases"]) for c in cmds)
    confirm_s = spec.get("confirm_seconds", 8)
    lines = [
        "# Local voice commands",
        "",
        "<!-- Generated from prompts/commands.json by simulator/voice/commands_doc.py.",
        "     Do not edit by hand: change commands.json and run the script (ctest checks it). -->",
        "",
        "Short phrases the board understands **on its own**, without the LLM and without",
        "internet: fast (well under a second), free, and working when the phone signal drops.",
        "Say the wake word, then the phrase. Anything else (starting a match with names,",
        "questions, banter) goes to the LLM when online.",
        "",
        "| Say | What it does | The board replies (example) |",
        "|---|---|---|",
    ]
    for c in cmds:
        say = " / ".join(f"`{p.lower()}`" for p in c["phrases"])
        lines.append(f"| {say} | {c.get('description', '')} | {c.get('reply', '')} |")
    lines += [
        "",
        "## Rules",
        "",
        "- **Left and right** are the sides of the board *now*, after any side swap",
        "  (automatic or manual). The board shows which team is where.",
        "- **Scores are called serving team first**, as a referee does: \"twelve ten\" means",
        "  the serving team has 12; \"eleven all\" for a tie. Then set point / match point,",
        "  switch sides, technical timeout when they apply.",
        f"- **Confirmation:** commands marked \"Asks for CONFIRM\" only run if `confirm` follows",
        f"  within {confirm_s} s. `cancel`, or any other command, drops them.",
        f"- **Unsure recognition** (confidence below {spec.get('min_confidence', 0.7)}) never acts:",
        "  the board says \"Say again?\", or hands the request to the LLM when online.",
        "- **Spoken replies** offline are pre-recorded clips (prompts/clips.json): ESP-SR has",
        "  no English text-to-speech. Names are not spoken offline; the panel shows everything.",
        "",
        "## Limits and where it runs",
        "",
        f"- {len(cmds)} commands, {phrases} phrases (MultiNet on the ESP32-S3 allows {MAX_PHRASES}).",
        "- Phrases are upper-case letters and single spaces in `commands.json` (MultiNet accepts",
        "  no digits or symbols); they are shown lower-case here.",
        "- **Board (Phase 4C):** ESP-SR wake word + MultiNet. The wake word \"Hey Ref\" needs",
        "  Espressif's customization service or a MultiNet-based wake phrase; built-in \"Hi ESP\"",
        "  or a button work meanwhile.",
        "- **Desktop harness:** `python simulator/voice/harness.py --local` (Vosk restricted to",
        "  these phrases; laptop mic) or `--hybrid` (local first, Gemini for the rest).",
        "",
        "## Changing the list",
        "",
        "1. Edit `prompts/commands.json` (id, phrases, tool + args from `prompts/tools.json`,",
        "   `description`, example `reply`).",
        "2. Run `python3 simulator/voice/commands_doc.py` to regenerate this page.",
        "3. Run the tests: `tests/voice_core` checks the phrases against MultiNet's rules and",
        "   that every spoken clip exists.",
        "",
    ]
    return "\n".join(lines)


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--check", action="store_true", help="fail if docs/local_commands.md is out of date")
    args = ap.parse_args()
    text = render(json.loads(COMMANDS.read_text(encoding="utf-8")))
    if args.check:
        current = DOC.read_text(encoding="utf-8") if DOC.exists() else ""
        if current != text:
            print(f"{DOC.relative_to(ROOT)} is out of date: run python3 simulator/voice/commands_doc.py",
                  file=sys.stderr)
            return 1
        print(f"{DOC.relative_to(ROOT)} is up to date")
        return 0
    DOC.write_text(text, encoding="utf-8", newline="\n")
    print(f"wrote {DOC.relative_to(ROOT)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
