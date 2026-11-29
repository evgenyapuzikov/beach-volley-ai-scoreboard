// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

namespace {
MatchConfig capped(int win_points = 21, int cap = 23) {
  auto c = make_config();
  c.win_points = win_points;
  c.point_cap = cap;
  return c;
}
}  // namespace

TEST(PointCap, ValidatesAgainstTarget) {
  std::string err;
  EXPECT_TRUE(MatchEngine::validate_config(capped(21, 0), &err));
  EXPECT_TRUE(MatchEngine::validate_config(capped(21, 22), &err));
  EXPECT_FALSE(MatchEngine::validate_config(capped(21, 21), &err));
  EXPECT_FALSE(MatchEngine::validate_config(capped(21, 20), &err));
  EXPECT_FALSE(MatchEngine::validate_config(capped(21, 256), &err));
  EXPECT_FALSE(MatchEngine::validate_config(capped(21, -1), &err));
  EXPECT_FALSE(err.empty());
}

TEST(PointCap, DecidingCapValidatedOnlyWhenThereIsADecider) {
  auto c = make_config();
  c.deciding_set_point_cap = 10;  // < 15, but best of 1 has no decider
  std::string err;
  EXPECT_TRUE(MatchEngine::validate_config(c, &err));
  c.best_of_sets = 3;
  EXPECT_FALSE(MatchEngine::validate_config(c, &err));
  c.deciding_set_point_cap = 17;
  EXPECT_TRUE(MatchEngine::validate_config(c, &err));
}

TEST(PointCap, TwoPointLeadStillWinsBeforeCap) {
  auto e = make_engine(capped());
  play_to(e, 20, 20);
  add_points(e, Team::A, 2);  // 22-20
  EXPECT_TRUE(e.is_match_over());
  EXPECT_EQ(e.match_winner(), Team::A);
}

TEST(PointCap, FirstToCapWinsWithOnePointLead) {
  auto e = make_engine(capped());
  play_to(e, 22, 22);
  EXPECT_EQ(e.phase(), Phase::InProgress);
  e.add_point(Team::B);  // 22-23
  EXPECT_TRUE(e.is_match_over());
  EXPECT_EQ(e.match_winner(), Team::B);
  EXPECT_EQ(e.state().sets[0].score[0], 22);
  EXPECT_EQ(e.state().sets[0].score[1], 23);
  EXPECT_TRUE(e.milestones().match_won);
}

TEST(PointCap, WithoutCapSameScoreContinues) {
  auto e = make_engine(make_config());
  play_to(e, 22, 22);
  e.add_point(Team::B);  // 22-23, uncapped: needs 2-point lead
  EXPECT_EQ(e.phase(), Phase::InProgress);
}

TEST(PointCap, MilestonesNearCap) {
  auto e = make_engine(capped());
  play_to(e, 21, 21);
  EXPECT_TRUE(e.milestones().deuce);          // next point can't end it
  EXPECT_FALSE(e.milestones().set_point[0]);
  EXPECT_FALSE(e.milestones().set_point[1]);

  e.add_point(Team::A);  // 22-21: A one away from both 2-point lead and cap
  EXPECT_TRUE(e.milestones().set_point[0]);
  EXPECT_FALSE(e.milestones().set_point[1]);
  EXPECT_FALSE(e.milestones().deuce);

  e.add_point(Team::B);  // 22-22: next point wins -> both on set/match point
  EXPECT_FALSE(e.milestones().deuce);
  EXPECT_TRUE(e.milestones().set_point[0]);
  EXPECT_TRUE(e.milestones().set_point[1]);
  EXPECT_TRUE(e.milestones().match_point[0]);
  EXPECT_TRUE(e.milestones().match_point[1]);
}

TEST(PointCap, CapOneAboveTargetMakesTargetAllSuddenDeath) {
  auto e = make_engine(capped(21, 22));
  play_to(e, 20, 20);
  EXPECT_TRUE(e.milestones().deuce);  // 21-20 would not end it yet
  EXPECT_FALSE(e.milestones().set_point[0]);
  e.add_point(Team::A);  // 21-20: lead 1, cap 22 not reached -> continue
  EXPECT_EQ(e.phase(), Phase::InProgress);
  EXPECT_TRUE(e.milestones().set_point[0]);  // 22 would hit the cap
  e.add_point(Team::B);  // 21-21: next point wins
  EXPECT_FALSE(e.milestones().deuce);
  EXPECT_TRUE(e.milestones().set_point[0]);
  EXPECT_TRUE(e.milestones().set_point[1]);
  e.add_point(Team::B);  // 21-22: cap
  EXPECT_TRUE(e.is_match_over());
  EXPECT_EQ(e.match_winner(), Team::B);
}

TEST(PointCap, DecidingSetUsesItsOwnCap) {
  auto c = make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3);
  c.point_cap = 0;               // regular sets uncapped
  c.deciding_set_point_cap = 17;
  auto e = make_engine(c);
  EXPECT_EQ(e.set_cap(0), 0);
  EXPECT_EQ(e.set_cap(2), 17);

  play_to(e, 24, 24);            // set 1 runs past any cap
  add_points(e, Team::A, 2);     // 26-24
  add_points(e, Team::B, 21);    // set 2
  e.add_point(Team::A);          // starts set 3
  play_to(e, 16, 16);
  e.add_point(Team::A);          // 17-16 -> cap
  EXPECT_TRUE(e.is_match_over());
  EXPECT_EQ(e.match_winner(), Team::A);
}

TEST(PointCap, UndoRestoresCapWin) {
  auto e = make_engine(capped());
  play_to(e, 22, 22);
  e.add_point(Team::A);
  ASSERT_TRUE(e.is_match_over());
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_FALSE(e.is_match_over());
  EXPECT_TRUE(e.milestones().set_point[1]);
  e.add_point(Team::B);
  EXPECT_EQ(e.match_winner(), Team::B);
}

TEST(PointCap, ReportedInJson) {
  auto c = capped();
  c.best_of_sets = 3;
  c.deciding_set_point_cap = 17;
  auto e = make_engine(c);
  const std::string j = e.to_json();
  ASSERT_TRUE(JsonValidator::valid(j)) << j;
  EXPECT_TRUE(contains(j, R"("point_cap":23)"));
  EXPECT_TRUE(contains(j, R"("deciding_set_point_cap":17)"));
  EXPECT_TRUE(contains(j, R"("set_cap":23)"));
  EXPECT_TRUE(contains(e.summary_json(), R"("cap":23)"));
}
