// SPDX-License-Identifier: MIT
#include "display_ui/helpers.hpp"

using namespace beachref;
using namespace beachref::display;
using namespace beachref::display::test;
namespace L = beachref::display::layout;

namespace {
const Rect kLeftDigits{L::kLeftAreaX, L::kDigitY, L::kTeamAreaWidth, kScoreDigitHeight};
const Rect kRightDigits{L::kRightAreaX, L::kDigitY, L::kTeamAreaWidth, kScoreDigitHeight};
const Rect kCenter{L::kCenterX, L::kSetScoreY, L::kCenterWidth, 5};
const Rect kLeftBar{L::kLeftAreaX + 5, L::kServeBarY, L::kServeBarWidth, L::kServeBarHeight};
const Rect kRightBar{L::kRightAreaX + 5, L::kServeBarY, L::kServeBarWidth, L::kServeBarHeight};

MemoryCanvas draw(const DisplayModel& m) {
  MemoryCanvas c;
  render_scoreboard(c, m);
  return c;
}
}  // namespace

TEST(Scoreboard, GoldenZeroZero) {
  EXPECT_TRUE(matches_golden("scoreboard_0_0_bo1", draw(model(0, 0))));
}

TEST(Scoreboard, GoldenMidSetBestOfThree) {
  EXPECT_TRUE(matches_golden("scoreboard_21_19_bo3_b_serves",
                             draw(model(21, 19, Team::B, 3, Team::A, 1, 0))));
}

TEST(Scoreboard, GoldenSwappedSides) {
  EXPECT_TRUE(matches_golden("scoreboard_7_15_swapped",
                             draw(model(7, 15, Team::A, 1, Team::B))));
}

TEST(Scoreboard, OnlyDesignatedRegionsAreLitForAllScores) {
  for (int a = 0; a <= 30; ++a)
    for (int b = 0; b <= 30; ++b)
      for (Team serving : {Team::A, Team::B}) {
        const MemoryCanvas c = draw(model(a, b, serving, 3, Team::A, 1, 1));
        std::string where;
        ASSERT_TRUE(only_lit_inside(c, {kLeftDigits, kRightDigits, kCenter, kLeftBar, kRightBar},
                                    &where))
            << a << "-" << b << " stray pixel at " << where;
      }
}

TEST(Scoreboard, DigitsUseTeamColorsAndFullDigitHeight) {
  const MemoryCanvas c = draw(model(88, 88));
  EXPECT_EQ(count_lit(c, kLeftDigits), count_color(c, kColorA, kLeftDigits));
  EXPECT_EQ(count_lit(c, kRightDigits), count_color(c, kColorB, kRightDigits));
  // 24 px tall digits: rows 2 and 25 lit, rows 1 and 26 dark.
  EXPECT_GT(count_lit(c, {0, 2, 64, 1}), 0);
  EXPECT_GT(count_lit(c, {0, 25, 64, 1}), 0);
  EXPECT_EQ(count_lit(c, {0, 1, 64, 1}), 0);
  EXPECT_EQ(count_lit(c, {0, 26, 64, 2}), 0);
}

TEST(Scoreboard, SingleDigitIsCentredInTeamArea) {
  const MemoryCanvas c = draw(model(8, 0));
  // "8" is 12 px wide in a 26 px area -> x 7..18.
  EXPECT_EQ(count_lit(c, {0, 0, 7, 26}), 0);
  EXPECT_GT(count_lit(c, {7, 2, 1, 24}), 0);
  EXPECT_GT(count_lit(c, {18, 2, 1, 24}), 0);
  EXPECT_EQ(count_lit(c, {19, 0, 7, 26}), 0);
}

TEST(Scoreboard, TwoDigitsFillTeamArea) {
  const MemoryCanvas c = draw(model(20, 0));
  EXPECT_GT(count_lit(c, {0, 2, 12, 24}), 0);   // "2"
  EXPECT_EQ(count_lit(c, {12, 0, 2, 26}), 0);   // 2 px gap
  EXPECT_GT(count_lit(c, {14, 2, 12, 24}), 0);  // "0"
}

TEST(Scoreboard, SwapSidesMovesTeamsAndColours) {
  const MemoryCanvas normal = draw(model(3, 9, Team::A, 1, Team::A));
  const MemoryCanvas swapped = draw(model(3, 9, Team::A, 1, Team::B));
  EXPECT_GT(count_color(normal, kColorA, kLeftDigits), 0);
  EXPECT_EQ(count_color(swapped, kColorA, kLeftDigits), 0);
  EXPECT_GT(count_color(swapped, kColorB, kLeftDigits), 0);
  // Team B's "9" moved from the right area to the left area, pixel for pixel.
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < L::kTeamAreaWidth; ++x)
      ASSERT_EQ(swapped.get(x, y), normal.get(x + L::kRightAreaX, y)) << x << "," << y;
}

