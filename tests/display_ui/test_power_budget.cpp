// SPDX-License-Identifier: MIT
//
// Power budget (CLAUDE.md invariant #4). Enforced on *estimated panel
// current* (colour-weighted from 8.2 A at full white): scoreboard frames over
// all scores 0-0 .. 30-30 must stay <= 1.5 A on average and <= 2.0 A worst
// case, keeping total draw well inside the 5 V / 3 A powerbank with room for
// the ESP32, Wi-Fi and audio. The lit-pixel share is printed for reference
// only: it counts dim elements (e.g. the grey clock) as fully lit.
#include <algorithm>
#include <cstdio>
#include <string>

#include "display_ui/helpers.hpp"

using namespace beachref;
using namespace beachref::display;
using namespace beachref::display::test;

namespace {
constexpr double kMaxAverageAmps = 1.5;
constexpr double kMaxWorstAmps = 2.0;
constexpr uint64_t kClockAt2828 = (28 * 60 + 28) * 1000ull;  // "28:28": a heavy clock
}  // namespace

// Every digit font and style (admin settings) must fit the budget.
class PowerBudgetLooks : public ::testing::TestWithParam<DigitLook> {};

TEST_P(PowerBudgetLooks, ScoreboardFramesStayWithinCurrentBudget) {
  const DigitLook look = GetParam();
  double sum_lit = 0, worst_lit = 0, sum_amps = 0, worst_amps = 0;
  int worst_a = 0, worst_b = 0, frames = 0;
  for (int a = 0; a <= 30; ++a)
    for (int b = 0; b <= 30; ++b) {
      // Busiest layout: best of 3 (sets digits), server number "2", clock
      // "28:28", and the switch sign.
      DisplayModel m = model(a, b, Team::A, 3, Team::A, 1, 1);
      m.digits = look;
      m.teams[0].players = m.teams[1].players = 2;
      m.server_number = 2;
      m.milestones.side_switch_due = true;
      MemoryCanvas c;
      render_scoreboard(c, m, kClockAt2828);
      const FrameStats s = frame_stats(c);
      sum_lit += s.lit_fraction;
      sum_amps += s.estimated_amps;
      worst_lit = std::max(worst_lit, s.lit_fraction);
      if (s.estimated_amps > worst_amps) {
        worst_amps = s.estimated_amps;
        worst_a = a;
        worst_b = b;
      }
      ++frames;
    }
  const double avg_amps = sum_amps / frames;
  std::printf("[ power    ] %s / %s: est. panel current average %.2f A, worst %.2f A at %d-%d "
              "(limits %.1f / %.1f A)\n",
              digit_font_name(look.font), digit_style_name(look.style), avg_amps, worst_amps, worst_a,
              worst_b, kMaxAverageAmps, kMaxWorstAmps);
  std::printf("[ power    ] lit pixels (info): average %.1f%%, worst %.1f%%\n",
              sum_lit / frames * 100, worst_lit * 100);
  EXPECT_LE(avg_amps, kMaxAverageAmps);
  EXPECT_LE(worst_amps, kMaxWorstAmps);
}

INSTANTIATE_TEST_SUITE_P(
    AllDigitLooks, PowerBudgetLooks,
    ::testing::Values(DigitLook{DigitFont::Classic, DigitStyle::Flat},
                      DigitLook{DigitFont::Classic, DigitStyle::Gradient},
                      DigitLook{DigitFont::Classic, DigitStyle::Bevel},
                      DigitLook{DigitFont::Classic, DigitStyle::Shadow},
                      DigitLook{DigitFont::Classic, DigitStyle::Bevel3d},
                      DigitLook{DigitFont::Varsity, DigitStyle::Flat},
                      DigitLook{DigitFont::Varsity, DigitStyle::Gradient},
                      DigitLook{DigitFont::Varsity, DigitStyle::Bevel},
                      DigitLook{DigitFont::Varsity, DigitStyle::Shadow},
                      DigitLook{DigitFont::Varsity, DigitStyle::Bevel3d}),
    [](const ::testing::TestParamInfo<DigitLook>& i) {
      return std::string(digit_font_name(i.param.font)) + "_" + digit_style_name(i.param.style);
    });

