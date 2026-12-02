// SPDX-License-Identifier: MIT
//
// Bitmap fonts for the 64x32 panel (5 mm pitch: 1 px = 5 mm).
//   * Score digits: 12x24 px (12 cm tall), 3 px strokes — readable at 8 m.
//   * Text: classic 5x7 font covering printable ASCII (lower-case is drawn
//     as upper-case; anything else as '?').
//     TextStyle::Banner draws it at 2x height (5x14, 7 cm) for banners.
//   * Tiny: 3x5 digits, '-', '/' and a 1 px ':' for sets won, the match clock
//     and the tournament game number.
// Glyph rows are ASCII art ('#' lit, '.' off) so they are easy to tune.
#pragma once

#include <string>

#include "display_ui/canvas.hpp"

namespace beachref::display {

struct Glyph {
  const char* const* rows;  // `height` strings of `width` chars
  int width;
  int height;
};

inline constexpr int kScoreDigitWidth = 12;
inline constexpr int kScoreDigitHeight = 24;

/// d in 0..9; nullptr otherwise.
const Glyph* score_digit_glyph(int d);
/// 5x7 glyph; lower-case maps to upper-case, unsupported chars to '?'.
const Glyph& text_glyph(char c);
/// 3x5 glyph for '0'..'9', '-' and '/' (':' is 1x5); nullptr otherwise.
const Glyph* tiny_glyph(char c);

void draw_glyph(ICanvas& canvas, const Glyph& g, int x, int y, Rgb color, int scale_x = 1,
                int scale_y = 1);

enum class TextStyle : uint8_t {
  Small,   // 5x7, 1 px spacing
  Banner,  // 5x14 (2x height), 2 px spacing
  Tiny,    // 3x5 (digits, '-', '/', ':'), 1 px spacing
};

int text_height(TextStyle style);
/// Width in pixels of `text` (no trailing spacing).
int text_width(const std::string& text, TextStyle style);
/// Draws `text` with its top-left at (x, y); returns the width drawn.
int draw_text(ICanvas& canvas, const std::string& text, int x, int y, Rgb color, TextStyle style);

}  // namespace beachref::display
