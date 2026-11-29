// SPDX-License-Identifier: MIT
//
// Power budget (CLAUDE.md invariant #4, as agreed for Phase 2):
//   scoreboard frames over all scores 0-0 .. 30-30 must light
//   <= 25% of pixels on average and <= 37% in the worst case.
// The estimated panel current is reported for information only.
#include <cstdio>

#include "display_ui/helpers.hpp"

using namespace beachref;
using namespace beachref::display;
using namespace beachref::display::test;

namespace {
constexpr double kMaxAverageLit = 0.25;
constexpr double kMaxWorstLit = 0.37;
}  // namespace

TEST(PowerBudget, ScoreboardFramesStayWithinLitPixelBudget) {
  double sum_lit = 0, worst_lit = 0, sum_amps = 0, worst_amps = 0;
  int worst_a = 0, worst_b = 0, frames = 0;
  for (int a = 0; a <= 30; ++a)
    for (int b = 0; b <= 30; ++b) {
      // Best of 3 with a set score shown and the serve bar: the busiest layout.
      MemoryCanvas c;
      render_scoreboard(c, model(a, b, Team::A, 3, Team::A, 1, 1));
      const FrameStats s = frame_stats(c);
      sum_lit += s.lit_fraction;
      sum_amps += s.estimated_amps;
      if (s.lit_fraction > worst_lit) {
        worst_lit = s.lit_fraction;
        worst_a = a;
        worst_b = b;
      }
      if (s.estimated_amps > worst_amps) worst_amps = s.estimated_amps;
      ++frames;
    }
  const double avg_lit = sum_lit / frames;
  std::printf("[ power    ] lit pixels: average %.1f%%, worst %.1f%% at %d-%d\n", avg_lit * 100,
              worst_lit * 100, worst_a, worst_b);
  std::printf("[ power    ] est. panel current: average %.2f A, worst %.2f A (8.2 A full white)\n",
              sum_amps / frames, worst_amps);
  EXPECT_LE(avg_lit, kMaxAverageLit);
  EXPECT_LE(worst_lit, kMaxWorstLit);
}

TEST(PowerBudget, BannersAndMatchOverWithinWorstCase) {
  for (BannerKind k : {BannerKind::SetWon, BannerKind::Switch, BannerKind::Timeout,
                       BannerKind::MatchPoint, BannerKind::SetPoint, BannerKind::Ace}) {
    Banner b;
    b.kind = k;
    b.duration_ms = banner_duration_ms(k);
    MemoryCanvas c;
    render_banner(c, model(0, 0), b, 0);
    EXPECT_LE(frame_stats(c).lit_fraction, kMaxWorstLit) << banner_text(k);
  }
  DisplayModel m = model(28, 26, Team::A, 1);
  m.phase = Phase::MatchOver;
  m.finished_sets = {{28, 26}};
  MemoryCanvas c;
  render_match_over(c, m, 0);
  EXPECT_LE(frame_stats(c).lit_fraction, kMaxWorstLit);
}
