// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

namespace {
MatchConfig best_of_three() { return make_config({"Anna", "Alex"}, {"Boris", "Bea"}, 21, 3); }
}  // namespace

TEST(SetsAndMatch, SetTargetsForBestOfThree) {
  auto e = make_engine(best_of_three());
  EXPECT_EQ(e.sets_to_win(), 2);
  EXPECT_EQ(e.set_target(0), 21);
  EXPECT_EQ(e.set_target(1), 21);
  EXPECT_EQ(e.set_target(2), 15);
  EXPECT_FALSE(e.is_deciding_set(1));
  EXPECT_TRUE(e.is_deciding_set(2));
}

TEST(SetsAndMatch, BestOfOneHasNoDecidingSetOverride) {
  auto e = make_engine(make_config());
  EXPECT_FALSE(e.is_deciding_set(0));
  EXPECT_EQ(e.set_target(0), 21);
}

TEST(SetsAndMatch, WinningSetEntersSetOver) {
  auto e = make_engine(best_of_three());
  play_to(e, 19, 21);
  EXPECT_EQ(e.phase(), Phase::SetOver);
  EXPECT_EQ(e.sets_won(Team::B), 1);
  EXPECT_TRUE(e.milestones().set_won);
  EXPECT_FALSE(e.milestones().match_won);
  EXPECT_TRUE(e.state().sets[0].finished);
  EXPECT_EQ(e.state().sets[0].winner, Team::B);
  // Final score of the finished set remains visible until the next rally.
  EXPECT_EQ(e.score(Team::A), 19);
  EXPECT_EQ(e.score(Team::B), 21);
}

TEST(SetsAndMatch, NextPointAutoStartsNextSet) {
  auto e = make_engine(best_of_three());
  win_set(e, Team::A);
  ASSERT_EQ(e.phase(), Phase::SetOver);
  e.add_point(Team::A);
  EXPECT_EQ(e.phase(), Phase::InProgress);
  EXPECT_EQ(e.current_set(), 1);
  EXPECT_EQ(e.score(Team::A), 1);
  EXPECT_EQ(e.score(Team::B), 0);
  // B served first in set 2, so A winning the rally is a side-out.
  EXPECT_TRUE(e.milestones().side_out);
  EXPECT_EQ(e.serving_team(), Team::A);
}

TEST(SetsAndMatch, BetweenSetsNextSetsFirstServerIsReported) {
  auto e = make_engine(best_of_three());
  add_points(e, Team::A, 21);  // A served throughout set 1 and won it
  ASSERT_EQ(e.phase(), Phase::SetOver);
  // Set 2 opens with B serving (A served first in set 1), player 0.
  EXPECT_EQ(e.serving_team(), Team::B);
  EXPECT_EQ(e.current_server_index(), 0);
  EXPECT_EQ(e.current_server_name(), "Boris");
  EXPECT_TRUE(contains(e.status_json(), R"("serving":{"team":"B","player_index":0,"player":"Boris")"));
  // The final score of set 1 is still what the board shows.
  EXPECT_EQ(e.score(Team::A), 21);

  e.add_point(Team::B);  // first rally of set 2, served by Boris
  EXPECT_EQ(e.current_set(), 1);
  EXPECT_FALSE(e.milestones().side_out);
  EXPECT_EQ(e.events().back().serving_team, Team::B);
  EXPECT_EQ(e.current_server_name(), "Boris");

  ASSERT_EQ(e.undo_last_point(), Status::Ok);  // back between sets
  EXPECT_EQ(e.serving_team(), Team::B);
  EXPECT_EQ(e.current_server_name(), "Boris");
}

TEST(SetsAndMatch, ChoosingTheServerBetweenSetsStartsTheNextSet) {
  auto e = make_engine(best_of_three());
  add_points(e, Team::A, 21);
  ASSERT_EQ(e.phase(), Phase::SetOver);
  EXPECT_EQ(e.serving_team(), Team::B);  // default: the team that received first
  // The players say A serves first in set 2 instead.
  ASSERT_EQ(e.set_first_server(Team::A), Status::Ok);
  EXPECT_EQ(e.phase(), Phase::InProgress);
  EXPECT_EQ(e.current_set(), 1);
  EXPECT_EQ(e.score(Team::A), 0);
  EXPECT_EQ(e.score(Team::B), 0);
  EXPECT_EQ(e.serving_team(), Team::A);
  EXPECT_EQ(e.current_server_name(), "Anna");
  EXPECT_EQ(e.sets_won(Team::A), 1);
  e.add_point(Team::A);  // A serves and scores: no side-out
  EXPECT_FALSE(e.milestones().side_out);
  EXPECT_EQ(e.score(Team::A), 1);
  // Changing it again once set 2 has begun is not possible.
  EXPECT_EQ(e.set_first_server(Team::B), Status::InvalidState);
  // Undo goes back through set 2 and then to before the set-winning point.
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.serving_team(), Team::A);
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.current_set(), 0);
  EXPECT_EQ(e.score(Team::A), 20);
}

