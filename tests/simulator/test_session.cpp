// SPDX-License-Identifier: MIT
//
// Protocol tests for the simulator session (simulator/sim/session.hpp).
#include <gtest/gtest.h>

#include <cstdio>
#include <string>

#include "display_ui/banner_director.hpp"
#include "display_ui/canvas.hpp"
#include "display_ui/renderer.hpp"
#include "match_engine/helpers.hpp"
#include "session.hpp"

using namespace beachref;
using beachref::sim::Session;
using beachref::test::contains;
using beachref::test::JsonValidator;

namespace {
std::string call(Session& s, const std::string& line, uint64_t now = 0) {
  const std::string r = s.handle(line, now);
  EXPECT_TRUE(JsonValidator::valid(r)) << r;
  return r;
}
bool ok(const std::string& r) { return contains(r, R"("ok":true)"); }
std::string field_string(const std::string& json, const std::string& key) {
  const std::string k = "\"" + key + "\":\"";
  const auto p = json.find(k);
  if (p == std::string::npos) return {};
  const auto e = json.find('"', p + k.size());
  return json.substr(p + k.size(), e - p - k.size());
}
}  // namespace

TEST(SimBase64, KnownVectors) {
  EXPECT_EQ(sim::base64_encode(""), "");
  EXPECT_EQ(sim::base64_encode("f"), "Zg==");
  EXPECT_EQ(sim::base64_encode("fo"), "Zm8=");
  EXPECT_EQ(sim::base64_encode("foo"), "Zm9v");
  EXPECT_EQ(sim::base64_encode("foobar"), "Zm9vYmFy");
  EXPECT_EQ(sim::base64_encode(std::string("\xff\x00\x10", 3)), "/wAQ");
}

TEST(SimSession, RejectsMalformedRequests) {
  Session s;
  EXPECT_TRUE(contains(call(s, "not json"), R"("ok":false)"));
  EXPECT_TRUE(contains(call(s, "[1]"), "must be a JSON object"));
  EXPECT_TRUE(contains(call(s, "{}"), "missing"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"fly"})"), R"(unknown cmd \"fly\")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"add_point","team":"C"})"), R"(\"team\")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"add_point"})"), R"("ok":false)"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":-5})"), "now_ms"));
  EXPECT_EQ(s.engine().state().total_points, 0u);
}

TEST(SimSession, PointsUndoSwapReset) {
  Session s;
  EXPECT_TRUE(ok(call(s, R"({"cmd":"add_point","team":"B","reason":"ace"})")));
  const std::string r = call(s, R"({"cmd":"add_point","team":"B"})");
  EXPECT_TRUE(contains(r, R"("score":{"A":0,"B":2})")) << r;
  EXPECT_TRUE(ok(call(s, R"({"cmd":"undo_last_point"})")));
  EXPECT_EQ(s.engine().score(Team::B), 1);
  EXPECT_TRUE(contains(call(s, R"({"cmd":"swap_sides"})"), R"("left_team":"B")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"set_sides","left_team":"A"})"), R"("left_team":"A")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"set_sides","left_team":"X"})"), R"("ok":false)"));
  EXPECT_TRUE(ok(call(s, R"({"cmd":"reset_match"})")));
  EXPECT_EQ(s.engine().score(Team::B), 0);
  EXPECT_TRUE(contains(call(s, R"({"cmd":"undo_last_point"})"), "nothing_to_undo"));
}

TEST(SimSession, StartMatchWithToolContractParameters) {
  Session s;
  const std::string r = call(s, R"({"cmd":"start_match","win_points":15,"best_of_sets":3,
      "point_cap":17,"team_a_name":"Sharks","team_a_players":["Kirill","Max"],
      "team_a_color":"#00FF80","team_b_name":"Gulls","team_b_players":["Olga"],
      "first_server_team":"B","win_by_two":true})");
  ASSERT_TRUE(ok(r)) << r;
  const MatchConfig& c = s.engine().config();
  EXPECT_EQ(c.win_points, 15);
  EXPECT_EQ(c.best_of_sets, 3);
  EXPECT_EQ(c.point_cap, 17);
  EXPECT_EQ(c.team_a.name, "Sharks");
  EXPECT_EQ(c.team_a.players.size(), 2u);
  EXPECT_EQ(c.team_a.color_rgb, 0x00FF80u);
  EXPECT_EQ(s.engine().serving_team(), Team::B);
  EXPECT_EQ(s.engine().current_server_name(), "Olga");
}

