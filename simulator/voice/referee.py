# SPDX-License-Identifier: MIT
"""The voice referee loop, independent of the LLM provider and of audio.

One referee turn:
  1. read the current board status (the engine is the only source of truth);
  2. start a fresh LLM conversation: system prompt (rules + persona), the
     status, the referee's last couple of replies, and the player's request
     (text, or audio for the model to hear);
  3. run every requested tool on the engine and feed the results back, for
     at most MAX_TOOL_ROUNDS rounds;
  4. check the final reply against the engine (score guard) and return it.

The LLM never carries the score from one turn to the next (CLAUDE.md
invariant #1): each turn is a new conversation that only sees the status
injected here and the tool results.
"""

from __future__ import annotations

import json
import re
from dataclasses import dataclass, field
from pathlib import Path

from llm import Provider, Reply, ToolCall

REPO = Path(__file__).resolve().parents[2]
PROMPTS = REPO / "prompts"
MAX_TOOL_ROUNDS = 4
MEMORY_TURNS = 2  # previous referee replies kept for conversational context


def load_tools() -> list[dict]:
    return json.loads((PROMPTS / "tools.json").read_text(encoding="utf-8"))["tools"]


def load_persona(name: str) -> dict:
    path = PROMPTS / "personas" / f"{name}.json"
    if not path.is_file():
        names = sorted(p.stem for p in (PROMPTS / "personas").glob("*.json"))
        raise ValueError(f'unknown persona "{name}" (available: {", ".join(names)})')
    return json.loads(path.read_text(encoding="utf-8"))


def system_prompt(persona: dict, status: dict, language: str = "English") -> str:
    template = (PROMPTS / "system_prompt.md").read_text(encoding="utf-8")
    return template.format(team_a=status["teams"]["A"], team_b=status["teams"]["B"],
                           language=language, persona_style=persona["style"])


# ---- Score guard ------------------------------------------------------------------------

_PAIR = re.compile(r"\b(\d{1,3})\s*(-|–|:|to)\s*(\d{1,3})\b", re.IGNORECASE)
_CLOCK_AMPM = re.compile(r"^\s*(?:am|pm)\b", re.IGNORECASE)
_RUN_WORD = re.compile(r"^\s+(?:run|streak)\b", re.IGNORECASE)


def _ignore_pair(text: str, m: re.Match) -> bool:
    sep = m.group(2)
    right = m.group(3)
    tail = text[m.end():]
    if sep == ":" and ((len(right) == 2 and right.startswith("0")) or _CLOCK_AMPM.match(tail)):
        return True
    if int(right) == 0 and _RUN_WORD.match(tail):
        return True
    return False


def _scrub_scores(text: str, status: dict) -> str:
    """Replaces numeric scores in previous replies so stale numbers do not
    re-enter future prompts (CLAUDE.md invariant #1)."""
    out = _PAIR.sub(lambda m: m.group(0) if _ignore_pair(text, m) else "<score>", text)
    for team in ("A", "B"):
        name = status["teams"][team]
        out = re.sub(r"(" + re.escape(name) + r"\s*(?:,|:|on|have|has)?\s+)\d{1,3}\b",
                     r"\1<score>", out, flags=re.IGNORECASE)
    return out


def score_violations(text: str, status: dict, extra_pairs: list[tuple[int, int]] = ()) -> list[str]:
    """Scores in `text` that the engine does not back.

    Checks "12-10" / "12 to 10" style pairs (must equal the current score,
    the sets score or a known set result, in either order) and "<team> <n>"
    (must equal that team's current score)."""
    a, b = status["score"]["A"], status["score"]["B"]
    allowed = {(a, b), (b, a), (status["sets_won"]["A"], status["sets_won"]["B"]),
               (status["sets_won"]["B"], status["sets_won"]["A"])}
    for x, y in extra_pairs:
        allowed |= {(x, y), (y, x)}
    bad = []
    for m in _PAIR.finditer(text):
        if _ignore_pair(text, m):
            continue
        pair = (int(m.group(1)), int(m.group(3)))
        if pair not in allowed:
            bad.append(m.group(0))
    for team in ("A", "B"):
        name = status["teams"][team]
        for m in re.finditer(re.escape(name) + r"\s*(?:,|:|on|have|has)?\s+(\d{1,3})\b", text, re.IGNORECASE):
            if int(m.group(1)) != status["score"][team]:
                bad.append(m.group(0))
    return bad


# ---- Referee ------------------------------------------------------------------------------

@dataclass
class TurnResult:
    text: str  # what to say (may be "")
    tool_calls: list[dict] = field(default_factory=list)  # [{"name", "args", "result"}]
    heard: str = ""  # the transcript, when the provider needed one (text-only models)
    guarded: bool = False  # the LLM's reply was replaced by the engine's announcement
    rounds: int = 0


class Referee:
    def __init__(self, board, provider: Provider, persona: dict, language: str = "English",
                 transcriber=None):
        self.board = board
        self.provider = provider
        # Speech to text for providers that take text only (hears_audio False):
        # wav bytes -> text (local_asr.Recognizer.transcribe).
        self.transcriber = transcriber
        self.persona = persona
        self.language = language
        self.tools = load_tools()
        self.memory: list[str] = []

    def turn(self, text: str | None = None, audio_wav: bytes | None = None) -> TurnResult:
        if not text and not audio_wav:
            raise ValueError("need text or audio")
        heard = ""
        if audio_wav and not text and not getattr(self.provider, "hears_audio", True):
            if self.transcriber is None:
                raise RuntimeError("this AI provider takes text: speech to text (Vosk) is needed")
            text = heard = (self.transcriber(audio_wav) or "").strip()
            audio_wav = None
            if not text:
                return TurnResult(text="")  # nothing understood: the caller says "say again"
        status = self.board.status()
        conv = self.provider.start(system_prompt(self.persona, status, self.language), self.tools)

        context = ["Board status (authoritative, from the scoreboard engine):",
                   json.dumps(status, ensure_ascii=False)]
        if self.memory:
            context.append("Your previous replies (for context only, scores in them may be outdated): "
                           + " | ".join(self.memory))
        context.append(f'Player said: "{text}"' if text else
                       "The player's spoken request is attached as audio.")
        reply: Reply = conv.send_user("\n".join(context), audio_wav)

        result = TurnResult(text="", heard=heard)
        announcement = None
        set_pairs: list[tuple[int, int]] = []
        while reply.calls and result.rounds < MAX_TOOL_ROUNDS:
            outcomes = []
            for call in reply.calls:
                out = self.board.tool(call.name, call.args)
                outcomes.append((call, out))
                result.tool_calls.append({"name": call.name, "args": call.args, "result": out})
                if out.get("announcement"):
                    announcement = out["announcement"]
            reply = conv.send_tool_results(outcomes)
            result.rounds += 1
        if reply.calls:  # still asking for tools after the limit
            reply = Reply(text=announcement or "")

        final = (reply.text or "").strip()
        fresh = self.board.status()
        # Finished sets may be quoted too ("they took the first set 21-18").
        for s in self.board.state()["sets"]:
            if s["finished"]:
                set_pairs.append((s["A"], s["B"]))
        if final and score_violations(final, fresh, set_pairs):
            final = announcement or self.board.tool("query_status", {}).get("announcement", "")
            result.guarded = True
        result.text = final
        if final:
            self.memory = (self.memory + [_scrub_scores(final, fresh)])[-MEMORY_TURNS:]
        return result
