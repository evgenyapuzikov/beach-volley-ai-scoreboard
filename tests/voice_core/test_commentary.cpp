// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>

#include "match_engine/helpers.hpp"
#include "voice_core/commentary.hpp"

using namespace beachref;
using namespace beachref::voice;

namespace {
Milestones routine() { return Milestones{}; }
Milestones with_switch() {
  Milestones m;
  m.side_switch_due = true;
  return m;
}
Milestones with_set_point() {
  Milestones m;
  m.set_point[0] = true;
  return m;
}
Milestones won_match() {
  Milestones m;
  m.set_won = m.match_won = true;
  return m;
}
}  // namespace

TEST(Commentary, LevelNames) {
  for (CommentaryLevel l :
       {CommentaryLevel::Silent, CommentaryLevel::Helpful, CommentaryLevel::TrashTalk}) {
    CommentaryLevel back = CommentaryLevel::Helpful;
    ASSERT_TRUE(parse_commentary_level(to_string(l), &back));
    EXPECT_EQ(back, l);
  }
  CommentaryLevel x;
  EXPECT_FALSE(parse_commentary_level("loud", &x));
}

TEST(Commentary, SilentSpeaksOnlyForEssentials) {
  CommentaryPolicy p(CommentaryLevel::Silent);
  EXPECT_FALSE(p.on_point(routine(), 1).speak);
  EXPECT_FALSE(p.on_point(with_set_point(), 2).speak);
  const CommentaryDecision d = p.on_point(with_switch(), 3);
  EXPECT_TRUE(d.speak);
  EXPECT_FALSE(d.banter);
  EXPECT_TRUE(p.on_point(won_match(), 4).speak);
  EXPECT_FALSE(p.on_point(won_match(), 5).banter);
}

TEST(Commentary, HelpfulAnnouncesEveryPointBantersAtKeyMoments) {
  CommentaryPolicy p(CommentaryLevel::Helpful);
  for (uint32_t i = 1; i <= 10; ++i) {
    const CommentaryDecision d = p.on_point(routine(), i);
    EXPECT_TRUE(d.speak);
    EXPECT_FALSE(d.banter) << i;  // routine points never banter
  }
  const CommentaryDecision sw = p.on_point(with_switch(), 11);
  EXPECT_TRUE(sw.banter);
  EXPECT_STREQ(sw.reason, "side switch");
  // Set point on the very next rally: inside the 2-point gap.
  EXPECT_FALSE(p.on_point(with_set_point(), 12).banter);
  EXPECT_TRUE(p.on_point(with_set_point(), 13).banter);
  // Winning the match always gets a line, even right after banter.
  EXPECT_TRUE(p.on_point(won_match(), 14).banter);
}

TEST(Commentary, TrashTalkBantersEveryFewPoints) {
  CommentaryPolicy p(CommentaryLevel::TrashTalk);
  std::vector<bool> banter;
  for (uint32_t i = 1; i <= 9; ++i) banter.push_back(p.on_point(routine(), i).banter);
  // Cooldown of 3 points: banter on points 3, 6, 9.
  EXPECT_EQ(banter, (std::vector<bool>{false, false, true, false, false, true, false, false, true}));
  EXPECT_STREQ(p.on_point(routine(), 10).reason, "banter cooldown");
  // A key moment 2 points after the last banter qualifies.
  EXPECT_TRUE(p.on_point(with_switch(), 11).banter);
}

TEST(Commentary, UndoRewindsCooldown) {
  CommentaryPolicy p(CommentaryLevel::TrashTalk);
  p.on_point(routine(), 1);
  p.on_point(routine(), 2);
  ASSERT_TRUE(p.on_point(routine(), 3).banter);
  // Undo back to point 2, then point 3 is played again: the banter at 3 is
  // forgotten, so the replayed point 3 may banter again.
  EXPECT_TRUE(p.on_point(routine(), 3).banter);
  p.reset();
  EXPECT_FALSE(p.on_point(routine(), 1).banter);
}

TEST(Commentary, InstructionsForTheLlm) {
  CommentaryDecision d;
  EXPECT_EQ(d.instruction(), "Stay silent unless a player speaks to you.");
  d.speak = true;
  EXPECT_EQ(d.instruction(), "Announce the score and the server in one short sentence. No jokes.");
  d.banter = true;
  d.reason = "side switch";
  EXPECT_EQ(d.instruction(),
            "Announce the score and the server, then add one short line of banter (side switch).");
}

TEST(Commentary, DrivenByRealMatch) {
  MatchEngine e = test::make_engine(test::make_config());
  CommentaryPolicy p(CommentaryLevel::Helpful);
  int banter = 0, spoken = 0;
  while (!e.is_match_over()) {
    e.add_point(e.state().total_points % 3 == 0 ? Team::B : Team::A);
    const CommentaryDecision d = p.on_point(e.milestones(), e.state().total_points);
    spoken += d.speak;
    banter += d.banter;
  }
  EXPECT_EQ(spoken, static_cast<int>(e.state().total_points));
  EXPECT_GT(banter, 0);
  EXPECT_LT(banter, static_cast<int>(e.state().total_points) / 2);  // not every point
}
