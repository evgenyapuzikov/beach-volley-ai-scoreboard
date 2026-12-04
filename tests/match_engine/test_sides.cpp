// SPDX-License-Identifier: MIT
//
// Manual side switching must only change board orientation, never scoring.
#include <gtest/gtest.h>

#include <regex>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

namespace {
// Full serialized scoring state with the orientation field masked out, so two
// engines compare equal iff everything except left/right placement matches.
std::string scoring_json(const MatchEngine& e) {
  static const std::regex side(R"("left_team":"[AB]")");
  return std::regex_replace(e.to_json(), side, R"("left_team":"?")") + e.summary_json();
}
}  // namespace

TEST(Sides, DefaultOrientationIsTeamAOnTheLeft) {
  MatchEngine e;
  EXPECT_EQ(e.left_team(), Team::A);
  EXPECT_EQ(e.right_team(), Team::B);
}

TEST(Sides, SwapMidSetLeavesScoringUntouched) {
  auto e = make_engine(make_config());
  play_to(e, 9, 5);  // 14 total: side switch due, Anna/Alex/Boris rotation in play
  ASSERT_TRUE(e.milestones().side_switch_due);
  const std::string before = scoring_json(e);
  const size_t events = e.events().size();
  const std::string server = e.current_server_name();

  e.swap_sides();

  EXPECT_EQ(e.left_team(), Team::B);
  EXPECT_EQ(e.right_team(), Team::A);
  EXPECT_EQ(scoring_json(e), before);
  EXPECT_EQ(e.events().size(), events);
  EXPECT_EQ(e.current_server_name(), server);
  EXPECT_EQ(e.score(Team::A), 9);
  EXPECT_EQ(e.score(Team::B), 5);
  EXPECT_TRUE(e.milestones().side_switch_due);  // flag belongs to the point, not the swap
}

TEST(Sides, SwapIsNotAnUndoableStep) {
  auto e = make_engine(make_config());
  e.add_point(Team::A);
  e.swap_sides();
  ASSERT_EQ(e.undo_last_point(), Status::Ok);  // undoes the point, not the swap
  EXPECT_EQ(e.score(Team::A), 0);
  EXPECT_EQ(e.left_team(), Team::B);
  EXPECT_EQ(e.undo_last_point(), Status::NothingToUndo);
}

TEST(Sides, DoubleSwapRestoresIdenticalJson) {
  auto e = make_engine(make_config());
  play_to(e, 4, 3);
  const std::string j = e.to_json();
  e.swap_sides();
  EXPECT_NE(e.to_json(), j);
  e.swap_sides();
  EXPECT_EQ(e.to_json(), j);
}

TEST(Sides, SetLeftTeamIsIdempotent) {
  auto e = make_engine(make_config());
  e.add_point(Team::B);
  const std::string before = scoring_json(e);
  e.set_left_team(Team::B);
  e.set_left_team(Team::B);  // duplicated voice command / webhook retry
  EXPECT_EQ(e.left_team(), Team::B);
  e.set_left_team(Team::A);
  EXPECT_EQ(e.left_team(), Team::A);
  EXPECT_EQ(scoring_json(e), before);
}

TEST(Sides, AllowedInAnyPhase) {
  auto e = make_engine(make_config({"A1"}, {"B1"}, 21, 3));
  add_points(e, Team::A, 21);
  ASSERT_EQ(e.phase(), Phase::SetOver);
  e.swap_sides();
  EXPECT_EQ(e.left_team(), Team::B);
  EXPECT_EQ(e.phase(), Phase::SetOver);
  add_points(e, Team::A, 21);
  ASSERT_TRUE(e.is_match_over());
  e.swap_sides();
  EXPECT_EQ(e.left_team(), Team::A);
  EXPECT_TRUE(e.is_match_over());
}

TEST(Sides, AutoSwapAtEachSideSwitch) {
  auto e = make_engine(make_config());  // 21-point set: switch every 7 points
  add_points(e, Team::A, 6);
  EXPECT_EQ(e.left_team(), Team::A);
  e.add_point(Team::B);  // 7th point
  EXPECT_TRUE(e.milestones().side_switch_due);
  EXPECT_EQ(e.left_team(), Team::B);
  EXPECT_TRUE(e.events().back().auto_swapped);
  add_points(e, Team::A, 6);
  EXPECT_EQ(e.left_team(), Team::B);  // no swap between switch points
  e.add_point(Team::A);  // 14th point
  EXPECT_EQ(e.left_team(), Team::A);
}

TEST(Sides, UndoOfSwitchPointSwapsBack) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 7);
  ASSERT_EQ(e.left_team(), Team::B);
  e.add_point(Team::A);  // 8th point: no swap
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.left_team(), Team::B);
  ASSERT_EQ(e.undo_last_point(), Status::Ok);  // undo the switch point itself
  EXPECT_EQ(e.left_team(), Team::A);
  e.add_point(Team::A);  // replay it: swaps again
  EXPECT_EQ(e.left_team(), Team::B);
}

TEST(Sides, ManualSwapAfterAutoSwapIsKeptByUndo) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 7);  // auto: left B
  e.swap_sides();             // players went back to where they were: left A
  e.undo_last_point();        // reverts only the auto swap
  EXPECT_EQ(e.left_team(), Team::B);
}

