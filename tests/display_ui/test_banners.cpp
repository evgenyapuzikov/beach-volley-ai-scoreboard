// SPDX-License-Identifier: MIT
#include "display_ui/helpers.hpp"

using namespace beachref;
using namespace beachref::display;
namespace et = beachref::test;  // engine test helpers

namespace {

struct Rig {
  MatchEngine engine;
  BannerDirector director;
  uint64_t now = 100000;

  explicit Rig(const MatchConfig& c = et::make_config()) : engine(et::make_engine(c)) { sync(); }

  void sync() { director.update(make_display_model(engine), now); }
  void point(Team t, PointReason r = PointReason::Normal) {
    engine.add_point(t, r, now);
    sync();
  }
  void points(Team t, int n) {
    for (int i = 0; i < n; ++i) point(t);
  }
  /// Alternate points so the set stays close, ending exactly at a:b.
  void play_to(int a, int b) {
    et::play_to(engine, a, b);
    sync();
  }
  const Banner* at(uint64_t offset) const { return director.current(now + offset); }
};

std::vector<BannerKind> kinds(const BannerDirector& d) {
  std::vector<BannerKind> out;
  for (const Banner& b : d.queue()) out.push_back(b.kind);
  return out;
}

}  // namespace

TEST(Banners, TextsFitAndDurations) {
  for (BannerKind k : {BannerKind::SetWon, BannerKind::Switch, BannerKind::Timeout,
                       BannerKind::MatchPoint, BannerKind::SetPoint, BannerKind::Ace}) {
    EXPECT_LE(text_width(banner_text(k), TextStyle::Banner), 64) << banner_text(k);
    EXPECT_GE(banner_duration_ms(k), 3000u);
    EXPECT_LE(banner_duration_ms(k), 4000u);
  }
}

TEST(Banners, NoneAtStartOrForOrdinaryPoints) {
  Rig r;
  EXPECT_EQ(r.at(0), nullptr);
  r.point(Team::A);
  r.point(Team::B);
  EXPECT_EQ(r.at(0), nullptr);
  EXPECT_TRUE(r.director.queue().empty());
}

TEST(Banners, SideSwitchShowsSwitchForFourSeconds) {
  Rig r;
  r.points(Team::A, 6);
  EXPECT_EQ(r.at(0), nullptr);
  r.point(Team::B);  // total 7
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::Switch);
  ASSERT_NE(r.at(3999), nullptr);
  EXPECT_EQ(r.at(4000), nullptr);
}

TEST(Banners, SeveralEventsAreQueuedInPriorityOrder) {
  Rig r;
  r.play_to(20, 15);  // 35 total: switch due, A on set (= match) point
  EXPECT_EQ(kinds(r.director),
            (std::vector<BannerKind>{BannerKind::Switch, BannerKind::MatchPoint}));
  EXPECT_EQ(r.at(0)->kind, BannerKind::Switch);
  EXPECT_EQ(r.at(4000)->kind, BannerKind::MatchPoint);
  EXPECT_EQ(r.at(4000)->team, Team::A);
  EXPECT_EQ(r.at(6999)->kind, BannerKind::MatchPoint);
  EXPECT_EQ(r.at(7000), nullptr);
}

TEST(Banners, TechnicalTimeoutAndSwitchAt21) {
  Rig r;
  r.play_to(11, 10);
  EXPECT_EQ(kinds(r.director), (std::vector<BannerKind>{BannerKind::Switch, BannerKind::Timeout}));
}

TEST(Banners, SetPointInFirstSetOfBestOfThree) {
  Rig r(et::make_config({"A1"}, {"B1"}, 21, 3));
  r.play_to(17, 20);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::SetPoint);
  EXPECT_EQ(r.at(0)->team, Team::B);
  EXPECT_FALSE(r.at(0)->both_teams);
}

TEST(Banners, BothTeamsOnMatchPointWithCapIsTheLastPoint) {
  auto c = et::make_config();
  c.point_cap = 23;
  Rig r(c);
  r.play_to(22, 22);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::LastPoint);
  EXPECT_TRUE(r.at(0)->both_teams);
}

TEST(Banners, TenTenInAGameToElevenIsTheLastPoint) {
  auto c = et::make_config();
  c.win_points = 11;
  c.win_by_two = false;
  c.side_switch_at = 6;  // the tournament's rules
  Rig r(c);
  r.play_to(10, 9);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::MatchPoint);  // game point for the leaders
  r.play_to(10, 10);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::LastPoint);
  EXPECT_EQ(banner_label(*r.at(0)), "LAST POINT");
}

