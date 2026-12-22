# SPDX-License-Identifier: MIT
"""AI providers other than Gemini (providers.py, provider_openai.py,
provider_anthropic.py) and the referee's transcript path. No network, no SDK:
HTTP and the Anthropic client are stand-ins. Run via ctest, or:
    BEACHREF_SIM=build/simulator/beachref_sim python -m unittest -v test_providers
"""

import io
import json
import os
import sys
import threading
import unittest
import urllib.error
import urllib.request
from pathlib import Path
from types import SimpleNamespace

VOICE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(VOICE))
sys.path.insert(0, str(VOICE.parent))

import providers  # noqa: E402
from llm import Reply, ToolCall  # noqa: E402
from provider_anthropic import Claude  # noqa: E402
from provider_fake import FakeProvider, call  # noqa: E402
from provider_openai import AllModelsFailed, OpenAICompatible, tool_specs  # noqa: E402
from referee import Referee, load_persona, load_tools  # noqa: E402

SIM = os.environ.get("BEACHREF_SIM")


# ---- OpenAI-compatible (OpenRouter / OpenAI / Groq) ---------------------------------

class FakeHttp:
    """urlopen stand-in: records requests, answers from a script of (status, body)."""

    def __init__(self, script):
        self.script = list(script)
        self.requests = []

    def __call__(self, req, timeout=None):
        self.requests.append({"url": req.full_url, "headers": dict(req.header_items()),
                              "body": json.loads(req.data.decode())})
        status, body = self.script.pop(0)
        if status != 200:
            raise urllib.error.HTTPError(req.full_url, status, "error", {}, io.BytesIO(b"{}"))
        return io.BytesIO(json.dumps(body).encode())


def completion(content="", tool_calls=None):
    msg = {"role": "assistant", "content": content}
    if tool_calls:
        msg["tool_calls"] = tool_calls
    return {"choices": [{"message": msg}]}


class OpenAICompatibleTest(unittest.TestCase):
    def test_unreadable_arguments_are_an_error_not_defaults(self):
        for text in ('{"win_points": 1', '["A"]'):
            http = FakeHttp([(200, completion(tool_calls=[
                {"id": "c1", "type": "function", "function": {"name": "start_match", "arguments": text}}]))])
            r = OpenAICompatible("openrouter", "k", opener=http, log=lambda *_: None).start(
                "system", load_tools()).send_user("new match")
            self.assertEqual(r.calls[0].args, {})
            self.assertIn("not a valid JSON object", r.calls[0].error)

    def test_tool_call_round_trip(self):
        http = FakeHttp([
            (200, completion(tool_calls=[{"id": "c1", "type": "function",
                                          "function": {"name": "add_point", "arguments": '{"team": "A"}'}}])),
            (200, completion("Sharks 1, Gulls 0.")),
        ])
        p = OpenAICompatible("openrouter", "k", opener=http, log=lambda *_: None)
        conv = p.start("system", load_tools())
        r = conv.send_user("point sharks")
        self.assertEqual(r.calls[0].name, "add_point")
        self.assertEqual(r.calls[0].args, {"team": "A"})
        r = conv.send_tool_results([(r.calls[0], {"ok": True})])
        self.assertEqual(r.text, "Sharks 1, Gulls 0.")
        first, second = http.requests
        self.assertEqual(first["url"], "https://openrouter.ai/api/v1/chat/completions")
        self.assertEqual(first["headers"]["Authorization"], "Bearer k")
        self.assertEqual(first["body"]["model"], "openrouter/free")
        self.assertEqual(first["body"]["tools"][0]["type"], "function")
        # The second request carries the assistant's tool call and the result.
        msgs = second["body"]["messages"]
        self.assertEqual(msgs[0]["role"], "system")
        self.assertEqual(msgs[2]["tool_calls"][0]["id"], "c1")
        self.assertEqual(msgs[3], {"role": "tool", "tool_call_id": "c1", "content": '{"ok": true}'})

    def test_busy_model_falls_back_and_bad_key_stops(self):
        http = FakeHttp([(503, None), (503, None), (200, completion("ok"))])
        p = OpenAICompatible("openai", "k", models=["a", "b"], opener=http, log=lambda *_: None)
        self.assertEqual(p.start("s", []).send_user("hi").text, "ok")
        self.assertEqual([r["body"]["model"] for r in http.requests], ["a", "a", "b"])
        self.assertEqual(p.models[0], "b")  # the model that answered goes first next time
        with self.assertRaises(AllModelsFailed):
            OpenAICompatible("groq", "bad", opener=FakeHttp([(401, None)]), log=lambda *_: None).start(
                "s", []).send_user("hi")

    def test_tool_specs_and_services(self):
        spec = tool_specs([{"name": "x", "description": "d", "parameters": {"type": "object"}}])
        self.assertEqual(spec, [{"type": "function", "function": {"name": "x", "description": "d",
                                                                   "parameters": {"type": "object"}}}])
        self.assertFalse(OpenAICompatible("openrouter", "k").hears_audio)
        self.assertTrue(OpenAICompatible("openrouter_audio", "k").hears_audio)
        with self.assertRaises(ValueError):
            OpenAICompatible("acme", "k")

    def test_audio_models_get_the_clip_itself(self):
        http = FakeHttp([(200, completion("Gulls 1.")), (200, completion("ok"))])
        p = OpenAICompatible("openrouter_audio", "k", opener=http, log=lambda *_: None)
        self.assertEqual(p.start("s", []).send_user("status...", b"RIFFwav").text, "Gulls 1.")
        body = http.requests[0]["body"]
        self.assertEqual(body["model"], "nvidia/nemotron-3-nano-omni-30b-a3b-reasoning:free")
        parts = body["messages"][1]["content"]
        self.assertEqual(parts[0], {"type": "text", "text": "status..."})
        self.assertEqual(parts[1], {"type": "input_audio", "input_audio": {"data": "UklGRndhdg==", "format": "wav"}})
        # A text-only model never gets the clip.
        p = OpenAICompatible("openrouter", "k", opener=http, log=lambda *_: None)
        p.start("s", []).send_user("status...", b"RIFFwav")
        self.assertEqual(http.requests[1]["body"]["messages"][1]["content"], "status...")


