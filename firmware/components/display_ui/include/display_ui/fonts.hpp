// SPDX-License-Identifier: MIT
//
// Bitmap fonts for the 64x32 panel (5 mm pitch: 1 px = 5 mm).
//   * Score digits: 12x24 px (12 cm tall), readable at 8 m; two fonts
//     (Classic 3 px strokes, Varsity 4 px stems) and five colour styles.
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

/// Score digit fonts, both 12x24 (admin setting "digit_font").
///   Classic: square, 3 px strokes, fills the 12x24 box.
///   Varsity: athletic block (octagon outline, rectangular holes, 4 px
///            stems); the face is 11x23 so a 1 px 3D shadow fits in the box.
enum class DigitFont : uint8_t { Classic, Varsity };
/// How a digit's pixels are coloured (admin setting "digit_style"); every
/// style keeps the team colour and stays on black.
///   Flat:     the team colour.
///   Gradient: 100 % at the top fading to 50 % at the bottom.
///   Bevel:    light top-left edges, dark bottom-right edges.
///   Shadow:   flat face, 1 px dim shadow down-right.
///   Bevel3d:  bevel plus a 1 px dim 3D extrusion down-right.
enum class DigitStyle : uint8_t { Flat, Gradient, Bevel, Shadow, Bevel3d };
/// Default-constructed: the plain Classic / Flat look (what frame tests pin).
/// The board starts with kBoardDigitLook (admin settings default).
struct DigitLook {
  DigitFont font = DigitFont::Classic;
  DigitStyle style = DigitStyle::Flat;
  friend constexpr bool operator==(DigitLook a, DigitLook b) { return a.font == b.font && a.style == b.style; }
  friend constexpr bool operator!=(DigitLook a, DigitLook b) { return !(a == b); }
};

inline constexpr DigitLook kBoardDigitLook{DigitFont::Varsity, DigitStyle::Bevel3d};

/// Setting names: "classic" / "varsity"; "flat" / "gradient" / "bevel" /
/// "shadow" / "bevel_3d". parse_* leave *out unchanged and return false on an
/// unknown name.
const char* digit_font_name(DigitFont f);
const char* digit_style_name(DigitStyle s);
bool parse_digit_font(const std::string& name, DigitFont* out);
bool parse_digit_style(const std::string& name, DigitStyle* out);

/// d in 0..9; nullptr otherwise.
const Glyph* score_digit_glyph(int d, DigitFont font = DigitFont::Classic);
/// One 12x24 score digit with its top-left at (x, y), coloured by `look`
/// (shadow pixels may reach one pixel past the box for the Classic font).
void draw_score_digit(ICanvas& canvas, int d, int x, int y, Rgb color, DigitLook look);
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
