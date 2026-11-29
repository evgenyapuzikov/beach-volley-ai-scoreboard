// SPDX-License-Identifier: MIT
#include "display_ui/renderer.hpp"

#include <string>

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

Rgb banner_color(const DisplayModel& model, const Banner& b) {
  switch (b.kind) {
    case BannerKind::Switch: return colors::kSwitch;
    case BannerKind::Timeout: return colors::kTimeout;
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

void render_scoreboard(ICanvas& canvas, const DisplayModel& model) {
  canvas.clear();
  const Team left = model.left_team;
  const Team right = model.right_team();
  draw_team_score(canvas, model.team(left).score, kLeftAreaX, model.team(left).color);
  draw_team_score(canvas, model.team(right).score, kRightAreaX, model.team(right).color);

  if (model.best_of_sets > 1) {
    draw_pair(canvas, model.team(left).sets, model.team(left).color, model.team(right).sets,
              model.team(right).color, kCenterX, kCenterWidth, kSetScoreY, TextStyle::Tiny);
  }

  if (model.phase != Phase::MatchOver) {
    const int area_x = model.serving_team == left ? kLeftAreaX : kRightAreaX;
    canvas.fill_rect(area_x + (kTeamAreaWidth - kServeBarWidth) / 2, kServeBarY, kServeBarWidth,
                     kServeBarHeight, model.team(model.serving_team).color);
  }
}

void render_banner(ICanvas& canvas, const DisplayModel& model, const Banner& banner,
                   uint64_t now_ms) {
  canvas.clear();
  if (banner.kind == BannerKind::Switch) {
    const uint64_t elapsed = now_ms - banner.start_ms;
    if ((elapsed / 250) % 2 == 1) return;  // flash: 250 ms on / 250 ms off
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
    render_scoreboard(canvas, model);
  }
  draw_status_pixel(canvas, model.device, now_ms);
  canvas.present();
}

}  // namespace beachref::display