TEST(SimSession, StartMatchValidation) {
  Session s;
  call(s, R"({"cmd":"add_point","team":"A"})");
  EXPECT_TRUE(contains(call(s, R"({"cmd":"start_match","best_of_sets":2})"), "best_of_sets"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"start_match","win_points":"21"})"), "wrong type"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"start_match","win_points":21.5})"), "wrong type"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"start_match","team_a_color":"red"})"), "#RRGGBB"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"start_match","first_server_team":"C"})"), "first_server"));
  EXPECT_EQ(s.engine().score(Team::A), 1);  // failed starts leave the match alone
}

TEST(SimSession, FrameMatchesDirectRender) {
  Session s;
  call(s, R"({"cmd":"add_point","team":"A","now_ms":100})");
  const std::string r = call(s, R"({"cmd":"frame","now_ms":200})");
  ASSERT_TRUE(ok(r));
  EXPECT_TRUE(contains(r, R"("width":64,"height":32,"screen":"scoreboard","banner":null)")) << r;

  display::MemoryCanvas expected;
  display::BannerDirector d;
  display::DisplayModel m = display::make_display_model(s.engine(), s.device());
  m.digits = display::kBoardDigitLook;  // the board's default digits (Varsity, 3D bevel)
  d.update(m, 200);
  display::render_frame(expected, m, d, 200);
  EXPECT_EQ(field_string(r, "rgb"), sim::base64_encode(expected.to_rgb_bytes()));
}

TEST(SimSession, DigitLookSettingReachesTheFrame) {
  Session s;
  call(s, R"({"cmd":"add_point","team":"A","now_ms":100})");
  auto frame_for = [&s](display::DigitLook look) {
    display::MemoryCanvas c;
    display::BannerDirector d;
    display::DisplayModel m = display::make_display_model(s.engine(), s.device());
    m.digits = look;
    d.update(m, 200);
    display::render_frame(c, m, d, 200);
    return sim::base64_encode(c.to_rgb_bytes());
  };
  auto put = [&s](const std::string& body) {
    return call(s, R"({"cmd":"http","method":"PUT","target":"/api/v1/settings",)"
                   R"("headers":[["Content-Type","application/json"]],"body":")" + body + "\"}");
  };
  EXPECT_EQ(field_string(call(s, R"({"cmd":"frame","now_ms":200})"), "rgb"), frame_for(display::kBoardDigitLook));
  EXPECT_TRUE(contains(put(R"({\"digit_font\":\"classic\",\"digit_style\":\"gradient\"})"), R"("status":200)"));
  EXPECT_EQ(field_string(call(s, R"({"cmd":"frame","now_ms":200})"), "rgb"),
            frame_for({display::DigitFont::Classic, display::DigitStyle::Gradient}));
  // Unknown names are refused; the look stays.
  EXPECT_FALSE(contains(put(R"({\"digit_font\":\"comic\"})"), R"("status":200)"));
  EXPECT_EQ(field_string(call(s, R"({"cmd":"frame","now_ms":200})"), "rgb"),
            frame_for({display::DigitFont::Classic, display::DigitStyle::Gradient}));
  EXPECT_NE(frame_for({display::DigitFont::Classic, display::DigitStyle::Gradient}),
            frame_for(display::kBoardDigitLook));
}

TEST(SimSession, BannersFollowTheClock) {
  Session s;
  for (int i = 0; i < 7; ++i) call(s, R"({"cmd":"add_point","team":"A","now_ms":1000})");
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":1000})"),
                       R"("screen":"banner","banner":"SWITCH")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":5000})"), R"("screen":"scoreboard")"));
}

