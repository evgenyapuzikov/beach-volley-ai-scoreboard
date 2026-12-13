// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <fstream>
#include <set>
#include <sstream>

#include "match_engine/helpers.hpp"
#include "match_engine/json_reader.hpp"
#include "voice_core/tool_dispatcher.hpp"

using namespace beachref;
using namespace beachref::test;
using beachref::voice::ToolDispatcher;
using beachref::voice::ToolResult;

namespace {
struct Rig {
  MatchEngine engine;
  voice::CommentaryPolicy policy;
  ToolDispatcher dispatcher{engine, &policy};
  explicit Rig(const MatchConfig& c = make_config()) { engine.start_match(c, 0); }
  ToolResult call(const std::string& name, const std::string& args = "{}", uint64_t now = 0) {
    ToolResult r = dispatcher.call(name, args, now);
    EXPECT_TRUE(JsonValidator::valid(r.json)) << r.json;
    return r;
  }
};

std::string read_file(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}
}  // namespace

// ---- Contract: prompts/tools.json is the single source of truth -----------------

TEST(ToolContract, ToolsJsonMatchesDispatcher) {
  const std::string text = read_file(std::string(BEACHREF_PROMPTS_DIR) + "/tools.json");
  ASSERT_FALSE(text.empty()) << "prompts/tools.json not found";
  json::JsonValue root;
  std::string err;
  ASSERT_TRUE(json::parse_json(text, &root, &err)) << err;
  const json::JsonValue* tools = root.get("tools");
  ASSERT_NE(tools, nullptr);

  std::set<std::string> in_file, owner_tools;
  for (const json::JsonValue& t : tools->items) {
    const json::JsonValue* name = t.get("name");
    ASSERT_NE(name, nullptr);
    // Owner tools (AdminCore::tournament_tool) take no parameters here.
    if (const json::JsonValue* by = t.get("handled_by")) {
      EXPECT_EQ(by->text, "tournament") << name->text;
      owner_tools.insert(name->text);
      EXPECT_TRUE(t.get("parameters")->get("properties")->keys.empty()) << name->text;
      continue;
    }
    in_file.insert(name->text);
    ASSERT_NE(t.get("description"), nullptr) << name->text;
    const json::JsonValue* params = t.get("parameters");
    ASSERT_NE(params, nullptr) << name->text;
    EXPECT_EQ(params->get("type")->text, "object") << name->text;
    // Every declared parameter is accepted by the dispatcher's parser (no
    // "unknown tool" and no type error for a well-typed sample value).
    for (std::size_t i = 0; i < params->get("properties")->keys.size(); ++i) {
      const std::string& key = params->get("properties")->keys[i];
      const json::JsonValue& schema = params->get("properties")->items[i];
      const std::string type = schema.get("type")->text;
      std::string sample;
      if (const json::JsonValue* en = schema.get("enum"))
        sample = en->items[0].is(json::JsonValue::Type::String) ? "\"" + en->items[0].text + "\""
                                                                 : en->items[0].text;
      else if (type == "integer")
        sample = key == "seconds"    ? (name->text == "start_timeout" ? "30" : name->text == "start_timer" ? "180" : name->text == "pair_watch" ? "120" : "5")
                 : key == "win_points" ? "21"
                 : key == "percent"    ? "50"
                                       : "0";
      else if (type == "boolean") sample = "true";
      else if (type == "array") sample = "[\"P\"]";
      else sample = "\"Hi\"";
      std::string args = "{\"" + key + "\":" + sample;
      if (name->text == "add_point" && key != "team") args += ",\"team\":\"A\"";
      if (name->text == "show_text" && key != "text") args += ",\"text\":\"Hi\"";
      args += "}";
      Rig r;
      const ToolResult res = r.call(name->text, args);
      EXPECT_TRUE(res.ok) << name->text << " " << args << " -> " << res.json;
    }
  }
  const auto& names = ToolDispatcher::tool_names();
  EXPECT_EQ(in_file, std::set<std::string>(names.begin(), names.end()));
  const auto& owner = ToolDispatcher::owner_tool_names();
  EXPECT_EQ(owner_tools, std::set<std::string>(owner.begin(), owner.end()));
}

// ---- Individual tools ----------------------------------------------------------------

