// SPDX-License-Identifier: MIT
//
// Renderer for the 64x32 outdoor panel. Every function draws the same pixels
// for the same inputs (time is passed in), so frames can be golden-tested.
//
// Scoreboard layout (x: 0..63, y: 0..31; 1 px = 5 mm):
//   left team area  x 0..25   two 12x24 digits, 2 px gap, y 2..25
//   centre          x 26..37  serve indicator in the serving team's colour:
//                   the server's number (5x14, x 29..33, y 10..23) = position
//                   in that team's serving order (2+ players), otherwise a
//                   4x4 dot (x 30..33, y 15..18)
//   switch sign     9x5 yellow "<-->" arrow, x 27..35, y 1..5, while the
//                   score is at a side switch (until the next point)
//   right team area x 38..63
//   bottom row      y 27..31 (one dark row under the digits): sets won under
//                   each score (3x5, best of 3+ only) and the match clock
//                   "m:ss" (3x5, grey) in the centre, alternating every
//                   3 s with the tournament game "7/15" during a tournament
//   status pixel    (63, 0)
// Background is always pure black.
#pragma once

#include <cstdint>
#include <string>

#include "display_ui/banner_director.hpp"
#include "display_ui/canvas.hpp"
#include "display_ui/display_model.hpp"
#include "display_ui/fonts.hpp"

