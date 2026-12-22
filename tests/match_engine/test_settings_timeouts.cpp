// SPDX-License-Identifier: MIT
//
// update_config() (settings of a running match) and team timeouts.
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

namespace {
MatchConfig with(MatchConfig c, int win_points) {
  c.win_points = win_points;
  return c;
}
}  // namespace

// ---- update_config: before the first point --------------------------------------

TEST(UpdateConfig, BeforeFirstPointAnythingChangesAndSidesStay) {
  auto e = make_engine(make_config());
  e.swap_sides();
  ASSERT_EQ(e.set_first_server(Team::B), Status::Ok);  // "right serves"
  MatchConfig c = e.config();
  c.win_points = 15;
  c.best_of_sets = 3;
  c.team_a.name = "Sharks";
  ASSERT_EQ(e.update_config(c), Status::Ok);
  EXPECT_EQ(e.config().win_points, 15);
  EXPECT_EQ(e.config().best_of_sets, 3);
  EXPECT_EQ(e.config().team_a.name, "Sharks");
  EXPECT_EQ(e.left_team(), Team::B);      // orientation kept
  EXPECT_EQ(e.serving_team(), Team::B);   // first-server choice kept
  EXPECT_EQ(e.score(Team::A), 0);
}

TEST(UpdateConfig, PlayersPerTeamBeforeFirstPoint) {
  auto e = make_engine(make_config({}, {}));
  MatchConfig c = e.config();
  c.players_per_team = 3;
  ASSERT_EQ(e.update_config(c), Status::Ok);
  EXPECT_EQ(e.team_size(Team::A), 3);
  EXPECT_EQ(e.current_server_index(), 0);
}

TEST(UpdateConfig, InvalidSettingsLeaveTheMatchUntouched) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 3);
  MatchConfig c = e.config();
  c.win_points = 0;
  std::string err;
  EXPECT_EQ(e.update_config(c, &err), Status::InvalidConfig);
  EXPECT_FALSE(err.empty());
  EXPECT_EQ(e.config().win_points, 21);
  EXPECT_EQ(e.score(Team::A), 3);
}

// ---- update_config: during the match ----------------------------------------------

TEST(UpdateConfig, NewTargetFromNowOn) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 13);
  add_points(e, Team::B, 10);
  ASSERT_EQ(e.update_config(with(e.config(), 15)), Status::Ok);
  EXPECT_EQ(e.score(Team::A), 13);
  EXPECT_EQ(e.set_target(0), 15);
  EXPECT_FALSE(e.milestones().set_point[0]);
  e.add_point(Team::A);  // 14-10: set point under the new target
  EXPECT_TRUE(e.milestones().set_point[0]);
  e.add_point(Team::A);  // 15-10
  EXPECT_TRUE(e.is_match_over());
}

TEST(UpdateConfig, SetPointFollowsTheNewTargetImmediately) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 14);
  ASSERT_FALSE(e.milestones().set_point[0]);
  ASSERT_EQ(e.update_config(with(e.config(), 15)), Status::Ok);
  EXPECT_TRUE(e.milestones().set_point[0]);
  EXPECT_TRUE(e.milestones().match_point[0]);
}

TEST(UpdateConfig, RejectsATargetTheSetIsAlreadyPast) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 12);
  add_points(e, Team::B, 3);
  std::string err;
  EXPECT_EQ(e.update_config(with(e.config(), 11), &err), Status::InvalidState);
  EXPECT_NE(err.find("already be over"), std::string::npos) << err;
  EXPECT_EQ(e.config().win_points, 21);
  // 16-15 to 15 points is still open (win by two): allowed.
  auto f = make_engine(make_config());
  add_points(f, Team::A, 15);
  add_points(f, Team::B, 15);
  f.add_point(Team::A);
  EXPECT_EQ(f.update_config(with(f.config(), 15)), Status::Ok);
  EXPECT_FALSE(f.is_match_over());
}

TEST(UpdateConfig, SideSwitchIntervalCountsTheSetTotal) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 8);  // standard 7 for 21: switched at 7
  MatchConfig c = e.config();
  c.side_switch_interval = 5;
  ASSERT_EQ(e.update_config(c), Status::Ok);
  EXPECT_EQ(e.points_until_side_switch(), 2);  // next at 10
  c.side_switch_interval = MatchConfig::kNoSideSwitches;
  ASSERT_EQ(e.update_config(c), Status::Ok);
  EXPECT_EQ(e.points_until_side_switch(), -1);
}

TEST(UpdateConfig, FixedSettingsOnlyBeforeTheFirstPoint) {
  auto e = make_engine(make_config());
  e.add_point(Team::A);
  for (auto change : {+[](MatchConfig& c) { c.players_per_team = 2; },
                      +[](MatchConfig& c) { c.team_a.name = "X"; },
                      +[](MatchConfig& c) { c.win_by_two = false; },
                      +[](MatchConfig& c) { c.first_server = Team::B; }}) {
    MatchConfig c = e.config();
    change(c);
    EXPECT_EQ(e.update_config(c), Status::InvalidState);
  }
}

TEST(UpdateConfig, BestOfSetsUntilTheFirstSetIsFinished) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 10);
  MatchConfig c = e.config();
  c.best_of_sets = 3;
  ASSERT_EQ(e.update_config(c), Status::Ok);
  add_points(e, Team::A, 11);  // set 1 won, match goes on
  EXPECT_EQ(e.phase(), Phase::SetOver);
  c.best_of_sets = 1;
  EXPECT_EQ(e.update_config(c), Status::InvalidState);
  c.best_of_sets = 3;
  c.win_points = 15;  // next sets to 15: allowed between sets
  EXPECT_EQ(e.update_config(c), Status::Ok);
  EXPECT_EQ(e.set_target(1), 15);
}

