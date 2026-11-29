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
  ToolDispatcher dispatcher{engine};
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
  EXPECT_EQ(res.clips, (Clips{"new_match", "n0", "all"}));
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
