// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <fstream>
#include <set>
#include <sstream>
#include <string>
#include <vector>

#include "match_engine/helpers.hpp"
#include "match_engine/json_reader.hpp"
#include "voice_core/local_commands.hpp"
#include "voice_core/tool_dispatcher.hpp"

using namespace beachref;
using namespace beachref::test;
using namespace beachref::voice;
using Kind = CommandRouter::Result::Kind;
using Clips = std::vector<std::string>;

namespace {

std::string read_file(const std::string& name) {
  std::ifstream f(std::string(BEACHREF_PROMPTS_DIR) + "/" + name, std::ios::binary);
  std::stringstream ss;
  ss << f.rdbuf();
  return ss.str();
}

CommandSet real_commands() {
  CommandSet set;
  std::string err;
  EXPECT_TRUE(CommandSet::parse(read_file("commands.json"), &set, &err)) << err;
  return set;
}

std::string parse_error(const std::string& commands_array) {
  CommandSet set;
  std::string err;
  EXPECT_FALSE(CommandSet::parse(R"({"commands":)" + commands_array + "}", &set, &err));
  return err;
}

struct Rig {
  MatchEngine engine;
  CommentaryPolicy policy;
  ToolDispatcher dispatcher{engine, &policy};
  CommandSet set = real_commands();
  CommandRouter router{set, engine, dispatcher};
  uint64_t now = 1000;
  std::vector<std::string> calls;

  explicit Rig(const MatchConfig& c = make_config()) { engine.start_match(c, 0); }
  CommandRouter::Result say(const std::string& id, double conf = 0.95) {
    now += 1000;
    return router.handle(id, conf, now, [this](const std::string& tool, const std::string& args) {
      calls.push_back(tool + " " + args);
      return dispatcher.call(tool, args, now);
    });
  }
};

}  // namespace

// ---- commands.json ---------------------------------------------------------------------

TEST(LocalCommands, RealFileIsValidForMultiNet) {
  const CommandSet set = real_commands();
  EXPECT_GE(set.commands().size(), 10u);
  EXPECT_LE(set.phrase_count(), CommandSet::kMaxPhrases);
  EXPECT_DOUBLE_EQ(set.min_confidence(), 0.7);
  EXPECT_EQ(set.confirm_ms(), 8000u);
  ASSERT_NE(set.find("point_left"), nullptr);
  EXPECT_EQ(set.find("point_left")->args_json, R"({"team":"left"})");
  EXPECT_TRUE(set.find("new_match")->confirm);
  EXPECT_EQ(set.find("confirm")->control, "confirm");
}

TEST(LocalCommands, ValidationErrors) {
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["point left"],"tool":"add_point"}])").find("upper-case"),
            std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["TEAM 1"],"tool":"add_point"}])").find("upper-case"),
            std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["TWO  SPACES"],"tool":"add_point"}])").find("upper-case"),
            std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["UNDO"],"tool":"undo_last_point"},)"
                        R"({"id":"b","phrases":["UNDO"],"tool":"undo_last_point"}])").find("used twice"),
            std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["X"],"tool":"fly"}])").find("unknown tool"), std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["X"],"tool":"add_point","args":{"team":"up"}}])").find("left, right"),
            std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["X"],"tool":"reset_match","confirm":true}])").find("confirm and a cancel"),
            std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["X"],"tool":"query_status"},{"id":"a","phrases":["Y"],"tool":"query_status"}])")
                .find("duplicate"),
            std::string::npos);
}

// ---- spoken reply ------------------------------------------------------------------------

TEST(SpokenReply, Numbers) {
  EXPECT_EQ(SpokenReply::number(0), Clips{"n0"});
  EXPECT_EQ(SpokenReply::number(14), Clips{"n14"});
  EXPECT_EQ(SpokenReply::number(20), Clips{"n20"});
  EXPECT_EQ(SpokenReply::number(21), (Clips{"n20", "n1"}));
  EXPECT_EQ(SpokenReply::number(100), (Clips{"n1", "hundred"}));
  EXPECT_EQ(SpokenReply::number(105), (Clips{"n1", "hundred", "n5"}));
  EXPECT_EQ(SpokenReply::number(-3), (Clips{"minus", "n3"}));
}