TEST(SimSession, MatchOverScreenAndSummary) {
  Session s;
  for (int i = 0; i < 21; ++i) call(s, R"({"cmd":"add_point","team":"B"})");
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})"), R"("screen":"match_over")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"add_point","team":"A"})"), "match_over"));
  const std::string sum = call(s, R"({"cmd":"summary"})");
  EXPECT_TRUE(contains(sum, R"("summary":{"phase":"match_over","winner":"B")")) << sum;
  EXPECT_TRUE(contains(call(s, R"({"cmd":"state"})"), R"("state":{"phase":"match_over")"));
}

TEST(SimSession, BootScreenForGivenSeconds) {
  Session s;
  EXPECT_TRUE(ok(call(s, R"({"cmd":"boot","text":"AP MODE","seconds":2,"now_ms":1000})")));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":2999})"), R"("screen":"boot")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":3000})"), R"("screen":"scoreboard")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"boot","seconds":-1})"), R"("ok":false)"));
}

TEST(SimSession, DeviceStatus) {
  Session s;
  EXPECT_EQ(s.device().wifi, display::WifiState::Connected);
  EXPECT_TRUE(ok(call(s, R"({"cmd":"set_device","wifi":"connecting","listening":true})")));
  EXPECT_EQ(s.device().wifi, display::WifiState::Connecting);
  EXPECT_TRUE(s.device().listening);
  EXPECT_FALSE(s.device().error);
  EXPECT_TRUE(contains(call(s, R"({"cmd":"set_device","wifi":"maybe"})"), R"("ok":false)"));
}

TEST(SimSession, ToolCommandMatchesDirectCommand) {
  Session s;
  const std::string r = call(s, R"({"cmd":"tool","name":"add_point","args":{"team":"A"}})");
  EXPECT_TRUE(ok(r)) << r;
  EXPECT_TRUE(contains(r, R"("announcement":)"));
  EXPECT_TRUE(contains(r, R"("commentary":{"level":"helpful")"));
  EXPECT_EQ(s.engine().score(Team::A), 1);
  EXPECT_TRUE(contains(call(s, R"({"cmd":"tool","name":"query_status"})"), R"("score":{"A":1,"B":0})"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"tool","name":"nope","args":{}})"), "unknown tool"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"tool"})"), "missing"));
}

TEST(SimSession, ShowTextAppearsOnTheBoard) {
  Session s;
  EXPECT_TRUE(ok(call(s, R"({"cmd":"tool","name":"show_text","args":{"text":"Nice block!"},"now_ms":1000})")));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":1500})"),
                       R"("screen":"banner","banner":"Nice block!")"));
  // "Nice block!" (75 px) scrolls past once in (75 + 64) px * 30 ms = 4.2 s,
  // so the 5 s minimum applies: shown from 1.0 s to 6.0 s.
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":5999})"), R"("screen":"banner")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":6000})"), R"("screen":"scoreboard")"));
}

TEST(SimSession, CommentaryLevel) {
  Session s;
  EXPECT_TRUE(ok(call(s, R"({"cmd":"set_commentary","level":"trash_talk"})")));
  EXPECT_EQ(s.commentary().level(), voice::CommentaryLevel::TrashTalk);
  EXPECT_TRUE(contains(call(s, R"({"cmd":"add_point","team":"B"})"), R"("level":"trash_talk")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"set_commentary","level":"loud"})"), R"("ok":false)"));
}

TEST(SimSession, PlayerRegistryCommands) {
  Session s;
  const std::string add = call(s, R"({"cmd":"player_add","name":"Kirill"})");
  EXPECT_TRUE(contains(add, R"("id":1)")) << add;
  EXPECT_TRUE(contains(call(s, R"({"cmd":"player_add","name":" kirill "})"), R"("id":1)"));
  EXPECT_TRUE(ok(call(s, R"({"cmd":"player_add","name":"Olga"})")));
  EXPECT_TRUE(ok(call(s, R"({"cmd":"player_rename","id":2,"name":"Olya"})")));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"player_rename","id":9,"name":"X"})"), "not_found"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"player_add","name":""})"), "invalid_argument"));
  const std::string list = call(s, R"({"cmd":"players"})");
  EXPECT_TRUE(contains(list, R"("name":"Olya")")) << list;
  EXPECT_TRUE(ok(call(s, R"({"cmd":"player_remove","id":1})")));
  EXPECT_EQ(s.players().size(), 1u);

  Session t;  // restore from the persisted form
  const std::string saved = s.players().to_json();
  std::string escaped;
  for (char c : saved) escaped += c == '"' ? std::string("\\\"") : std::string(1, c);
  EXPECT_TRUE(ok(call(t, R"({"cmd":"players_load","json":")" + escaped + R"("})")));
  EXPECT_EQ(t.players().to_json(), saved);
  EXPECT_TRUE(contains(call(t, R"({"cmd":"players_load","json":"{}"})"), R"("ok":false)"));
  EXPECT_EQ(t.players().size(), 1u);  // failed load keeps the list
}

