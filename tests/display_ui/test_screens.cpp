// SPDX-License-Identifier: MIT
#include "display_ui/helpers.hpp"

using namespace beachref;
using namespace beachref::display;
using namespace beachref::display::test;
namespace L = beachref::display::layout;
namespace et = beachref::test;

namespace {
Banner banner(BannerKind k, Team t = Team::A, bool both = false, uint64_t start = 0) {
  Banner b;
  b.kind = k;
  b.team = t;
  b.both_teams = both;
  b.start_ms = start;
  b.duration_ms = banner_duration_ms(k);
  return b;
}
MemoryCanvas draw_banner(const Banner& b, uint64_t now) {
  MemoryCanvas c;
  render_banner(c, model(0, 0), b, now);
  return c;
}
}  // namespace

// ---- Banners ----------------------------------------------------------------

TEST(Screens, GoldenSwitchBanner) {
  EXPECT_TRUE(matches_golden("banner_switch", draw_banner(banner(BannerKind::Switch), 0)));
}

TEST(Screens, GoldenMatchPointBanner) {
  EXPECT_TRUE(matches_golden("banner_match_pt", draw_banner(banner(BannerKind::MatchPoint), 0)));
}

TEST(Screens, SwitchBannerFlashesYellow) {
  const Banner b = banner(BannerKind::Switch, Team::A, false, 1000);
  const MemoryCanvas on = draw_banner(b, 1000);
  EXPECT_GT(count_color(on, colors::kSwitch, {0, 0, 64, 32}), 0);
  EXPECT_EQ(count_lit(on, {0, 0, 64, 32}), count_color(on, colors::kSwitch, {0, 0, 64, 32}));
  EXPECT_EQ(count_lit(draw_banner(b, 1250), {0, 0, 64, 32}), 0);
  EXPECT_GT(count_lit(draw_banner(b, 1500), {0, 0, 64, 32}), 0);
}

TEST(Screens, BannerColours) {
  const Rect all{0, 0, 64, 32};
  auto only = [&](const MemoryCanvas& c, Rgb col) {
    return count_lit(c, all) > 0 && count_lit(c, all) == count_color(c, col, all);
  };
  EXPECT_TRUE(only(draw_banner(banner(BannerKind::SetPoint, Team::B), 0), kColorB));
  EXPECT_TRUE(only(draw_banner(banner(BannerKind::SetPoint, Team::A, true), 0), colors::kNeutral));
  EXPECT_TRUE(only(draw_banner(banner(BannerKind::Ace, Team::A), 0), kColorA));
  EXPECT_TRUE(only(draw_banner(banner(BannerKind::Timeout), 0), colors::kTimeout));
  EXPECT_TRUE(only(draw_banner(banner(BannerKind::SetWon, Team::B), 0), kColorB));
}

TEST(Screens, BannerTextIsCentredInMiddleBand) {
  const MemoryCanvas c = draw_banner(banner(BannerKind::Ace), 0);
  std::string where;
  EXPECT_TRUE(only_lit_inside(c, {{0, L::kBannerY, 64, 14}}, &where)) << where;
  const int w = text_width("ACE!", TextStyle::Banner);
  EXPECT_EQ(count_lit(c, {0, 0, (64 - w) / 2, 32}), 0);
  EXPECT_EQ(count_lit(c, {(64 - w) / 2 + w, 0, 64, 32}), 0);
}

TEST(Screens, MessageBannerIsCentredOrScrolls) {
  BannerDirector d;
  d.show_message("hi there", 3, 1000);
  MemoryCanvas c;
  render_banner(c, model(0, 0), *d.current(1000), 1000);
  EXPECT_EQ(count_lit(c, {0, 0, 64, 32}), count_color(c, colors::kMessage, {0, 0, 64, 32}));
  EXPECT_TRUE(matches_golden("banner_message_short", c));

  d.show_message("Kirill serves like a lighthouse", 3, 0);
  MemoryCanvas t0, t1;
  render_banner(t0, model(0, 0), *d.current(800), 800);
  render_banner(t1, model(0, 0), *d.current(800 + L::kScrollMsPerPixel), 800 + L::kScrollMsPerPixel);
  for (int y = 0; y < 32; ++y)
    for (int x = 0; x < 63; ++x) ASSERT_EQ(t1.get(x, y), t0.get(x + 1, y)) << x << "," << y;
}