TEST(ToolDispatcher, AddPointReturnsStatusEventsAnnouncementAndCommentary) {
  Rig r;
  const ToolResult res = r.call("add_point", R"({"team":"B","reason":"ace"})", 1000);
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_TRUE(res.engine_changed);
  EXPECT_EQ(r.engine.score(Team::B), 1);
  EXPECT_TRUE(contains(res.json, R"("tool":"add_point")"));
  EXPECT_TRUE(contains(res.json, R"("score":{"A":0,"B":1})"));
  EXPECT_TRUE(contains(res.json, R"("side_out":true)"));
  EXPECT_TRUE(contains(res.json, R"("ace":true)"));
  EXPECT_TRUE(contains(res.json, R"("announcement":"Team 1 0, Team 2 1. Boris (Team 2) to serve.")"))
      << res.json;
  EXPECT_TRUE(contains(res.json, R"("commentary":{"level":"helpful","speak":true)"));
}

TEST(ToolDispatcher, ArgumentErrors) {
  Rig r;
  EXPECT_TRUE(contains(r.call("add_point", R"({"team":"C"})").json, R"(\"team\")"));
  EXPECT_TRUE(contains(r.call("add_point", "{}").json, R"("ok":false)"));
  EXPECT_TRUE(contains(r.call("add_point", "[1]").json, "JSON object"));
  EXPECT_TRUE(contains(r.call("add_point", "{oops").json, "not valid JSON"));
  EXPECT_TRUE(contains(r.call("set_sides", R"({"left_team":1})").json, R"(\"left_team\")"));
  EXPECT_TRUE(contains(r.call("fly").json, R"(unknown tool \"fly\")"));
  EXPECT_TRUE(contains(r.call("start_match", R"({"best_of_sets":2})").json, "best_of_sets"));
  EXPECT_TRUE(contains(r.call("start_match", R"({"win_points":"21"})").json, "wrong type"));
  EXPECT_TRUE(contains(r.call("start_match", R"({"unknown_extra":42})").json, "unknown parameter"));
  EXPECT_TRUE(contains(r.call("change_settings", R"({"points_to_win":15})").json, "unknown parameter"));
  EXPECT_TRUE(contains(r.call("undo_last_point", R"({"x":1})").json, "unknown parameter"));
  EXPECT_TRUE(contains(r.call("add_point", R"({"team":"A","reason":"spike"})").json, R"(\"reason\")"));
  EXPECT_EQ(r.engine.state().total_points, 0u);
}

TEST(ToolDispatcher, EngineStatusErrorsAreReported) {
  Rig r;
  const ToolResult undo = r.call("undo_last_point");
  EXPECT_FALSE(undo.ok);
  EXPECT_TRUE(contains(undo.json, R"("error":"nothing_to_undo")"));
  add_points(r.engine, Team::A, 21);
  const ToolResult late = r.call("add_point", R"({"team":"B"})");
  EXPECT_FALSE(late.ok);
  EXPECT_TRUE(contains(late.json, R"("error":"match_over")"));
  EXPECT_FALSE(late.engine_changed);
}

TEST(ToolDispatcher, StartMatchWithContractParameters) {
  Rig r;
  const ToolResult res = r.call("start_match", R"({"win_points":15,"best_of_sets":3,
      "point_cap":17,"team_a_name":"Sharks","team_a_players":["Kirill","Max"],
      "team_b_name":"Gulls","team_b_players":["Olga","Ira"],"first_server_team":"B"})");
  ASSERT_TRUE(res.ok) << res.json;
  const MatchConfig& c = r.engine.config();
  EXPECT_EQ(c.win_points, 15);
  EXPECT_EQ(c.best_of_sets, 3);
  EXPECT_EQ(c.point_cap, 17);
  EXPECT_EQ(c.team_b.players.size(), 2u);
  EXPECT_EQ(r.engine.current_server_name(), "Olga");
  EXPECT_TRUE(contains(res.json, R"("announcement":"Sharks 0, Gulls 0. Olga (Gulls) to serve.")"));
}

TEST(ToolDispatcher, StartMatchSideSwitchSetting) {
  Rig r;
  ASSERT_TRUE(r.call("start_match", R"({"win_points":15,"side_switch_interval":0})").ok);
  EXPECT_EQ(r.engine.config().side_switch_interval, MatchConfig::kNoSideSwitches);
  for (int i = 0; i < 5; ++i) EXPECT_FALSE(contains(r.call("add_point", R"({"team":"A"})").json, "Switch sides"));
  ASSERT_TRUE(r.call("start_match", R"({"win_points":15,"side_switch_interval":7})").ok);
  EXPECT_EQ(r.engine.config().side_switch_interval, 7);
  ASSERT_TRUE(r.call("start_match", R"({"win_points":15})").ok);
  EXPECT_EQ(r.engine.config().side_switch_interval, MatchConfig::kSideSwitchAuto);
  EXPECT_FALSE(r.call("start_match", R"({"side_switch_interval":-1})").ok);  // auto = omit it
}