TEST(SimSession, FinishedMatchIsRecordedInRegistry) {
  Session s;
  call(s, R"({"cmd":"start_match","team_a_players":["Kirill","Max"],"team_b_players":["Olga"]})");
  for (int i = 0; i < 21; ++i) call(s, R"({"cmd":"add_point","team":"A"})");
  ASSERT_EQ(s.players().size(), 3u);
  EXPECT_EQ(s.players().find("Kirill")->matches_won, 1u);
  EXPECT_EQ(s.players().find("Olga")->matches_played, 1u);
  EXPECT_EQ(s.players().find("Olga")->matches_won, 0u);
}

TEST(SimSession, Quit) {
  Session s;
  EXPECT_FALSE(s.quit_requested());
  EXPECT_TRUE(ok(call(s, R"({"cmd":"quit"})")));
  EXPECT_TRUE(s.quit_requested());
}

TEST(SimSession, HttpCommandReachesAdminCore) {
  Session s;
  std::string r = call(s, R"({"cmd":"http","method":"GET","target":"/api/v1/auth"})");
  EXPECT_TRUE(contains(r, R"("status":200)")) << r;
  EXPECT_TRUE(contains(r, R"(\"pin_set\":false)")) << r;

  r = call(s, R"({"cmd":"http","method":"POST","target":"/api/v1/match/point",)"
              R"("headers":[["Content-Type","application/json"]],"body":"{\"team\":\"A\"}"})");
  EXPECT_TRUE(contains(r, R"("status":200)")) << r;
  EXPECT_EQ(s.engine().score(Team::A), 1);

  r = call(s, R"({"cmd":"http","method":"PUT","target":"/api/v1/auth/pin",)"
              R"("headers":[["Content-Type","application/json"]],"body":"{\"pin\":\"2468\"}"})");
  EXPECT_TRUE(contains(r, R"(["Set-Cookie","beachref_session=)")) << r;

  EXPECT_FALSE(ok(call(s, R"({"cmd":"http","method":"GET"})")));
  EXPECT_FALSE(ok(call(s, R"({"cmd":"http","method":"GET","target":"/","headers":{}})")));
}

TEST(SimSession, AdminConfigSetsPersonas) {
  Session s;
  EXPECT_TRUE(ok(call(s, R"({"cmd":"admin_config","personas":["classic","hype"]})")));
  const std::string r = call(s, R"({"cmd":"http","method":"GET","target":"/api/v1/options"})");
  EXPECT_TRUE(contains(r, R"(\"personas\":[\"classic\",\"hype\"])")) << r;
  EXPECT_FALSE(ok(call(s, R"({"cmd":"admin_config","personas":[1]})")));
}

TEST(SimFileStore, RoundTripsJsonValues) {
  const std::string path = ::testing::TempDir() + "beachref_filestore_test.json";
  std::remove(path.c_str());
  {
    sim::FileStore store(path);
    store.set("settings", R"({"volume":30,"speech_rate":1.25})");
    store.set("history", R"([{"winner":"A","note":"x\"y"}])");
  }
  sim::FileStore reloaded(path);
  std::string v;
  ASSERT_TRUE(reloaded.get("settings", &v));
  EXPECT_EQ(v, R"({"volume":30,"speech_rate":1.25})");
  ASSERT_TRUE(reloaded.get("history", &v));
  EXPECT_EQ(v, R"([{"winner":"A","note":"x\"y"}])");
  EXPECT_FALSE(reloaded.get("pin", &v));
  std::remove(path.c_str());
}

