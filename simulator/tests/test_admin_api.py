# SPDX-License-Identifier: MIT
"""End-to-end tests of the admin REST API (docs/rest_api.md), answered by admin_core
 inside beachref_sim, and of web_ui/.

Run via ctest (sets BEACHREF_SIM), or:
    BEACHREF_SIM=build/simulator/beachref_sim python -m unittest -v test_admin_api
"""

import gzip
import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import unittest
import urllib.error
import urllib.request
from http.cookiejar import CookieJar
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))
import server  # noqa: E402

SIM = os.environ.get("BEACHREF_SIM")
WEB_UI = Path(__file__).resolve().parents[2] / "web_ui"


class Client:
    def __init__(self, base):
        self.base = base
        self.jar = CookieJar()
        self.opener = urllib.request.build_opener(urllib.request.HTTPCookieProcessor(self.jar))

    def req(self, method, path, body=None, raw=None, ctype="application/json"):
        data = raw if raw is not None else (json.dumps(body).encode() if body is not None else None)
        headers = {"Content-Type": ctype} if (ctype and (data is not None or method in ("POST", "PUT", "DELETE"))) else {}
        r = urllib.request.Request(self.base + path, data=data, method=method, headers=headers)
        try:
            with self.opener.open(r, timeout=10) as resp:
                return resp.status, json.loads(resp.read() or b"{}")
        except urllib.error.HTTPError as e:
            return e.code, json.loads(e.read() or b"{}")

    def get(self, path):
        return self.req("GET", path)

    def post(self, path, body=None, **kw):
        return self.req("POST", path, body if body is not None else {}, **kw)

    def put(self, path, body):
        return self.req("PUT", path, body)

    def delete(self, path):
        return self.req("DELETE", path)


