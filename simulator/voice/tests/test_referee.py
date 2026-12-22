# SPDX-License-Identifier: MIT
"""Tests for the desktop voice harness, against the real simulator and engine.

The LLM is the scripted FakeProvider: no network, no API key, no SDK. Run via
ctest (sets BEACHREF_SIM), or:
    BEACHREF_SIM=build/simulator/beachref_sim python -m unittest -v test_referee
"""

import importlib.util
import json
import os
import sys
import tempfile
import threading
import unittest
from pathlib import Path
from types import SimpleNamespace

VOICE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(VOICE))
sys.path.insert(0, str(VOICE.parent))

import server  # noqa: E402
from board import Board  # noqa: E402
from harness import load_dotenv  # noqa: E402
from llm import Reply, ToolCall  # noqa: E402
from provider_fake import FakeProvider, call  # noqa: E402
from referee import (MAX_TOOL_ROUNDS, MEMORY_TURNS, PROMPTS, Referee, load_persona,  # noqa: E402
                     load_tools, score_violations, system_prompt)

SIM = os.environ.get("BEACHREF_SIM")
HAVE_GENAI = importlib.util.find_spec("google") is not None and importlib.util.find_spec("google.genai") is not None


class PromptFilesTest(unittest.TestCase):
    def test_personas_complete(self):
        names = sorted(p.stem for p in (PROMPTS / "personas").glob("*.json"))
        self.assertIn("classic", names)  # the admin API's default persona
        for n in names:
            p = load_persona(n)
            for key in ("name", "display_name", "style", "voice", "tts_style", "default_commentary"):
                self.assertTrue(p.get(key), f"{n}: {key}")
            self.assertEqual(p["name"], n)
            self.assertIn(p["default_commentary"], ["silent", "helpful", "trash_talk"])
        with self.assertRaises(ValueError):
            load_persona("nobody")

    def test_system_prompt_fills_every_placeholder(self):
        status = {"teams": {"A": "Sharks", "B": "Gulls"}}
        text = system_prompt(load_persona("classic"), status)
        self.assertIn('Team A is "Sharks"', text)
        self.assertIn("calm, precise", text)
        self.assertNotIn("{", text)

    def test_tools_come_from_the_shared_contract(self):
        names = [t["name"] for t in load_tools()]
        self.assertIn("add_point", names)
        self.assertIn("show_text", names)


class ScoreGuardTest(unittest.TestCase):
    STATUS = {"teams": {"A": "Sharks", "B": "Gulls"}, "score": {"A": 12, "B": 10},
              "sets_won": {"A": 1, "B": 0}}

    def test_accepts_engine_scores(self):
        for text in ["Sharks 12, Gulls 10.", "It's 12-10.", "10 to 12 now", "Sets 1-0.",
                     "Nice block! Kirill to serve.", "Gulls have 10",
                     "It's 12:05 pm and Gulls are on a 4-0 run!"]:
            self.assertEqual(score_violations(text, self.STATUS), [], text)

    def test_rejects_made_up_scores(self):
        self.assertTrue(score_violations("Sharks 13, Gulls 10.", self.STATUS))
        self.assertTrue(score_violations("That makes it 11-10.", self.STATUS))
        self.assertTrue(score_violations("gulls 9", self.STATUS))

    def test_numbers_that_are_not_the_score(self):
        for text in ("Sharks 12, Gulls 10. Sets: Sharks 1, Gulls 0.",
                     "Set 1: 12-10, Sharks lead.",
                     "Sharks have 1 timeout left, 2:30 left in the break.",
                     "Sharks won 3 points in a row; Gulls 4 in a row.",
                     "Point Gulls, 12-10. We do it 4 all the time."):
            self.assertEqual(score_violations(text, self.STATUS), [], text)
        for text in ("12 — 11", "12 − 11", "It is 9 all!", "9-all", "Set 1: 12-11", "Sharks have 1"):
            self.assertEqual(len(score_violations(text, self.STATUS)), 1, text)

    def test_default_team_names(self):
        status = {**self.STATUS, "teams": {"A": "Team 1", "B": "Team 2"}}
        for text in ("Team 1 12, Team 2 10.", "Team 1: 12, Team 2: 10", "Team 1, 12-10."):
            self.assertEqual(score_violations(text, status), [], text)
        self.assertTrue(score_violations("Team 1: 13", status))
        self.assertTrue(score_violations("Team 1, 13-10.", status))

    def test_known_set_results_allowed(self):
        self.assertEqual(score_violations("They took set one 21-18.", self.STATUS, [(21, 18)]), [])


class DotenvTest(unittest.TestCase):
    def test_loads_without_overriding(self):
        with tempfile.TemporaryDirectory() as d:
            p = Path(d) / ".env"
            p.write_text("# comment\nBEACHREF_T1=\"one\"\nBEACHREF_T2=two\n", encoding="utf-8")
            os.environ["BEACHREF_T2"] = "env-wins"
            try:
                load_dotenv(p)
                self.assertEqual(os.environ["BEACHREF_T1"], "one")
                self.assertEqual(os.environ["BEACHREF_T2"], "env-wins")
            finally:
                os.environ.pop("BEACHREF_T1", None)
                os.environ.pop("BEACHREF_T2", None)