TEST(SimSession, ClimateScreenAndOverheatDimming) {
  Session s;
  std::string r = call(s, R"({"cmd":"show_climate"})");
  EXPECT_TRUE(contains(r, R"("climate":null)")) << r;
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})"), R"("banner":"BOX --C RH --%")"));

  EXPECT_TRUE(ok(call(s, R"({"cmd":"set_climate","temperature_c":41,"humidity_pct":30})")));
  call(s, R"({"cmd":"show_climate"})", 1000);
  r = call(s, R"({"cmd":"frame","now_ms":1500})");
  EXPECT_TRUE(contains(r, R"("banner":"BOX 41C RH 30%")")) << r;
  EXPECT_TRUE(contains(r, R"("brightness":1)"));
  EXPECT_FALSE(s.device().error);

  call(s, R"({"cmd":"set_climate","temperature_c":66,"humidity_pct":30})");
  r = call(s, R"({"cmd":"frame","now_ms":20000})");
  EXPECT_TRUE(contains(r, R"("brightness":0.1)")) << r;
  EXPECT_TRUE(contains(r, R"("overheated":true)"));
  EXPECT_TRUE(s.device().error);  // red status pixel


  EXPECT_TRUE(ok(call(s, R"({"cmd":"set_climate"})")));  // no sensor: no dimming, no red pixel
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame","now_ms":30000})"), R"("brightness":1)"));
  EXPECT_FALSE(s.device().error);
  EXPECT_FALSE(ok(call(s, R"({"cmd":"set_climate","temperature_c":"hot","humidity_pct":1})")));
}

TEST(SimSession, AdminBrightnessDimsTheSimulatedPanel) {
  Session s;
  call(s, R"({"cmd":"http","method":"PUT","target":"/api/v1/settings",)"
          R"("headers":[["Content-Type","application/json"]],)"
          R"("body":"{\"brightness_sunset\":40,\"brightness_mode\":\"sunset\"}"})");
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})"), R"("brightness":0.4)"));
}

TEST(SimSession, LocalCommands) {
  Session s;
  EXPECT_FALSE(ok(call(s, R"({"cmd":"local_command","id":"point_left"})")));  // no list yet
  EXPECT_FALSE(ok(call(s, R"({"cmd":"set_commands","json":"{\"commands\":[{\"id\":\"x\",\"phrases\":[\"x\"],\"tool\":\"query_status\"}]}"})")));
  std::string r = call(s, R"({"cmd":"set_commands","json":"{\"min_confidence\":0.7,\"commands\":[)"
                          R"({\"id\":\"point_left\",\"phrases\":[\"POINT LEFT\"],\"tool\":\"add_point\",\"args\":{\"team\":\"left\"}},)"
                          R"({\"id\":\"switch\",\"phrases\":[\"SWITCH SIDES\"],\"tool\":\"swap_sides\"}]}"})");
  EXPECT_TRUE(contains(r, R"("phrases":2)")) << r;

  r = call(s, R"({"cmd":"local_command","id":"point_left","confidence":0.9})");
  EXPECT_TRUE(contains(r, R"("kind":"executed")")) << r;
  EXPECT_TRUE(contains(r, R"("args":{"team":"A"})"));
  EXPECT_TRUE(contains(r, R"("clips":["n1","n0"])"));
  EXPECT_EQ(s.engine().score(Team::A), 1);
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})"), R"("A":1)"));  // went through the normal tool path

  call(s, R"({"cmd":"local_command","id":"switch"})");
  r = call(s, R"({"cmd":"local_command","id":"point_left"})");  // B is on the left now
  EXPECT_TRUE(contains(r, R"("args":{"team":"B"})")) << r;

  r = call(s, R"({"cmd":"local_command","id":"point_left","confidence":0.3})");
  EXPECT_TRUE(contains(r, R"("kind":"rejected")"));
  EXPECT_TRUE(contains(r, R"("clips":["say_again"])"));
}