# ---- Claude (Anthropic SDK) ------------------------------------------------------------

class FakeAnthropic:
    """The SDK's exception classes, as the provider catches them."""

    class APIStatusError(Exception):
        def __init__(self, status_code=500):
            self.status_code = status_code

    class AuthenticationError(APIStatusError):
        pass

    class NotFoundError(APIStatusError):
        pass

    class RateLimitError(APIStatusError):
        pass

    class APIConnectionError(Exception):
        pass


def block(type_, **kw):
    return SimpleNamespace(type=type_, **kw)


class FakeClaudeClient:
    def __init__(self, script):
        self.script = list(script)
        self.requests = []
        self.beta = SimpleNamespace(messages=SimpleNamespace(create=self.create))

    def create(self, **kw):
        self.requests.append(kw)
        item = self.script.pop(0)
        if isinstance(item, Exception):
            raise item
        return item


class ClaudeTest(unittest.TestCase):
    def test_tool_round_trip_keeps_the_content(self):
        first = SimpleNamespace(stop_reason="tool_use", content=[
            block("thinking", thinking=""), block("tool_use", id="t1", name="add_point", input={"team": "B"})])
        second = SimpleNamespace(stop_reason="end_turn", content=[block("text", text="Gulls 1.")])
        client = FakeClaudeClient([first, second])
        p = Claude(client=client, sdk=FakeAnthropic, log=lambda *_: None)
        conv = p.start("system", load_tools())
        r = conv.send_user("point gulls")
        self.assertEqual((r.calls[0].name, r.calls[0].args, r.calls[0].id), ("add_point", {"team": "B"}, "t1"))
        self.assertEqual(conv.send_tool_results([(r.calls[0], {"ok": True})]).text, "Gulls 1.")
        req = client.requests[0]
        self.assertEqual(req["model"], "claude-opus-5-5")
        self.assertEqual(req["output_config"], {"effort": "low"})
        self.assertEqual(req["fallbacks"], "default")
        self.assertEqual(req["tools"][0]["input_schema"]["type"], "object")
        msgs = client.requests[1]["messages"]
        self.assertIs(msgs[1]["content"], first.content)  # the assistant turn goes back unchanged
        self.assertEqual(msgs[2]["content"][0], {"type": "tool_result", "tool_use_id": "t1", "content": '{"ok": true}'})

    def test_refusal_and_errors(self):
        refusal = SimpleNamespace(stop_reason="refusal", content=[])
        p = Claude(client=FakeClaudeClient([refusal]), sdk=FakeAnthropic, log=lambda *_: None)
        self.assertEqual(p.start("s", []).send_user("x").text, "")
        p = Claude(client=FakeClaudeClient([FakeAnthropic.APIStatusError(529), FakeAnthropic.APIStatusError(529)]),
                   sdk=FakeAnthropic, log=lambda *_: None)
        with self.assertRaises(Exception):
            p.start("s", []).send_user("x")
        p = Claude(client=FakeClaudeClient([FakeAnthropic.AuthenticationError(401)]), sdk=FakeAnthropic,
                   log=lambda *_: None)
        with self.assertRaisesRegex(Exception, "refused"):
            p.start("s", []).send_user("x")


# ---- Factory and the referee's transcript path ---------------------------------------