TEST(PowerBudget, BannersAndMatchOverWithinWorstCase) {
  for (BannerKind k : {BannerKind::SetWon, BannerKind::Switch, BannerKind::Timeout,
                       BannerKind::MatchPoint, BannerKind::SetPoint, BannerKind::Ace}) {
    Banner b;
    b.kind = k;
    b.duration_ms = banner_duration_ms(k);
    for (bool both : {false, true}) {  // both-teams banners are light grey
      b.both_teams = both;
      MemoryCanvas c;
      render_banner(c, model(0, 0), b, 0);
      EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps) << banner_text(k);
    }
  }
  DisplayModel m = model(28, 26, Team::A, 1);
  m.phase = Phase::MatchOver;
  m.finished_sets = {{28, 26}};
  MemoryCanvas c;
  render_match_over(c, m, 0);
  EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps);
}

TEST(PowerBudget, FullWhiteEstimateIsCalibrationPoint) {
  MemoryCanvas c;
  c.clear(Rgb{255, 255, 255});
  EXPECT_DOUBLE_EQ(frame_stats(c).estimated_amps, 8.2);
}

TEST_P(PowerBudgetLooks, BreakAndTimeoutStayWithinWorstCase) {
  const DigitLook look = GetParam();
  DisplayModel m = model(28, 28, Team::A, 3);
  m.digits = look;

  for (uint32_t secs : {600u, 538u, 88u}) {  // "10:00", "8:58", "1:28"
    BannerDirector d;
    d.start_break(secs, 0);
    MemoryCanvas c;
    render_frame(c, m, d, 0);
    EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps)
        << digit_font_name(look.font) << "/" << digit_style_name(look.style) << " break " << secs;
  }

  BannerDirector d_to;
  d_to.start_timeout(false, Team::A, 88, 0);  // "88" neutral orange
  MemoryCanvas c_to;
  render_frame(c_to, m, d_to, 0);
  EXPECT_LE(frame_stats(c_to).estimated_amps, kMaxWorstAmps);
}

TEST_P(PowerBudgetLooks, WhiteTeamColorsClampedWithinBudget) {
  const DigitLook look = GetParam();
  MatchConfig cfg = beachref::test::make_config();
  cfg.team_a.color_rgb = 0xFFFFFFu;
  cfg.team_b.color_rgb = 0xFFFFFFu;
  cfg.best_of_sets = 3;
  cfg.players_per_team = 2;
  MatchEngine e = beachref::test::make_engine(cfg);
  DisplayModel base = make_display_model(e);
  base.digits = look;
  base.teams[0].sets = base.teams[1].sets = 1;
  base.server_number = 2;
  base.milestones.side_switch_due = true;

  double sum_amps = 0, worst_amps = 0;
  int frames = 0;
  for (int a = 0; a <= 30; ++a)
    for (int b = 0; b <= 30; ++b) {
      base.teams[0].score = a;
      base.teams[1].score = b;
      MemoryCanvas c;
      render_scoreboard(c, base, kClockAt2828);
      const double amps = frame_stats(c).estimated_amps;
      sum_amps += amps;
      worst_amps = std::max(worst_amps, amps);
      ++frames;
    }
  EXPECT_LE(sum_amps / frames, kMaxAverageAmps)
      << digit_font_name(look.font) << "/" << digit_style_name(look.style);
  EXPECT_LE(worst_amps, kMaxWorstAmps)
      << digit_font_name(look.font) << "/" << digit_style_name(look.style);
}

TEST(PowerBudget, AllOtherScreensStayWithinWorstCase) {
  DisplayModel m = model(28, 26, Team::A, 1);
  for (BannerKind k : {BannerKind::TimeUp, BannerKind::LastPoint}) {
    Banner b;
    b.kind = k;
    MemoryCanvas c;
    render_banner(c, m, b, 0);
    EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps) << banner_text(k);
  }
  {
    BannerDirector d;
    d.show_message("WWWWWWWWWWWWWWWW", 5, 0);
    MemoryCanvas c;
    render_banner(c, m, *d.current(0), 1000);
    EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps);
  }
  {
    BannerDirector d;
    d.show_climate(true, 65, 99, 8, 0);
    MemoryCanvas c;
    render_banner(c, m, *d.current(0), 0);
    EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps);
  }
  {
    MemoryCanvas c;
    render_pairing(c, "BR-8888", 120, {}, 0);
    EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps);
  }
  {
    MemoryCanvas c;
    render_boot(c, "beachref.local 192.168.43.57", {}, 0);  // QR screen
    EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps);
  }
  {
    BannerDirector d;
    d.start_timeout(false, Team::A, 120, 0);
    MemoryCanvas c;
    render_banner(c, m, *d.current(0), 0);
    EXPECT_LE(frame_stats(c).estimated_amps, kMaxWorstAmps);
  }
}