// ---- The match survives a restart (saved in the store, replayed on start) -----------

TEST(SimSession, MatchSurvivesRestart) {
  sim::MemoryStore store;
  std::string before;
  {
    Session s(&store);
    ASSERT_TRUE(ok(call(s, R"({"cmd":"start_match","players_per_team":2,"team_a_name":"Sharks","win_points":15})", 1000)));
    for (const char* team : {"B", "A", "A", "B", "B"})
      ASSERT_TRUE(ok(call(s, std::string(R"({"cmd":"add_point","team":")") + team + "\"}", 2000)));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"undo_last_point"})", 3000)));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"swap_sides"})", 4000)));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"tool","name":"add_point","args":{"team":"A","reason":"ace"}})", 5000)));
    ASSERT_FALSE(ok(call(s, R"({"cmd":"set_sides","left_team":"X"})", 5500)));  // failed: not saved
    before = s.engine().to_json();
  }
  Session s(&store);
  EXPECT_EQ(s.engine().to_json(), before);
  EXPECT_EQ(s.engine().config().team_a.name, "Sharks");
  EXPECT_EQ(s.engine().config().players_per_team, 2);
  // Undo history came back too, and new actions keep being saved.
  ASSERT_TRUE(ok(call(s, R"({"cmd":"undo_last_point"})")));
  ASSERT_TRUE(ok(call(s, R"({"cmd":"add_point","team":"B"})")));
  const std::string after = s.engine().status_json();
  Session again(&store);
  EXPECT_EQ(again.engine().status_json(), after);
}

TEST(SimSession, ResetAndNewMatchReplaceTheSavedMatch) {
  sim::MemoryStore store;
  {
    Session s(&store);
    ASSERT_TRUE(ok(call(s, R"({"cmd":"start_match","team_b_name":"Gulls"})")));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"add_point","team":"A"})")));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"reset_match"})")));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"add_point","team":"B"})")));
  }
  Session s(&store);
  EXPECT_EQ(s.engine().config().team_b.name, "Gulls");  // reset keeps the settings
  EXPECT_EQ(s.engine().score(Team::A), 0);
  EXPECT_EQ(s.engine().score(Team::B), 1);
}

TEST(SimSession, ResetKeepsSettingsAndSidesAcrossARestart) {
  sim::MemoryStore store;
  std::string before;
  {
    Session s(&store);
    ASSERT_TRUE(ok(call(s, R"({"cmd":"start_match","win_points":21})", 1000)));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"add_point","team":"A"})", 2000)));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"change_settings","win_points":15})", 900000)));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"swap_sides"})", 900000)));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"start_timer","seconds":300})", 900000)));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"reset_match"})", 901000)));
    EXPECT_FALSE(s.banners().timeout_running(901000));  // the old break is over too
    ASSERT_TRUE(ok(call(s, R"({"cmd":"add_point","team":"B"})", 902000)));
    before = s.engine().status_json();
    EXPECT_TRUE(contains(before, R"("set_target":15)")) << before;
  }
  Session s(&store);
  EXPECT_EQ(s.engine().score(Team::B), 1);
  EXPECT_EQ(s.engine().config().win_points, 15);
  EXPECT_EQ(s.engine().left_team(), Team::B);
}

TEST(SimSession, NoStoreOrUnreadableSavedMatchStartsFresh) {
  Session none;
  EXPECT_EQ(none.engine().score(Team::A), 0);
  sim::MemoryStore store;
  store.set("match", "{\"version\":1}");
  Session s(&store);
  EXPECT_EQ(s.engine().config().team_a.name, "Team 1");
  store.set("match", R"({"version":1,"started_unix":1,"start":{"win_points":0},"ops":[]})");
  Session bad(&store);
  EXPECT_EQ(bad.engine().config().win_points, 21);
}

// ---- Timeouts, settings, address ---------------------------------------------------------

