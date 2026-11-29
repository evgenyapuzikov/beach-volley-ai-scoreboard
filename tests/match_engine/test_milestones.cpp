// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

// ---- Side switches --------------------------------------------------------

TEST(SideSwitch, EverySevenPointsIn21PointSet) {
  auto e = make_engine(make_config());
  EXPECT_EQ(e.side_switch_interval(0), 7);
  for (int total = 1; total <= 35; ++total) {
    // Alternate to keep the set alive (max 18-17).
    e.add_point(total % 2 ? Team::A : Team::B);
    EXPECT_EQ(e.milestones().side_switch_due, total % 7 == 0) << "total=" << total;
  }
}

TEST(SideSwitch, EveryFivePointsIn15PointSet) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 15));
  EXPECT_EQ(e.side_switch_interval(0), 5);
  for (int total = 1; total <= 20; ++total) {
    e.add_point(total % 2 ? Team::A : Team::B);
    EXPECT_EQ(e.milestones().side_switch_due, total % 5 == 0) << "total=" << total;
  }
}

TEST(SideSwitch, DecidingSetOfBestOfThreeUsesFive) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  EXPECT_EQ(e.side_switch_interval(0), 7);
  EXPECT_EQ(e.side_switch_interval(2), 5);
}

TEST(SideSwitch, IntervalOverride) {
  auto c = make_config();
  c.side_switch_interval = 4;
  auto e = make_engine(c);
  add_points(e, Team::A, 3);
  EXPECT_FALSE(e.milestones().side_switch_due);
  e.add_point(Team::B);
  EXPECT_TRUE(e.milestones().side_switch_due);
}

TEST(SideSwitch, CustomIntervalAppliesToEverySet) {
  auto c = make_config({"A1", "A2"}, {"B1", "B2"}, 15, 3);
  c.side_switch_interval = 7;  // "15 points, switch every 7"
  auto e = make_engine(c);
  EXPECT_EQ(e.side_switch_interval(0), 7);
  EXPECT_EQ(e.side_switch_interval(2), 7);
  add_points(e, Team::A, 5);
  EXPECT_FALSE(e.milestones().side_switch_due);
  add_points(e, Team::B, 2);
  EXPECT_TRUE(e.milestones().side_switch_due);
}

TEST(SideSwitch, ZeroMeansNoSideSwitches) {
  auto c = make_config();
  c.side_switch_interval = MatchConfig::kNoSideSwitches;
  auto e = make_engine(c);
  const Team left = e.left_team();
  EXPECT_EQ(e.side_switch_interval(0), 0);
  EXPECT_EQ(e.points_until_side_switch(), -1);
  for (int i = 0; i < 14; ++i) {
    e.add_point(i % 2 ? Team::A : Team::B);
    EXPECT_FALSE(e.milestones().side_switch_due) << "after point " << i + 1;
  }
  EXPECT_EQ(e.left_team(), left);  // never swapped automatically
  e.swap_sides();                  // manual swap still works
  EXPECT_NE(e.left_team(), left);
  EXPECT_NE(e.status_json().find(R"("points_until_side_switch":null)"), std::string::npos);
  EXPECT_NE(e.to_json().find(R"("side_switch_interval":0)"), std::string::npos);
}

TEST(SideSwitch, AutoIsTheDefault) {
  EXPECT_EQ(MatchConfig{}.side_switch_interval, MatchConfig::kSideSwitchAuto);
}

TEST(SideSwitch, PointsUntilSideSwitch) {
  auto e = make_engine(make_config());
  EXPECT_EQ(e.points_until_side_switch(), 7);
  add_points(e, Team::A, 5);
  EXPECT_EQ(e.points_until_side_switch(), 2);
  add_points(e, Team::B, 2);
  EXPECT_EQ(e.points_until_side_switch(), 7);
}

TEST(SideSwitch, FlagClearsOnNextPoint) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 7);
  EXPECT_TRUE(e.milestones().side_switch_due);
  e.add_point(Team::A);
  EXPECT_FALSE(e.milestones().side_switch_due);
}

TEST(SideSwitch, NotFlaggedOnSetWinningPoint) {
  auto e = make_engine(make_config());
  play_to(e, 20, 14);
  e.add_point(Team::A);  // 21-14 = 35 total, but the set is over
  ASSERT_TRUE(e.milestones().set_won);
  EXPECT_FALSE(e.milestones().side_switch_due);
}

// ---- Technical timeout ------------------------------------------------------

TEST(TechnicalTimeout, FlaggedAtTotal21In21PointSet) {
  auto e = make_engine(make_config());
  play_to(e, 11, 9);
  EXPECT_FALSE(e.milestones().technical_timeout_due);
  e.add_point(Team::B);  // 11-10
  EXPECT_TRUE(e.milestones().technical_timeout_due);
  EXPECT_TRUE(e.milestones().side_switch_due);  // 21 is also a multiple of 7
  e.add_point(Team::B);
  EXPECT_FALSE(e.milestones().technical_timeout_due);
}

TEST(TechnicalTimeout, NotFlaggedInDecidingSet) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  add_points(e, Team::A, 21);
  add_points(e, Team::B, 21);
  play_to(e, 11, 10);  // 21 total in the 15-point decider
  EXPECT_EQ(e.current_set(), 2);
  EXPECT_FALSE(e.milestones().technical_timeout_due);
}