TEST(Banners, AceUsesScoringTeam) {
  Rig r;
  r.point(Team::B);  // side-out, B serves
  r.point(Team::B, PointReason::Ace);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::Ace);
  EXPECT_EQ(r.at(0)->team, Team::B);
}

TEST(Banners, SetWonThenScoreboard) {
  Rig r(et::make_config({"A1"}, {"B1"}, 21, 3));
  r.points(Team::A, 20);
  r.point(Team::A);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::SetWon);
  EXPECT_EQ(r.at(0)->team, Team::A);
  EXPECT_EQ(r.director.queue().size(), 1u);  // no switch/set-point noise on a won set
  EXPECT_EQ(r.at(3000), nullptr);
}

TEST(Banners, MatchWonShowsNoBanner) {
  Rig r;
  r.points(Team::A, 21);
  EXPECT_TRUE(r.engine.is_match_over());
  EXPECT_TRUE(r.director.queue().empty());
}

TEST(Banners, NewPointReplacesQueue) {
  Rig r;
  r.points(Team::A, 7);
  ASSERT_EQ(r.at(0)->kind, BannerKind::Switch);
  r.now += 1000;
  r.point(Team::A);  // ordinary point, mid-banner
  EXPECT_EQ(r.at(0), nullptr);
  EXPECT_TRUE(r.director.queue().empty());
}

TEST(Banners, UndoAndResetClearBanners) {
  Rig r;
  r.points(Team::A, 7);
  ASSERT_NE(r.at(0), nullptr);
  r.engine.undo_last_point();
  r.sync();
  EXPECT_EQ(r.at(0), nullptr);

  r.points(Team::A, 1);  // back to 7: switch again
  ASSERT_NE(r.at(0), nullptr);
  r.engine.reset_match(r.now);
  r.sync();
  EXPECT_EQ(r.at(0), nullptr);
}

TEST(Banners, SwapSidesDoesNotTriggerOrClear) {
  Rig r;
  r.points(Team::A, 7);
  r.engine.swap_sides();
  r.sync();
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::Switch);
}

TEST(Messages, ShortTextStaysForMinSeconds) {
  BannerDirector d;
  d.show_message("Nice!", 4, 1000);
  ASSERT_NE(d.current(1000), nullptr);
  EXPECT_EQ(d.current(1000)->kind, BannerKind::Message);
  EXPECT_EQ(d.current(1000)->text, "Nice!");
  EXPECT_NE(d.current(4999), nullptr);
  EXPECT_EQ(d.current(5000), nullptr);
}

TEST(Messages, LongTextStaysUntilScrolledPastOnce) {
  BannerDirector d;
  const std::string text = "Kirill serves like a lighthouse";  // much wider than 64 px
  d.show_message(text, 2, 0);
  const int w = text_width(text, TextStyle::Banner);
  const uint64_t scroll = static_cast<uint64_t>(w + 64) * layout::kScrollMsPerPixel;
  ASSERT_GT(scroll, 2000u);
  EXPECT_NE(d.current(scroll - 1), nullptr);
  EXPECT_EQ(d.current(scroll), nullptr);
}

TEST(Messages, SanitizedCappedAndReplaced) {
  BannerDirector d;
  d.show_message("ok\x01" + std::string(80, 'x'), 3, 0);
  ASSERT_NE(d.message(), nullptr);
  EXPECT_EQ(d.message()->text.size(), BannerDirector::kMaxMessageLength);
  EXPECT_EQ(d.message()->text.substr(0, 3), "ok?");
  d.show_message("second", 3, 100);
  EXPECT_EQ(d.current(100)->text, "second");
  d.show_message("   ", 3, 200);  // blank: ignored
  EXPECT_EQ(d.current(200)->text, "second");
  d.clear();
  EXPECT_EQ(d.current(200), nullptr);
}

TEST(Messages, GameBannersTakePriority) {
  Rig r;
  r.director.show_message("Go Sharks", 10, r.now);
  ASSERT_EQ(r.at(0)->kind, BannerKind::Message);
  r.points(Team::A, 7);  // SWITCH for 4 s
  EXPECT_EQ(r.at(0)->kind, BannerKind::Switch);
  EXPECT_EQ(r.at(4000)->kind, BannerKind::Message);  // message resumes afterwards
  r.point(Team::A);  // an ordinary point does not cancel the message
  EXPECT_EQ(r.at(0)->kind, BannerKind::Message);
  EXPECT_EQ(r.at(10000), nullptr);  // it keeps its own timer
}