TEST(SimSession, TimeoutCountdownInFramesThenWhistleCounter) {
  Session s;
  ASSERT_TRUE(ok(call(s, R"({"cmd":"start_timeout","team":"B"})", 1000)));
  std::string f = call(s, R"({"cmd":"frame"})", 6500);
  EXPECT_TRUE(contains(f, R"("timeout":{"team":"B","seconds_left":25})")) << f.substr(0, 200);
  EXPECT_TRUE(contains(f, R"("timeouts_over":0)"));
  EXPECT_TRUE(contains(f, R"("banner":"TIMEOUT")"));
  f = call(s, R"({"cmd":"frame"})", 31500);
  EXPECT_TRUE(contains(f, R"("timeout":null)"));
  EXPECT_TRUE(contains(f, R"("timeouts_over":1)"));
  EXPECT_TRUE(contains(f, R"("banner":"TIME")"));
  EXPECT_TRUE(contains(f, R"("timeouts":{"A":0,"B":1})"));  // status: counted
  // A point ends a running countdown without a whistle.
  ASSERT_TRUE(ok(call(s, R"({"cmd":"start_timeout"})", 40000)));
  ASSERT_TRUE(ok(call(s, R"({"cmd":"add_point","team":"A"})", 41000)));
  f = call(s, R"({"cmd":"frame"})", 80000);
  EXPECT_TRUE(contains(f, R"("timeout":null)"));
  EXPECT_TRUE(contains(f, R"("timeouts_over":1)"));
}

TEST(SimSession, BreakTimerInFramesAndWatchState) {
  Session s;
  // The watch protocol's state ("bt" break, "tl" team timeout).
  auto sync = [&s](uint64_t t) {
    return call(s, R"({"cmd":"http","method":"POST","target":"/watch",)"
                   R"("headers":[["Content-Type","application/json"]],"body":"{\"v\":1,\"do\":\"sync\"}"})", t);
  };
  ASSERT_TRUE(ok(call(s, R"({"cmd":"start_timer","seconds":120})", 1000)));
  std::string f = call(s, R"({"cmd":"frame"})", 31500);
  EXPECT_TRUE(contains(f, R"("timeout":{"team":null,"seconds_left":90,"break":true})")) << f.substr(0, 200);
  EXPECT_TRUE(contains(f, R"("banner":"BREAK")"));
  std::string w = sync(31500);
  EXPECT_TRUE(contains(w, R"(\"bt\":90)")) << w;
  EXPECT_TRUE(contains(w, R"(\"tl\":null)")) << w;  // not a team timeout
  f = call(s, R"({"cmd":"frame"})", 121500);
  EXPECT_TRUE(contains(f, R"("timeout":null)"));
  EXPECT_TRUE(contains(f, R"("timeouts_over":1)"));  // whistle
  EXPECT_TRUE(contains(sync(121500), R"(\"bt\":null)"));
  // stop_timer ends it without a whistle.
  ASSERT_TRUE(ok(call(s, R"({"cmd":"start_timer","seconds":60})", 130000)));
  ASSERT_TRUE(ok(call(s, R"({"cmd":"stop_timer"})", 131000)));
  f = call(s, R"({"cmd":"frame"})", 200000);
  EXPECT_TRUE(contains(f, R"("timeout":null)"));
  EXPECT_TRUE(contains(f, R"("timeouts_over":1)"));
}

TEST(SimSession, PairAWatchOverBleThenScore) {
  Session s;
  ASSERT_TRUE(ok(call(s, R"({"cmd":"tool","name":"pair_watch","args":{}})", 1000)));
  std::string f = call(s, R"({"cmd":"frame"})", 2000);
  EXPECT_TRUE(contains(f, R"("screen":"pairing")")) << f.substr(0, 200);
  EXPECT_TRUE(contains(f, R"("seconds_left":119)"));
  // PAIR from a watch (id 01..08): paired, the panel says so.
  std::string r = call(s, R"({"cmd":"ble","conn":1,"write":"020000010102030405060708"})", 3000);
  ASSERT_TRUE(ok(r)) << r;
  // State frame: type 01, score 0-0 ... result byte 16 = 00 (ok).
  EXPECT_EQ(r.find(R"("frame":"01)"), r.find(R"("frame":")"));
  // Point A, seq 1 (11 0100 01): the engine scores it; the point closes pairing.
  r = call(s, R"({"cmd":"ble","conn":1,"write":"11010001"})", 4000);
  ASSERT_TRUE(ok(r)) << r;
  EXPECT_EQ(s.engine().score(Team::A), 1);
  f = call(s, R"({"cmd":"frame"})", 4500);
  EXPECT_TRUE(contains(f, R"("pairing":null)")) << f.substr(0, 200);
  EXPECT_TRUE(contains(f, R"("banner":"WATCH PAIRED")") || contains(f, R"("screen":"banner")")) << f.substr(0, 300);
  // The paired list on the admin API.
  r = call(s, R"({"cmd":"http","method":"GET","target":"/api/v1/watches"})", 5000);
  EXPECT_TRUE(contains(r, "ble-0102030405060708")) << r;
}

