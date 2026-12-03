// SPDX-License-Identifier: MIT
#include "display_ui/helpers.hpp"

using namespace beachref;
using namespace beachref::display;
using namespace beachref::display::test;
namespace L = beachref::display::layout;

namespace {
const Rect kLeftDigits{L::kLeftAreaX, L::kDigitY, L::kTeamAreaWidth, kScoreDigitHeight};
const Rect kRightDigits{L::kRightAreaX, L::kDigitY, L::kTeamAreaWidth, kScoreDigitHeight};
const Rect kServerNumber{L::kServerNumberX, L::kServerNumberY, L::kServerNumberWidth,
                         L::kServerNumberHeight};
const Rect kLeftSets{L::kLeftAreaX + 11, L::kBottomY, 3, 5};
const Rect kRightSets{L::kRightAreaX + 11, L::kBottomY, 3, 5};
const Rect kClock{20, L::kBottomY, 24, 5};  // "m:ss" .. "99:59", centred
const Rect kBottomRow{0, L::kBottomY, 64, 5};
const Rect kSwitchSign{L::kSwitchSignX, L::kSwitchSignY, L::kSwitchSignWidth,
                       L::kSwitchSignHeight};

DisplayModel at_switch(DisplayModel m) {
  m.milestones.side_switch_due = true;
  return m;
}

MemoryCanvas draw(const DisplayModel& m, uint64_t now_ms = 0) {
  MemoryCanvas c;
  render_scoreboard(c, m, now_ms);
  return c;
}

/// Two-player teams with the given 1-based server number.
DisplayModel with_server(DisplayModel m, int number) {
  m.teams[0].players = 2;
  m.teams[1].players = 2;
  m.server_number = number;
  return m;
}

/// No lit pixel inside `box` has a lit 8-neighbour outside it.
::testing::AssertionResult isolated(const MemoryCanvas& c, const Rect& box) {
  for (int y = box.y; y < box.y + box.h; ++y)
    for (int x = box.x; x < box.x + box.w; ++x) {
      if (c.get(x, y).is_black()) continue;
      for (int dy = -1; dy <= 1; ++dy)
        for (int dx = -1; dx <= 1; ++dx) {
          const int nx = x + dx, ny = y + dy;
          if (!box.contains(nx, ny) && !c.get(nx, ny).is_black())
            return ::testing::AssertionFailure() << "pixel (" << x << "," << y << ") touches ("
                                                 << nx << "," << ny << ")";
        }
    }
  return ::testing::AssertionSuccess();
}
}  // namespace

// ---- Golden frames ----------------------------------------------------------------

TEST(Scoreboard, GoldenZeroZero) {
  EXPECT_TRUE(matches_golden("scoreboard_0_0_bo1", draw(model(0, 0))));
}

TEST(Scoreboard, GoldenVarsity3dDigits) {
  // The board's default digits: all ten varsity shapes plus the 3D shadow.
  for (const auto& [a, b] : {std::pair<int, int>{18, 20}, {34, 56}, {79, 0}}) {
    DisplayModel m = model(a, b);
    m.digits = kBoardDigitLook;
    EXPECT_TRUE(matches_golden("scoreboard_varsity3d_" + std::to_string(a) + "_" + std::to_string(b), draw(m)));
  }
}

TEST(Scoreboard, GoldenMidSetBestOfThree) {
  DisplayModel m = model(21, 19, Team::B, 3, Team::A, 1, 0);
  m.clock_start_ms = 1000;
  EXPECT_TRUE(matches_golden("scoreboard_21_19_bo3_b_serves", draw(m, 1000 + 754000)));  // 12:34
}

TEST(Scoreboard, GoldenSwappedSides) {
  EXPECT_TRUE(matches_golden("scoreboard_7_15_swapped",
                             draw(model(7, 15, Team::A, 1, Team::B), 65000)));  // 1:05
}

TEST(Scoreboard, GoldenSwitchSign) {
  EXPECT_TRUE(matches_golden("scoreboard_7_7_switch_sign",
                             draw(at_switch(with_server(model(7, 7, Team::A), 2)), 0)));
}

TEST(Scoreboard, GoldenServerNumber) {
  EXPECT_TRUE(matches_golden("scoreboard_12_10_server_2",
                             draw(with_server(model(12, 10, Team::B, 3, Team::A, 1, 0), 2), 0)));
}

// ---- Layout properties for every score -----------------------------------------------