TEST(SpokenReply, EveryClipExistsInClipsJson) {
  json::JsonValue root;
  std::string err;
  ASSERT_TRUE(json::parse_json(read_file("clips.json"), &root, &err)) << err;
  const json::JsonValue* clips = root.get("clips");
  ASSERT_NE(clips, nullptr);
  for (const std::string& id : SpokenReply::vocabulary(255))
    EXPECT_NE(clips->get(id.c_str()), nullptr) << "clips.json has no \"" << id << "\"";
}

TEST(SpokenReply, ServerScoreFirst) {
  MatchEngine e = make_engine(make_config());  // A serves
  EXPECT_EQ(SpokenReply::score(e), (Clips{"n0", "all"}));
  add_points(e, Team::B, 3);  // B serves now: 3-0 from B's side
  EXPECT_EQ(SpokenReply::score(e), (Clips{"n3", "n0"}));
  add_points(e, Team::A, 1);  // side-out: A serves, A 1 B 3
  EXPECT_EQ(SpokenReply::score(e), (Clips{"n1", "n3"}));
}

TEST(SpokenReply, SwitchSidesSetPointAndMatchOver) {
  MatchEngine e = make_engine(make_config());
  add_points(e, Team::A, 7);
  EXPECT_EQ(SpokenReply::score(e), (Clips{"n7", "n0", "switch_sides"}));
  add_points(e, Team::A, 13);  // 20-0
  EXPECT_EQ(SpokenReply::score(e), (Clips{"n20", "n0", "match_point"}));
  e.add_point(Team::A);
  EXPECT_EQ(SpokenReply::score(e), (Clips{"match_over", "n20", "n1", "n0"}));
}

TEST(SpokenReply, Climate) {
  ClimateReading c;
  EXPECT_EQ(SpokenReply::climate(c), Clips{"no_sensor"});
  c.valid = true;
  c.temperature_c = 41.4;
  c.humidity_pct = 29.6;
  EXPECT_EQ(SpokenReply::climate(c), (Clips{"inside_box", "n40", "n1", "degrees", "n30", "percent"}));
}

// ---- router --------------------------------------------------------------------------------

TEST(CommandRouter, PointLeftAndRightFollowTheBoardSides) {
  Rig r;
  ASSERT_EQ(r.engine.left_team(), Team::A);
  auto res = r.say("point_left");
  EXPECT_EQ(res.kind, Kind::Executed);
  EXPECT_EQ(res.args_json, R"({"team":"A"})");
  EXPECT_EQ(res.clips, (Clips{"n1", "n0"}));
  r.say("switch_sides");
  ASSERT_EQ(r.engine.left_team(), Team::B);
  res = r.say("point_left");  // B is on the left now
  EXPECT_EQ(res.args_json, R"({"team":"B"})");
  EXPECT_EQ(r.engine.score(Team::B), 1);
  EXPECT_EQ(res.clips, (Clips{"n1", "all"}));  // B serves after the side-out
}

TEST(CommandRouter, AceUndoScoreAndSwitch) {
  Rig r;
  auto res = r.say("ace_right");
  EXPECT_EQ(res.args_json, R"({"team":"B","reason":"ace"})");
  EXPECT_EQ(res.clips, (Clips{"ace", "n1", "n0"}));
  res = r.say("undo");
  EXPECT_EQ(res.clips, (Clips{"undo", "n0", "all"}));
  EXPECT_EQ(r.say("score").clips, (Clips{"n0", "all"}));
  EXPECT_EQ(r.say("switch_sides").clips, Clips{"sides_switched"});
}