namespace beachref::display {

namespace layout {
inline constexpr int kWidth = 64;
inline constexpr int kHeight = 32;
inline constexpr int kTeamAreaWidth = 26;
inline constexpr int kLeftAreaX = 0;
inline constexpr int kRightAreaX = 38;
inline constexpr int kCenterX = 26;
inline constexpr int kCenterWidth = 12;
inline constexpr int kDigitY = 2;
inline constexpr int kDigitGap = 2;
inline constexpr int kServerNumberWidth = 5;
inline constexpr int kServerNumberHeight = 14;  // TextStyle::Banner
inline constexpr int kServerNumberX = kCenterX + (kCenterWidth - kServerNumberWidth) / 2;  // 29
// Centred between the switch sign (ends y 5) and the bottom row (starts y 27).
inline constexpr int kServerNumberY = 10;
inline constexpr int kServeDotSize = 4;
inline constexpr int kServeDotX = kCenterX + (kCenterWidth - kServeDotSize) / 2;               // 30
inline constexpr int kServeDotY = kServerNumberY + (kServerNumberHeight - kServeDotSize) / 2;  // 15
inline constexpr int kBottomY = kDigitY + 24 + 1;  // 27: one dark row below the digits
inline constexpr int kSwitchSignWidth = 9;
inline constexpr int kSwitchSignHeight = 5;
inline constexpr int kSwitchSignX = kCenterX + (kCenterWidth - kSwitchSignWidth) / 2;  // 27
inline constexpr int kSwitchSignY = 1;  // above the server number (y 10)
inline constexpr int kStatusX = 63;
inline constexpr int kStatusY = 0;
inline constexpr int kBannerY = (kHeight - 14) / 2;  // Banner text is 14 px tall
inline constexpr uint32_t kScrollMsPerPixel = 30;    // ~33 px/s marquee
inline constexpr uint64_t kAddressAlternateMs = 5000;  // address screen: QR <-> text
inline constexpr uint64_t kGameLabelAlternateMs = 3000;  // tournament: clock <-> "7/15"
}  // namespace layout

namespace colors {
inline constexpr Rgb kSwitch = Rgb::from_hex(0xFFD000);   // flashing yellow
inline constexpr Rgb kTimeout = Rgb::from_hex(0xFF8000);  // orange
inline constexpr Rgb kNeutral = Rgb::from_hex(0xC0C0C0);  // both-teams banners, separators
inline constexpr Rgb kBreak = Rgb::from_hex(0xA0A0A0);    // break timer big digits (stays <= 2.0 A)
inline constexpr Rgb kBootText = Rgb::from_hex(0xA0A0A0);
inline constexpr Rgb kMessage = Rgb::from_hex(0xD0D0D0);  // free-text running line
inline constexpr Rgb kClock = Rgb::from_hex(0x707070);  // dim grey: secondary info
inline constexpr Rgb kQrLight = Rgb::from_hex(0xA0A0A0);  // QR light modules + quiet zone
inline constexpr Rgb kPair = Rgb::from_hex(0x0090FF);     // pairing screen
inline constexpr Rgb kStatusError = Rgb::from_hex(0xFF0000);
inline constexpr Rgb kStatusWifiOk = Rgb::from_hex(0x004000);
inline constexpr Rgb kStatusWifiConnecting = Rgb::from_hex(0x00A000);
inline constexpr Rgb kStatusWifiDown = Rgb::from_hex(0x603000);
}  // namespace colors

/// Status pixel colour: error (red, 2 Hz blink) > listening (cyan pulse, 1 s)
/// > Wi-Fi (connected: dim green, connecting: green 1 Hz blink,
/// disconnected: dim amber).
Rgb status_color(const DeviceStatus& device, uint64_t now_ms);
void draw_status_pixel(ICanvas& canvas, const DeviceStatus& device, uint64_t now_ms);

/// Score for one team, centred in a 26 px team area. 0..99 use the 12x24
/// digits in `look`; 100+ fall back to the banner font.
void draw_team_score(ICanvas& canvas, int score, int area_x, Rgb color, DigitLook look = {});

/// Break timer time in the 12x24 score digits, centred: "m:ss" (up to
/// "10:00", 58 px wide).
void draw_big_time(ICanvas& canvas, int seconds, Rgb color, DigitLook look = {});

/// Match clock text: "m:ss" (minutes capped at 99:59).
std::string format_clock(uint64_t elapsed_ms);
/// Elapsed match time at `now_ms`; frozen once the match is over.
uint64_t match_clock_ms(const DisplayModel& model, uint64_t now_ms);

/// Text centred horizontally if it fits, otherwise a right-to-left marquee
/// based on `elapsed_ms`.
void draw_marquee(ICanvas& canvas, const std::string& text, int y, Rgb color, TextStyle style,
                  uint64_t elapsed_ms);

// ---- Whole screens (each clears the canvas; none calls present()) --------

void render_scoreboard(ICanvas& canvas, const DisplayModel& model, uint64_t now_ms = 0);
void render_banner(ICanvas& canvas, const DisplayModel& model, const Banner& banner,
                   uint64_t now_ms);
/// Winner name (flashing, marquee if long) + final set score or sets won.
void render_match_over(ICanvas& canvas, const DisplayModel& model, uint64_t now_ms);
/// Boot / connection info, e.g. "BEACHREF.LOCAL 192.168.4.1", as a marquee.
/// "HTTP://192.168.43.57" for the first IPv4 address in `text` (upper case:
/// QR alphanumeric mode), or "" if there is none.
std::string address_qr_text(const std::string& text);

/// The pairing screen of the Bluetooth watch link (docs/watch_ble.md):
/// "PAIR", the board name ("BR-4821") and the time left (m:ss).
void render_pairing(ICanvas& canvas, const std::string& board_name, uint32_t seconds_left,
                    const DeviceStatus& device, uint64_t now_ms);

/// Boot / address screen: the text as a running line. When the text holds an
/// IPv4 address it alternates every 5 s with a QR code of "HTTP://<ip>" (scan
/// it to open the admin page; `.local` names do not resolve on many phones),
/// QR first.
void render_boot(ICanvas& canvas, const std::string& text, const DeviceStatus& device,
                 uint64_t elapsed_ms);

/// Top-level frame: match-over screen, else the active banner, else the
/// scoreboard; then the status pixel; then present().
void render_frame(ICanvas& canvas, const DisplayModel& model, const BannerDirector& banners,
                  uint64_t now_ms);

}  // namespace beachref::display