TEST(SetsAndMatch, StartNextSetOnlyAllowedWhenSetIsOver) {
  auto e = make_engine(best_of_three());
  EXPECT_EQ(e.start_next_set(), Status::InvalidState);
  e.add_point(Team::A);
  EXPECT_EQ(e.start_next_set(), Status::InvalidState);
}

TEST(SetsAndMatch, CanChooseFirstServerOfNextSet) {
  auto e = make_engine(best_of_three());
  win_set(e, Team::A);
  ASSERT_EQ(e.start_next_set(), Status::Ok);
  ASSERT_EQ(e.set_first_server(Team::A, 1), Status::Ok);
  EXPECT_EQ(e.current_server_name(), "Alex");
  EXPECT_EQ(e.state().sets[1].first_server, Team::A);
}

TEST(SetsAndMatch, StraightSetsWin) {
  auto e = make_engine(best_of_three());
  win_set(e, Team::B);
  win_set(e, Team::B);
  EXPECT_EQ(e.phase(), Phase::MatchOver);
  EXPECT_EQ(e.match_winner(), Team::B);
  EXPECT_TRUE(e.milestones().set_won);
  EXPECT_TRUE(e.milestones().match_won);
  EXPECT_EQ(e.sets_won(Team::B), 2);
  EXPECT_EQ(e.sets_won(Team::A), 0);
}

TEST(SetsAndMatch, DecidingSetPlayedTo15) {
  auto e = make_engine(best_of_three());
  win_set(e, Team::A);
  win_set(e, Team::B);
  e.add_point(Team::A);  // starts set 3
  EXPECT_EQ(e.current_set(), 2);
  EXPECT_EQ(e.serving_team(), Team::A);  // first servers alternate A, B, A
  play_to(e, 14, 13);
  EXPECT_EQ(e.phase(), Phase::InProgress);
  e.add_point(Team::A);  // 15-13
  EXPECT_EQ(e.phase(), Phase::MatchOver);
  EXPECT_EQ(e.match_winner(), Team::A);
  EXPECT_EQ(e.sets_won(Team::A), 2);
  EXPECT_EQ(e.sets_won(Team::B), 1);
}

TEST(SetsAndMatch, DecidingSetAlsoNeedsTwoPointLead) {
  auto e = make_engine(best_of_three());
  win_set(e, Team::A);
  win_set(e, Team::B);
  e.add_point(Team::A);
  play_to(e, 14, 14);
  e.add_point(Team::A);  // 15-14
  EXPECT_EQ(e.phase(), Phase::InProgress);
  e.add_point(Team::A);  // 16-14
  EXPECT_EQ(e.phase(), Phase::MatchOver);
}

TEST(SetsAndMatch, CustomDecidingSetPoints) {
  auto c = best_of_three();
  c.deciding_set_points = 11;
  auto e = make_engine(c);
  win_set(e, Team::A);
  win_set(e, Team::B);
  add_points(e, Team::B, 11);
  EXPECT_EQ(e.phase(), Phase::MatchOver);
  EXPECT_EQ(e.match_winner(), Team::B);
}

TEST(SetsAndMatch, BestOfFiveNeedsThreeSets) {
  auto c = make_config();
  c.best_of_sets = 5;
  auto e = make_engine(c);
  EXPECT_EQ(e.sets_to_win(), 3);
  win_set(e, Team::A);
  win_set(e, Team::A);
  EXPECT_EQ(e.phase(), Phase::SetOver);
  win_set(e, Team::A);
  EXPECT_EQ(e.phase(), Phase::MatchOver);
}

TEST(SetsAndMatch, ElevenPointSingleSet) {
  auto e = make_engine(make_config({"A1"}, {"B1"}, 11));
  play_to(e, 10, 9);
  e.add_point(Team::A);
  EXPECT_EQ(e.phase(), Phase::MatchOver);
}