TEST(Scoreboard, OnlyDesignatedRegionsAreLitForAllScores) {
  for (int a = 0; a <= 30; ++a)
    for (int b = 0; b <= 30; ++b)
      for (Team serving : {Team::A, Team::B})
        for (int number : {0, 2}) {
          DisplayModel m = model(a, b, serving, 3, Team::A, 1, 1);
          if (number) m = with_server(m, number);
          const MemoryCanvas c = draw(m, 3599000);
          std::string where;
          ASSERT_TRUE(only_lit_inside(c, {kLeftDigits, kRightDigits, kServerNumber, kBottomRow},
                                      &where))
              << a << "-" << b << " stray pixel at " << where;
          const MemoryCanvas s = draw(at_switch(m), 3599000);
          ASSERT_TRUE(only_lit_inside(
                          s, {kLeftDigits, kRightDigits, kServerNumber, kBottomRow, kSwitchSign},
                          &where))
              << a << "-" << b << " (switch) stray pixel at " << where;
        }
}

TEST(Scoreboard, SmallElementsNeverTouchOtherElements) {
  // Regression: "0-0" level with the digits once touched a two-digit left
  // score ("20b-0"). No small element may touch anything else, for any score.
  for (int a = 0; a <= 30; ++a)
    for (int b = 0; b <= 30; ++b)
      for (Team serving : {Team::A, Team::B})
        for (int number : {0, 1, 2, 8}) {
          DisplayModel m = model(a, b, serving, 3, Team::A, 2, 2);
          if (number) m = with_server(m, number);
          const MemoryCanvas c = draw(m, 5999000);  // "99:59", the widest clock
          ASSERT_TRUE(isolated(c, kServerNumber)) << a << "-" << b << " server " << number;
          ASSERT_TRUE(isolated(c, kLeftSets)) << a << "-" << b << " left sets";
          ASSERT_TRUE(isolated(c, kRightSets)) << a << "-" << b << " right sets";
          ASSERT_TRUE(isolated(c, kClock)) << a << "-" << b << " clock";
          const MemoryCanvas s = draw(at_switch(m), 5999000);
          ASSERT_TRUE(isolated(s, kSwitchSign)) << a << "-" << b << " switch sign";
          ASSERT_TRUE(isolated(s, kServerNumber)) << a << "-" << b << " server (switch)";
        }
}

TEST(Scoreboard, SwitchSignOnlyWhileSwitchIsDue) {
  const MemoryCanvas due = draw(at_switch(model(7, 0)));
  EXPECT_EQ(count_color(due, colors::kSwitch, kSwitchSign), 17);
  EXPECT_EQ(count_lit(due, kSwitchSign), 17);
  EXPECT_EQ(count_lit(draw(model(7, 0)), kSwitchSign), 0);
  DisplayModel over = at_switch(model(21, 14));
  over.phase = Phase::MatchOver;
  EXPECT_EQ(count_lit(draw(over), kSwitchSign), 0);
}

TEST(Scoreboard, SwitchSignFromEngineUntilNextPoint) {
  MatchEngine e = beachref::test::make_engine(beachref::test::make_config());
  beachref::test::add_points(e, Team::A, 7);
  MemoryCanvas c;
  render_scoreboard(c, make_display_model(e));
  EXPECT_EQ(count_color(c, colors::kSwitch, kSwitchSign), 17);
  // The board has been swapped automatically: team A's 7 is now on the right.
  EXPECT_GT(count_color(c, kColorA, kRightDigits), 0);
  e.add_point(Team::A);
  render_scoreboard(c, make_display_model(e));
  EXPECT_EQ(count_lit(c, kSwitchSign), 0);
}

TEST(Scoreboard, DigitsUseTeamColorsAndFullDigitHeight) {
  const MemoryCanvas c = draw(model(88, 88));
  EXPECT_EQ(count_lit(c, kLeftDigits), count_color(c, kColorA, kLeftDigits));
  EXPECT_EQ(count_lit(c, kRightDigits), count_color(c, kColorB, kRightDigits));
  // 24 px tall digits: rows 2 and 25 lit; rows 0-1 and 26 dark.
  EXPECT_GT(count_lit(c, {0, 2, 64, 1}), 0);
  EXPECT_GT(count_lit(c, {0, 25, 64, 1}), 0);
  EXPECT_EQ(count_lit(c, {0, 0, 64, 2}), 0);
  EXPECT_EQ(count_lit(c, {0, 26, 64, 1}), 0);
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
  for (int y = 0; y < L::kDigitY + kScoreDigitHeight; ++y)
    for (int x = 0; x < L::kTeamAreaWidth; ++x)
      ASSERT_EQ(swapped.get(x, y), normal.get(x + L::kRightAreaX, y)) << x << "," << y;
}

