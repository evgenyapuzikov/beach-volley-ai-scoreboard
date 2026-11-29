// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <cstdint>

#include "match_engine/helpers.hpp"

using namespace beachref;
using namespace beachref::test;

TEST(Undo, NothingToUndoOnFreshMatch) {
  auto e = make_engine(make_config());
  EXPECT_EQ(e.undo_last_point(), Status::NothingToUndo);
  EXPECT_EQ(e.score(Team::A), 0);
}

TEST(Undo, RevertsSimplePoint) {
  auto e = make_engine(make_config());
  e.add_point(Team::A);
  e.add_point(Team::A);
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.score(Team::A), 1);
  EXPECT_EQ(e.state().serve_run, 1);
  EXPECT_EQ(e.events().size(), 1u);
  EXPECT_EQ(e.state().total_points, 1u);
}

TEST(Undo, RevertsSideOutAndRotation) {
  auto e = make_engine(make_config());
  e.add_point(Team::B);  // Boris
  e.add_point(Team::A);  // Alex
  ASSERT_EQ(e.current_server_name(), "Alex");
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.serving_team(), Team::B);
  EXPECT_EQ(e.current_server_name(), "Boris");
  // Re-awarding the point must advance A's rotation to Alex again, not Anna.
  e.add_point(Team::A);
  EXPECT_EQ(e.current_server_name(), "Alex");
}

TEST(Undo, RevertsFirstSideOutToUnservedTeam) {
  auto e = make_engine(make_config());
  e.add_point(Team::B);
  e.undo_last_point();
  EXPECT_EQ(e.serving_team(), Team::A);
  EXPECT_EQ(e.state().server_index[1], -1);
  e.add_point(Team::B);
  EXPECT_EQ(e.current_server_name(), "Boris");
}

TEST(Undo, RevertsSetWinningPoint) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  play_to(e, 20, 15);
  e.add_point(Team::A);
  ASSERT_EQ(e.phase(), Phase::SetOver);
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.phase(), Phase::InProgress);
  EXPECT_EQ(e.current_set(), 0);
  EXPECT_EQ(e.sets_won(Team::A), 0);
  EXPECT_EQ(e.score(Team::A), 20);
  EXPECT_FALSE(e.state().sets[0].finished);
  EXPECT_TRUE(e.milestones().set_point[0]);
}

TEST(Undo, RevertsFirstPointOfNewSetBackToSetOver) {
  auto e = make_engine(make_config({"A1", "A2"}, {"B1", "B2"}, 21, 3));
  add_points(e, Team::A, 21);
  e.add_point(Team::B);  // auto-starts set 2
  ASSERT_EQ(e.current_set(), 1);
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.phase(), Phase::SetOver);
  EXPECT_EQ(e.current_set(), 0);
  EXPECT_EQ(e.score(Team::A), 21);
  EXPECT_EQ(e.sets_won(Team::A), 1);
  EXPECT_TRUE(e.milestones().set_won);
}

TEST(Undo, RevertsMatchWinningPoint) {
  auto e = make_engine(make_config());
  add_points(e, Team::B, 21);
  ASSERT_TRUE(e.is_match_over());
  ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_FALSE(e.is_match_over());
  EXPECT_EQ(e.score(Team::B), 20);
  e.add_point(Team::A);
  EXPECT_EQ(e.score(Team::A), 1);
}

TEST(Undo, RevertsLongestRunAndStats) {
  auto e = make_engine(make_config());
  add_points(e, Team::A, 4, PointReason::Ace);
  EXPECT_EQ(e.state().longest_run.length, 4);
  e.undo_last_point();
  EXPECT_EQ(e.state().longest_run.length, 3);
  EXPECT_EQ(e.state().reason_counts[0][static_cast<size_t>(PointReason::Ace)], 3);
}

TEST(Undo, DoesNotRevertManualSideOrientation) {
  auto c = make_config();
  c.auto_swap_sides = false;
  auto e = make_engine(c);
  add_points(e, Team::A, 7);
  e.swap_sides();
  e.undo_last_point();
  EXPECT_EQ(e.left_team(), Team::B);
  EXPECT_FALSE(e.milestones().side_switch_due);
}

TEST(Undo, UndoAllTheWayBackToStart) {
  auto e = make_engine(make_config());
  const std::string initial = e.to_json();
  play_to(e, 12, 9);
  while (e.can_undo()) ASSERT_EQ(e.undo_last_point(), Status::Ok);
  EXPECT_EQ(e.to_json(), initial);
  EXPECT_EQ(e.undo_last_point(), Status::NothingToUndo);
}

// Property test: for a long pseudo-random multi-set match, undoing N points
// must reproduce exactly the serialized state observed N points earlier.
TEST(Undo, RandomMatchUndoRestoresEveryPriorState) {
  for (uint32_t seed : {1u, 7u, 42u, 1234u, 99991u}) {
    auto c = make_config({"A1", "A2", "A3"}, {"B1", "B2"}, 21, 3);
    auto e = make_engine(c);
    std::vector<std::string> snapshots{e.to_json()};
    uint32_t rng = seed;
    uint64_t t = 0;
    while (!e.is_match_over()) {
      rng = rng * 1664525u + 1013904223u;  // LCG, deterministic across platforms
      const Team winner = (rng >> 16) % 100 < 52 ? Team::A : Team::B;
      const auto reason = static_cast<PointReason>((rng >> 8) % 5);
      t += 15000;
      ASSERT_EQ(e.add_point(winner, reason, t).status, Status::Ok);
      snapshots.push_back(e.to_json());
      ASSERT_LT(snapshots.size(), 400u) << "match should terminate";
    }
    snapshots.pop_back();
    while (!snapshots.empty()) {
      ASSERT_EQ(e.undo_last_point(), Status::Ok) << "seed " << seed;
      ASSERT_EQ(e.to_json(), snapshots.back()) << "seed " << seed;
      snapshots.pop_back();
    }
    EXPECT_FALSE(e.can_undo());
  }
}

TEST(Reset, ResetMatchKeepsConfigAndClearsHistory) {
  auto c = make_config({"Kirill", "Max"}, {"Olga", "Ira"}, 15);
  c.first_server = Team::B;
  c.auto_swap_sides = false;  // this test is about manual orientation
  auto e = make_engine(c);
  add_points(e, Team::A, 5);
  e.swap_sides();
  e.reset_match();
  EXPECT_EQ(e.score(Team::A), 0);
  EXPECT_EQ(e.config().win_points, 15);
  EXPECT_EQ(e.serving_team(), Team::B);
  EXPECT_EQ(e.current_server_name(), "Olga");
  EXPECT_FALSE(e.can_undo());
  EXPECT_TRUE(e.events().empty());
  EXPECT_EQ(e.left_team(), Team::B);  // orientation is physical, keep it
}

TEST(Reset, StartMatchResetsOrientation) {
  auto e = make_engine(make_config());
  e.swap_sides();
  ASSERT_EQ(e.start_match(make_config()), Status::Ok);
  EXPECT_EQ(e.left_team(), Team::A);
}
