// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

TEST(BasicScoring, DefaultEngineStartsAtZeroZero) {
  MatchEngine e;
  EXPECT_EQ(e.phase(), Phase::InProgress);
  EXPECT_EQ(e.current_set(), 0);
  EXPECT_EQ(e.score(Team::A), 0);
  EXPECT_EQ(e.score(Team::B), 0);
  EXPECT_EQ(e.sets_won(Team::A), 0);
  EXPECT_EQ(e.serving_team(), Team::A);
  EXPECT_EQ(e.config().win_points, 21);
  EXPECT_TRUE(e.config().win_by_two);
  EXPECT_EQ(e.config().best_of_sets, 1);
  EXPECT_EQ(e.config().team_a.name, "Team 1");
  EXPECT_EQ(e.config().team_b.name, "Team 2");
  EXPECT_FALSE(e.can_undo());
  EXPECT_TRUE(e.events().empty());
}

TEST(BasicScoring, AddPointIncrementsWinnerOnly) {
  auto e = make_engine(make_config());
  auto r = e.add_point(Team::A);
  EXPECT_EQ(r.status, Status::Ok);
  EXPECT_EQ(e.score(Team::A), 1);
  EXPECT_EQ(e.score(Team::B), 0);
  e.add_point(Team::B);
  e.add_point(Team::B);
  EXPECT_EQ(e.score(Team::A), 1);
  EXPECT_EQ(e.score(Team::B), 2);
  EXPECT_EQ(e.state().total_points, 3u);
}

TEST(BasicScoring, EventLogRecordsEachRally) {
  auto e = make_engine(make_config());
  e.add_point(Team::A, PointReason::Ace, 1000);
  e.add_point(Team::B, PointReason::Net, 2000);
  ASSERT_EQ(e.events().size(), 2u);

  const PointEvent& first = e.events()[0];
  EXPECT_EQ(first.seq, 1u);
  EXPECT_EQ(first.team, Team::A);
  EXPECT_EQ(first.reason, PointReason::Ace);
  EXPECT_EQ(first.serving_team, Team::A);
  EXPECT_EQ(first.server, 0);
  EXPECT_FALSE(first.side_out);
  EXPECT_EQ(first.score_after[0], 1);
  EXPECT_EQ(first.timestamp_ms, 1000u);

  const PointEvent& second = e.events()[1];
  EXPECT_EQ(second.seq, 2u);
  EXPECT_EQ(second.serving_team, Team::A);  // A served the rally B won
  EXPECT_TRUE(second.side_out);
  EXPECT_EQ(second.score_after[1], 1);
}

TEST(BasicScoring, SetNeedsTargetPoints) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 20);
  EXPECT_EQ(e.phase(), Phase::InProgress);
  e.add_point(Team::A);
  EXPECT_EQ(e.phase(), Phase::MatchOver);
  EXPECT_EQ(e.match_winner(), Team::A);
}

TEST(BasicScoring, WinByTwoExtendsSet) {
  auto e = make_engine(make_config());
  play_to(e, 20, 20);
  e.add_point(Team::A);  // 21-20
  EXPECT_EQ(e.phase(), Phase::InProgress);
  e.add_point(Team::B);  // 21-21
  e.add_point(Team::B);  // 21-22
  EXPECT_EQ(e.phase(), Phase::InProgress);
  e.add_point(Team::B);  // 21-23
  EXPECT_EQ(e.phase(), Phase::MatchOver);
  EXPECT_EQ(e.match_winner(), Team::B);
  EXPECT_EQ(e.state().sets[0].score[0], 21);
  EXPECT_EQ(e.state().sets[0].score[1], 23);
}

TEST(BasicScoring, WithoutWinByTwoFirstToTargetWins) {
  auto c = make_config();
  c.win_by_two = false;
  auto e = make_engine(c);
  play_to(e, 20, 20);
  e.add_point(Team::B);  // 20-21
  EXPECT_EQ(e.phase(), Phase::MatchOver);
  EXPECT_EQ(e.match_winner(), Team::B);
}

TEST(BasicScoring, PointsAfterMatchOverAreRejected) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 21);
  ASSERT_TRUE(e.is_match_over());
  const size_t events = e.events().size();
  auto r = e.add_point(Team::B);
  EXPECT_EQ(r.status, Status::MatchOver);
  EXPECT_EQ(e.score(Team::B), 0);
  EXPECT_EQ(e.events().size(), events);
}

TEST(BasicScoring, ReasonsAreCountedPerTeam) {
  auto e = make_engine(make_config());
  e.add_point(Team::A, PointReason::Ace);
  e.add_point(Team::A, PointReason::Ace);
  e.add_point(Team::B, PointReason::Block);
  e.add_point(Team::B, PointReason::Out);
  const auto& rc = e.state().reason_counts;
  EXPECT_EQ(rc[0][static_cast<size_t>(PointReason::Ace)], 2);
  EXPECT_EQ(rc[1][static_cast<size_t>(PointReason::Block)], 1);
  EXPECT_EQ(rc[1][static_cast<size_t>(PointReason::Out)], 1);
  EXPECT_EQ(rc[0][static_cast<size_t>(PointReason::Normal)], 0);
}

TEST(BasicScoring, ReasonParsingMatchesToolContract) {
  EXPECT_EQ(point_reason_from_string("normal"), PointReason::Normal);
  EXPECT_EQ(point_reason_from_string("ace"), PointReason::Ace);
  EXPECT_EQ(point_reason_from_string("block"), PointReason::Block);
  EXPECT_EQ(point_reason_from_string("out"), PointReason::Out);
  EXPECT_EQ(point_reason_from_string("net"), PointReason::Net);
  EXPECT_EQ(point_reason_from_string("bogus"), PointReason::Normal);
  EXPECT_EQ(point_reason_from_string(""), PointReason::Normal);
}

TEST(BasicScoring, InvalidReasonSentinelIsTreatedAsNormal) {
  auto e = make_engine(make_config());
  e.add_point(Team::A, PointReason::kCount);
  EXPECT_EQ(e.events().back().reason, PointReason::Normal);
}

TEST(BasicScoring, SwapSidesTogglesOrientationOnly) {
  auto e = make_engine(make_config());
  e.add_point(Team::A);
  EXPECT_EQ(e.left_team(), Team::A);
  e.swap_sides();
  EXPECT_EQ(e.left_team(), Team::B);
  EXPECT_EQ(e.score(Team::A), 1);
  e.swap_sides();
  EXPECT_EQ(e.left_team(), Team::A);
}
