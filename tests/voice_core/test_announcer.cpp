// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "match_engine/helpers.hpp"
#include "voice_core/announcer.hpp"

using namespace beachref;
using namespace beachref::test;
using namespace beachref::voice;
using Clips = std::vector<std::string>;

TEST(Announcer, PointSaysTheScoreServerFirst) {
  MatchEngine e = make_engine(make_config());
  e.add_point(Team::B);  // side-out: B serves, 1-0 from B's side
  EXPECT_EQ(announce("add_point", e, CommentaryLevel::Helpful), (Clips{"n1", "n0"}));
  e.add_point(Team::A);
  EXPECT_EQ(announce("add_point", e, CommentaryLevel::TrashTalk), (Clips{"n1", "all"}));
}

TEST(Announcer, AceComesFirst) {
  MatchEngine e = make_engine(make_config());
  e.add_point(Team::A, PointReason::Ace);
  EXPECT_EQ(announce("add_point", e, CommentaryLevel::Helpful), (Clips{"ace", "n1", "n0"}));
}

TEST(Announcer, SilentKeepsOnlyKeyMoments) {
  MatchEngine e = make_engine(make_config());
  e.add_point(Team::A);
  EXPECT_TRUE(announce("add_point", e, CommentaryLevel::Silent).empty());
  add_points(e, Team::A, 6);  // 7-0: switch
  EXPECT_EQ(announce("add_point", e, CommentaryLevel::Silent), (Clips{"switch_sides"}));
  EXPECT_EQ(announce("add_point", e, CommentaryLevel::Helpful), (Clips{"n7", "n0", "switch_sides"}));
  add_points(e, Team::A, 14);  // 21-0: match over (best of 1)
  EXPECT_EQ(announce("add_point", e, CommentaryLevel::Silent), (Clips{"match_over", "n20", "n1", "n0"}));
}

TEST(Announcer, UndoSidesAndNewMatch) {
  MatchEngine e = make_engine(make_config());
  add_points(e, Team::A, 2);
  e.undo_last_point();
  EXPECT_EQ(announce("undo_last_point", e, CommentaryLevel::Helpful), (Clips{"undo", "n1", "n0"}));
  EXPECT_EQ(announce("swap_sides", e, CommentaryLevel::Helpful), (Clips{"sides_switched"}));
  EXPECT_EQ(announce("set_sides", e, CommentaryLevel::Helpful), (Clips{"sides_switched"}));
  EXPECT_EQ(announce("start_match", e, CommentaryLevel::Helpful), (Clips{"new_match"}));
  EXPECT_EQ(announce("reset_match", e, CommentaryLevel::Helpful), (Clips{"new_match"}));
  EXPECT_TRUE(announce("undo_last_point", e, CommentaryLevel::Silent).empty());
  EXPECT_TRUE(announce("query_status", e, CommentaryLevel::Helpful).empty());
  EXPECT_TRUE(announce("show_text", e, CommentaryLevel::Helpful).empty());
}