@unittest.skipUnless(SIM and Path(SIM).is_file(), "BEACHREF_SIM not set to a built beachref_sim")
class RefereeTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.httpd, cls.sim = server.serve(SIM, "127.0.0.1", 0)
        threading.Thread(target=cls.httpd.serve_forever, daemon=True).start()
        cls.board = Board(f"http://127.0.0.1:{cls.httpd.server_address[1]}")

    @classmethod
    def tearDownClass(cls):
        cls.httpd.shutdown()
        cls.httpd.server_close()
        cls.sim.close()

    def setUp(self):
        r = self.board.tool("start_match", {"team_a_name": "Sharks", "team_a_players": ["Kirill", "Max"],
                                            "team_b_name": "Gulls", "team_b_players": ["Olga", "Ira"]})
        self.assertTrue(r["ok"], r)
        self.fake = FakeProvider()
        self.ref = Referee(self.board, self.fake, load_persona("classic"))

    def test_point_via_tool_call(self):
        self.fake.add(Reply(calls=[call("add_point", team="A", reason="ace")]),
                      Reply(text="Ace! Sharks 1, Gulls 0. Kirill to serve."))
        res = self.ref.turn(text="point Sharks, ace")
        self.assertEqual(self.board.status()["score"], {"A": 1, "B": 0})
        self.assertEqual(res.text, "Ace! Sharks 1, Gulls 0. Kirill to serve.")
        self.assertFalse(res.guarded)
        self.assertEqual(res.rounds, 1)
        self.assertTrue(res.tool_calls[0]["result"]["ok"])
        conv = self.fake.conversations[0]
        self.assertIn('"score": {"A": 0, "B": 0}', conv.requests[0]["text"])  # fresh status injected
        self.assertIn('Player said: "point Sharks, ace"', conv.requests[0]["text"])
        name, result = conv.requests[1]["results"][0]
        self.assertEqual(name, "add_point")
        self.assertIn("commentary", result)  # the policy decision reaches the LLM
        self.assertIn("Sharks", conv.system_prompt)

    def test_score_guard_replaces_wrong_score(self):
        self.fake.add(Reply(calls=[call("add_point", team="B")]),
                      Reply(text="Gulls lead 5-0!"))
        res = self.ref.turn(text="point Gulls")
        self.assertTrue(res.guarded)
        self.assertEqual(res.text, res.tool_calls[0]["result"]["announcement"])
        self.assertIn("Sharks 0, Gulls 1.", res.text)

    def test_guard_without_tool_call_uses_query_status(self):
        self.fake.add(Reply(text="Sharks 7, Gulls 3."))
        res = self.ref.turn(text="what's the score?")
        self.assertTrue(res.guarded)
        self.assertIn("Sharks 0, Gulls 0.", res.text)

    def test_no_answer_after_the_tools_says_what_they_did(self):
        self.fake.add(Reply(calls=[call("add_point", team="A")]), TimeoutError("down"))
        res = self.ref.turn(text="point Sharks")
        self.assertEqual(self.board.status()["score"], {"A": 1, "B": 0})
        self.assertIn("Sharks 1, Gulls 0.", res.text)
        self.fake.add(TimeoutError("down"))
        with self.assertRaises(TimeoutError):  # nothing happened: the caller reports it
            self.ref.turn(text="point Sharks")

    def test_unreadable_tool_arguments_run_nothing(self):
        bad = ToolCall(name="start_timeout", args={}, error="arguments are not valid JSON")
        self.fake.add(Reply(calls=[bad]), Reply(text="Say that again?"))
        res = self.ref.turn(text="time out")
        self.assertEqual(res.tool_calls[0]["result"],
                         {"ok": False, "tool": "start_timeout", "error": "arguments are not valid JSON"})
        self.assertEqual(res.text, "Say that again?")

    def test_tool_error_is_passed_back(self):
        self.fake.add(Reply(calls=[call("add_point", team="C")]), Reply(text="Which team scored?"))
        res = self.ref.turn(text="point to them")
        self.assertFalse(res.tool_calls[0]["result"]["ok"])
        self.assertEqual(res.text, "Which team scored?")
        self.assertEqual(self.board.status()["score"], {"A": 0, "B": 0})

    def test_tool_rounds_are_bounded(self):
        self.fake.add(*[Reply(calls=[call("query_status")]) for _ in range(MAX_TOOL_ROUNDS + 3)])
        res = self.ref.turn(text="loop forever")
        self.assertEqual(res.rounds, MAX_TOOL_ROUNDS)
        self.assertIn("Sharks 0, Gulls 0.", res.text)  # falls back to the engine's words

    def test_each_turn_is_a_fresh_conversation_with_short_memory(self):
        for i in range(MEMORY_TURNS + 2):
            self.fake.add(Reply(text=f"reply {i}"))
            self.ref.turn(text=f"hello {i}")
        self.assertEqual(len(self.fake.conversations), MEMORY_TURNS + 2)
        last = self.fake.conversations[-1].requests[0]["text"]
        self.assertIn(f"reply {MEMORY_TURNS}", last)
        self.assertNotIn("reply 0", last)

    def test_memory_scrubs_prior_scores(self):
        self.fake.add(Reply(calls=[call("add_point", team="A")]),
                      Reply(text="Sharks 1, Gulls 0 (1-0)."))
        self.ref.turn(text="point Sharks")
        self.fake.add(Reply(calls=[call("add_point", team="A")]),
                      Reply(text="Sharks 2, Gulls 0."))
        self.ref.turn(text="point Sharks")
        prev = self.fake.conversations[-1].requests[0]["text"]
        self.assertNotIn("Sharks 1", prev)
        self.assertNotIn("1-0", prev)
        self.assertIn("<score>", prev)

    def test_audio_is_forwarded(self):
        self.fake.add(Reply(text="Got it."))
        self.ref.turn(audio_wav=b"RIFF....WAVE")
        req = self.fake.conversations[0].requests[0]
        self.assertEqual(req["audio"], b"RIFF....WAVE")
        self.assertIn("attached as audio", req["text"])

    def test_show_text_reaches_the_board(self):
        self.fake.add(Reply(calls=[call("show_text", text="Nice block!")]), Reply(text="Nice block!"))
        self.ref.turn(text="say nice block on the board")
        frame = self.board._cmd({"cmd": "frame"})
        self.assertEqual(frame["banner"], "Nice block!")

    def test_finished_set_scores_pass_the_guard(self):
        self.board.tool("start_match", {"team_a_name": "Sharks", "team_b_name": "Gulls", "best_of_sets": 3})
        for _ in range(21):
            self.board.tool("add_point", {"team": "A"})
        self.board.tool("add_point", {"team": "B"})  # set 2: 0-1
        self.fake.add(Reply(text="Sharks took set one 21-0; now Gulls lead 1-0."))
        res = self.ref.turn(text="recap")
        self.assertFalse(res.guarded, res.text)