TEST(Screens, PrintableAsciiRendersWithoutQuestionMarks) {
  BannerDirector d;
  // 16 chars scroll in from the right edge; compare 1.5 s in, when text is on screen.
  d.show_message("{[(A&B)]}=<#1@%>", 3, 0);
  MemoryCanvas c, q;
  render_banner(c, model(0, 0), *d.current(1500), 1500);
  d.show_message("????????????????", 3, 0);
  render_banner(q, model(0, 0), *d.current(1500), 1500);
  EXPECT_GT(count_lit(c, {0, 0, 64, 32}), 0);
  EXPECT_NE(c.to_ascii(), q.to_ascii());
}

// ---- Match over ---------------------------------------------------------------

TEST(Screens, GoldenMatchOverBestOfThree) {
  DisplayModel m = model(15, 9, Team::A, 3, Team::A, 2, 1);
  m.phase = Phase::MatchOver;
  m.winner = Team::A;
  MemoryCanvas c;
  render_match_over(c, m, 0);
  EXPECT_TRUE(matches_golden("match_over_bo3", c));
}

TEST(Screens, MatchOverBestOfOneShowsFinalScoreAndFlashesName) {
  DisplayModel m = model(19, 21, Team::B, 1, Team::A);
  m.phase = Phase::MatchOver;
  m.winner = Team::B;
  m.finished_sets = {{19, 21}};
  MemoryCanvas on, off;
  render_match_over(on, m, 0);
  render_match_over(off, m, 800);
  const Rect name{0, 0, 64, 16}, score{0, 16, 64, 16};
  EXPECT_GT(count_color(on, kColorB, name), 0);  // "TEAM 2" in the winner's colour
  EXPECT_EQ(count_lit(off, name), 0);            // flash off-phase
  EXPECT_EQ(count_lit(on, score), count_lit(off, score));
  EXPECT_GT(count_color(on, kColorA, score), 0);  // "19" for the left team
  EXPECT_GT(count_color(on, kColorB, score), 0);  // "21"
  EXPECT_TRUE(matches_golden("match_over_bo1", on));
}

TEST(Screens, LongNamesScroll) {
  DisplayModel m = model(21, 5);
  m.teams[0].name = "Kirill and Maxim";
  m.phase = Phase::MatchOver;
  m.finished_sets = {{21, 5}};
  MemoryCanvas t0, t1;
  render_match_over(t0, m, 400);
  render_match_over(t1, m, 400 + L::kScrollMsPerPixel);
  // One pixel to the left per kScrollMsPerPixel.
  for (int y = 0; y < 16; ++y)
    for (int x = 0; x < 63; ++x) ASSERT_EQ(t1.get(x, y), t0.get(x + 1, y)) << x << "," << y;
}

// ---- Boot -----------------------------------------------------------------------

TEST(Screens, GoldenBootMarquee) {
  MemoryCanvas c;
  // With an IP address: QR for 5 s, then the running text (2 s into it here).
  render_boot(c, "beachref.local 192.168.4.1", DeviceStatus{WifiState::Connected, false, false},
              7000);
  EXPECT_TRUE(matches_golden("boot_marquee_2s", c));
}

TEST(Screens, BootAddressScrollFinishesBeforeReturningToQr) {
  const std::string addr = "beachref.local 192.168.4.1";
  const DeviceStatus dev{WifiState::Connected, false, false};
  const int tw = text_width("BEACHREF.LOCAL 192.168.4.1", TextStyle::Banner);
  const uint64_t scroll_ms = static_cast<uint64_t>(tw + L::kWidth) * L::kScrollMsPerPixel;
  ASSERT_GT(scroll_ms, L::kAddressAlternateMs);

  MemoryCanvas past_5s, qr_again;
  // 6 s into the text phase (t = 11000 ms): still scrolling text (only in y 9..22),
  // not cut back to the QR code (which occupies y 3..27) at 5 s.
  render_boot(past_5s, addr, dev, L::kAddressAlternateMs + 6000);
  EXPECT_EQ(count_lit(past_5s, {0, 2, 30, 6}), 0);
  EXPECT_GT(count_color(past_5s, colors::kBootText, {0, L::kBannerY, 64, 14}), 0);

  // Once the full scroll completes, it alternates back to the QR code.
  render_boot(qr_again, addr, dev, L::kAddressAlternateMs + scroll_ms + 100);
  EXPECT_GT(count_lit(qr_again, {0, 2, 30, 6}), 25);
}