TEST(CommandRouter, RejectsUnknownAndUnsure) {
  Rig r;
  auto res = r.say("point_left", 0.5);
  EXPECT_EQ(res.kind, Kind::Rejected);
  EXPECT_EQ(res.clips, Clips{"say_again"});
  EXPECT_EQ(r.say("fly_away").kind, Kind::Rejected);
  EXPECT_TRUE(r.calls.empty());
}

TEST(CommandRouter, FailedToolSaysNotPossible) {
  Rig r;
  const auto res = r.say("undo");  // nothing to undo
  EXPECT_EQ(res.kind, Kind::Failed);
  EXPECT_EQ(res.clips, Clips{"not_possible"});
}

TEST(CommandRouter, NewMatchNeedsConfirm) {
  Rig r;
  r.say("point_left");
  auto res = r.say("new_match");
  EXPECT_EQ(res.kind, Kind::AskConfirm);
  EXPECT_EQ(res.clips, Clips{"say_confirm"});
  EXPECT_EQ(r.engine.score(Team::A), 1);  // nothing happened yet
  res = r.say("confirm");
  EXPECT_EQ(res.kind, Kind::Executed);
  EXPECT_EQ(res.tool, "reset_match");
  EXPECT_EQ(r.engine.score(Team::A), 0);
  EXPECT_EQ(res.clips, (Clips{"new_match", "n0", "all", "who_serves_first"}));
}

TEST(CommandRouter, ConfirmCancelAndTimeout) {
  Rig r;
  r.say("point_left");
  r.say("new_match");
  EXPECT_EQ(r.say("cancel").kind, Kind::Cancelled);
  EXPECT_EQ(r.say("confirm").clips, Clips{"say_again"});  // nothing left to confirm
  EXPECT_EQ(r.engine.score(Team::A), 1);

  r.say("new_match");
  r.now += 8000;  // confirm window (8 s) passes
  EXPECT_EQ(r.say("confirm").clips, Clips{"say_again"});
  EXPECT_EQ(r.engine.score(Team::A), 1);

  r.say("new_match");
  r.say("point_right");  // anything else drops the pending confirmation
  EXPECT_EQ(r.say("confirm").clips, Clips{"say_again"});
  EXPECT_EQ(r.engine.score(Team::B), 1);
}

TEST(CommandRouter, Temperature) {
  Rig r;
  EXPECT_EQ(r.say("temperature").clips, Clips{"no_sensor"});
  ClimateReading c;
  c.valid = true;
  c.temperature_c = 38;
  c.humidity_pct = 45;
  r.dispatcher.set_climate(c);
  EXPECT_EQ(r.say("temperature").clips, (Clips{"inside_box", "n30", "n8", "degrees", "n40", "n5", "percent"}));
}

// ---- Settings, timeouts, queries, repeat ------------------------------------------------

TEST(CommandRouter, SettingsCommands) {
  Rig r;
  for (int i = 0; i < 4; ++i) r.say("point_left");
  auto res = r.say("play_to_15");
  ASSERT_EQ(res.kind, Kind::Executed) << res.tool_json;
  EXPECT_EQ(res.clips, (Clips{"playing_to", "n15"}));
  EXPECT_EQ(r.engine.config().win_points, 15);
  EXPECT_EQ(r.engine.score(Team::A), 4);
  EXPECT_EQ(r.say("switch_every_5").clips, (Clips{"switch_every", "n5", "points"}));
  EXPECT_EQ(r.engine.config().side_switch_interval, 5);
  EXPECT_EQ(r.say("no_switches").clips, Clips{"no_switches"});
  EXPECT_EQ(r.say("switch_at_6").clips, (Clips{"switch_at", "n6"}));
  EXPECT_EQ(r.engine.config().side_switch_at, 6);
  EXPECT_EQ(r.say("switch_every_5").clips, (Clips{"switch_every", "n5", "points"}));
  EXPECT_EQ(r.engine.config().side_switch_at, 0);  // an interval replaces it
  EXPECT_EQ(r.say("best_of_three").clips, (Clips{"best_of", "n3"}));
  // After the first point: team size and first server are fixed.
  EXPECT_EQ(r.say("two_on_two").kind, Kind::Failed);
  EXPECT_EQ(r.say("left_serves").clips, Clips{"not_possible"});
}

