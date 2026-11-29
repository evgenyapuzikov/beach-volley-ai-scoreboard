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

TEST(Sides, ReportedInStatusAndStateJson) {
  auto e = make_engine(make_config());
  EXPECT_TRUE(contains(e.status_json(), R"("left_team":"A")"));
  e.set_left_team(Team::B);
  const std::string s = e.status_json();
  ASSERT_TRUE(JsonValidator::valid(s)) << s;
  EXPECT_TRUE(contains(s, R"("left_team":"B")"));
  EXPECT_TRUE(contains(e.to_json(), R"("left_team":"B")"));
}