@unittest.skipUnless(HAVE_GENAI, "google-genai not installed")
class GeminiProviderTest(unittest.TestCase):
    """Request building and response parsing, with a stub client (no network)."""

    def test_declarations_and_function_call_round_trip(self):
        from google.genai import types
        from provider_gemini import Gemini

        sent = []

        def generate_content(model, contents, config):
            sent.append((model, list(contents), config))
            if len(sent) == 1:
                part = types.Part(function_call=types.FunctionCall(name="add_point", args={"team": "A"}))
            else:
                part = types.Part.from_text(text="Sharks 1, Gulls 0.")
            return SimpleNamespace(candidates=[SimpleNamespace(content=types.Content(role="model", parts=[part]))])

        client = SimpleNamespace(models=SimpleNamespace(generate_content=generate_content))
        g = Gemini(models=["test-model"], client=client)
        conv = g.start("system", load_tools())
        decls = conv.config.tools[0].function_declarations
        self.assertEqual({d.name for d in decls}, {t["name"] for t in load_tools()})
        r = conv.send_user("hi", b"RIFF")
        self.assertEqual(r.calls[0].name, "add_point")
        self.assertEqual(r.calls[0].args, {"team": "A"})
        r2 = conv.send_tool_results([(r.calls[0], {"ok": True})])
        self.assertEqual(r2.text, "Sharks 1, Gulls 0.")
        model, contents, _ = sent[1]
        self.assertEqual(model, "test-model")
        self.assertEqual(len(contents), 3)  # user, model(function_call), user(function_response)
        self.assertEqual(contents[2].parts[0].function_response.name, "add_point")

    def test_retry_then_fallback_then_sticky(self):
        from google.genai import errors, types
        from provider_gemini import AllModelsFailed, Gemini
        import provider_gemini
        provider_gemini.RETRY_DELAY_S = 0
        tried = []

        def generate_content(model, contents, config):
            tried.append(model)
            if model == "busy":
                raise errors.ServerError(503, {"error": {"code": 503, "message": "busy", "status": "UNAVAILABLE"}})
            if model == "gone":
                raise errors.ClientError(404, {"error": {"code": 404, "message": "gone", "status": "NOT_FOUND"}})
            part = types.Part.from_text(text="ok")
            return SimpleNamespace(candidates=[SimpleNamespace(content=types.Content(role="model", parts=[part]))])

        logs = []
        client = SimpleNamespace(models=SimpleNamespace(generate_content=generate_content))
        g = Gemini(models=["busy", "gone", "good"], client=client, log=logs.append)
        self.assertEqual(g.start("s", []).send_user("hi").text, "ok")
        self.assertEqual(tried, ["busy", "busy", "gone", "good"])  # busy retried once, 404 not retried
        self.assertEqual(g.models[0], "good")                     # the working model goes first next time
        self.assertTrue(any("retrying" in m for m in logs))
        tried.clear()
        g.start("s", []).send_user("again")
        self.assertEqual(tried, ["good"])
        with self.assertRaises(AllModelsFailed):
            Gemini(models=["busy", "gone"], client=client, log=logs.append).start("s", []).send_user("x")


if __name__ == "__main__":
    unittest.main()