TEST(Scoreboard, ServeBarFollowsServingTeamAndSide) {
  auto bar_on_left = [](const MemoryCanvas& c) { return count_lit(c, kLeftBar) > 0; };
  auto bar_on_right = [](const MemoryCanvas& c) { return count_lit(c, kRightBar) > 0; };
  const MemoryCanvas a_left = draw(model(1, 1, Team::A, 1, Team::A));
  EXPECT_TRUE(bar_on_left(a_left));
  EXPECT_FALSE(bar_on_right(a_left));
  EXPECT_EQ(count_color(a_left, kColorA, kLeftBar), L::kServeBarWidth * L::kServeBarHeight);

  const MemoryCanvas b_left = draw(model(1, 1, Team::B, 1, Team::A));
  EXPECT_TRUE(bar_on_right(b_left));
  EXPECT_EQ(count_color(b_left, kColorB, kRightBar), L::kServeBarWidth * L::kServeBarHeight);

  const MemoryCanvas a_swapped = draw(model(1, 1, Team::A, 1, Team::B));
  EXPECT_TRUE(bar_on_right(a_swapped));
  EXPECT_FALSE(bar_on_left(a_swapped));
}

TEST(Scoreboard, SetScoreOnlyForMultiSetMatches) {
  EXPECT_EQ(count_lit(draw(model(5, 5, Team::A, 1, Team::A, 0, 0)), kCenter), 0);
  const MemoryCanvas c = draw(model(5, 5, Team::A, 3, Team::A, 1, 0));
  EXPECT_GT(count_color(c, kColorA, {L::kCenterX, L::kSetScoreY, 4, 5}), 0);   // "1" left
  EXPECT_GT(count_color(c, colors::kNeutral, kCenter), 0);                      // "-"
  EXPECT_GT(count_color(c, kColorB, {L::kCenterX + 8, L::kSetScoreY, 4, 5}), 0);  // "0"
}

TEST(Scoreboard, SetScoreNeverTouchesOtherElements) {
  // Regression: level with the digits, "0-0" touched a two-digit left score
  // ("20" + "0-0" read as "20b-0"). No set-score pixel may have a lit
  // 8-neighbour outside the set-score box.
  for (int a = 0; a <= 30; ++a)
    for (int b = 0; b <= 30; ++b)
      for (Team serving : {Team::A, Team::B}) {
        const MemoryCanvas c = draw(model(a, b, serving, 3, Team::A, 2, 2));
        for (int y = kCenter.y; y < kCenter.y + kCenter.h; ++y)
          for (int x = kCenter.x; x < kCenter.x + kCenter.w; ++x) {
            if (c.get(x, y).is_black()) continue;
            for (int dy = -1; dy <= 1; ++dy)
              for (int dx = -1; dx <= 1; ++dx) {
                const int nx = x + dx, ny = y + dy;
                if (kCenter.contains(nx, ny)) continue;
                ASSERT_TRUE(c.get(nx, ny).is_black())
                    << a << "-" << b << ": set score pixel (" << x << "," << y
                    << ") touches (" << nx << "," << ny << ")";
              }
          }
      }
}

TEST(Scoreboard, SetScoreFollowsSides) {
  const MemoryCanvas c = draw(model(5, 5, Team::A, 3, Team::B, 1, 0));
  // Team B (0 sets) now on the left of the centre column.
  EXPECT_GT(count_color(c, kColorB, {L::kCenterX, L::kSetScoreY, 4, 5}), 0);
  EXPECT_GT(count_color(c, kColorA, {L::kCenterX + 8, L::kSetScoreY, 4, 5}), 0);
}

TEST(Scoreboard, ThreeDigitScoresStayInsideTeamArea) {
  const MemoryCanvas c = draw(model(123, 7));
  std::string where;
  EXPECT_TRUE(only_lit_inside(c, {kLeftDigits, kRightDigits, kLeftBar}, &where)) << where;
  EXPECT_GT(count_lit(c, kLeftDigits), 0);
}

TEST(Scoreboard, BlackTeamColourFallsBackToDefault) {
  MatchConfig cfg = beachref::test::make_config();
  cfg.team_a.color_rgb = 0;
  MatchEngine e = beachref::test::make_engine(cfg);
  const DisplayModel m = make_display_model(e);
  EXPECT_EQ(m.team(Team::A).color, kDefaultTeamColor[0]);
}
