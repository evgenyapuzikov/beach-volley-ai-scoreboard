# SPDX-License-Identifier: MIT
"""Local voice commands in the desktop harness: phrase matching, the
generated doc, clips, and the C++ router through the real simulator.

Run via ctest (sets BEACHREF_SIM), or:
    BEACHREF_SIM=build/simulator/beachref_sim python -m unittest -v test_local
"""

import io
import os
import sys
import threading
import unittest
from contextlib import redirect_stdout
from pathlib import Path

VOICE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(VOICE))
sys.path.insert(0, str(VOICE.parent))

import clips  # noqa: E402
import commands_doc  # noqa: E402
import server  # noqa: E402
from board import Board  # noqa: E402
from harness import local_turn  # noqa: E402
from local_asr import load_commands, match_text, normalize, phrase_map  # noqa: E402

SIM = os.environ.get("BEACHREF_SIM")


class PhraseTest(unittest.TestCase):
    def test_typed_phrases_match_exactly(self):
        self.assertEqual(match_text("point left"), ("point_left", 1.0))
        self.assertEqual(match_text("  Point, LEFT! "), ("point_left", 1.0))
        self.assertEqual(match_text("what is the score?"), ("score", 1.0))
        self.assertEqual(match_text("point to the left please"), (None, 0.0))
        self.assertEqual(normalize("ace-left 2"), "ACE LEFT")

    def test_every_phrase_is_unique_and_in_the_doc(self):
        spec = load_commands()
        phrases = phrase_map(spec)
        self.assertEqual(len(phrases), sum(len(c["phrases"]) for c in spec["commands"]))
        doc = commands_doc.DOC.read_text(encoding="utf-8")
        for p in phrases:
            self.assertIn(f"`{p.lower()}`", doc)

    def test_clip_words(self):
        self.assertEqual(clips.words(["n12", "n10"]), "twelve ten")
        self.assertEqual(clips.words(["nope"]), "<nope>")


@unittest.skipUnless(SIM, "set BEACHREF_SIM to the beachref_sim binary")
class LocalCommandsOnSimulatorTest(unittest.TestCase):
    def setUp(self):
        self.httpd, self.sim = server.serve(SIM, "127.0.0.1", 0, None)  # loads prompts/commands.json
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.board = Board(f"http://127.0.0.1:{self.httpd.server_address[1]}")
        self.addCleanup(self.sim.close)
        self.addCleanup(self.httpd.server_close)
        self.addCleanup(self.httpd.shutdown)

    def turn(self, said):
        out = io.StringIO()
        with redirect_stdout(out):
            handled = local_turn(self.board, None, said, None, speak=False)
        return handled, out.getvalue()

    def test_point_switch_and_score_without_llm(self):
        handled, out = self.turn("point left")
        self.assertTrue(handled)
        self.assertIn("ref> one zero", out)
        self.assertEqual(self.board.status()["score"]["A"], 1)
        self.turn("switch sides")
        _, out = self.turn("point left")  # team B is on the left now
        self.assertEqual(self.board.status()["score"]["B"], 1)
        self.assertIn("ref> one all", out)

    def test_new_match_asks_for_confirm(self):
        self.turn("point right")
        _, out = self.turn("new match")
        self.assertIn("Say confirm", out)
        self.assertEqual(self.board.status()["score"]["B"], 1)
        _, out = self.turn("confirm")
        self.assertIn("New match. zero all", out)
        self.assertEqual(self.board.status()["score"]["B"], 0)

    def test_tournament_next_game_and_standings(self):
        """docs/tournament.md: the board speaks the pairing with player numbers."""
        _, out = self.turn("next game")
        self.assertIn("Not possible", out)  # no tournament yet
        r = self.sim.call({"cmd": "http", "method": "POST", "target": "/api/v1/tournament",
                           "headers": [["Content-Type", "application/json"]],
                           "body": '{"names":["Irik","Misha","Kirill","Zhenya","Volodya"]}'})
        self.assertEqual(r["status"], 200, r)
        _, out = self.turn("who sits out")
        self.assertIn("player five sits out", out)
        _, out = self.turn("next game")
        self.assertIn("game one player one with player two on the left, player three with player four on the right."
                      " player one serves. player five sits out.", out)
        self.assertEqual(self.board.status()["teams"], {"A": "Irik+Misha", "B": "Kirill+Zhenya"})
        for _ in range(11):  # by team: the sides swap at 6
            self.board.tool("add_point", {"team": "B"})
        _, out = self.turn("standings")
        self.assertIn("player three and player four lead with one win.", out)
        # The LLM gets the same through the tool contract.
        r = self.board.tool("tournament_status", {})
        self.assertTrue(r["ok"])
        self.assertIn("Next: game 2 of 15.", r["announcement"])

    def test_unknown_phrase_is_not_handled(self):
        handled, _ = self.turn("roast kirill")
        self.assertFalse(handled)  # goes to the LLM in hybrid mode


if __name__ == "__main__":
    unittest.main()