TEST(Sides, AutoSwapCanBeDisabled) {
  auto c = make_config();
  c.auto_swap_sides = false;
  auto e = make_engine(c);
  add_points(e, Team::A, 14);
  EXPECT_EQ(e.left_team(), Team::A);
  EXPECT_FALSE(e.events()[6].auto_swapped);
  EXPECT_TRUE(contains(e.to_json(), R"("auto_swap_sides":false)"));
}

TEST(Sides, DecidingSetSwapsEveryFivePoints) {
  auto e = make_engine(make_config({"A1"}, {"B1"}, 21, 3));
  add_points(e, Team::A, 21);  // set 1: switches at 7 and 14 -> back to A
  ASSERT_EQ(e.left_team(), Team::A);
  add_points(e, Team::B, 21);  // set 2: 7, 14 -> A again (21 wins the set: no switch)
  ASSERT_EQ(e.left_team(), Team::A);
  add_points(e, Team::A, 5);  // deciding set to 15: switch at 5
  EXPECT_EQ(e.left_team(), Team::B);
}

TEST(Sides, ReportedInStatusAndStateJson) {
  auto e = make_engine(make_config());
  EXPECT_TRUE(contains(e.status_json(), R"("left_team":"A")"));
  e.set_left_team(Team::B);
  const std::string s = e.status_json();
  ASSERT_TRUE(JsonValidator::valid(s)) << s;
  EXPECT_TRUE(contains(s, R"("left_team":"B")"));
  EXPECT_TRUE(contains(e.to_json(), R"("left_team":"B")"));
}

// ---- One switch at a team score (tournament games) ------------------------------

TEST(SideSwitchAt, OnceWhenATeamFirstReachesTheScore) {
  MatchConfig c = make_config({"Anna", "Alex"}, {"Boris", "Bea"}, 11, 1);
  c.win_by_two = false;
  c.side_switch_at = 6;
  auto e = make_engine(c);
  EXPECT_EQ(e.side_switch_interval(0), 0);
  EXPECT_EQ(e.points_until_side_switch(), 6);
  const Team left = e.left_team();
  add_points(e, Team::A, 5);
  add_points(e, Team::B, 5);
  EXPECT_FALSE(e.milestones().side_switch_due);
  EXPECT_EQ(e.points_until_side_switch(), 1);
  e.add_point(Team::B);  // 5-6: B is the first to 6
  EXPECT_TRUE(e.milestones().side_switch_due);
  EXPECT_NE(e.left_team(), left);  // auto swap
  EXPECT_EQ(e.points_until_side_switch(), -1);
  e.add_point(Team::A);  // 6-6: A reaches 6 too, no second switch
  EXPECT_FALSE(e.milestones().side_switch_due);
  add_points(e, Team::A, 4);  // 10-6
  EXPECT_FALSE(e.milestones().side_switch_due);
  // Undo back over the switch point swaps the board back.
  for (int i = 0; i < 5; ++i) ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_TRUE(e.milestones().side_switch_due);
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.left_team(), left);
  EXPECT_FALSE(e.milestones().side_switch_due);
}

TEST(SideSwitchAt, NoWinByTwoFirstToElevenWins) {
  MatchConfig c = make_config({"Anna", "Alex"}, {"Boris", "Bea"}, 11, 1);
  c.win_by_two = false;
  c.side_switch_at = 6;
  auto e = make_engine(c);
  add_points(e, Team::A, 10);
  add_points(e, Team::B, 10);
  EXPECT_TRUE(e.milestones().match_point[0]);  // 10:10, the next point wins
  EXPECT_TRUE(e.milestones().match_point[1]);
  e.add_point(Team::B);
  EXPECT_EQ(e.phase(), Phase::MatchOver);
  EXPECT_EQ(e.match_winner(), Team::B);
}

TEST(SideSwitchAt, ValidatedAndInTheConfigJson) {
  MatchConfig c = make_config();
  c.side_switch_at = 256;
  MatchEngine e;
  EXPECT_EQ(e.start_match(c, 0), Status::InvalidConfig);
  c.side_switch_at = 8;
  ASSERT_EQ(e.start_match(c, 0), Status::Ok);
  EXPECT_NE(e.to_json().find(R"("side_switch_at":8)"), std::string::npos);
}

TEST(Sides, PointsUntilSwitchBetweenSetsUsesNextSet) {
  MatchConfig c = make_config({"A1"}, {"B1"}, 21, 3);
  c.side_switch_at = 6;
  auto e = make_engine(c);
  add_points(e, Team::A, 21);
  ASSERT_EQ(e.phase(), Phase::SetOver);
  EXPECT_EQ(e.points_until_side_switch(), 6);

  auto d = make_engine(make_config({"A1"}, {"B1"}, 21, 3));
  add_points(d, Team::A, 21);
  add_points(d, Team::B, 21);
  ASSERT_EQ(d.phase(), Phase::SetOver);
  EXPECT_EQ(d.points_until_side_switch(), 5);  // deciding set is to 15 -> interval 5
}