TEST(Screens, GoldenAddressQr) {
  MemoryCanvas c;
  render_boot(c, "beachref.local 192.168.43.57", DeviceStatus{WifiState::Connected, false, false}, 1000);
  EXPECT_TRUE(matches_golden("address_qr", c));
  EXPECT_EQ(address_qr_text("beachref.local 192.168.43.57"), "HTTP://192.168.43.57");
  EXPECT_EQ(address_qr_text("10.0.0.7 x"), "HTTP://10.0.0.7");
  EXPECT_EQ(address_qr_text("BeachRef-Setup 192.168.4.1"), "HTTP://192.168.4.1");
  EXPECT_EQ(address_qr_text("beachref.local"), "");
  EXPECT_EQ(address_qr_text("1.2.3"), "");
  EXPECT_EQ(address_qr_text("256.1.1.1"), "");
  EXPECT_EQ(address_qr_text("1.2.3.4.5"), "");
  // No address: always the running text.
  MemoryCanvas a, b;
  render_boot(a, "BEACHREF", {}, 0);
  render_boot(b, "BEACHREF", {}, 0);
  EXPECT_EQ(a.to_ascii(), b.to_ascii());
}

TEST(Screens, GoldenPairing) {
  MemoryCanvas c;
  render_pairing(c, "BR-4821", 118, DeviceStatus{WifiState::Connected, false, false}, 0);
  EXPECT_TRUE(matches_golden("pairing", c));
}

TEST(Screens, ShortBootTextIsCentredAndStatic) {
  MemoryCanvas a, b;
  render_boot(a, "AP MODE", {}, 0);
  render_boot(b, "AP MODE", {}, 5000);
  EXPECT_EQ(a.to_ascii(), b.to_ascii());
  EXPECT_GT(count_lit(a, {0, 0, 64, 32}), 1);
}

// ---- Status pixel -----------------------------------------------------------------

TEST(StatusPixel, WifiStates) {
  EXPECT_EQ(status_color({WifiState::Connected, false, false}, 0), colors::kStatusWifiOk);
  EXPECT_EQ(status_color({WifiState::Disconnected, false, false}, 0), colors::kStatusWifiDown);
  EXPECT_EQ(status_color({WifiState::Connecting, false, false}, 0), colors::kStatusWifiConnecting);
  EXPECT_EQ(status_color({WifiState::Connecting, false, false}, 500), kBlack);
  EXPECT_EQ(status_color({WifiState::Connecting, false, false}, 1000), colors::kStatusWifiConnecting);
}

TEST(StatusPixel, ListeningPulsesCyan) {
  const DeviceStatus d{WifiState::Connected, true, false};
  const Rgb low = status_color(d, 0), high = status_color(d, 500), mid = status_color(d, 250);
  EXPECT_EQ(low.r, 0);
  EXPECT_EQ(low.g, low.b);
  EXPECT_GT(low.g, 0);  // never fully dark
  EXPECT_GT(high.g, mid.g);
  EXPECT_GT(mid.g, low.g);
  EXPECT_EQ(status_color(d, 1000), low);
}

TEST(StatusPixel, ErrorBlinksRedAndWins) {
  const DeviceStatus d{WifiState::Connected, true, true};
  EXPECT_EQ(status_color(d, 0), colors::kStatusError);
  EXPECT_EQ(status_color(d, 250), kBlack);
  EXPECT_EQ(status_color(d, 500), colors::kStatusError);
}

// ---- Top-level frame ----------------------------------------------------------------

TEST(Frame, PicksScreenAndAlwaysDrawsStatusPixel) {
  MatchEngine e = et::make_engine(et::make_config());
  BannerDirector d;
  const DeviceStatus dev{WifiState::Connected, false, false};
  MemoryCanvas c;

  render_frame(c, make_display_model(e, dev), d, 0);
  EXPECT_EQ(c.present_count(), 1);
  EXPECT_EQ(c.get(L::kStatusX, L::kStatusY), colors::kStatusWifiOk);
  const Rect server_box{L::kServerNumberX, L::kServerNumberY, L::kServerNumberWidth,
                       L::kServerNumberHeight};
  EXPECT_GT(count_color(c, kColorA, server_box), 0);  // scoreboard: Anna (1) serves

  et::add_points(e, Team::A, 7);  // switch
  d.update(make_display_model(e, dev), 1000);
  render_frame(c, make_display_model(e, dev), d, 1000);
  EXPECT_GT(count_color(c, colors::kSwitch, {0, 0, 64, 32}), 0);
  EXPECT_EQ(c.get(L::kStatusX, L::kStatusY), colors::kStatusWifiOk);

  render_frame(c, make_display_model(e, dev), d, 5000);  // banner over
  // Only the 17-pixel switch sign stays yellow (score still at the switch).
  EXPECT_EQ(count_color(c, colors::kSwitch, {0, 0, 64, 32}), 17);
  EXPECT_GT(count_color(c, kColorA, server_box), 0);

  et::add_points(e, Team::A, 14);  // 21-0: match over
  d.update(make_display_model(e, dev), 6000);
  render_frame(c, make_display_model(e, dev), d, 6000);
  MemoryCanvas expected;  // the match-over screen plus the status pixel
  render_match_over(expected, make_display_model(e, dev), 6000);
  draw_status_pixel(expected, dev, 6000);
  EXPECT_EQ(c.to_rgb_bytes(), expected.to_rgb_bytes());
  EXPECT_GT(count_color(c, kColorA, {0, 0, 64, 16}), 0);  // winner name
  EXPECT_EQ(c.present_count(), 4);
}