class FactoryTest(unittest.TestCase):
    def test_env_keys_and_models(self):
        self.assertEqual(providers.with_defaults("m", ["a", "m"]), ["m", "a"])
        self.assertEqual(providers.with_defaults("", ["a"]), ["a"])
        old = os.environ.get("OPENROUTER_API_KEY")
        try:
            os.environ["OPENROUTER_API_KEY"] = "your-openrouter-key"
            self.assertIsNone(providers.env_key("openrouter"))  # placeholder from .env.example
            os.environ["OPENROUTER_API_KEY"] = "sk-x"
            self.assertEqual(providers.env_key("openrouter"), "sk-x")
        finally:
            if old is None:
                os.environ.pop("OPENROUTER_API_KEY", None)
            else:
                os.environ["OPENROUTER_API_KEY"] = old
        p = providers.make("openrouter", "k", "my/model")
        self.assertEqual(p.models[0], "my/model")
        with self.assertRaises(ValueError):
            providers.make("acme", "k")


class StubBoard:
    def status(self):
        return {"teams": {"A": "Team 1", "B": "Team 2"}, "score": {"A": 0, "B": 0}, "sets_won": {"A": 0, "B": 0}}

    def state(self):
        return {"sets": []}

    def tool(self, name, args):
        return {"ok": True, "announcement": "Team 1 1, Team 2 0."}


class TranscriptTest(unittest.TestCase):
    def test_text_only_provider_gets_the_transcript(self):
        fake = FakeProvider()
        fake.hears_audio = False
        fake.add(Reply(text="Done."))
        heard = []
        ref = Referee(StubBoard(), fake, load_persona("classic"),
                      transcriber=lambda wav: heard.append(wav) or "point team one")
        result = ref.turn(audio_wav=b"RIFF....")
        self.assertEqual(result.heard, "point team one")
        req = fake.conversations[0].requests[0]
        self.assertIn('Player said: "point team one"', req["text"])
        self.assertIsNone(req["audio"])  # the clip itself is not sent
        # Nothing understood: no LLM request at all.
        ref.transcriber = lambda wav: "  "
        self.assertEqual(ref.turn(audio_wav=b"RIFF").text, "")
        self.assertEqual(len(fake.conversations), 1)
        # Without a transcriber a text-only provider cannot take audio.
        ref.transcriber = None
        with self.assertRaises(RuntimeError):
            ref.turn(audio_wav=b"RIFF")

    def test_audio_provider_still_hears_the_clip(self):
        fake = FakeProvider()
        fake.add(Reply(text="Hi."))
        Referee(StubBoard(), fake, load_persona("classic"), transcriber=lambda wav: "unused").turn(audio_wav=b"W")
        self.assertEqual(fake.conversations[0].requests[0]["audio"], b"W")


@unittest.skipUnless(SIM, "BEACHREF_SIM not set (run via ctest)")
class AdminSelectionTest(unittest.TestCase):
    """The voice service uses the provider, model and key set on the admin page."""

    def setUp(self):
        import server
        import web_voice
        self.logs = []
        self.httpd, self.sim = server.serve(SIM, "127.0.0.1", 0, None,
                                            voice_factory=lambda s: web_voice.build(
                                                s, local=False, llm="none", log=self.logs.append))
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.base = f"http://127.0.0.1:{self.httpd.server_address[1]}"
        self.addCleanup(self.sim.close)
        self.addCleanup(self.httpd.server_close)
        self.addCleanup(self.httpd.shutdown)

    def request(self, method, path, body=None):
        data = json.dumps(body).encode() if body is not None else None
        r = urllib.request.Request(self.base + path, data=data, method=method,
                                   headers={"Content-Type": "application/json"})
        try:
            with urllib.request.urlopen(r, timeout=10) as resp:
                return resp.status, json.loads(resp.read())
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read())

    def test_admin_key_selects_the_provider(self):
        self.assertFalse(self.request("GET", "/api/voice")[1]["llm"])  # no key anywhere yet
        status, r = self.request("PUT", "/api/v1/llm", {"provider": "openrouter", "api_key": "sk-test"})
        self.assertEqual(status, 200, r)
        self.assertEqual(r["model"], "")  # another provider: its default model
        cfg = self.sim.call({"cmd": "llm_config"})
        self.assertEqual((cfg["provider"], cfg["api_key"]), ("openrouter", "sk-test"))
        # OpenRouter takes text, and local speech recognition is off here: no AI referee, said why.
        self.assertFalse(self.request("GET", "/api/voice")[1]["llm"])
        self.assertTrue(any("takes text" in line for line in self.logs), self.logs)
        # The browser cannot read the key through the command endpoint.
        status, r = self.request("POST", "/api/cmd", {"cmd": "llm_config"})
        self.assertNotEqual(status, 200)
        self.assertNotIn("sk-test", json.dumps(r))


if __name__ == "__main__":
    unittest.main()