TEST(CommandRouter, SetupBeforeTheFirstPointUsesBoardSides) {
  Rig r(make_config({}, {}));
  r.engine.swap_sides();  // B on the left
  EXPECT_EQ(r.say("three_on_three").clips, (Clips{"n3", "on", "n3"}));
  EXPECT_EQ(r.engine.team_size(Team::A), 3);
  auto res = r.say("left_serves");
  ASSERT_EQ(res.kind, Kind::Executed) << res.tool_json;
  EXPECT_EQ(res.args_json, R"({"first_server_team":"B"})");
  EXPECT_EQ(res.clips, (Clips{"left", "serves"}));
  EXPECT_EQ(r.engine.serving_team(), Team::B);
  EXPECT_EQ(r.say("one_set").clips, Clips{"one_set"});
}

TEST(CommandRouter, TimeoutsAreCountedPerSide) {
  Rig r;
  auto res = r.say("timeout_right");  // B is on the right
  ASSERT_EQ(res.kind, Kind::Executed) << res.tool_json;
  EXPECT_EQ(res.args_json, R"({"team":"B"})");
  EXPECT_EQ(res.clips, (Clips{"team_timeout", "right", "n30", "seconds"}));
  EXPECT_EQ(r.engine.timeouts_taken(Team::B), 1);
  res = r.say("timeout_right");
  EXPECT_EQ(res.kind, Kind::Failed);
  EXPECT_EQ(res.clips, Clips{"no_timeouts"});
  EXPECT_EQ(r.say("timeout").clips, (Clips{"team_timeout", "n30", "seconds"}));
  EXPECT_EQ(r.say("end_timeout").clips, Clips{"play_on"});
}

