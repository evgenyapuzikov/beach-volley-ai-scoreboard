# SPDX-License-Identifier: MIT
"""Voice control on the simulator page: POST /api/voice (web_voice.py) through
the real server and beachref_sim, with a scripted recognizer and the fake LLM
(no Vosk, no network).

Run via ctest (sets BEACHREF_SIM), or:
    BEACHREF_SIM=build/simulator/beachref_sim python -m unittest -v test_web_voice
"""

import io
import json
import os
import sys
import threading
import unittest
import urllib.error
import urllib.request
import wave
from pathlib import Path

VOICE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(VOICE))
sys.path.insert(0, str(VOICE.parent))

import server  # noqa: E402
import web_voice  # noqa: E402
from llm import Reply  # noqa: E402
from provider_fake import FakeProvider, call  # noqa: E402
from referee import Referee, load_persona  # noqa: E402

SIM = os.environ.get("BEACHREF_SIM")


def wav(seconds=1.0, rate=16000, channels=1):
    buf = io.BytesIO()
    with wave.open(buf, "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(rate)
        w.writeframes(b"\0\0" * int(seconds * rate) * channels)
    return buf.getvalue()


class ScriptedRecognizer:
    """Returns the queued (command id, confidence, heard) for each clip."""

    def __init__(self):
        self.queue = []

    def recognize(self, wav_bytes):
        return self.queue.pop(0) if self.queue else (None, 0.0, "")


class Clock:
    def __init__(self):
        self.t = 1000.0

    def __call__(self):
        return self.t


class UnitTest(unittest.TestCase):
    def test_wav_checks(self):
        self.assertAlmostEqual(web_voice.read_wav(wav(1.0), 6), 1.0)
        for bad, msg in [(b"nope", "not a WAV"), (wav(1.0, rate=44100), "16 kHz"),
                         (wav(1.0, channels=2), "16 kHz"), (wav(0.1), "too short"), (wav(7.0), "too long")]:
            with self.assertRaisesRegex(ValueError, msg):
                web_voice.read_wav(bad, 6)

    def test_rate_limiter(self):
        clock, wall = Clock(), Clock()
        rl = web_voice.RateLimiter(per_minute=2, per_day=3, clock=clock, wall=wall)
        self.assertEqual(rl.take_minute(), 0)
        self.assertEqual(rl.take_minute(), 0)
        self.assertGreater(rl.take_minute(), 0)  # third within a minute
        clock.t += 61
        self.assertEqual(rl.take_minute(), 0)
        self.assertTrue(rl.take_day() and rl.take_day() and rl.take_day())
        self.assertFalse(rl.take_day())
        wall.t += 86400  # next UTC day
        self.assertTrue(rl.take_day())
        self.assertEqual(rl.used_today(), 1)

    def test_clip_ids_are_checked(self):
        self.assertIsNone(web_voice.clip_path("../server"))
        self.assertIsNone(web_voice.clip_path("not_a_clip_xyz"))


@unittest.skipUnless(SIM, "set BEACHREF_SIM to the beachref_sim binary")
class VoiceEndpointTest(unittest.TestCase):
    def setUp(self):
        self.recognizer = ScriptedRecognizer()
        self.provider = FakeProvider()
        self.logs = []

        def factory(sim):
            referee = Referee(web_voice.SimBoard(sim), self.provider, load_persona("classic"))
            self.service = web_voice.VoiceService(sim, self.recognizer, referee, per_minute=5, llm_per_day=2,
                                                  log=self.logs.append)
            return self.service

        self.httpd, self.sim = server.serve(SIM, "127.0.0.1", 0, None, voice_factory=factory)
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.base = f"http://127.0.0.1:{self.httpd.server_address[1]}"
        self.addCleanup(self.sim.close)
        self.addCleanup(self.httpd.server_close)
        self.addCleanup(self.httpd.shutdown)

    def post(self, body):
        r = urllib.request.Request(self.base + "/api/voice", data=body, headers={"Content-Type": "audio/wav"})
        try:
            with urllib.request.urlopen(r, timeout=10) as resp:
                return resp.status, json.loads(resp.read())
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read())

    def status(self):
        return self.sim.call({"cmd": "status"})["status"]

    def test_info(self):
        with urllib.request.urlopen(self.base + "/api/voice", timeout=10) as r:
            info = json.loads(r.read())
        self.assertTrue(info["local"] and info["llm"])
        self.assertEqual(info["llm_per_day"], 2)

    def test_local_command_runs_without_the_llm(self):
        left = self.status()["left_team"]
        self.recognizer.queue.append(("point_left", 0.95, "point left"))
        code, body = self.post(wav())
        self.assertEqual(code, 200, body)
        self.assertEqual((body["path"], body["command"], body["heard"]), ("local", "point_left", "point left"))
        self.assertTrue(body["clips"] and body["text"])
        self.assertEqual(self.status()["score"][left], 1)
        self.assertEqual(self.provider.conversations, [])  # no LLM request

    def test_unsure_local_match_and_free_speech_go_to_the_llm(self):
        self.recognizer.queue.append(("point_left", 0.2, "point left"))  # below min_confidence
        self.provider.add(Reply(calls=[call("add_point", team="B")]), Reply(text="Point to Team 2."))
        code, body = self.post(wav())
        self.assertEqual(code, 200, body)
        self.assertEqual(body["path"], "llm")
        self.assertEqual(body["tools"], [{"name": "add_point", "args": {"team": "B"}, "ok": True}])
        self.assertEqual(body["text"], "Point to Team 2.")
        self.assertEqual(self.status()["score"]["B"], 1)
        self.assertIsNotNone(self.provider.conversations[0].requests[0]["audio"])  # the model hears the clip

    def test_daily_llm_limit_keeps_local_commands_working(self):
        for _ in range(2):
            self.provider.add(Reply(text="Hello."))
            self.assertEqual(self.post(wav())[1]["path"], "llm")
        code, body = self.post(wav())
        self.assertEqual(code, 200)
        self.assertEqual((body["path"], body["limit"], body["clips"]), ("none", True, ["say_again"]))
        self.recognizer.queue.append(("undo", 0.9, "undo"))
        self.assertEqual(self.post(wav())[1]["path"], "local")

    def test_per_minute_limit(self):
        for _ in range(5):
            self.recognizer.queue.append(("score", 0.9, "score"))
            self.assertEqual(self.post(wav())[0], 200)
        code, body = self.post(wav())
        self.assertEqual(code, 429)
        self.assertGreater(body["retry_after"], 0)

    def test_bad_uploads(self):
        self.assertEqual(self.post(b"x" * 100)[0], 400)
        self.assertEqual(self.post(wav(1.0, rate=48000))[0], 400)
        self.assertEqual(self.post(b"\0" * (self.service.max_body + 1))[0], 413)

    def test_llm_failure_is_reported_not_fatal(self):
        def boom(*a, **k):
            raise ConnectionError("network down")
        self.service.referee.turn = boom
        code, body = self.post(wav())
        self.assertEqual(code, 502)
        self.assertIn("not reachable", body["error"])
        self.recognizer.queue.append(("score", 0.9, "score"))
        self.assertEqual(self.post(wav())[0], 200)  # still serving

    def test_clips_and_health(self):
        with urllib.request.urlopen(self.base + "/healthz", timeout=10) as r:
            self.assertEqual(r.read(), b"ok")
        with self.assertRaises(urllib.error.HTTPError) as e:
            urllib.request.urlopen(self.base + "/clips/..%2Fserver.wav", timeout=10)
        self.assertEqual(e.exception.code, 404)


@unittest.skipUnless(SIM, "set BEACHREF_SIM to the beachref_sim binary")
class VoiceOffTest(unittest.TestCase):
    def test_page_hides_voice_without_the_flag(self):
        httpd, sim = server.serve(SIM, "127.0.0.1", 0, None)
        threading.Thread(target=httpd.serve_forever, daemon=True).start()
        self.addCleanup(sim.close)
        self.addCleanup(httpd.server_close)
        self.addCleanup(httpd.shutdown)
        base = f"http://127.0.0.1:{httpd.server_address[1]}"
        with self.assertRaises(urllib.error.HTTPError) as e:
            urllib.request.urlopen(base + "/api/voice", timeout=10)
        self.assertEqual(e.exception.code, 404)
        r = urllib.request.Request(base + "/api/voice", data=wav(), headers={"Content-Type": "audio/wav"})
        with self.assertRaises(urllib.error.HTTPError) as e:
            urllib.request.urlopen(r, timeout=10)
        self.assertEqual(e.exception.code, 404)


if __name__ == "__main__":
    unittest.main()
