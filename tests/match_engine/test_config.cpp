// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

namespace {
void expect_invalid(const MatchConfig& c) {
  std::string err;
  EXPECT_FALSE(MatchEngine::validate_config(c, &err));
  EXPECT_FALSE(err.empty());
  MatchEngine e;
  EXPECT_EQ(e.start_match(c, 0, &err), Status::InvalidConfig);
}
}  // namespace

TEST(Config, DefaultsAreValid) {
  std::string err;
  EXPECT_TRUE(MatchEngine::validate_config(MatchConfig{}, &err));
  EXPECT_TRUE(err.empty());
}

TEST(Config, RejectsBadWinPoints) {
  auto c = make_config();
  c.win_points = 0;
  expect_invalid(c);
  c.win_points = 300;
  expect_invalid(c);
}

TEST(Config, RejectsEvenOrTooManySets) {
  auto c = make_config();
  c.best_of_sets = 2;
  expect_invalid(c);
  c.best_of_sets = 7;
  expect_invalid(c);
  c.best_of_sets = 0;
  expect_invalid(c);
}

TEST(Config, RejectsBadDecidingSetPointsOnlyWhenUsed) {
  auto c = make_config();
  c.deciding_set_points = 0;
  std::string err;
  EXPECT_TRUE(MatchEngine::validate_config(c, &err));  // best of 1: unused
  c.best_of_sets = 3;
  expect_invalid(c);
}

TEST(Config, RejectsEmptyTeamNameAndHugeRoster) {
  auto c = make_config();
  c.team_b.name.clear();
  expect_invalid(c);
  c = make_config();
  c.team_a.players.assign(9, "P");
  expect_invalid(c);
}

TEST(Config, RejectsNegativeIntervalsAndTimeout) {
  auto c = make_config();
  c.side_switch_interval = -1;
  expect_invalid(c);
  c = make_config();
  c.technical_timeout_at = 0;
  expect_invalid(c);
}

TEST(Config, FailedStartLeavesCurrentMatchUntouched) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 3);
  auto bad = make_config();
  bad.best_of_sets = 4;
  EXPECT_EQ(e.start_match(bad), Status::InvalidConfig);
  EXPECT_EQ(e.score(Team::A), 3);
  EXPECT_EQ(e.config().best_of_sets, 1);
}

TEST(Config, FirstServerTeamB) {
  auto c = make_config();
  c.first_server = Team::B;
  auto e = make_engine(c);
  EXPECT_EQ(e.serving_team(), Team::B);
  EXPECT_EQ(e.current_server_name(), "Boris");
  e.add_point(Team::B);
  EXPECT_FALSE(e.milestones().side_out);
}

TEST(Config, FourVsFourRoster) {
  auto e = make_engine(make_config({"a1", "a2", "a3", "a4"}, {"b1", "b2", "b3", "b4"}));
  EXPECT_EQ(e.config().team_a.players.size(), 4u);
  Team next = Team::B;
  std::string last;
  for (int i = 0; i < 8; ++i) {
    e.add_point(next);
    last = e.current_server_name();
    next = other(next);
  }
  EXPECT_EQ(last, "a1");  // A cycled a2,a3,a4,a1
}

TEST(Config, StartMatchResetsEverything) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 10);
  ASSERT_EQ(e.start_match(make_config({"X"}, {"Y"}, 15, 3), 500), Status::Ok);
  EXPECT_EQ(e.score(Team::A), 0);
  EXPECT_EQ(e.config().win_points, 15);
  EXPECT_EQ(e.current_server_name(), "X");
  EXPECT_FALSE(e.can_undo());
  EXPECT_EQ(e.start_ms(), 500u);
}