TEST(TechnicalTimeout, CanBeDisabled) {
  auto c = make_config();
  c.technical_timeout_enabled = false;
  auto e = make_engine(c);
  play_to(e, 11, 10);
  EXPECT_FALSE(e.milestones().technical_timeout_due);
}

// ---- Set point / match point / deuce ----------------------------------------

TEST(SetPoint, AtTwentyWithLead) {
  auto e = make_engine(make_config({"A1"}, {"B1"}, 21, 3));
  play_to(e, 20, 18);
  EXPECT_TRUE(e.milestones().set_point[0]);
  EXPECT_FALSE(e.milestones().set_point[1]);
  EXPECT_FALSE(e.milestones().match_point[0]);  // first set of best-of-3
}

TEST(SetPoint, NoSetPointAtTwentyAllWithWinByTwo) {
  auto e = make_engine(make_config());
  play_to(e, 20, 20);
  EXPECT_FALSE(e.milestones().set_point[0]);
  EXPECT_FALSE(e.milestones().set_point[1]);
  EXPECT_TRUE(e.milestones().deuce);
  e.add_point(Team::B);  // 20-21
  EXPECT_TRUE(e.milestones().set_point[1]);
  EXPECT_FALSE(e.milestones().deuce);
  e.add_point(Team::A);  // 21-21
  EXPECT_TRUE(e.milestones().deuce);
}

TEST(SetPoint, BothTeamsWithoutWinByTwo) {
  auto c = make_config();
  c.win_by_two = false;
  auto e = make_engine(c);
  play_to(e, 20, 20);
  EXPECT_TRUE(e.milestones().set_point[0]);
  EXPECT_TRUE(e.milestones().set_point[1]);
  EXPECT_FALSE(e.milestones().deuce);
}

TEST(SetPoint, DeuceStartsAtTargetMinusOne) {
  auto e = make_engine(make_config());
  play_to(e, 19, 19);
  EXPECT_FALSE(e.milestones().deuce);
  play_to(e, 20, 20);
  EXPECT_TRUE(e.milestones().deuce);
}

TEST(MatchPoint, SingleSetMatchPointEqualsSetPoint) {
  auto e = make_engine(make_config());
  play_to(e, 18, 20);
  EXPECT_TRUE(e.milestones().set_point[1]);
  EXPECT_TRUE(e.milestones().match_point[1]);
}

TEST(MatchPoint, SecondSetOfBestOfThree) {
  auto e = make_engine(make_config({"A1"}, {"B1"}, 21, 3));
  add_points(e, Team::A, 21);
  play_to(e, 20, 10);
  EXPECT_TRUE(e.milestones().match_point[0]);
  play_to(e, 20, 20);
  EXPECT_FALSE(e.milestones().match_point[0]);
  EXPECT_FALSE(e.milestones().match_point[1]);  // B leads 0-1 in sets: set point only
  e.add_point(Team::B);
  EXPECT_TRUE(e.milestones().set_point[1]);
  EXPECT_FALSE(e.milestones().match_point[1]);
}

// ---- Streaks, aces, side-outs -------------------------------------------------

TEST(ServeStreak, ReportedFromThreeConsecutivePoints) {
  auto e = make_engine(make_config());
  e.add_point(Team::A);
  e.add_point(Team::A);
  EXPECT_EQ(e.milestones().serve_streak, 0);
  EXPECT_EQ(e.state().serve_run, 2);
  e.add_point(Team::A);
  EXPECT_EQ(e.milestones().serve_streak, 3);
  e.add_point(Team::A);
  EXPECT_EQ(e.milestones().serve_streak, 4);
}

TEST(ServeStreak, SideOutResetsRunAndDoesNotCountForNewServer) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 4);
  e.add_point(Team::B);  // side-out
  EXPECT_EQ(e.state().serve_run, 0);
  EXPECT_EQ(e.milestones().serve_streak, 0);
  add_points(e, Team::B, 2);
  EXPECT_EQ(e.milestones().serve_streak, 0);
  e.add_point(Team::B);
  EXPECT_EQ(e.milestones().serve_streak, 3);
}

TEST(ServeStreak, LongestRunTracksPlayerAndSet) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 3);  // Anna x3
  e.add_point(Team::B);       // -> Boris
  add_points(e, Team::B, 5);  // Boris x5
  e.add_point(Team::A);       // -> Alex
  add_points(e, Team::A, 2);
  const ServeRun& lr = e.state().longest_run;
  EXPECT_EQ(lr.team, Team::B);
  EXPECT_EQ(lr.player, 0);
  EXPECT_EQ(lr.length, 5);
  EXPECT_EQ(lr.set_index, 0);
}

TEST(Milestones, AceAndSideOutFlags) {
  auto e = make_engine(make_config());
  auto r = e.add_point(Team::A, PointReason::Ace);
  EXPECT_TRUE(r.milestones.ace);
  EXPECT_FALSE(r.milestones.side_out);
  r = e.add_point(Team::B, PointReason::Out);
  EXPECT_FALSE(r.milestones.ace);
  EXPECT_TRUE(r.milestones.side_out);
}

TEST(Milestones, PointResultMirrorsEngineState) {
  auto e = make_engine(make_config());
  play_to(e, 19, 20);
  const auto r = e.add_point(Team::B);
  EXPECT_EQ(r.status, Status::Ok);
  EXPECT_TRUE(r.milestones.match_won);
  EXPECT_TRUE(e.milestones().match_won);
}
