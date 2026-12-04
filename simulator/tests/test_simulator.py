# SPDX-License-Identifier: MIT
"""End-to-end tests: the real beachref_sim binary and the HTTP server.

Run via ctest (sets BEACHREF_SIM), or:
    BEACHREF_SIM=build/simulator/beachref_sim python -m unittest -v test_simulator
"""

import base64
import json
import os
import sys
import threading
import unittest
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import server  # noqa: E402

SIM = os.environ.get("BEACHREF_SIM")


@unittest.skipUnless(SIM and Path(SIM).is_file(), "BEACHREF_SIM not set to a built beachref_sim")
class SimProcessTest(unittest.TestCase):
    def setUp(self):
        self.sim = server.Sim(SIM)

    def tearDown(self):
        self.sim.close()

    def test_point_and_frame(self):
        r = self.sim.call({"cmd": "add_point", "team": "A"})
        self.assertTrue(r["ok"])
        self.assertEqual(r["status"]["score"], {"A": 1, "B": 0})
        f = self.sim.call({"cmd": "frame"})
        self.assertEqual((f["width"], f["height"]), (64, 32))
        rgb = base64.b64decode(f["rgb"])
        self.assertEqual(len(rgb), 64 * 32 * 3)
        lit = sum(1 for i in range(0, len(rgb), 3) if any(rgb[i:i + 3]))
        self.assertGreater(lit, 100)

    def test_unicode_names_round_trip(self):
        r = self.sim.call({"cmd": "start_match", "team_a_name": "Équipe", "team_b_name": "Ки"})
        self.assertTrue(r["ok"], r)
        self.assertEqual(r["status"]["teams"], {"A": "Équipe", "B": "Ки"})

    def test_errors_keep_process_alive(self):
        self.assertFalse(self.sim.call({"cmd": "nope"})["ok"])
        self.assertTrue(self.sim.call({"cmd": "status"})["ok"])


@unittest.skipUnless(SIM and Path(SIM).is_file(), "BEACHREF_SIM not set to a built beachref_sim")
class ServerTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.httpd, cls.sim = server.serve(SIM, "127.0.0.1", 0)
        cls.base = f"http://127.0.0.1:{cls.httpd.server_address[1]}"
        cls.thread = threading.Thread(target=cls.httpd.serve_forever, daemon=True)
        cls.thread.start()

    @classmethod
    def tearDownClass(cls):
        cls.httpd.shutdown()
        cls.httpd.server_close()
        cls.sim.close()

    def post(self, body, raw=None, ctype="application/json"):
        data = raw if raw is not None else json.dumps(body).encode()
        req = urllib.request.Request(self.base + "/api/cmd", data=data,
                                     headers={"Content-Type": ctype})
        try:
            with urllib.request.urlopen(req, timeout=10) as r:
                return r.status, json.loads(r.read())
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read())

    def get(self, path):
        with urllib.request.urlopen(self.base + path, timeout=10) as r:
            return r.status, r.headers.get("Content-Type"), r.read()

    def test_serves_page_and_assets(self):
        for path, ctype in [("/", "text/html"), ("/app.js", "text/javascript"),
                            ("/style.css", "text/css")]:
            status, got_type, body = self.get(path)
            self.assertEqual(status, 200)
            self.assertTrue(got_type.startswith(ctype), got_type)
            self.assertGreater(len(body), 100)

    def test_unknown_paths_404(self):
        for path in ["/server.py", "/../server.py", "/web/app.js", "/api/nope"]:
            with self.assertRaises(urllib.error.HTTPError) as cm:
                self.get(path)
            self.assertEqual(cm.exception.code, 404, path)

    def test_command_and_frame(self):
        self.post({"cmd": "reset_match"})
        status, r = self.post({"cmd": "add_point", "team": "B"})
        self.assertEqual(status, 200)
        self.assertTrue(r["ok"])
        _, _, body = self.get("/api/frame")
        frame = json.loads(body)
        self.assertEqual(frame["status"]["score"]["B"], 1)
        self.assertEqual(len(base64.b64decode(frame["rgb"])), 6144)

    def test_rejects_bad_requests(self):
        self.assertEqual(self.post({"cmd": "quit"})[0], 400)  # reserved for the server
        self.assertEqual(self.post({"nocmd": 1})[0], 400)
        self.assertEqual(self.post(None, raw=b"{oops")[0], 400)
        self.assertEqual(self.post({"cmd": "status"}, ctype="text/plain")[0], 415)
        self.assertEqual(self.post(None, raw=b"x" * (server.MAX_BODY + 1))[0], 400)
        self.assertIsNone(server._parse_content_length({"Content-Length": "-5"}))
        self.assertIsNone(server._parse_content_length({"Content-Length": "abc"}))
        # /healthz reports 200 ok while healthy.
        status, _, body = self.get("/healthz")
        self.assertEqual(status, 200)
        self.assertEqual(body, b"ok")
        # The sim is still alive afterwards.
        self.assertTrue(self.post({"cmd": "status"})[1]["ok"])

    def test_stream_sends_a_frame(self):
        with urllib.request.urlopen(self.base + "/api/stream", timeout=10) as r:
            self.assertTrue(r.headers.get("Content-Type").startswith("text/event-stream"))
            line = r.readline().decode()
            self.assertTrue(line.startswith("data: "), line)
            frame = json.loads(line[len("data: "):])
            self.assertIn(frame["screen"], {"scoreboard", "banner", "match_over", "boot"})


if __name__ == "__main__":
    unittest.main()