TEST(Banners, MissedUpdatesUseLatestPointOnly) {
  Rig r;
  et::add_points(r.engine, Team::A, 7);  // 7th point is a switch...
  r.engine.add_point(Team::A);           // ...but the 8th is not, and we sync only now
  r.sync();
  EXPECT_EQ(r.at(0), nullptr);
}

// ---- Climate screen (show_climate) ---------------------------------------------------

TEST(ClimateBanner, ShowsRoundedReadingWithHeatLevel) {
  BannerDirector d;
  d.show_climate(true, 41.4, 30.6, 8, 1000);
  const Banner* b = d.current(1000);
  ASSERT_NE(b, nullptr);
  EXPECT_EQ(b->kind, BannerKind::Climate);
  EXPECT_EQ(b->text, "BOX 41C");
  EXPECT_EQ(b->text2, "RH 31%");
  EXPECT_EQ(b->heat, 0);
  EXPECT_EQ(banner_label(*b), "BOX 41C RH 31%");
  EXPECT_NE(d.current(8999), nullptr);
  EXPECT_EQ(d.current(9000), nullptr);  // 8 s, then back to the scoreboard
  d.show_climate(true, 47, 20, 8, 0);
  EXPECT_EQ(d.current(0)->heat, 1);
  d.show_climate(true, 58, 20, 8, 0);
  EXPECT_EQ(d.current(0)->heat, 2);
}

TEST(ClimateBanner, NoSensorShowsDashes) {
  BannerDirector d;
  d.show_climate(false, 0, 0, 8, 0);
  EXPECT_EQ(banner_label(*d.current(0)), "BOX --C RH --%");
}

TEST(ClimateBanner, ReplacesARunningMessageAndViceVersa) {
  BannerDirector d;
  d.show_message("HELLO", 5, 0);
  d.show_climate(true, 30, 40, 8, 100);
  EXPECT_EQ(d.current(200)->kind, BannerKind::Climate);
  d.show_message("BYE", 5, 300);
  EXPECT_EQ(d.current(400)->kind, BannerKind::Message);
}

// ---- Team timeout countdown ----------------------------------------------------------

TEST(Timeout, CountdownCoversBannersThenTimeAndCounter) {
  Rig r;
  r.points(Team::A, 7);  // SWITCH banner queued
  r.director.start_timeout(true, Team::B, 30, r.now);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::Countdown);
  EXPECT_EQ(r.director.timeout_seconds_left(r.now), 30u);
  EXPECT_EQ(r.director.timeout_seconds_left(r.now + 29001), 1u);
  EXPECT_EQ(r.director.timeouts_over(), 0u);

  r.now += 30000;  // ran out
  r.sync();
  EXPECT_EQ(r.director.timeouts_over(), 1u);
  EXPECT_FALSE(r.director.timeout_running(r.now));
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::TimeUp);
  EXPECT_EQ(r.at(BannerDirector::kTimeUpMs), nullptr);  // back to the scoreboard
  r.sync();
  EXPECT_EQ(r.director.timeouts_over(), 1u);  // counted once
}

TEST(Timeout, PointOrEndStopsItWithoutWhistle) {
  Rig r;
  r.director.start_timeout(false, Team::A, 30, r.now);
  r.now += 5000;
  r.point(Team::A);
  EXPECT_FALSE(r.director.timeout_running(r.now));
  r.director.start_timeout(true, Team::A, 30, r.now);
  r.director.end_timeout();
  r.now += 40000;
  r.sync();
  EXPECT_EQ(r.director.timeouts_over(), 0u);
  EXPECT_EQ(r.at(0), nullptr);
}

TEST(Timeout, CountdownScreenShowsSecondsInTeamColourAndScore) {
  using beachref::display::test::count_color;
  using beachref::display::test::kColorA;
  using beachref::display::test::kColorB;
  using beachref::display::test::Rect;
  Rig r;
  r.points(Team::A, 3);
  r.director.start_timeout(true, Team::B, 30, r.now);
  MemoryCanvas c;
  const DisplayModel m = make_display_model(r.engine);
  render_frame(c, m, r.director, r.now + 5500);  // 25 s left
  EXPECT_GT(count_color(c, kColorB, Rect{19, 2, 26, 24}), 40);  // big "25"
  EXPECT_GT(count_color(c, colors::kClock, Rect{0, 27, 64, 5}), 5);  // "3-0"
  EXPECT_EQ(count_color(c, kColorA, Rect{0, 0, 64, 32}), 0);
  // Without a team: neutral colour.
  r.director.start_timeout(false, Team::A, 30, r.now);
  render_frame(c, m, r.director, r.now);
  EXPECT_GT(count_color(c, colors::kNeutral, Rect{19, 2, 26, 24}), 40);
}

