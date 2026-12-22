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
import sys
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

# The same rules as Referee::score_violations in voice_core/src/referee.cpp.

_NUMBER = re.compile(r"\b(\d{1,3})\b")
_SECOND = re.compile(r"\s*(-|–|—|−|:|to)\s*(\d{1,3})\b", re.IGNORECASE)
_TIE = re.compile(r"(?:\s+|\s*-)all\b(?=\s*(?:$|[^\w\s])|\s+(?:and|now|in|at|with|so)\b)", re.IGNORECASE)
_SET_BEFORE = re.compile(r"\bset\s+$", re.IGNORECASE)
_CLOCK_AMPM = re.compile(r"\s*(?:am|pm)\b", re.IGNORECASE)
_CLOCK_LEFT = re.compile(r"\s+(?:left|remaining|minutes|played|break)\b", re.IGNORECASE)
_RUN_WORD = re.compile(r"\s+(?:run|streak)\b", re.IGNORECASE)
_COUNT_OF = re.compile(r"\s+(?:timeouts?|seconds?|minutes?|aces?|blocks?|players)\b"
                       r"|(?:\s+points)?\s+(?:in a row|straight)\b", re.IGNORECASE)


def _score_pairs(text: str, status: dict) -> list[tuple[int, int, int, int]]:
    """(begin, end, x, y) of "12-10", "12 to 10", "12 all"; not clock times,
    "3-0 run", or the number of a team or a set ("Team 1: 12", "Set 2: 12-10")."""
    names = [status["teams"][t].lower() for t in ("A", "B")]
    out = []
    i = 0
    while m := _NUMBER.search(text, i):
        x, end = int(m.group(1)), m.end()
        before = text[:end].lower()
        of_team = any(len(n) > len(m.group(1)) and before.endswith(n) for n in names)
        of_set = bool(_SET_BEFORE.search(text[:m.start()]))
        if tie := _TIE.match(text, end):
            if not of_team and not of_set:
                out.append((m.start(), tie.end(), x, x))
            i = tie.end()
            continue
        p = _SECOND.match(text, end)
        if not p or of_team or (of_set and _SECOND.match(text, p.end())):
            i = end
            continue
        sep, right = p.group(1), p.group(2)
        i = p.end()
        if sep == ":" and ((len(right) == 2 and right.startswith("0")) or _CLOCK_AMPM.match(text, i)
                           or (len(right) == 2 and _CLOCK_LEFT.match(text, i))):
            continue
        if int(right) == 0 and _RUN_WORD.match(text, i):
            continue
        out.append((m.start(), i, x, int(right)))
    return out


def _team_numbers(text: str, name: str) -> list[tuple[int, int, int, int]]:
    """(begin, number begin, end, n) of "<team> 12", "<team> have 12"; not the
    first number of a pair, not a count of something else ("have 1 timeout")."""
    if not name:
        return []
    out = []
    for m in re.finditer(r"(?<![^\W_])" + re.escape(name) + r"(?![^\W_])\s*(?:,|:|on|have|has)?\s+(\d{1,3})\b",
                         text, re.IGNORECASE):
        if not _SECOND.match(text, m.end()) and not _COUNT_OF.match(text, m.end()):
            out.append((m.start(), m.start(1), m.end(), int(m.group(1))))
    return out


def _about_sets(text: str, at: int) -> bool:
    begin = max(text.rfind(c, 0, at) for c in ".!?") + 1
    return bool(re.search(r"\bsets?\b", re.split(r"[.!?]", text[begin:], maxsplit=1)[0], re.IGNORECASE))


def _scrub_scores(text: str, status: dict) -> str:
    """Replaces numeric scores in previous replies so stale numbers do not
    re-enter future prompts (CLAUDE.md invariant #1)."""
    cuts = [(b, e) for b, e, _, _ in _score_pairs(text, status)]
    for team in ("A", "B"):
        for _, n, e, _ in _team_numbers(text, status["teams"][team]):
            if not any(b <= n < end for b, end in cuts):
                cuts.append((n, e))
    for b, e in sorted(cuts, reverse=True):
        text = text[:b] + "<score>" + text[e:]
    return text


def score_violations(text: str, status: dict, extra_pairs: list[tuple[int, int]] = ()) -> list[str]:
    """Scores in `text` that the engine does not back.

    Checks "12-10" / "12 to 10" / "12 all" pairs (must equal the current
    score, the sets score or a known set result, in either order) and
    "<team> <n>" (must equal that team's current score, or its sets won in a
    sentence about sets)."""
    score, sets = status["score"], status["sets_won"]
    allowed = {(score["A"], score["B"]), (sets["A"], sets["B"]), *extra_pairs}
    bad = [text[b:e] for b, e, x, y in _score_pairs(text, status)
           if (x, y) not in allowed and (y, x) not in allowed]
    for team in ("A", "B"):
        for b, num, e, n in _team_numbers(text, status["teams"][team]):
            if n != score[team] and not (n == sets[team] and _about_sets(text, num)):
                bad.append(text[b:e])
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
                out = ({"ok": False, "tool": call.name, "error": call.error} if call.error
                       else self.board.tool(call.name, call.args))
                outcomes.append((call, out))
                result.tool_calls.append({"name": call.name, "args": call.args, "result": out})
                if out.get("announcement"):
                    announcement = out["announcement"]
            result.rounds += 1
            try:
                reply = conv.send_tool_results(outcomes)
            except Exception as e:  # any provider's network / API error
                # The tools already ran (the point is on the board): say so
                # instead of failing the turn.
                if not announcement:
                    raise
                print(f"referee: no reply after the tools ({type(e).__name__}); using the announcement",
                      file=sys.stderr)
                reply = Reply(text=announcement)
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