TEST(Scoreboard, ThreeDigitScoresStayInsideTeamArea) {
  const MemoryCanvas c = draw(model(123, 7));
  std::string where;
  EXPECT_TRUE(only_lit_inside(c, {kLeftDigits, kRightDigits, kServerNumber, kBottomRow}, &where))
      << where;
  EXPECT_GT(count_lit(c, kLeftDigits), 0);
}

TEST(Scoreboard, BlackTeamColourFallsBackToDefault) {
  MatchConfig cfg = beachref::test::make_config();
  cfg.team_a.color_rgb = 0;
  MatchEngine e = beachref::test::make_engine(cfg);
  const DisplayModel m = make_display_model(e);
  EXPECT_EQ(m.team(Team::A).color, kDefaultTeamColor[0]);
}

// ---- Serve indicator ------------------------------------------------------------------

TEST(Scoreboard, NoServeBar) {
  // The serving team is shown by the centre indicator only: nothing under
  // the scores except the sets digits (best of 3+), which this match lacks.
  const MemoryCanvas c = draw(with_server(model(4, 3, Team::A), 1));
  EXPECT_EQ(count_lit(c, {0, L::kBottomY, 20, 5}), 0);
  EXPECT_EQ(count_lit(c, {44, L::kBottomY, 20, 5}), 0);
}

TEST(Scoreboard, ServerNumberIsBannerSizeInServingTeamColour) {
  const MemoryCanvas a = draw(with_server(model(4, 3, Team::A), 1));
  EXPECT_GT(count_lit(a, kServerNumber), 0);
  EXPECT_EQ(count_lit(a, kServerNumber), count_color(a, kColorA, kServerNumber));
  // 14 px tall: top and bottom rows of the box are used.
  EXPECT_GT(count_lit(a, {kServerNumber.x, kServerNumber.y, 5, 1}), 0);
  EXPECT_GT(count_lit(a, {kServerNumber.x, kServerNumber.y + 13, 5, 1}), 0);
  const MemoryCanvas b = draw(with_server(model(4, 3, Team::B), 2));
  EXPECT_EQ(count_lit(b, kServerNumber), count_color(b, kColorB, kServerNumber));
  EXPECT_NE(count_lit(a, kServerNumber), count_lit(b, kServerNumber));  // "1" vs "2"
}

TEST(Scoreboard, DotWhenNoPlayerNumbers) {
  const Rect dot{L::kServeDotX, L::kServeDotY, L::kServeDotSize, L::kServeDotSize};
  for (int players : {0, 1}) {
    DisplayModel m = with_server(model(4, 3, Team::B), 1);
    m.teams[1].players = players;
    const MemoryCanvas c = draw(m);
    EXPECT_EQ(count_color(c, kColorB, dot), 12) << players;  // 4x4 minus corners
    EXPECT_EQ(count_lit(c, kServerNumber), 12) << players;   // nothing else in the box
  }
  // Only the serving team's size matters.
  DisplayModel m = with_server(model(4, 3, Team::B), 2);
  m.teams[0].players = 1;
  EXPECT_GT(count_lit(draw(m), kServerNumber), 12);
}

TEST(Scoreboard, NoServeIndicatorOnceMatchIsOver) {
  DisplayModel m = with_server(model(21, 10, Team::A), 1);
  m.phase = Phase::MatchOver;
  EXPECT_EQ(count_lit(draw(m), kServerNumber), 0);
}

TEST(Scoreboard, ServerNumberFollowsRotationFromEngine) {
  MatchEngine e = beachref::test::make_engine(
      beachref::test::make_config({"Anna", "Alex"}, {"Boris", "Bea", "Ben"}));
  // The model's server number, after checking it is drawn in `color`.
  auto shown = [](const MatchEngine& eng, Rgb color) {
    MemoryCanvas c;
    const DisplayModel m = make_display_model(eng);
    render_scoreboard(c, m);
    return count_color(c, color, kServerNumber) > 0 ? m.server_number : 0;
  };
  EXPECT_EQ(shown(e, kColorA), 1);  // Anna
  e.add_point(Team::B);
  EXPECT_EQ(shown(e, kColorB), 1);  // Boris
  e.add_point(Team::A);
  EXPECT_EQ(shown(e, kColorA), 2);  // Alex
  e.add_point(Team::B);
  EXPECT_EQ(shown(e, kColorB), 2);  // Bea
  e.add_point(Team::A);
  e.add_point(Team::B);
  EXPECT_EQ(shown(e, kColorB), 3);  // Ben
}