TEST(UpdateConfig, NotAfterTheMatch) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 21);
  ASSERT_TRUE(e.is_match_over());
  EXPECT_EQ(e.update_config(with(e.config(), 25)), Status::InvalidState);
}

TEST(UpdateConfig, UnchangedSettingsKeepUndo) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 3);
  ASSERT_EQ(e.update_config(e.config()), Status::Ok);
  ASSERT_TRUE(e.can_undo());
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.score(Team::A), 2);
}

TEST(UpdateConfig, FinishedSetsKeepTheirTargetInTheSummary) {
  auto cfg = make_config();
  cfg.best_of_sets = 3;
  auto e = make_engine(cfg);
  add_points(e, Team::A, 21);
  e.add_point(Team::B);  // set 2
  ASSERT_EQ(e.update_config(with(e.config(), 11)), Status::Ok);
  const std::string s = e.summary_json();
  EXPECT_NE(s.find(R"("set_number":1,"target":21)"), std::string::npos) << s;
  EXPECT_NE(s.find(R"("set_number":2,"target":11)"), std::string::npos) << s;
}

TEST(UpdateConfig, ClearsUndoHistoryAfterFirstPoint) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 12);
  add_points(e, Team::B, 10);
  e.add_point(Team::A);  // 13-10
  add_points(e, Team::B, 2);  // 13-12
  ASSERT_EQ(e.update_config(with(e.config(), 11)), Status::Ok);
  EXPECT_FALSE(e.can_undo());
  EXPECT_EQ(e.undo_last_point(), Status::NothingToUndo);
  EXPECT_EQ(e.score(Team::A), 13);
  EXPECT_EQ(e.score(Team::B), 12);
  // New points scored after the settings change remain undoable up to 13-12.
  e.add_point(Team::B);  // 13-13
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.score(Team::B), 12);
  EXPECT_EQ(e.undo_last_point(), Status::NothingToUndo);
}

// ---- Team timeouts -----------------------------------------------------------------

TEST(Timeouts, OnePerTeamPerSet) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  EXPECT_EQ(e.timeouts_left(Team::A), 1);
  ASSERT_EQ(e.take_timeout(Team::A), Status::Ok);
  EXPECT_EQ(e.timeouts_taken(Team::A), 1);
  EXPECT_EQ(e.timeouts_left(Team::A), 0);
  EXPECT_EQ(e.take_timeout(Team::A), Status::CapacityExceeded);
  EXPECT_EQ(e.take_timeout(Team::B), Status::Ok);
  add_points(e, Team::A, 21);  // set 1 over
  EXPECT_EQ(e.take_timeout(Team::A), Status::InvalidState);  // between sets
  e.add_point(Team::B);  // set 2 starts: new timeouts
  EXPECT_EQ(e.timeouts_taken(Team::A), 0);
  EXPECT_EQ(e.take_timeout(Team::A), Status::Ok);
}

TEST(Timeouts, NoLimitAndAfterTheMatch) {
  MatchConfig c = make_config();
  c.timeouts_per_set = 0;
  auto e = make_engine(c);
  for (int i = 0; i < 4; ++i) ASSERT_EQ(e.take_timeout(Team::B), Status::Ok);
  EXPECT_EQ(e.timeouts_left(Team::B), -1);
  add_points(e, Team::A, 21);
  EXPECT_EQ(e.take_timeout(Team::B), Status::InvalidState);
}

TEST(Timeouts, UndoKeepsTimeoutsTakenAfterThePoint) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  e.add_point(Team::A);
  ASSERT_EQ(e.take_timeout(Team::B), Status::Ok);
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.timeouts_taken(Team::B), 1);
  // Undo across a set boundary restores the earlier set's own count.
  ASSERT_EQ(e.take_timeout(Team::A), Status::Ok);
  add_points(e, Team::A, 21);
  e.add_point(Team::B);  // set 2
  EXPECT_EQ(e.timeouts_taken(Team::A), 0);
  ASSERT_EQ(e.undo_last_point(), Status::Ok);  // back in set 1 (set over)
  EXPECT_EQ(e.timeouts_taken(Team::A), 1);
}

TEST(Timeouts, InStatusJson) {
  auto e = make_engine(make_config());
  ASSERT_EQ(e.take_timeout(Team::B), Status::Ok);
  EXPECT_TRUE(contains(e.status_json(), R"("timeouts":{"A":0,"B":1})")) << e.status_json();
  EXPECT_TRUE(contains(e.status_json(), R"("set_target":21)"));
  EXPECT_TRUE(contains(e.to_json(), R"("timeouts_per_set":1)"));
}

TEST(Timeouts, RejectsBadLimit) {
  MatchConfig c = make_config();
  c.timeouts_per_set = 10;
  std::string err;
  EXPECT_FALSE(MatchEngine::validate_config(c, &err));
  c.timeouts_per_set = -1;
  EXPECT_FALSE(MatchEngine::validate_config(c, &err));
}

TEST(SettingsMidMatch, ZeroZeroUpdateKeepsStartingServerAndTimeouts) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  ASSERT_EQ(e.set_starting_server(Team::A, 1), Status::Ok);
  ASSERT_EQ(e.take_timeout(Team::B), Status::Ok);
  MatchConfig next = e.config();
  next.win_points = 15;
  ASSERT_EQ(e.update_config(next), Status::Ok);
  EXPECT_EQ(e.config().win_points, 15);
  EXPECT_EQ(e.current_server_name(), "A2");
  EXPECT_EQ(e.timeouts_taken(Team::B), 1);
}