// ---- Break timer --------------------------------------------------------------------

TEST(BreakTimer, SharesTheCountdownSlotWithTimeUpAndWhistle) {
  Rig r;
  r.director.start_break(180, r.now);
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::Break);
  EXPECT_TRUE(r.director.break_running(r.now));
  EXPECT_EQ(r.director.timeout_seconds_left(r.now + 500), 180u);
  r.now += 180000;
  r.sync();
  EXPECT_FALSE(r.director.break_running(r.now));
  EXPECT_EQ(r.director.timeouts_over(), 1u);  // same whistle counter
  ASSERT_NE(r.at(0), nullptr);
  EXPECT_EQ(r.at(0)->kind, BannerKind::TimeUp);
  // A team timeout replaces a running break; a point ends either.
  r.director.start_break(60, r.now);
  r.director.start_timeout(true, Team::A, 30, r.now);
  EXPECT_FALSE(r.director.break_running(r.now));
  EXPECT_TRUE(r.director.timeout_running(r.now));
  r.director.start_break(60, r.now);
  r.now += 1000;
  r.point(Team::B);
  EXPECT_FALSE(r.director.timeout_running(r.now));
  r.now += 70000;
  r.sync();
  EXPECT_EQ(r.director.timeouts_over(), 1u);  // no whistle for the ended break
}

TEST(BreakTimer, ScreenShowsMinutesAndSecondsAndScore) {
  using beachref::display::test::count_color;
  using beachref::display::test::Rect;
  Rig r;
  r.points(Team::A, 2);
  r.director.start_break(600, r.now);
  MemoryCanvas c;
  const DisplayModel m = make_display_model(r.engine);
  render_frame(c, m, r.director, r.now);  // "10:00": 58 px wide, centred
  EXPECT_GT(count_color(c, colors::kBreak, Rect{3, 2, 12, 24}), 10);   // the "1"
  EXPECT_GT(count_color(c, colors::kBreak, Rect{47, 2, 14, 24}), 40);  // the last "0"
  EXPECT_GT(count_color(c, colors::kClock, Rect{0, 27, 64, 5}), 5);      // "2-0"
  render_frame(c, m, r.director, r.now + 600000 - 59000);  // "0:59": narrower
  EXPECT_EQ(count_color(c, colors::kBreak, Rect{0, 0, 9, 27}), 0);
  EXPECT_GT(count_color(c, colors::kBreak, Rect{9, 2, 46, 24}), 100);
}

TEST(BreakTimer, BigTimeFormat) {
  using beachref::display::test::count_color;
  using beachref::display::test::Rect;
  MemoryCanvas c;
  c.clear();
  draw_big_time(c, 125, colors::kNeutral);  // "2:05": 12+2+2+2+26 = 44 px from x 10
  EXPECT_EQ(count_color(c, colors::kNeutral, Rect{0, 0, 10, 32}), 0);
  EXPECT_EQ(count_color(c, colors::kNeutral, Rect{54, 0, 10, 32}), 0);
  EXPECT_GT(count_color(c, colors::kNeutral, Rect{24, 2, 2, 24}), 8);  // colon dots
}

TEST(TimeoutCountdown, LongTimeoutUsesFullHeightDigitsAbove99) {
  using beachref::display::test::count_color;
  using beachref::display::test::kColorA;
  using beachref::display::test::Rect;
  Rig r;
  r.director.start_timeout(true, Team::A, 120, r.now);
  MemoryCanvas c;
  const DisplayModel m = make_display_model(r.engine);
  render_frame(c, m, r.director, r.now);
  // 120 uses three 12x24 digits (40 px centred from x=12, y=2..25).
  EXPECT_GT(count_color(c, kColorA, Rect{12, 2, 40, 5}), 10);   // top rows (banner font wouldn't reach y=2)
  EXPECT_GT(count_color(c, kColorA, Rect{12, 21, 40, 5}), 10);  // bottom rows
}