TEST(CommandRouter, WhoServesSetsTimeAndRepeat) {
  Rig r(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  r.say("point_right");  // side-out: B (right) serves, player 1
  EXPECT_EQ(r.say("who_serves").clips, (Clips{"right", "serves", "player", "n1"}));
  EXPECT_EQ(r.say("set_score").clips, (Clips{"sets", "left", "n0", "right", "n0"}));
  // The engine's clock started at 0; the rig's clock is at a few seconds.
  EXPECT_EQ(r.say("match_time").clips, (Clips{"n0", "minutes"}));
  r.now = 61000;
  EXPECT_EQ(r.say("match_time").clips, (Clips{"n1", "minute"}));
  EXPECT_EQ(r.say("repeat").clips, (Clips{"n1", "minute"}));
  EXPECT_EQ(r.calls.size(), 5u);  // repeat runs no tool
  r.engine.add_point(Team::A);    // from a watch: the old reply is out of date
  EXPECT_EQ(r.say("repeat").clips, SpokenReply::score(r.engine));
}

TEST(CommandRouter, BreakTimer) {
  Rig r;
  EXPECT_EQ(r.say("timer_left").clips, Clips{"no_timer"});
  auto res = r.say("timer_3m");
  ASSERT_EQ(res.kind, Kind::Executed) << res.tool_json;
  EXPECT_EQ(res.tool, "start_timer");
  EXPECT_EQ(res.args_json, R"({"seconds":180})");
  EXPECT_EQ(res.clips, (Clips{"break_timer", "n3", "minutes"}));
  EXPECT_EQ(r.say("timer_1m").clips, (Clips{"break_timer", "n1", "minute"}));
  EXPECT_EQ(r.say("timer_30s").clips, (Clips{"break_timer", "n30", "seconds"}));
  EXPECT_EQ(r.say("timer_90s").clips, (Clips{"break_timer", "n1", "minute", "n30", "seconds"}));
  r.now += 28000;  // +1 s per command: 61 s of the 90 s break left
  EXPECT_EQ(r.say("timer_left").clips, (Clips{"break_timer", "n1", "minute", "n1", "second"}));
  EXPECT_EQ(r.say("stop_timer").clips, Clips{"timer_stopped"});
  EXPECT_EQ(r.say("timer_left").clips, Clips{"no_timer"});
  EXPECT_EQ(r.say("timer_10m").args_json, R"({"seconds":600})");
}

TEST(SpokenReply, Duration) {
  EXPECT_EQ(SpokenReply::duration(0), (Clips{"n0", "seconds"}));
  EXPECT_EQ(SpokenReply::duration(1), (Clips{"n1", "second"}));
  EXPECT_EQ(SpokenReply::duration(150), (Clips{"n2", "minutes", "n30", "seconds"}));
  EXPECT_EQ(SpokenReply::duration(600), (Clips{"n10", "minutes"}));
}

TEST(CommandRouter, AfterASetItAsksWhoServesAndTheAnswerStartsTheNextSet) {
  Rig r(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  add_points(r.engine, Team::A, 20);
  const Team left = r.engine.left_team();
  auto res = r.say(left == Team::A ? "point_left" : "point_right");  // set point converted
  ASSERT_EQ(res.kind, Kind::Executed) << res.tool_json;
  ASSERT_FALSE(res.clips.empty());
  EXPECT_EQ(res.clips.back(), "who_serves_first");
  const Team right = r.engine.right_team();
  res = r.say("right_serves");
  ASSERT_EQ(res.kind, Kind::Executed) << res.tool_json;
  EXPECT_EQ(r.engine.current_set(), 1);  // set 2 started at 0-0
  EXPECT_EQ(r.engine.score(Team::A), 0);
  EXPECT_EQ(r.engine.serving_team(), right);
}

TEST(CommandRouter, RepeatWithNothingSaidGivesTheScore) {
  Rig r;
  EXPECT_EQ(r.say("repeat").clips, (Clips{"n0", "all"}));
}

TEST(CommandRouter, CommentaryLevels) {
  Rig r;
  EXPECT_EQ(r.say("quiet").clips, Clips{"quiet_mode"});
  EXPECT_EQ(r.policy.level(), CommentaryLevel::Silent);
  EXPECT_EQ(r.say("trash_talk").clips, Clips{"trash_talk_on"});
  EXPECT_EQ(r.say("talk_more").clips, Clips{"talk_more"});
  EXPECT_EQ(r.policy.level(), CommentaryLevel::Helpful);
  EXPECT_EQ(r.say("show_address").clips, Clips{"address_shown"});
}

TEST(LocalCommands, SayAndRepeatValidation) {
  EXPECT_NE(parse_error(R"([{"id":"x","phrases":["X"],"tool":"query_status","say":"weather"}])").find("say"),
            std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"x","phrases":["X"],"tool":"undo_last_point","say":"time"}])").find("only for"),
            std::string::npos);
}

TEST(CommandRouter, BrighterAndDimmer) {
  Rig r;
  r.dispatcher.set_brightness_percent(70);
  auto res = r.say("brighter");
  ASSERT_EQ(res.kind, Kind::Executed) << res.tool_json;
  EXPECT_EQ(res.clips, (Clips{"brightness", "n80", "n5", "percent_plain"}));
  EXPECT_EQ(r.say("dimmer").clips, (Clips{"brightness", "n70", "percent_plain"}));
}

// ---- Tournament (docs/tournament.md): replies with player numbers ------------------------

namespace {
const char* kWaiting =
    R"({"ok":true,"tool":"next_game","tournament":{"phase":"playing","total":15,"played":1,)"
    R"("pairing":{"game":2,"left":[5,2],"right":[1,3],"server":5,"sits":4},)"
    R"("standings":[{"player":3,"wins":1,"place":1},{"player":4,"wins":1,"place":1},{"player":5,"wins":0,"place":3}]}})";
}  // namespace

