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

#include "display_ui/helpers.hpp"

using namespace beachref;
using namespace beachref::display;
using namespace beachref::display::test;

namespace {
constexpr double kMaxAverageAmps = 1.5;
constexpr double kMaxWorstAmps = 2.0;
constexpr uint64_t kClockAt2828 = (28 * 60 + 28) * 1000ull;  // "28:28": a heavy clock
}  // namespace

TEST(PowerBudget, ScoreboardFramesStayWithinCurrentBudget) {
  double sum_lit = 0, worst_lit = 0, sum_amps = 0, worst_amps = 0;
  int worst_a = 0, worst_b = 0, frames = 0;
  for (int a = 0; a <= 30; ++a)
    for (int b = 0; b <= 30; ++b) {
      // Busiest layout: best of 3 (sets digits), server number "2", clock
      // "28:28", and the switch sign.
      DisplayModel m = model(a, b, Team::A, 3, Team::A, 1, 1);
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
  std::printf("[ power    ] est. panel current: average %.2f A, worst %.2f A at %d-%d "
              "(limits %.1f / %.1f A)\n",
              avg_amps, worst_amps, worst_a, worst_b, kMaxAverageAmps, kMaxWorstAmps);
  std::printf("[ power    ] lit pixels (info): average %.1f%%, worst %.1f%%\n",
              sum_lit / frames * 100, worst_lit * 100);
  EXPECT_LE(avg_amps, kMaxAverageAmps);
  EXPECT_LE(worst_amps, kMaxWorstAmps);
}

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
