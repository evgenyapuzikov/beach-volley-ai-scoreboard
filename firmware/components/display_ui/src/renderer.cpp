// SPDX-License-Identifier: MIT
#include "display_ui/renderer.hpp"

#include <string>
#include <utility>

#include "display_ui/fonts.hpp"

namespace beachref::display {

using namespace layout;

// ---------------------------------------------------------------------------
// Building blocks
// ---------------------------------------------------------------------------

Rgb status_color(const DeviceStatus& device, uint64_t now_ms) {
  if (device.error) return (now_ms / 250) % 2 == 0 ? colors::kStatusError : kBlack;
  if (device.listening) {
    // Triangle pulse, 1 s period, never fully dark.
    const uint64_t phase = now_ms % 1000;
    const uint64_t tri = phase < 500 ? phase : 1000 - phase;  // 0..500
    const auto level = static_cast<uint8_t>(40 + tri * 215 / 500);
    return Rgb{0, level, level};
  }
  switch (device.wifi) {
    case WifiState::Connected: return colors::kStatusWifiOk;
    case WifiState::Connecting:
      return (now_ms / 500) % 2 == 0 ? colors::kStatusWifiConnecting : kBlack;
    case WifiState::Disconnected: return colors::kStatusWifiDown;
  }
  return kBlack;
}

void draw_status_pixel(ICanvas& canvas, const DeviceStatus& device, uint64_t now_ms) {
  canvas.set_pixel(kStatusX, kStatusY, status_color(device, now_ms));
}

void draw_team_score(ICanvas& canvas, int score, int area_x, Rgb color) {
  if (score < 0) score = 0;
  const std::string s = std::to_string(score);
  if (s.size() <= 2) {
    const int n = static_cast<int>(s.size());
    const int w = n * kScoreDigitWidth + (n - 1) * kDigitGap;
    int x = area_x + (kTeamAreaWidth - w) / 2;
    for (char c : s) {
      draw_glyph(canvas, *score_digit_glyph(c - '0'), x, kDigitY, color);
      x += kScoreDigitWidth + kDigitGap;
    }
    return;
  }
  // 100+ (only reachable with exotic configs): smaller font, still centred.
  const int w = text_width(s, TextStyle::Banner);
  const int y = kDigitY + (kScoreDigitHeight - text_height(TextStyle::Banner)) / 2;
  draw_text(canvas, s, area_x + (kTeamAreaWidth - w) / 2, y, color, TextStyle::Banner);
}

void draw_big_time(ICanvas& canvas, int seconds, Rgb color) {
  if (seconds < 0) seconds = 0;
  const int minutes = seconds / 60;
  const int secs = seconds % 60;
  const std::string m = std::to_string(minutes);
  const char ss[3] = {static_cast<char>('0' + secs / 10), static_cast<char>('0' + secs % 10), 0};
  const std::string s = ss;
  // Width: digits 12 px with 2 px gaps, colon 2 px with 2 px on each side.
  const auto digits_w = [](const std::string& d) {
    return static_cast<int>(d.size()) * kScoreDigitWidth + (static_cast<int>(d.size()) - 1) * kDigitGap;
  };
  const int colon_w = 2;
  const int w = digits_w(m) + kDigitGap + colon_w + kDigitGap + digits_w(s);
  int x = (kWidth - w) / 2;
  for (char c : m) {
    draw_glyph(canvas, *score_digit_glyph(c - '0'), x, kDigitY, color);
    x += kScoreDigitWidth + kDigitGap;
  }
  // Colon: two 2x3 dots at a third and two thirds of the digit height.
  for (int dy : {kScoreDigitHeight / 3 - 1, 2 * kScoreDigitHeight / 3 - 1})
    for (int yy = 0; yy < 3; ++yy)
      for (int xx = 0; xx < colon_w; ++xx) canvas.set_pixel(x + xx, kDigitY + dy + yy, color);
  x += colon_w + kDigitGap;
  for (char c : s) {
    draw_glyph(canvas, *score_digit_glyph(c - '0'), x, kDigitY, color);
    x += kScoreDigitWidth + kDigitGap;
  }
}

void draw_marquee(ICanvas& canvas, const std::string& text, int y, Rgb color, TextStyle style,
                  uint64_t elapsed_ms) {
  const int w = text_width(text, style);
  const int cw = canvas.width();
  if (w <= cw) {
    draw_text(canvas, text, (cw - w) / 2, y, color, style);
    return;
  }
  // Enters from the right edge, leaves on the left, repeats.
  const auto period = static_cast<uint64_t>(w + cw);
  const auto offset = static_cast<int>((elapsed_ms / kScrollMsPerPixel) % period);
  draw_text(canvas, text, cw - offset, y, color, style);
}

namespace {

std::string upper(const std::string& s) {
  std::string out = s;
  for (char& c : out)
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  return out;
}

/// "L-R" with each number in its team's colour, centred in [x, x+width).
void draw_pair(ICanvas& canvas, int left_value, Rgb left_color, int right_value, Rgb right_color,
               int x, int width, int y, TextStyle style) {
  const std::string l = std::to_string(left_value);
  const std::string r = std::to_string(right_value);
  const int total = text_width(l + "-" + r, style);
  const int spacing = text_width("--", style) - 2 * text_width("-", style);
  int cx = x + (width - total) / 2;
  cx += draw_text(canvas, l, cx, y, left_color, style) + spacing;
  cx += draw_text(canvas, "-", cx, y, colors::kNeutral, style) + spacing;
  draw_text(canvas, r, cx, y, right_color, style);
}

// "<-->" double-headed arrow shown on the scoreboard while a side switch is due.
constexpr const char* kSwitchSignRows[layout::kSwitchSignHeight] = {
    "..#...#..",
    ".#.....#.",
    "#########",
    ".#.....#.",
    "..#...#..",
};
const Glyph kSwitchSign{kSwitchSignRows, layout::kSwitchSignWidth, layout::kSwitchSignHeight};

Rgb banner_color(const DisplayModel& model, const Banner& b) {
  switch (b.kind) {
    case BannerKind::Switch: return colors::kSwitch;
    case BannerKind::Timeout: return colors::kTimeout;
    case BannerKind::TimeUp: return colors::kTimeout;
    case BannerKind::Message:
    case BannerKind::Climate: return colors::kMessage;
    case BannerKind::Break: return colors::kNeutral;
    case BannerKind::Countdown:
    case BannerKind::SetWon:
    case BannerKind::MatchPoint:
    case BannerKind::SetPoint:
    case BannerKind::Ace: break;
  }
  return b.both_teams ? colors::kNeutral : model.team(b.team).color;
}

}  // namespace

// ---------------------------------------------------------------------------
// Screens
// ---------------------------------------------------------------------------

std::string format_clock(uint64_t elapsed_ms) {
  uint64_t secs = elapsed_ms / 1000;
  if (secs > 99 * 60 + 59) secs = 99 * 60 + 59;
  const uint64_t m = secs / 60, sec = secs % 60;
  return std::to_string(m) + ":" + (sec < 10 ? "0" : "") + std::to_string(sec);
}

uint64_t match_clock_ms(const DisplayModel& model, uint64_t now_ms) {
  const uint64_t end = model.clock_stopped ? model.clock_stop_ms : now_ms;
  return end > model.clock_start_ms ? end - model.clock_start_ms : 0;
}

void render_scoreboard(ICanvas& canvas, const DisplayModel& model, uint64_t now_ms) {
  canvas.clear();
  const Team left = model.left_team;
  const Team right = model.right_team();
  draw_team_score(canvas, model.team(left).score, kLeftAreaX, model.team(left).color);
  draw_team_score(canvas, model.team(right).score, kRightAreaX, model.team(right).color);

  // Bottom row: sets won under each team's score, match clock in the centre.
  if (model.best_of_sets > 1) {
    for (const auto& [team, area_x] : {std::pair<Team, int>{left, kLeftAreaX},
                                       std::pair<Team, int>{right, kRightAreaX}}) {
      const std::string sets = std::to_string(model.team(team).sets);
      const int w = text_width(sets, TextStyle::Tiny);
      draw_text(canvas, sets, area_x + (kTeamAreaWidth - w) / 2, kBottomY, model.team(team).color,
                TextStyle::Tiny);
    }
  }
  const std::string clock = format_clock(match_clock_ms(model, now_ms));
  draw_text(canvas, clock, (kWidth - text_width(clock, TextStyle::Tiny)) / 2, kBottomY,
            colors::kClock, TextStyle::Tiny);

  // Switch sign: the score is at a side switch (the board has already been
  // swapped if auto_swap_sides is on). Shown until the next point.
  if (model.phase == Phase::InProgress && model.milestones.side_switch_due)
    draw_glyph(canvas, kSwitchSign, kSwitchSignX, kSwitchSignY, colors::kSwitch);

  // Serve indicator, in the serving team's colour (no serve bar any more).
  if (model.phase != Phase::MatchOver) {
    const TeamView& server_team = model.team(model.serving_team);
    if (server_team.players >= 2 && model.server_number >= 1 && model.server_number <= 9) {
      draw_text(canvas, std::to_string(model.server_number), kServerNumberX, kServerNumberY,
                server_team.color, TextStyle::Banner);
    } else {
      // Rounded 4x4 dot.
      canvas.fill_rect(kServeDotX + 1, kServeDotY, 2, kServeDotSize, server_team.color);
      canvas.fill_rect(kServeDotX, kServeDotY + 1, kServeDotSize, 2, server_team.color);
    }
  }
}

void render_banner(ICanvas& canvas, const DisplayModel& model, const Banner& banner,
                   uint64_t now_ms) {
  canvas.clear();
  if (banner.kind == BannerKind::Switch || banner.kind == BannerKind::TimeUp) {
    const uint64_t elapsed = now_ms - banner.start_ms;
    if ((elapsed / 250) % 2 == 1) return;  // flash: 250 ms on / 250 ms off
  }
  if (banner.kind == BannerKind::Countdown || banner.kind == BannerKind::Break) {
    // Seconds left in big digits (team colour), or m:ss for a break; the
    // score small below it.
    const uint64_t end = banner.start_ms + banner.duration_ms;
    const int left = now_ms >= end ? 0 : static_cast<int>((end - now_ms + 999) / 1000);
    if (banner.kind == BannerKind::Break) {
      draw_big_time(canvas, left, banner_color(model, banner));
    } else {
      draw_team_score(canvas, left, (kWidth - kTeamAreaWidth) / 2, banner_color(model, banner));
    }
    const std::string score = std::to_string(model.team(model.left_team).score) + "-" +
                              std::to_string(model.team(model.right_team()).score);
    draw_text(canvas, score, (kWidth - text_width(score, TextStyle::Tiny)) / 2, kBottomY, colors::kClock,
              TextStyle::Tiny);
    return;
  }
  if (banner.kind == BannerKind::Climate) {
    // Static, two 5x14 lines: temperature in its heat colour, humidity below.
    const Rgb heat = banner.heat == 2 ? colors::kStatusError : banner.heat == 1 ? colors::kSwitch : colors::kMessage;
    draw_text(canvas, banner.text, (kWidth - text_width(banner.text, TextStyle::Banner)) / 2, 1, heat,
              TextStyle::Banner);
    draw_text(canvas, banner.text2, (kWidth - text_width(banner.text2, TextStyle::Banner)) / 2, 17,
              colors::kMessage, TextStyle::Banner);
    return;
  }
  if (banner.kind == BannerKind::Message) {
    // Running line: centred if it fits, otherwise scrolls in from the right.
    draw_marquee(canvas, upper(banner.text), kBannerY, colors::kMessage, TextStyle::Banner,
                 now_ms - banner.start_ms);
    return;
  }
  const std::string text = banner_text(banner.kind);
  const int w = text_width(text, TextStyle::Banner);
  draw_text(canvas, text, (kWidth - w) / 2, kBannerY, banner_color(model, banner),
            TextStyle::Banner);
}

void render_match_over(ICanvas& canvas, const DisplayModel& model, uint64_t now_ms) {
  canvas.clear();
  const TeamView& w = model.team(model.winner);
  // Name flashes 700 ms on / 300 ms off; the marquee keeps moving meanwhile.
  if (now_ms % 1000 < 700)
    draw_marquee(canvas, upper(w.name), 1, w.color, TextStyle::Banner, now_ms);

  const Team left = model.left_team;
  const Team right = model.right_team();
  int lv = model.team(left).sets;
  int rv = model.team(right).sets;
  if (model.best_of_sets == 1 && !model.finished_sets.empty()) {
    const auto& last = model.finished_sets.back();
    lv = last[slot(left)];
    rv = last[slot(right)];
  }
  draw_pair(canvas, lv, model.team(left).color, rv, model.team(right).color, 0, kWidth, 17,
            TextStyle::Banner);
}

void render_boot(ICanvas& canvas, const std::string& text, const DeviceStatus& device,
                 uint64_t elapsed_ms) {
  canvas.clear();
  draw_marquee(canvas, upper(text), kBannerY, colors::kBootText, TextStyle::Banner, elapsed_ms);
  draw_status_pixel(canvas, device, elapsed_ms);
}

void render_frame(ICanvas& canvas, const DisplayModel& model, const BannerDirector& banners,
                  uint64_t now_ms) {
  if (model.phase == Phase::MatchOver) {
    render_match_over(canvas, model, now_ms);
  } else if (const Banner* b = banners.current(now_ms)) {
    render_banner(canvas, model, *b, now_ms);
  } else {
    render_scoreboard(canvas, model, now_ms);
  }
  draw_status_pixel(canvas, model.device, now_ms);
  canvas.present();
}

}  // namespace beachref::display