TEST(SpokenReply, TournamentPairingGameSitsAndLeaders) {
  EXPECT_EQ(SpokenReply::tournament(kWaiting, "pairing"),
            (Clips{"game", "n2", "player", "n5", "with", "player", "n2", "on_the_left", "player", "n1", "with",
                   "player", "n3", "on_the_right", "player", "n5", "serves", "player", "n4", "sits_out"}));
  EXPECT_EQ(SpokenReply::tournament(kWaiting, "game"), (Clips{"game", "n2", "of", "n15"}));  // playing: no pairing
  EXPECT_EQ(SpokenReply::tournament(kWaiting, "sits"), (Clips{"player", "n4", "sits_out"}));
  EXPECT_EQ(SpokenReply::tournament(kWaiting, "standings"),
            (Clips{"player", "n3", "and", "player", "n4", "lead_with", "n1", "win"}));
  EXPECT_EQ(SpokenReply::tournament(R"({"ok":true,"tournament":{"phase":"waiting","played":0,"standings":[]}})",
                                    "standings"),
            Clips{"no_results"});
  EXPECT_EQ(SpokenReply::tournament(
                R"({"ok":true,"tournament":{"phase":"finished","played":3,"pairing":null,"standings":[)"
                R"({"player":2,"wins":3,"place":1},{"player":1,"wins":0,"place":2}]}})",
                "standings"),
            (Clips{"tournament_over", "place_1", "player", "n2", "n3", "wins", "place_2", "player", "n1", "n0",
                   "wins"}));
  EXPECT_EQ(SpokenReply::tournament(R"({"ok":true,"tournament":{"phase":"finished"}})", "sits"),
            Clips{"tournament_over"});
  EXPECT_EQ(SpokenReply::tournament("nonsense", "sits"), Clips{"not_possible"});
}

TEST(CommandSet, TournamentCommandsAndSayValues) {
  CommandSet set;
  std::string err;
  ASSERT_TRUE(CommandSet::parse(R"({"commands":[{"id":"a","phrases":["NEXT GAME"],"tool":"next_game"},)"
                                R"({"id":"b","phrases":["STANDINGS"],"tool":"tournament_status"},)"
                                R"({"id":"c","phrases":["WHO SITS OUT"],"tool":"tournament_status","say":"sits"}]})",
                                &set, &err))
      << err;
  EXPECT_EQ(set.find("b")->say, "standings");  // the default for tournament_status
  EXPECT_EQ(set.find("c")->say, "sits");
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["X"],"tool":"tournament_status","say":"score"}])").find("standings"),
            std::string::npos);
  EXPECT_NE(parse_error(R"([{"id":"a","phrases":["X"],"tool":"query_status","say":"sits"}])").find("score"),
            std::string::npos);
}

TEST(LocalCommands, ArgsMatchToolsJsonSchema) {
  json::JsonValue tools_root;
  std::string err;
  ASSERT_TRUE(json::parse_json(read_file("tools.json"), &tools_root, &err)) << err;
  const json::JsonValue* tools = tools_root.get("tools");
  ASSERT_NE(tools, nullptr);
  const CommandSet set = real_commands();
  for (const LocalCommand& cmd : set.commands()) {
    if (cmd.control.size() || cmd.args_json.empty()) continue;
    json::JsonValue args;
    ASSERT_TRUE(json::parse_json(cmd.args_json, &args, &err)) << cmd.id << ": " << err;
    const json::JsonValue* schema = nullptr;
    for (const json::JsonValue& t : tools->items) {
      const json::JsonValue* nm = t.get("name");
      if (nm && nm->text == cmd.tool) schema = &t;
    }
    ASSERT_NE(schema, nullptr) << cmd.id << " -> " << cmd.tool;
    const json::JsonValue* props = schema->get("parameters")->get("properties");
    ASSERT_NE(props, nullptr);
    for (const std::string& k : args.keys)
      EXPECT_NE(props->get(k.c_str()), nullptr) << cmd.id << " uses undeclared arg \"" << k << "\" for " << cmd.tool;
  }
}