TEST(Frame, ModelReflectsEngine) {
  MatchConfig cfg = et::make_config({"Anna"}, {"Boris"}, 21, 3);
  MatchEngine e = et::make_engine(cfg);
  et::add_points(e, Team::B, 21);
  e.add_point(Team::A, PointReason::Ace);
  e.swap_sides();
  const DisplayModel m = make_display_model(e, {WifiState::Connecting, true, false});
  EXPECT_EQ(m.team(Team::A).name, "Team 1");
  EXPECT_EQ(m.team(Team::A).score, 1);
  EXPECT_EQ(m.team(Team::B).sets, 1);
  EXPECT_EQ(m.left_team, Team::B);
  EXPECT_EQ(m.serving_team, Team::A);
  EXPECT_EQ(m.server_number, 1);  // Anna (only player)
  EXPECT_EQ(m.team(Team::A).players, 1);
  EXPECT_EQ(m.best_of_sets, 3);
  EXPECT_EQ(m.point_seq, 22u);
  EXPECT_EQ(m.last_point_team, Team::A);
  EXPECT_TRUE(m.milestones.ace);
  ASSERT_EQ(m.finished_sets.size(), 1u);
  EXPECT_EQ(m.finished_sets[0][1], 21);
  EXPECT_TRUE(m.device.listening);
}

TEST(Screens, GoldenClimateScreen) {
  BannerDirector d;
  d.show_climate(true, 41, 30, 8, 0);
  MemoryCanvas c = draw_banner(*d.current(0), 0);
  EXPECT_TRUE(matches_golden("banner_climate", c));
  EXPECT_EQ(c.get(0, 0), Rgb{});  // corner kept free for the status pixel
}

TEST(Screens, ClimateHeatColours) {
  BannerDirector d;
  auto first_lit = [](const MemoryCanvas& c) {
    for (int y = 0; y < 16; ++y)
      for (int x = 0; x < L::kWidth; ++x)
        if (c.get(x, y) != Rgb{}) return c.get(x, y);
    return Rgb{};
  };
  d.show_climate(true, 30, 30, 8, 0);
  EXPECT_EQ(first_lit(draw_banner(*d.current(0), 0)), colors::kMessage);
  d.show_climate(true, 50, 30, 8, 0);
  EXPECT_EQ(first_lit(draw_banner(*d.current(0), 0)), colors::kSwitch);
  d.show_climate(true, 60, 30, 8, 0);
  EXPECT_EQ(first_lit(draw_banner(*d.current(0), 0)), colors::kStatusError);
}

TEST(Frame, OverlaysTakePriorityOverMatchOver) {
  MatchEngine e = et::make_engine(et::make_config());
  et::add_points(e, Team::A, 21);
  ASSERT_TRUE(e.is_match_over());
  const DeviceStatus dev{WifiState::Connected, false, false};
  const DisplayModel m = make_display_model(e, dev);

  auto check_overlay = [&](BannerDirector& d, uint64_t during_ms, uint64_t after_ms) {
    MemoryCanvas active, expired, match_over;
    render_frame(active, m, d, during_ms);
    render_match_over(match_over, m, during_ms);
    draw_status_pixel(match_over, dev, during_ms);
    EXPECT_NE(active.to_rgb_bytes(), match_over.to_rgb_bytes());

    d.update(m, after_ms);
    render_frame(expired, m, d, after_ms);
    render_match_over(match_over, m, after_ms);
    draw_status_pixel(match_over, dev, after_ms);
    EXPECT_EQ(expired.to_rgb_bytes(), match_over.to_rgb_bytes());
  };

  BannerDirector d_break;
  d_break.start_break(60, 1000);
  check_overlay(d_break, 2000, 65000);  // past break + 3 s TIME banner

  BannerDirector d_msg;
  d_msg.show_message("HELLO", 4, 1000);
  check_overlay(d_msg, 2000, 6000);

  BannerDirector d_climate;
  d_climate.show_climate(true, 41, 30, 8, 1000);
  check_overlay(d_climate, 2000, 10000);
}