TEST(Scoreboard, ServerNumberForTeamsWithoutNames) {
  MatchConfig cfg = beachref::test::make_config({}, {});
  cfg.players_per_team = 2;
  MatchEngine e = beachref::test::make_engine(cfg);
  auto shown = [](const MatchEngine& eng, Rgb color) {
    MemoryCanvas c;
    const DisplayModel m = make_display_model(eng);
    render_scoreboard(c, m);
    return count_color(c, color, kServerNumber) > 0 ? m.server_number : 0;
  };
  EXPECT_EQ(shown(e, kColorA), 1);
  e.add_point(Team::B);
  EXPECT_EQ(shown(e, kColorB), 1);
  e.add_point(Team::A);
  EXPECT_EQ(shown(e, kColorA), 2);
}

// ---- Sets won -------------------------------------------------------------------------

TEST(Scoreboard, SetsWonUnderEachScoreForMultiSetMatches) {
  EXPECT_EQ(count_lit(draw(model(5, 5, Team::A, 1, Team::A, 0, 0)), kLeftSets), 0);
  const MemoryCanvas c = draw(model(5, 5, Team::A, 3, Team::A, 1, 0));
  EXPECT_GT(count_lit(c, kLeftSets), 0);
  EXPECT_EQ(count_lit(c, kLeftSets), count_color(c, kColorA, kLeftSets));
  EXPECT_GT(count_lit(c, kRightSets), 0);
  EXPECT_EQ(count_lit(c, kRightSets), count_color(c, kColorB, kRightSets));
}

TEST(Scoreboard, SetsWonFollowSides) {
  const MemoryCanvas c = draw(model(5, 5, Team::A, 3, Team::B, 1, 0));
  EXPECT_EQ(count_lit(c, kLeftSets), count_color(c, kColorB, kLeftSets));    // B's "0"
  EXPECT_EQ(count_lit(c, kRightSets), count_color(c, kColorA, kRightSets));  // A's "1"
  EXPECT_GT(count_lit(c, kLeftSets), 0);
}

// ---- Match clock ------------------------------------------------------------------------

TEST(MatchClock, Format) {
  EXPECT_EQ(format_clock(0), "0:00");
  EXPECT_EQ(format_clock(999), "0:00");
  EXPECT_EQ(format_clock(59999), "0:59");
  EXPECT_EQ(format_clock(60000), "1:00");
  EXPECT_EQ(format_clock(754000), "12:34");
  EXPECT_EQ(format_clock(5999000), "99:59");
  EXPECT_EQ(format_clock(10ull * 3600 * 1000), "99:59");  // capped
}

TEST(MatchClock, RunsFromStartAndStopsAtMatchEnd) {
  DisplayModel m = model(3, 2);
  m.clock_start_ms = 10000;
  EXPECT_EQ(match_clock_ms(m, 5000), 0u);  // before start: 0, never negative
  EXPECT_EQ(match_clock_ms(m, 70000), 60000u);
  m.clock_stopped = true;
  m.clock_stop_ms = 40000;
  EXPECT_EQ(match_clock_ms(m, 999999), 30000u);
}

TEST(MatchClock, DrawnGreyAndCentred) {
  const MemoryCanvas c = draw(model(1, 1), 754000);  // "12:34", 17 px wide -> x 23..39
  EXPECT_GT(count_lit(c, kClock), 0);
  EXPECT_EQ(count_lit(c, kClock), count_color(c, colors::kClock, kClock));
  EXPECT_EQ(count_lit(c, {0, L::kBottomY, 23, 5}), 0);
  EXPECT_GT(count_lit(c, {23, L::kBottomY, 1, 5}), 0);
  EXPECT_GT(count_lit(c, {39, L::kBottomY, 1, 5}), 0);
  EXPECT_EQ(count_lit(c, {40, L::kBottomY, 24, 5}), 0);
}

TEST(MatchClock, FromEngine) {
  MatchEngine e;
  ASSERT_EQ(e.start_match(beachref::test::make_config(), 5000), Status::Ok);
  DisplayModel m = make_display_model(e);
  EXPECT_EQ(match_clock_ms(m, 65000), 60000u);
  beachref::test::add_points(e, Team::A, 20);
  e.add_point(Team::A, PointReason::Normal, 125000);  // 21-0 at 2:00
  m = make_display_model(e);
  EXPECT_TRUE(m.clock_stopped);
  EXPECT_EQ(match_clock_ms(m, 999000), 120000u);
  e.reset_match(200000);
  EXPECT_EQ(match_clock_ms(make_display_model(e), 230000), 30000u);
}
