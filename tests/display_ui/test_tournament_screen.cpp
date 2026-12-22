// SPDX-License-Identifier: MIT
// Tournament screens (docs/tournament.md, section 8).
#include <string>

#include "display_ui/helpers.hpp"
#include "display_ui/tournament_screen.hpp"
#include "tournament/tournament.hpp"

using namespace beachref;
using namespace beachref::display;
using namespace beachref::display::test;
using Screen = TournamentView::Screen;

namespace {

tournament::Tournament five() {
  tournament::Settings s;
  s.names = {"Irik", "Misha", "Kirill", "Zhenya", "Volodya"};
  tournament::Tournament t;
  std::string why;
  EXPECT_TRUE(t.start(s, &why)) << why;
  return t;
}

MemoryCanvas draw(const TournamentView& v, uint64_t elapsed, const DisplayModel& m = model(11, 7)) {
  MemoryCanvas c;
  render_tournament(c, m, v, elapsed, 0);
  return c;
}

}  // namespace

TEST(TournamentScreen, ViewFollowsThePhase) {
  tournament::Tournament t = five();
  TournamentView v = make_tournament_view(t, false);
  EXPECT_EQ(v.screen, Screen::Pairing);
  EXPECT_EQ(v.game, 1);
  EXPECT_EQ(v.total, 15);
  EXPECT_EQ(v.left, (std::array<std::string, 2>{"IRIK", "MISHA"}));  // player 1 serves
  EXPECT_EQ(v.right, (std::array<std::string, 2>{"KIRILL", "ZHENYA"}));
  EXPECT_EQ(v.sits, "VOLODYA");
  EXPECT_EQ(tournament_game_label(t), "");

  ASSERT_TRUE(t.begin_game());
  EXPECT_EQ(make_tournament_view(t, false).screen, Screen::None);  // the scoreboard
  EXPECT_EQ(tournament_game_label(t), "1/15");

  ASSERT_TRUE(t.update(true, 7, 11));
  v = make_tournament_view(t, true);
  EXPECT_EQ(v.screen, Screen::Result);
  EXPECT_EQ(v.result_label, "1/15");
  EXPECT_EQ(v.game, 2);  // the pairing that follows
  EXPECT_EQ(v.leaders, "1 KIRILL 1W +4   1 ZHENYA 1W +4   3 VOLODYA 0W 0");
  EXPECT_EQ(make_tournament_view(t, false).screen, Screen::Pairing);  // e.g. after a restart

  t.end();
  v = make_tournament_view(t, false);
  EXPECT_EQ(v.screen, Screen::Final);
  EXPECT_EQ(v.standings.rfind("4 IRIK 0W -4   4 MISHA 0W -4"), v.standings.size() - 28);
}

TEST(TournamentScreen, PairingGolden) {
  tournament::Tournament t = five();
  const TournamentView v = make_tournament_view(t, false);
  EXPECT_TRUE(matches_golden("tournament_pairing", draw(v, 0)));
  // The bottom line alternates SERVE IRIK / GAME 1/15.
  const MemoryCanvas a = draw(v, 0), b = draw(v, tlayout::kServeAlternateMs);
  EXPECT_NE(count_lit(a, {0, 24, 64, 8}), count_lit(b, {0, 24, 64, 8}));
  EXPECT_EQ(count_color(a, colors::kSwitch, {0, 24, 64, 8}), count_lit(a, {0, 24, 64, 8}));
  EXPECT_EQ(count_color(a, kColorA, {0, 0, 63, 7}), count_lit(a, {0, 0, 63, 7}));  // (63, 0): status
  EXPECT_EQ(count_color(a, kColorB, {0, 8, 64, 7}), count_lit(a, {0, 8, 64, 7}));
  // "KIRILL ZHENYA" is wider than the panel: it starts at the left edge.
  EXPECT_GT(count_lit(a, {0, 8, 6, 7}), 0);
  const MemoryCanvas slid = draw(v, 1000 + 12 * layout::kScrollMsPerPixel);
  EXPECT_NE(a.to_ascii(), slid.to_ascii());
}

TEST(TournamentScreen, ResultThenLeadersThenPairing) {
  tournament::Tournament t = five();
  ASSERT_TRUE(t.begin_game());
  ASSERT_TRUE(t.update(true, 11, 7));
  const TournamentView v = make_tournament_view(t, true);
  EXPECT_TRUE(matches_golden("tournament_result", draw(v, 0)));
  const uint64_t end = tournament_result_ms(v);
  EXPECT_GT(end, tlayout::kResultScoreMs + 4000);  // the leaders are wider than the panel

  TournamentScreen s;
  s.set(v, 1000);
  EXPECT_STREQ(s.name(1000), "tournament_result");
  EXPECT_STREQ(s.name(1000 + tlayout::kResultScoreMs), "tournament_standings");
  EXPECT_STREQ(s.name(1000 + end), "tournament_pairing");
  MemoryCanvas late, pairing;
  s.render(late, model(11, 7), 1000 + end);
  render_tournament(pairing, model(11, 7), make_tournament_view(t, false), 0, 0);
  EXPECT_EQ(late.to_ascii(), pairing.to_ascii());

  // Same screen and game again: the clock keeps running.
  s.set(v, 5000);
  EXPECT_STREQ(s.name(1000 + end), "tournament_pairing");
  // A reorder during the result does not start it again.
  TournamentView reordered = v;
  reordered.game = 5;
  s.set(reordered, 5500);
  EXPECT_STREQ(s.name(1000 + end), "tournament_pairing");
  s.set(TournamentView{}, 6000);
  EXPECT_FALSE(s.active());
  EXPECT_STREQ(s.name(6000), "");
}

TEST(TournamentScreen, FinalGolden) {
  tournament::Tournament t = five();
  t.end();
  EXPECT_TRUE(matches_golden("tournament_final", draw(make_tournament_view(t, false), 0)));
}

TEST(TournamentScreen, ScoreboardAlternatesClockAndGameNumber) {
  DisplayModel m = model(3, 2);
  m.game_label = "7/15";
  MemoryCanvas clock, label, plain;
  render_scoreboard(clock, m, 0);
  render_scoreboard(label, m, layout::kGameLabelAlternateMs);
  m.game_label.clear();
  render_scoreboard(plain, m, layout::kGameLabelAlternateMs);
  EXPECT_NE(clock.to_ascii(), label.to_ascii());
  EXPECT_NE(label.to_ascii(), plain.to_ascii());  // 0:03 without a tournament
  EXPECT_TRUE(matches_golden("scoreboard_game_label", label));
}