@unittest.skipUnless(SIM and Path(SIM).is_file(), "BEACHREF_SIM not set to a built beachref_sim")
class AdminApiTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.mkdtemp()
        self.state = Path(self.tmp) / "state.json"
        self.start()

    def start(self, pin=None):
        self.logs = []
        self.httpd, self.sim = server.serve(SIM, "127.0.0.1", 0, str(self.state), pin, log=self.logs.append)
        self.base = f"http://127.0.0.1:{self.httpd.server_address[1]}"
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.c = Client(self.base)

    def stop(self):
        self.httpd.shutdown()
        self.httpd.server_close()
        self.sim.close()

    def tearDown(self):
        self.stop()
        shutil.rmtree(self.tmp, ignore_errors=True)

    def restart(self, pin=None):
        self.stop()
        self.start(pin)

    def set_pin(self, pin="2468"):
        status, r = self.c.put("/api/v1/auth/pin", {"pin": pin})
        self.assertEqual(status, 200, r)

    # ---- static & basics --------------------------------------------------------------

    def test_serves_admin_spa(self):
        for path, ctype in [("/admin/", "text/html"), ("/admin/app.js", "text/javascript"),
                            ("/admin/style.css", "text/css")]:
            with urllib.request.urlopen(self.base + path, timeout=10) as r:
                self.assertEqual(r.status, 200)
                self.assertTrue(r.headers["Content-Type"].startswith(ctype))
        for path in ["/admin/../server.py", "/admin/admin_api.py", "/api/v1/nope"]:
            status, _ = self.c.get(path)
            self.assertEqual(status, 404, path)

    def test_status_and_options(self):
        status, r = self.c.get("/api/v1/status")
        self.assertEqual(status, 200)
        self.assertEqual(r["status"]["score"], {"A": 0, "B": 0})
        _, o = self.c.get("/api/v1/options")
        self.assertIn("gemini", o["providers"])
        self.assertEqual(o["commentary"], ["silent", "helpful", "trash_talk"])

    def test_board_view_frame_and_debug(self):
        import base64
        status, f = self.c.get("/api/v1/frame")
        self.assertEqual(status, 200)
        self.assertEqual((f["width"], f["height"]), (64, 32))
        self.assertEqual(len(base64.b64decode(f["rgb"])), 64 * 32 * 3)
        self.assertGreater(f["seq"], 0)
        _, again = self.c.get(f"/api/v1/frame?since={f['seq']}")
        if again["seq"] == f["seq"]:  # the clock may have ticked in between
            self.assertTrue(again["unchanged"])
            self.assertNotIn("rgb", again)
        self.c.post("/api/v1/match/point", {"team": "A"})
        _, after = self.c.get(f"/api/v1/frame?since={f['seq']}")
        self.assertGreater(after["seq"], f["seq"])
        self.assertIn("rgb", after)
        status, d = self.c.get("/api/v1/debug")
        self.assertEqual(status, 200)
        self.assertEqual(d["info"]["version"], "simulator")
        self.assertIsNone(d["info"]["crash"])
        self.assertIn("terminal", d["log"])
        self.assertEqual(self.c.delete("/api/v1/debug/crash")[0], 404)
        # Firmware updates are the board's (the page hides the section on 404).
        self.assertEqual(self.c.get("/api/v1/firmware")[0], 404)
        status, _ = self.c.post("/api/v1/firmware", raw=bytes([0xE9]) + bytes(400), ctype="application/octet-stream")
        self.assertEqual(status, 404)

    def test_rejects_non_json_writes(self):
        status, r = self.c.post("/api/v1/match/point", raw=b"team=A", ctype="application/x-www-form-urlencoded")
        self.assertEqual(status, 415)
        self.assertEqual(self.c.req("POST", "/api/v1/match/reset", raw=b"", ctype=None)[0], 415)
        self.assertEqual(self.c.req("DELETE", "/api/v1/history", ctype=None)[0], 415)

    # ---- match ---------------------------------------------------------------------------

    def test_match_actions_use_the_tool_dispatcher(self):
        status, r = self.c.post("/api/v1/match/start", {"team_a_name": "Sharks", "team_a_players": ["Kirill", "Max"],
                                                       "team_b_name": "Gulls"})
        self.assertEqual(status, 200, r)
        status, r = self.c.post("/api/v1/match/point", {"team": "A", "reason": "ace"})
        self.assertEqual(status, 200)
        self.assertIn("Sharks 1, Gulls 0.", r["announcement"])
        self.assertEqual(self.c.post("/api/v1/match/point", {"team": "C"})[0], 400)
        self.assertEqual(self.c.post("/api/v1/match/undo")[0], 200)
        self.assertEqual(self.c.post("/api/v1/match/undo")[0], 409)  # nothing to undo
        self.assertEqual(self.c.post("/api/v1/match/swap")[0], 200)
        self.assertEqual(self.c.post("/api/v1/match/sides", {"left_team": "A"})[0], 200)
        self.assertEqual(self.c.post("/api/v1/match/text", {"text": "Hello"})[0], 200)
        _, s = self.c.get("/api/v1/status")
        self.assertEqual(s["banner"], "Hello")
        _, m = self.c.get("/api/v1/match")
        self.assertEqual(m["match"]["teams"]["A"]["name"], "Sharks")
        self.assertEqual(self.c.post("/api/v1/match/reset")[0], 200)

    def test_side_switch_setting(self):
        self.assertEqual(self.c.post("/api/v1/match/start", {"win_points": 15, "side_switch_interval": 0})[0], 200)
        _, s = self.c.get("/api/v1/status")
        self.assertIsNone(s["status"]["points_until_side_switch"])
        self.c.post("/api/v1/match/start", {"win_points": 15, "side_switch_interval": 7})
        _, s = self.c.get("/api/v1/status")
        self.assertEqual(s["status"]["points_until_side_switch"], 7)
        self.c.post("/api/v1/match/start", {"win_points": 15})  # omitted = auto: 5 for sets to 15
        _, s = self.c.get("/api/v1/status")
        self.assertEqual(s["status"]["points_until_side_switch"], 5)

    def test_tournament_with_the_real_engine(self):
        """docs/tournament.md: the board plays each game as a match to 11 and records it."""
        names = ["Irik", "Misha", "Kirill", "Zhenya", "Volodya"]
        status, r = self.c.post("/api/v1/tournament", {"names": names})
        self.assertEqual(status, 200, r)
        t = r["tournament"]
        self.assertEqual((t["phase"], t["total"]), ("waiting", 15))
        self.assertEqual(t["pairing"], {"game": 1, "left": [1, 2], "right": [3, 4], "server": 1, "sits": 5})
        self.assertEqual(self.c.get("/api/v1/status")[1]["screen"], "tournament_pairing")
        self.assertEqual(self.c.post("/api/v1/tournament/next")[0], 200)
        _, s = self.c.get("/api/v1/status")
        self.assertEqual(s["screen"], "scoreboard")
        st = s["status"]
        self.assertEqual(st["teams"], {"A": "Irik+Misha", "B": "Kirill+Zhenya"})
        self.assertEqual(st["points_until_side_switch"], 6)  # one switch, at 6
        for _ in range(3):
            self.c.post("/api/v1/match/point", {"team": "A"})
        for _ in range(10):
            self.c.post("/api/v1/match/point", {"team": "B"})
        self.assertEqual(self.c.get("/api/v1/tournament")[1]["tournament"]["played"], 0)  # 3:10, no two-point lead
        self.c.post("/api/v1/match/point", {"team": "B"})
        t = self.c.get("/api/v1/tournament")[1]["tournament"]
        self.assertEqual(t["games"][0]["score"], [3, 11])
        self.assertEqual(self.c.get("/api/v1/status")[1]["screen"], "tournament_result")
        self.assertEqual(t["pairing"]["game"], 2)
        self.assertEqual(t["pairing"]["server"], 5)  # the player who sat out serves
        # Part 9: the game counts in the player registry, not as a history match.
        self.assertEqual(self.c.get("/api/v1/history")[1]["history"], [])
        played = {p["name"]: (p["matches_played"], p["matches_won"]) for p in self.c.get("/api/v1/players")[1]["players"]}
        self.assertEqual((played["Kirill"], played["Irik"]), ((1, 1), (1, 0)))
        self.assertNotIn("Volodya", played)  # sat out
        # Undo before "next game" reopens the game; the point again closes it.
        self.c.post("/api/v1/match/undo")
        self.assertEqual(self.c.get("/api/v1/tournament")[1]["tournament"]["phase"], "playing")
        self.c.post("/api/v1/match/point", {"team": "B"})
        # A correction on the phone, then a restart keeps everything.
        self.assertEqual(self.c.put("/api/v1/tournament/games/1", {"score": [11, 9]})[0], 200)
        self.restart()
        t = self.c.get("/api/v1/tournament")[1]["tournament"]
        self.assertEqual((t["phase"], t["games"][0]["score"]), ("waiting", [11, 9]))
        top = {x["name"]: x for x in t["standings"]}
        self.assertEqual((top["Irik"]["wins"], top["Irik"]["diff"], top["Irik"]["place"]), (1, 2, 1))
        # An ordinary match takes the board back; "next game" returns to the tournament.
        self.c.post("/api/v1/match/start", {})
        self.assertEqual(self.c.get("/api/v1/status")[1]["screen"], "scoreboard")
        self.assertEqual(self.c.post("/api/v1/tournament/next")[0], 200)
        _, s = self.c.get("/api/v1/status")
        self.assertEqual(s["status"]["teams"], {"A": "Volodya+Misha", "B": "Irik+Kirill"})
        # Ended early: one history entry with the table and standings.
        self.assertEqual(self.c.delete("/api/v1/tournament")[0], 200)
        h = self.c.get("/api/v1/history")[1]["history"]
        self.assertEqual([(e["type"], e["played"], e["total"]) for e in h], [("tournament", 1, 15)])
        self.assertEqual(h[0]["standings"][0]["name"], "Irik")

    def test_status_reports_box_climate(self):
        _, s = self.c.get("/api/v1/status")
        self.assertIsNone(s["climate"])
        self.sim.call({"cmd": "set_climate", "temperature_c": 60, "humidity_pct": 25})
        _, s = self.c.get("/api/v1/status")
        self.assertEqual(s["climate"]["temperature_c"], 60)
        self.assertLess(s["climate"]["brightness_scale"], 1)
        self.assertFalse(s["climate"]["overheated"])

    def test_finished_match_goes_to_history_and_players(self):
        self.c.post("/api/v1/match/start", {"team_a_players": ["Kirill"], "team_b_players": ["Olga"]})
        for _ in range(21):
            self.c.post("/api/v1/match/point", {"team": "B"})
        self.assertEqual(self.c.post("/api/v1/match/point", {"team": "A"})[0], 409)  # match over
        _, h = self.c.get("/api/v1/history")
        self.assertEqual(len(h["history"]), 1)
        self.assertEqual(h["history"][0]["winner"], "B")
        _, p = self.c.get("/api/v1/players")
        names = {x["name"]: x for x in p["players"]}
        self.assertEqual(names["Olga"]["matches_won"], 1)
        # Persisted across a restart.
        self.restart()
        self.assertEqual(len(self.c.get("/api/v1/history")[1]["history"]), 1)
        self.assertEqual(len(self.c.get("/api/v1/players")[1]["players"]), 2)
        # Undo of the winning point (after the restart too) takes the match
        # back; won again, it counts once, for the new winner.
        self.assertEqual(self.c.post("/api/v1/match/undo")[0], 200)
        self.assertEqual(self.c.get("/api/v1/history")[1]["history"], [])
        names = {x["name"]: x for x in self.c.get("/api/v1/players")[1]["players"]}
        self.assertEqual((names["Olga"]["matches_played"], names["Olga"]["matches_won"]), (0, 0))
        for _ in range(22):
            self.c.post("/api/v1/match/point", {"team": "A"})
        h = self.c.get("/api/v1/history")[1]["history"]
        self.assertEqual([e["winner"] for e in h], ["A"])
        names = {x["name"]: x for x in self.c.get("/api/v1/players")[1]["players"]}
        self.assertEqual((names["Kirill"]["matches_played"], names["Kirill"]["matches_won"]), (1, 1))
        self.assertEqual((names["Olga"]["matches_played"], names["Olga"]["matches_won"]), (1, 0))

    def test_points_from_the_simulator_page_also_reach_history(self):
        for _ in range(21):
            self.c.post("/api/cmd", {"cmd": "add_point", "team": "A"})
        self.assertEqual(len(self.c.get("/api/v1/history")[1]["history"]), 1)

    # ---- PIN & sessions ---------------------------------------------------------------------

    def test_everything_open_until_a_pin_is_set(self):
        _, a = self.c.get("/api/v1/auth")
        self.assertFalse(a["pin_set"])
        self.assertTrue(a["authenticated"])
        self.assertEqual(self.c.get("/api/v1/settings")[0], 200)

    def test_pin_protects_configuration_not_scoring(self):
        self.set_pin()
        other = Client(self.base)  # a second phone without a session
        for path in ["/api/v1/settings", "/api/v1/llm", "/api/v1/wifi", "/api/v1/watch"]:
            self.assertEqual(other.get(path)[0], 401, path)
        self.assertEqual(other.delete("/api/v1/history")[0], 401)
        self.assertEqual(other.post("/api/v1/match/point", {"team": "A"})[0], 200)  # scoring is open
        self.assertEqual(other.get("/api/v1/status")[0], 200)
        # Login opens it; logout closes it again.
        self.assertEqual(other.post("/api/v1/auth/login", {"pin": "0000"})[0], 401)
        self.assertEqual(other.post("/api/v1/auth/login", {"pin": "2468"})[0], 200)
        self.assertEqual(other.get("/api/v1/settings")[0], 200)
        self.assertEqual(other.post("/api/v1/auth/logout")[0], 200)
        self.assertEqual(other.get("/api/v1/settings")[0], 401)

    def test_changing_pin_needs_current_pin_and_session(self):
        self.set_pin("2468")
        self.assertEqual(Client(self.base).put("/api/v1/auth/pin", {"pin": "1357"})[0], 401)
        self.assertEqual(self.c.put("/api/v1/auth/pin", {"pin": "1357", "current_pin": "0000"})[0], 403)
        self.assertEqual(self.c.put("/api/v1/auth/pin", {"pin": "13", "current_pin": "2468"})[0], 400)
        self.assertEqual(self.c.put("/api/v1/auth/pin", {"pin": "1357", "current_pin": "2468"})[0], 200)
        self.assertEqual(Client(self.base).post("/api/v1/auth/login", {"pin": "1357"})[0], 200)

    def test_login_lockout(self):
        self.set_pin()
        other = Client(self.base)
        for _ in range(5):
            self.assertEqual(other.post("/api/v1/auth/login", {"pin": "0000"})[0], 401)
        status, r = other.post("/api/v1/auth/login", {"pin": "2468"})
        self.assertEqual(status, 429, r)  # even the right PIN waits out the lockout

    def test_pin_is_stored_only_as_a_hash(self):
        self.set_pin("975310")
        text = self.state.read_text()
        self.assertNotIn("975310", text)
        self.assertIn('"hash"', text)

    def test_cookie_flags(self):
        r = urllib.request.Request(self.base + "/api/v1/auth/pin", data=b'{"pin":"2468"}', method="PUT",
                                   headers={"Content-Type": "application/json"})
        with urllib.request.urlopen(r, timeout=10) as resp:
            cookie = resp.headers["Set-Cookie"]
        self.assertIn("HttpOnly", cookie)
        self.assertIn("SameSite=Strict", cookie)

    # ---- secrets ------------------------------------------------------------------------------

    def test_llm_key_is_write_only_and_never_persisted(self):
        key = "AIzaFAKE-test-key-1234567890"
        status, r = self.c.put("/api/v1/llm", {"provider": "gemini", "model": "gemini-2.5-flash", "api_key": key})
        self.assertEqual(status, 200, r)
        self.assertTrue(r["api_key_set"])
        self.assertNotIn(key, json.dumps(r))
        _, g = self.c.get("/api/v1/llm")
        self.assertNotIn(key, json.dumps(g))
        self.assertNotIn(key, self.state.read_text())
        self.assertEqual(self.c.put("/api/v1/llm", {"provider": "claude"})[0], 400)
        self.assertFalse(self.c.put("/api/v1/llm", {"api_key": ""})[1]["api_key_set"])

    def test_wifi_passwords_never_returned_or_persisted(self):
        pw = "sup3r-secret-pass"
        self.assertEqual(self.c.post("/api/v1/wifi/networks", {"ssid": "Phone", "password": pw, "priority": 5})[0], 200)
        self.assertEqual(self.c.post("/api/v1/wifi/networks", {"ssid": "Bar", "password": ""})[0], 200)
        _, w = self.c.get("/api/v1/wifi")
        self.assertEqual([n["ssid"] for n in w["networks"]], ["Phone", "Bar"])  # by priority
        self.assertTrue(w["networks"][0]["has_password"])
        self.assertNotIn(pw, json.dumps(w))
        self.assertNotIn(pw, self.state.read_text())
        self.assertEqual(self.c.post("/api/v1/wifi/networks", {"ssid": "X", "password": "short"})[0], 400)
        self.assertEqual(self.c.delete("/api/v1/wifi/networks/Phone")[0], 200)
        self.assertEqual(self.c.delete("/api/v1/wifi/networks/Phone")[0], 404)
        self.assertGreater(len(self.c.get("/api/v1/wifi/scan")[1]["networks"]), 0)

    # ---- settings -------------------------------------------------------------------------------

    def test_settings_validation_and_persistence(self):
        status, r = self.c.put("/api/v1/settings", {"volume": 55, "commentary": "trash_talk", "speech_rate": 1.3})
        self.assertEqual(status, 200, r)
        for bad in [{"volume": 101}, {"volume": "loud"}, {"commentary": "rude"}, {"speech_rate": 3},
                    {"brightness_day": 0}, {"nope": 1}, {"language": "xx"}]:
            self.assertEqual(self.c.put("/api/v1/settings", bad)[0], 400, bad)
        # Commentary level reaches the voice core.
        _, p = self.c.post("/api/v1/match/point", {"team": "A"})
        self.assertEqual(p["commentary"]["level"], "trash_talk")
        self.restart()
        self.assertEqual(self.c.get("/api/v1/settings")[1]["settings"]["volume"], 55)

    def test_digit_font_and_style(self):
        s = self.c.get("/api/v1/settings")[1]["settings"]
        self.assertEqual((s["digit_font"], s["digit_style"]), ("varsity", "bevel_3d"))
        o = self.c.get("/api/v1/options")[1]
        self.assertEqual(o["digit_fonts"], ["varsity", "classic"])
        self.assertEqual(o["digit_styles"], ["bevel_3d", "bevel", "gradient", "shadow", "flat"])
        self.assertEqual(self.c.put("/api/v1/settings", {"digit_font": "classic", "digit_style": "flat"})[0], 200)
        self.assertEqual(self.c.put("/api/v1/settings", {"digit_font": "comic"})[0], 400)
        self.restart()
        s = self.c.get("/api/v1/settings")[1]["settings"]
        self.assertEqual((s["digit_font"], s["digit_style"]), ("classic", "flat"))

    # ---- players -----------------------------------------------------------------------------------

    def test_players_crud(self):
        status, r = self.c.post("/api/v1/players", {"name": "Kirill"})
        self.assertEqual(status, 200, r)
        pid = r["id"]
        self.assertEqual(self.c.post("/api/v1/players", {"name": ""})[0], 400)
        self.assertEqual(self.c.put(f"/api/v1/players/{pid}", {"name": "Kir"})[0], 200)
        self.assertEqual(self.c.put("/api/v1/players/999", {"name": "X"})[0], 404)
        self.assertEqual(self.c.get("/api/v1/players")[1]["players"][0]["name"], "Kir")
        self.assertEqual(self.c.delete(f"/api/v1/players/{pid}")[0], 200)
        self.assertEqual(self.c.get("/api/v1/players")[1]["players"], [])

    # ---- Watch ----------------------------------------------------------------------------------------

    def test_watch_requests_are_logged_and_garmin_score_is_gone(self):
        self.assertEqual(self.c.post("/watch", {"v": 1, "do": "sync"})[0], 200)
        raw = b'{"v":1,\n "do":"dance"}'  # a line break in the payload stays on one log line
        self.assertEqual(self.c.post("/watch", raw=raw, ctype="application/json")[0], 400)
        self.c.get("/api/v1/status")  # not logged
        self.assertEqual(len(self.logs), 2, self.logs)
        for line in self.logs:
            self.assertTrue(line.startswith("watch: "))
            self.assertNotIn("\n", line)
        ok, bad = (json.loads(line[len("watch: "):]) for line in self.logs)
        self.assertEqual((ok["method"], ok["path"], ok["status"]), ("POST", "/watch", 200))
        self.assertIn('"ok":true', ok["reply"])
        self.assertEqual((bad["status"], bad["type"]), (400, "application/json"))
        self.assertEqual(bad["body"], raw.decode())
        self.assertEqual(bad["from"], "127.0.0.1")
        # The old Garmin webhook and its mapping were removed.
        with self.assertRaises(urllib.error.HTTPError) as gone:  # plain 404 page, not JSON
            urllib.request.urlopen(self.base + "/garmin-score?team=A", timeout=10)
        self.assertEqual(gone.exception.code, 404)
        self.assertEqual(self.c.get("/api/v1/garmin")[0], 404)

    def test_watch_protocol_with_the_real_engine(self):
        self.assertEqual(self.c.post("/api/v1/match/start", {"players_per_team": 2, "team_a_name": "Sharks"})[0], 200)
        status, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 1, "do": "point", "team": "B"})
        self.assertEqual(status, 200)
        self.assertTrue(r["ok"])
        s = r["s"]
        self.assertEqual((s["a"], s["b"], s["srv"], s["p"], s["na"], s["left"]), (0, 1, "B", 1, "Sharks", "A"))
        self.assertIsInstance(s["el"], int)  # match time from the board's clock
        self.assertGreaterEqual(s["el"], 0)
        self.assertIsNone(s["tl"])
        _, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 2, "do": "timeout", "team": "A"})
        self.assertTrue(r["ok"])
        self.assertEqual((r["s"]["ta"], r["s"]["tl"]), (1, 30))  # counted, countdown running
        _, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 3, "do": "timeout", "team": "A"})
        self.assertFalse(r["ok"])
        self.assertIn("no timeouts left", r["error"])
        _, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 3, "do": "point", "team": "A"})
        self.assertTrue(r["dup"])  # same seq: not applied
        self.assertEqual(r["s"]["a"], 0)
        for i in range(4, 10):  # B to 7 points: side switch due on 7
            self.c.post("/watch", {"v": 1, "id": "t", "seq": i, "do": "point", "team": "B"})
        _, r = self.c.post("/watch", {"v": 1, "do": "sync"})
        self.assertEqual((r["s"]["bo"], r["s"]["si"], r["s"]["pp"]), (1, -1, 2))  # match settings
        _, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 20, "do": "settings", "win_points": 25,
                                      "side_switch_interval": 5})
        self.assertTrue(r["ok"], r)
        self.assertEqual((r["s"]["to"], r["s"]["si"], r["s"]["sat"]), (25, 5, 0))
        # Once per set at a team score (watch menu "At 11"), then back to an interval.
        _, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 21, "do": "settings", "side_switch_at": 11})
        self.assertTrue(r["ok"], r)
        self.assertEqual(r["s"]["sat"], 11)
        _, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 22, "do": "settings", "side_switch_interval": 5})
        self.assertEqual((r["s"]["si"], r["s"]["sat"]), (5, 0))
        _, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 23, "do": "settings", "side_switch_interval": -1})
        self.assertTrue(r["ok"], r)
        self.assertEqual((r["s"]["si"], r["s"]["sat"]), (-1, 0))
        _, r = self.c.post("/watch", {"v": 1, "id": "t", "seq": 24, "do": "settings", "players_per_team": 3})
        self.assertFalse(r["ok"])  # only before the first point
        _, r = self.c.post("/watch", {"v": 1, "do": "sync"})
        self.assertEqual(r["s"]["b"], 7)
        self.assertTrue(r["s"]["sw"])
        self.assertEqual(r["s"]["left"], "B")  # auto swap

    def test_watch_token_from_the_server_option(self):
        self.stop()
        self.httpd, self.sim = server.serve(SIM, "127.0.0.1", 0, str(self.state), None,
                                            log=self.logs.append, watch_token="env-token")
        self.base = f"http://127.0.0.1:{self.httpd.server_address[1]}"
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()
        self.c = Client(self.base)
        self.assertEqual(self.c.post("/watch", {"v": 1, "do": "sync"})[0], 401)
        self.assertEqual(self.c.post("/watch?token=env-token", {"v": 1, "do": "sync"})[0], 200)
        self.assertTrue(self.c.get("/api/v1/watch")[1]["token_set"])
        joined = "\n".join(self.logs)
        self.assertNotIn("env-token", joined)
        self.assertIn("/watch?token=***", joined)

    # ---- live events --------------------------------------------------------------------------------------

    def test_event_stream_sends_status(self):
        with urllib.request.urlopen(self.base + "/api/v1/events", timeout=10) as r:
            self.assertTrue(r.headers["Content-Type"].startswith("text/event-stream"))
            line = r.readline().decode()
            self.assertTrue(line.startswith("data: "), line)
            self.assertIn("score", json.loads(line[6:])["status"])

    def test_quiet_event_stream_is_pinged(self):
        ping, server.EVENTS_PING_S = server.EVENTS_PING_S, 0.3
        try:
            with urllib.request.urlopen(self.base + "/api/v1/events", timeout=10) as r:
                lines = [r.readline().decode() for _ in range(3)]  # the status, "", then the comment
            self.assertEqual(lines[2], ": ping\n")
        finally:
            server.EVENTS_PING_S = ping

    def test_trust_proxy_uses_rightmost_forwarded_ip_for_lockout(self):
        self.stop()
        self.httpd, self.sim = server.serve(SIM, "127.0.0.1", 0, str(self.state), "1234",
                                            log=self.logs.append, trust_proxy=True)
        self.base = f"http://127.0.0.1:{self.httpd.server_address[1]}"
        threading.Thread(target=self.httpd.serve_forever, daemon=True).start()

        def login_from(pin, xff):
            req = urllib.request.Request(
                self.base + "/api/v1/auth/login",
                data=json.dumps({"pin": pin}).encode(),
                headers={"Content-Type": "application/json", "X-Forwarded-For": xff},
                method="POST",
            )
            try:
                with urllib.request.urlopen(req, timeout=5) as r:
                    return r.status
            except urllib.error.HTTPError as e:
                return e.code

        for _ in range(5):
            self.assertEqual(login_from("9999", "203.0.113.1"), 401)
        self.assertEqual(login_from("1234", "203.0.113.1"), 429)
        self.assertEqual(login_from("1234", "203.0.113.2"), 200)


class WebUiBudgetTest(unittest.TestCase):
    """CLAUDE.md: the admin SPA must stay under 50 KB gzipped (LittleFS)."""

    def test_gzipped_size_under_50kb(self):
        total = sum(len(gzip.compress(p.read_bytes(), 9)) for p in WEB_UI.glob("*") if p.is_file())
        print(f"\n[ web_ui   ] {total / 1024:.1f} KB gzipped", file=sys.stderr)
        self.assertLess(total, 50 * 1024)

    @unittest.skipUnless(shutil.which("node"), "node not installed")
    def test_javascript_syntax(self):
        subprocess.run(["node", "--check", str(WEB_UI / "app.js")], check=True)

    def test_no_external_resources(self):
        html = (WEB_UI / "index.html").read_text(encoding="utf-8")
        self.assertNotIn("http://", html)
        self.assertNotIn("https://", html)


if __name__ == "__main__":
    unittest.main()