TEST(ToolDispatcher, StartMatchPlayersPerTeam) {
  Rig r;
  const ToolResult res = r.call("start_match", R"({"players_per_team":2,"first_server_team":"B"})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_EQ(r.engine.config().players_per_team, 2);
  EXPECT_TRUE(contains(res.json, "player 1 (Team 2) to serve.")) << res.json;
  EXPECT_TRUE(contains(r.call("add_point", R"({"team":"A"})").json, "player 1 (Team 1) to serve."));
  EXPECT_TRUE(contains(r.call("add_point", R"({"team":"B"})").json, "player 2 (Team 2) to serve."));
  EXPECT_FALSE(r.call("start_match", R"({"players_per_team":2,"team_a_players":["X"]})").ok);
  EXPECT_FALSE(r.call("start_match", R"({"players_per_team":9})").ok);
}

TEST(ToolDispatcher, DefaultsWhenStartMatchHasNoArguments) {
  Rig r(make_config({"X"}, {"Y"}, 15, 3));
  ASSERT_TRUE(r.call("start_match").ok);
  EXPECT_EQ(r.engine.config().win_points, 21);
  EXPECT_EQ(r.engine.config().best_of_sets, 1);
  EXPECT_EQ(r.engine.config().team_a.name, "Team 1");
}

TEST(ToolDispatcher, QueryUndoSwapSetSidesReset) {
  Rig r;
  r.call("add_point", R"({"team":"A"})");
  const ToolResult q = r.call("query_status");
  ASSERT_TRUE(q.ok);
  EXPECT_FALSE(q.engine_changed);
  EXPECT_TRUE(contains(q.json, R"("score":{"A":1,"B":0})"));
  EXPECT_FALSE(contains(q.json, "\"events\""));  // events only after a point
  EXPECT_TRUE(r.call("swap_sides").engine_changed);
  EXPECT_EQ(r.engine.left_team(), Team::B);
  EXPECT_TRUE(r.call("set_sides", R"({"left_team":"A"})").ok);
  EXPECT_EQ(r.engine.left_team(), Team::A);
  EXPECT_TRUE(r.call("undo_last_point").ok);
  EXPECT_EQ(r.engine.score(Team::A), 0);
  r.call("add_point", R"({"team":"A"})");
  EXPECT_TRUE(r.call("reset_match").ok);
  EXPECT_EQ(r.engine.score(Team::A), 0);
  EXPECT_FALSE(r.engine.can_undo());
}

TEST(ToolDispatcher, ShowTextSanitizesAndCaps) {
  Rig r;
  ToolResult res = r.call("show_text", R"({"text":"  Nice block, Kirill!  ","seconds":8})");
  ASSERT_TRUE(res.ok);
  EXPECT_FALSE(res.engine_changed);
  ASSERT_TRUE(res.has_message);
  EXPECT_EQ(res.message.text, "Nice block, Kirill!");
  EXPECT_EQ(res.message.seconds, 8u);

  res = r.call("show_text", R"({"text":"Ole Ð\u009eÐ»Ñ\u008f 😀!","seconds":99})");
  ASSERT_TRUE(res.ok);
  EXPECT_EQ(res.message.seconds, 30u);  // clamped
  for (char c : res.message.text) EXPECT_TRUE(c >= 0x20 && c < 0x7F) << res.message.text;

  res = r.call("show_text", R"({"text":")" + std::string(80, 'x') + R"("})");
  ASSERT_TRUE(res.ok);
  EXPECT_EQ(res.message.text.size(), ToolDispatcher::kMaxTextLength);
  EXPECT_TRUE(contains(res.json, R"("truncated":true)"));

  EXPECT_FALSE(r.call("show_text", R"({"text":"   "})").ok);
  EXPECT_FALSE(r.call("show_text", "{}").ok);
}

TEST(ToolDispatcher, SanitizeText) {
  EXPECT_EQ(ToolDispatcher::sanitize_text("Hi\tthere\n"), "Hi there");
  EXPECT_EQ(ToolDispatcher::sanitize_text("\xD0\x9E\xD0\xBB\xD1\x8F"), "???");  // one '?' per letter
  EXPECT_EQ(ToolDispatcher::sanitize_text("a\x01" "b"), "a?b");
  EXPECT_EQ(ToolDispatcher::sanitize_text("\x80x"), "x");  // stray continuation byte
}

// ---- Announcements: the facts the LLM must say, computed by the engine ---------------

TEST(Announcement, MidSetWithMilestones) {
  MatchEngine e = make_engine(make_config({"Anna", "Alex"}, {"Boris", "Bea"}));
  play_to(e, 11, 10);  // total 21: switch + technical timeout
  const std::string a = ToolDispatcher::announcement(e);
  EXPECT_TRUE(contains(a, "Team 1 11, Team 2 10.")) << a;
  EXPECT_TRUE(contains(a, "Switch sides.")) << a;
  EXPECT_TRUE(contains(a, "Technical timeout.")) << a;
}

TEST(Announcement, SetPointMatchPointDeuceAndStreak) {
  MatchEngine e = make_engine(make_config({"Anna", "Alex"}, {"Boris", "Bea"}, 21, 3));
  add_points(e, Team::A, 4);
  EXPECT_TRUE(contains(ToolDispatcher::announcement(e), "Anna has won 4 points in a row on serve."));
  play_to(e, 20, 18);
  EXPECT_TRUE(contains(ToolDispatcher::announcement(e), "Set point Team 1."));
  play_to(e, 20, 20);
  EXPECT_TRUE(contains(ToolDispatcher::announcement(e), "Deuce."));
  add_points(e, Team::A, 2);  // set 1 to A
  const std::string set = ToolDispatcher::announcement(e);
  EXPECT_TRUE(contains(set, "Set 1 to Team 1, 22-20. Sets: Team 1 1, Team 2 0.")) << set;
  EXPECT_TRUE(contains(set, "Boris (Team 2) serves first in the next set.")) << set;
  add_points(e, Team::A, 20);
  EXPECT_TRUE(contains(ToolDispatcher::announcement(e), "Match point Team 1."));
  e.add_point(Team::A);
  EXPECT_EQ(ToolDispatcher::announcement(e), "Team 1 win the match, 2 sets to 0!");
}

TEST(Announcement, BestOfOneMatchWonGivesFinalScore) {
  MatchEngine e = make_engine(make_config());
  play_to(e, 15, 21);
  EXPECT_EQ(ToolDispatcher::announcement(e), "Team 2 win the match 21-15!");
}

TEST(Announcement, NoPlayerNamesUsesTeam) {
  MatchEngine e = make_engine(make_config({}, {}));
  EXPECT_TRUE(contains(ToolDispatcher::announcement(e), "Team 1 to serve."));
}

TEST(ToolDispatcher, ShowClimate) {
  Rig r;
  ToolResult res = r.call("show_climate");
  ASSERT_TRUE(res.ok);
  EXPECT_TRUE(res.show_climate);
  EXPECT_TRUE(contains(res.json, R"("climate":null)"));
  EXPECT_TRUE(contains(res.json, "The temperature sensor is not available."));

  voice::ClimateReading c;
  c.valid = true;
  c.temperature_c = 41.26;
  c.humidity_pct = 29.5;
  r.dispatcher.set_climate(c);
  res = r.call("show_climate");
  EXPECT_TRUE(contains(res.json, R"("temperature_c":41.3)")) << res.json;
  EXPECT_TRUE(contains(res.json, "inside the sealed scoreboard box"));
  EXPECT_TRUE(contains(res.json,
                       "Inside the scoreboard box it is 41 degrees Celsius and 30 percent humidity. "
                       "The air on court is cooler than that."));
  EXPECT_FALSE(res.engine_changed);
}

// ---- Settings, timeouts, address, commentary -------------------------------------------

TEST(ToolDispatcher, ChangeSettingsDuringTheMatch) {
  Rig r;
  for (int i = 0; i < 9; ++i) ASSERT_TRUE(r.call("add_point", R"({"team":"A"})").ok);
  ToolResult res = r.call("change_settings", R"({"win_points":15,"side_switch_interval":5})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_TRUE(res.engine_changed);
  EXPECT_EQ(r.engine.score(Team::A), 9);
  EXPECT_EQ(r.engine.config().win_points, 15);
  EXPECT_TRUE(contains(res.json, R"("settings":{"win_points":15,"best_of_sets":1,"side_switch_interval":5)"));
  EXPECT_TRUE(contains(res.json, "Sets to 15 points, one set. Sides switch every 5 points.")) << res.json;
  res = r.call("change_settings", R"({"side_switch_interval":0})");
  EXPECT_TRUE(contains(res.json, "No side switches.")) << res.json;
  res = r.call("change_settings", R"({"win_points":7})");  // 9-0 would be over
  EXPECT_FALSE(res.ok);
  EXPECT_TRUE(contains(res.json, "already be over")) << res.json;
  EXPECT_FALSE(r.call("change_settings", R"({"players_per_team":3})").ok);  // after the first point
  EXPECT_FALSE(r.call("change_settings", R"({"side_switch_interval":-2})").ok);
  // Once per set at a team score (the watch's "At 6"); an interval turns it off.
  res = r.call("change_settings", R"({"side_switch_at":11})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_EQ(r.engine.config().side_switch_at, 11);
  EXPECT_TRUE(contains(res.json, R"("side_switch_at":11)")) << res.json;
  EXPECT_TRUE(contains(res.json, "Sides switch once, when a team reaches 11.")) << res.json;
  EXPECT_EQ(r.engine.points_until_side_switch(), 2);  // 9-0
  res = r.call("change_settings", R"({"side_switch_interval":7})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_EQ(r.engine.config().side_switch_at, 0);
  EXPECT_TRUE(contains(res.json, "Sides switch every 7 points.")) << res.json;
  res = r.call("change_settings", R"({"side_switch_at":11})");
  ASSERT_TRUE(res.ok) << res.json;
  res = r.call("change_settings", R"({"side_switch_interval":-1})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_EQ(r.engine.config().side_switch_interval, MatchConfig::kSideSwitchAuto);
  EXPECT_EQ(r.engine.config().side_switch_at, 0);
  EXPECT_FALSE(r.call("change_settings", R"({"side_switch_interval":-2})").ok);
  EXPECT_FALSE(r.call("change_settings", R"({"side_switch_at":256})").ok);
}

TEST(ToolDispatcher, ChangeSettingsBeforeTheFirstPoint) {
  Rig r(make_config({}, {}));
  const ToolResult res =
      r.call("change_settings", R"({"players_per_team":2,"best_of_sets":3,"first_server_team":"B"})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_EQ(r.engine.config().best_of_sets, 3);
  EXPECT_EQ(r.engine.team_size(Team::B), 2);
  EXPECT_EQ(r.engine.serving_team(), Team::B);
  // A later setting keeps the first-server choice.
  ASSERT_TRUE(r.call("change_settings", R"({"win_points":15})").ok);
  EXPECT_EQ(r.engine.serving_team(), Team::B);
}

TEST(ToolDispatcher, ChangeSettingsDropsACapBelowTheNewTarget) {
  MatchConfig c = make_config();
  c.point_cap = 23;
  Rig r(c);
  ASSERT_TRUE(r.call("change_settings", R"({"win_points":25})").ok);
  EXPECT_EQ(r.engine.config().point_cap, 0);
}

TEST(ToolDispatcher, ChangeSettingsIsAtomicOnFirstServerError) {
  Rig r;
  ASSERT_TRUE(r.call("add_point", R"({"team":"A"})").ok);
  ASSERT_TRUE(r.call("add_point", R"({"team":"B"})").ok);
  const ToolResult res =
      r.call("change_settings", R"({"win_points":15,"first_server_team":"B"})");
  EXPECT_FALSE(res.ok);
  EXPECT_FALSE(res.engine_changed);
  EXPECT_EQ(r.engine.config().win_points, 21);
}

TEST(ToolDispatcher, ChangeSettingsUpdatesDecidingSetTarget) {
  Rig r(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  for (int i = 0; i < 21; ++i) ASSERT_TRUE(r.call("add_point", R"({"team":"A"})").ok);
  for (int i = 0; i < 21; ++i) ASSERT_TRUE(r.call("add_point", R"({"team":"B"})").ok);
  ASSERT_EQ(r.engine.phase(), Phase::SetOver);
  // Between set 2 and set 3 (deciding set): "play to 11" sets deciding_set_points.
  ToolResult res = r.call("change_settings", R"({"win_points":11})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_EQ(r.engine.config().deciding_set_points, 11);
  EXPECT_EQ(r.engine.set_target(2), 11);
  EXPECT_TRUE(contains(res.json, "Deciding set to 11 points.")) << res.json;
  for (int i = 0; i < 10; ++i) ASSERT_TRUE(r.call("add_point", R"({"team":"A"})").ok);
  EXPECT_FALSE(r.engine.is_match_over());
  ASSERT_TRUE(r.call("add_point", R"({"team":"A"})").ok);  // 11-0 wins set 3 and the match
  EXPECT_TRUE(r.engine.is_match_over());
}

TEST(ToolDispatcher, TeamTimeouts) {
  Rig r;
  ToolResult res = r.call("start_timeout", R"({"team":"B"})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_TRUE(res.timeout.start);
  EXPECT_TRUE(res.timeout.has_team);
  EXPECT_EQ(res.timeout.team, Team::B);
  EXPECT_EQ(res.timeout.seconds, 30u);
  EXPECT_TRUE(contains(res.json, R"("timeout":{"team":"B","seconds":30,"left":0})")) << res.json;
  EXPECT_TRUE(contains(res.json, "Timeout Team 2, 30 seconds."));
  res = r.call("start_timeout", R"({"team":"B"})");
  EXPECT_FALSE(res.ok);
  EXPECT_FALSE(res.timeout.start);
  EXPECT_TRUE(contains(res.json, "no timeouts left for Team 2")) << res.json;
  // Without a team: a countdown only, not counted.
  res = r.call("start_timeout", R"({"seconds":45})");
  ASSERT_TRUE(res.ok);
  EXPECT_FALSE(res.timeout.has_team);
  EXPECT_EQ(res.timeout.seconds, 45u);
  EXPECT_FALSE(r.call("start_timeout", R"({"seconds":5})").ok);
  res = r.call("end_timeout");
  ASSERT_TRUE(res.ok);
  EXPECT_TRUE(res.timeout.end);
  EXPECT_TRUE(contains(res.json, "Play on."));
}

TEST(ToolDispatcher, BreakTimer) {
  Rig r;
  ToolResult res = r.call("start_timer", R"({"seconds":180})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_TRUE(res.timeout.start);
  EXPECT_TRUE(res.timeout.is_break);
  EXPECT_EQ(res.timeout.seconds, 180u);
  EXPECT_TRUE(contains(res.json, "Break, 3 minutes.")) << res.json;
  EXPECT_TRUE(contains(res.json, R"("timer":{"seconds":180})")) << res.json;
  EXPECT_EQ(r.engine.timeouts_taken(Team::A) + r.engine.timeouts_taken(Team::B), 0);  // not a team timeout
  EXPECT_FALSE(r.call("start_timer").ok);                       // seconds required
  EXPECT_FALSE(r.call("start_timer", R"({"seconds":9})").ok);
  EXPECT_FALSE(r.call("start_timer", R"({"seconds":601})").ok);
  EXPECT_TRUE(r.call("start_timer", R"({"seconds":600})").ok);
  res = r.call("stop_timer");
  ASSERT_TRUE(res.ok);
  EXPECT_TRUE(res.timeout.end);
  EXPECT_TRUE(contains(res.json, "Play on."));
  EXPECT_EQ(ToolDispatcher::duration_phrase(90), "1 minute 30 seconds");
  EXPECT_EQ(ToolDispatcher::duration_phrase(45), "45 seconds");
  EXPECT_EQ(ToolDispatcher::duration_phrase(60), "1 minute");
}

TEST(ToolDispatcher, BreakTimeLeftUntilPointOrStop) {
  MatchEngine e;
  ToolDispatcher d(e);
  ASSERT_TRUE(d.call("start_timer", R"({"seconds":120})", 1000).ok);
  EXPECT_EQ(d.break_seconds_left(1000), 120u);
  EXPECT_EQ(d.break_seconds_left(31500), 90u);
  const ToolResult q = d.call("query_status", "", 31000);
  EXPECT_TRUE(contains(q.json, "Break: 1 minute 30 seconds left.")) << q.json;
  EXPECT_TRUE(contains(q.json, R"("timer_seconds_left":90)")) << q.json;
  EXPECT_EQ(d.break_seconds_left(121000), 0u);  // ran out
  ASSERT_TRUE(d.call("start_timer", R"({"seconds":120})", 200000).ok);
  ASSERT_TRUE(d.call("add_point", R"({"team":"A"})", 201000).ok);  // play resumed
  EXPECT_EQ(d.break_seconds_left(202000), 0u);
  ASSERT_TRUE(d.call("start_timer", R"({"seconds":120})", 300000).ok);
  ASSERT_TRUE(d.call("start_timeout", "", 301000).ok);  // the timeout replaces it
  EXPECT_EQ(d.break_seconds_left(302000), 0u);
  ASSERT_TRUE(d.call("start_timer", R"({"seconds":120})", 400000).ok);
  ASSERT_TRUE(d.call("stop_timer", "", 401000).ok);
  EXPECT_EQ(d.break_seconds_left(402000), 0u);
  EXPECT_TRUE(contains(d.call("query_status", "", 403000).json, R"("timer_seconds_left":0)"));
  ASSERT_TRUE(d.call("start_timer", R"({"seconds":120})", 500000).ok);
  ASSERT_TRUE(d.call("start_match", "", 501000).ok);  // a new match ends the break
  EXPECT_EQ(d.break_seconds_left(502000), 0u);
  ASSERT_TRUE(d.call("start_timer", R"({"seconds":120})", 600000).ok);
  ASSERT_TRUE(d.call("reset_match", "", 601000).ok);  // so does a reset (watch / page "new match")
  EXPECT_EQ(d.break_seconds_left(602000), 0u);
}

TEST(ToolDispatcher, ShowAddressAndCommentary) {
  Rig r;
  const ToolResult a = r.call("show_address");
  ASSERT_TRUE(a.ok);
  EXPECT_TRUE(a.show_address);
  ToolResult c = r.call("set_commentary", R"({"level":"silent"})");
  ASSERT_TRUE(c.ok) << c.json;
  EXPECT_EQ(r.policy.level(), voice::CommentaryLevel::Silent);
  EXPECT_TRUE(contains(c.json, R"("level":"silent")"));
  EXPECT_FALSE(r.call("set_commentary", R"({"level":"loud"})").ok);
  MatchEngine e;
  ToolDispatcher no_policy(e);
  EXPECT_FALSE(no_policy.call("set_commentary", R"({"level":"silent"})", 0).ok);
}

TEST(ToolDispatcher, ChangeBrightnessStepsFromTheCurrentSetting) {
  Rig r;
  r.dispatcher.set_brightness_percent(40);  // e.g. sunset value
  ToolResult res = r.call("change_brightness", R"({"step":15})");
  ASSERT_TRUE(res.ok) << res.json;
  EXPECT_EQ(res.brightness_percent, 55);
  EXPECT_TRUE(contains(res.json, R"("brightness":55)"));
  EXPECT_TRUE(contains(res.json, "Brightness 55 percent."));
  EXPECT_EQ(r.call("change_brightness", R"({"step":15})").brightness_percent, 70);  // steps on
  res = r.call("change_brightness", R"({"step":50})");
  EXPECT_EQ(res.brightness_percent, 100);
  EXPECT_TRUE(contains(res.json, "(maximum)"));
  EXPECT_EQ(r.call("change_brightness", R"({"percent":5})").brightness_percent, 5);
  EXPECT_EQ(r.call("change_brightness", R"({"step":-15})").brightness_percent, 5);  // clamped
  EXPECT_FALSE(r.call("change_brightness", "{}").ok);
  EXPECT_FALSE(r.call("change_brightness", R"({"percent":2})").ok);
  EXPECT_FALSE(r.call("change_brightness", R"({"step":"up"})").ok);
  EXPECT_EQ(r.call("query_status").brightness_percent, -1);  // other tools leave it
}

TEST(ToolDispatcher, FailedStartTimeoutPreservesRunningBreakTimer) {
  MatchEngine e;
  ToolDispatcher d(e);
  ASSERT_TRUE(d.call("start_timeout", R"({"team":"A"})", 1000).ok);  // Team A uses its 1 timeout
  ASSERT_TRUE(d.call("start_timer", R"({"seconds":120})", 2000).ok);
  EXPECT_FALSE(d.call("start_timeout", R"({"team":"A"})", 3000).ok);  // CapacityExceeded
  EXPECT_EQ(d.break_seconds_left(3000), 119u);
  EXPECT_FALSE(d.call("start_timeout", R"({"team":"C"})", 3000).ok);  // bad team
  EXPECT_EQ(d.break_seconds_left(3000), 119u);
}