TEST(SimSession, ShowAddressShowsTheBootText) {
  Session s;
  ASSERT_TRUE(ok(call(s, R"({"cmd":"boot","text":"beachref.local 10.0.0.7","seconds":0})", 0)));
  ASSERT_TRUE(ok(call(s, R"({"cmd":"show_address"})", 1000)));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})", 2000), R"("screen":"boot")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})", 17000), R"("screen":"scoreboard")"));
}

TEST(SimSession, SettingsAndTimeoutsSurviveRestart) {
  sim::MemoryStore store;
  {
    Session s(&store);
    ASSERT_TRUE(ok(call(s, R"({"cmd":"change_settings","players_per_team":2,"first_server_team":"B"})")));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"add_point","team":"A"})")));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"change_settings","win_points":15,"side_switch_interval":5})")));
    ASSERT_TRUE(ok(call(s, R"({"cmd":"start_timeout","team":"A"})")));
  }
  Session s(&store);
  EXPECT_EQ(s.engine().config().win_points, 15);
  EXPECT_EQ(s.engine().config().side_switch_interval, 5);
  EXPECT_EQ(s.engine().team_size(Team::B), 2);
  EXPECT_EQ(s.engine().score(Team::A), 1);
  EXPECT_EQ(s.engine().timeouts_taken(Team::A), 1);
  EXPECT_FALSE(s.banners().timeout_running(0));  // the countdown itself is not restored
}

TEST(SimSession, BrightnessByVoiceReachesPanelAndAdminSettings) {
  Session s;
  ASSERT_TRUE(ok(call(s, R"({"cmd":"change_brightness","step":-15})")));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})"), R"("brightness":0.85)"));
  const std::string settings =
      call(s, R"({"cmd":"http","method":"GET","target":"/api/v1/settings"})");
  EXPECT_TRUE(contains(settings, R"(\"brightness_day\":85)")) << settings;
  // The next step starts from the stored value.
  ASSERT_TRUE(ok(call(s, R"({"cmd":"change_brightness","step":-15})")));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})"), R"("brightness":0.7)"));
}

TEST(SimSession, OverlaysShowOnTopOfTournamentScreen) {
  Session s;
  ASSERT_TRUE(ok(call(s, R"({"cmd":"http","method":"POST","target":"/api/v1/tournament",)"
                         R"("headers":[["Content-Type","application/json"]],)"
                         R"("body":"{\"names\":[\"A\",\"B\",\"C\",\"D\",\"E\"]}"})",
                      1000)));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})", 1500), R"("screen":"tournament_pairing")"));

  ASSERT_TRUE(ok(call(s, R"({"cmd":"start_timer","seconds":30})", 2000)));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})", 2500), R"("banner":"BREAK")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"http","method":"GET","target":"/api/v1/status"})", 2500),
                       R"(\"banner\":\"BREAK\")"));

  // Once the break and TIME banner expire, the tournament pairing returns.
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})", 36000), R"("screen":"tournament_pairing")"));

  ASSERT_TRUE(ok(call(s, R"({"cmd":"show_climate"})", 40000)));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})", 40500), R"("banner":"BOX --C RH --%")"));
  EXPECT_TRUE(contains(call(s, R"({"cmd":"frame"})", 50000), R"("screen":"tournament_pairing")"));
}
