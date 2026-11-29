// SPDX-License-Identifier: MIT
#include <algorithm>
#include <set>

#include "display_ui/fonts.hpp"
#include "display_ui/helpers.hpp"

using namespace beachref::display;
using namespace beachref::display::test;

// ---- Canvas -------------------------------------------------------------------

TEST(Canvas, StartsBlackAndClipsOutOfRange) {
  MemoryCanvas c;
  EXPECT_EQ(c.width(), 64);
  EXPECT_EQ(c.height(), 32);
  EXPECT_EQ(frame_stats(c).lit_pixels, 0);
  c.set_pixel(-1, 0, kColorA);
  c.set_pixel(64, 0, kColorA);
  c.set_pixel(0, 32, kColorA);
  c.set_pixel(0, -5, kColorA);
  EXPECT_EQ(frame_stats(c).lit_pixels, 0);
  EXPECT_EQ(c.get(-1, -1), kBlack);
}

TEST(Canvas, SetGetFillClear) {
  MemoryCanvas c(4, 3);
  c.set_pixel(1, 2, kColorB);
  EXPECT_EQ(c.get(1, 2), kColorB);
  c.fill_rect(2, 0, 5, 2, kColorA);  // clipped at the right edge
  EXPECT_EQ(c.to_ascii(), "..##\n..##\n.#..\n");
  c.clear();
  EXPECT_EQ(c.to_ascii(), "....\n....\n....\n");
  c.present();
  c.present();
  EXPECT_EQ(c.present_count(), 2);
}

TEST(Canvas, RgbBytesAreRowMajor) {
  MemoryCanvas c(2, 1);
  c.set_pixel(1, 0, Rgb{1, 2, 3});
  EXPECT_EQ(c.to_rgb_bytes(), std::string("\0\0\0\x01\x02\x03", 6));
}

TEST(Canvas, RgbHexRoundTrip) {
  constexpr Rgb c = Rgb::from_hex(0x12ABEF);
  static_assert(c.r == 0x12 && c.g == 0xAB && c.b == 0xEF, "from_hex");
  EXPECT_EQ(c.to_hex(), 0x12ABEFu);
  EXPECT_TRUE(kBlack.is_black());
}

TEST(Canvas, FrameStats) {
  MemoryCanvas c(2, 2);
  c.set_pixel(0, 0, Rgb{255, 255, 255});
  c.set_pixel(1, 0, Rgb{255, 0, 0});
  const FrameStats s = frame_stats(c, 8.0);
  EXPECT_EQ(s.lit_pixels, 2);
  EXPECT_DOUBLE_EQ(s.lit_fraction, 0.5);
  EXPECT_NEAR(s.drive_fraction, (1.0 + 1.0 / 3.0) / 4.0, 1e-12);
  EXPECT_NEAR(s.estimated_amps, 8.0 * s.drive_fraction, 1e-12);
}

// ---- Score digits (CLAUDE.md: 22–26 px tall, 3–4 px strokes) -----------------

namespace {
bool lit(const Glyph& g, int x, int y) {
  return x >= 0 && y >= 0 && x < g.width && y < g.height && g.rows[y][x] == '#';
}
int run_len(const Glyph& g, int x, int y, int dx, int dy) {
  int n = 1;
  for (int i = 1; lit(g, x + i * dx, y + i * dy); ++i) ++n;
  for (int i = 1; lit(g, x - i * dx, y - i * dy); ++i) ++n;
  return n;
}
std::string bitmap(const Glyph& g) {
  std::string s;
  for (int y = 0; y < g.height; ++y) s += g.rows[y];
  return s;
}
}  // namespace

TEST(Fonts, ScoreDigitsHaveSpecSizeAndStrokes) {
  std::set<std::string> distinct;
  for (int d = 0; d <= 9; ++d) {
    const Glyph* g = score_digit_glyph(d);
    ASSERT_NE(g, nullptr) << d;
    EXPECT_EQ(g->width, 12);
    ASSERT_EQ(g->height, 24);
    EXPECT_GE(g->height, 22);
    EXPECT_LE(g->height, 26);
    for (int y = 0; y < g->height; ++y) ASSERT_EQ(std::string(g->rows[y]).size(), 12u) << d;
    // Uses the full height: something lit in the first and last row.
    EXPECT_TRUE(std::string(g->rows[0]).find('#') != std::string::npos) << d;
    EXPECT_TRUE(std::string(g->rows[23]).find('#') != std::string::npos) << d;
    // Stroke rule: every lit pixel is part of a >= 3 px run in some direction.
    for (int y = 0; y < g->height; ++y)
      for (int x = 0; x < g->width; ++x)
        if (lit(*g, x, y))
          EXPECT_GE(std::max(run_len(*g, x, y, 1, 0), run_len(*g, x, y, 0, 1)), 3)
              << "digit " << d << " pixel (" << x << "," << y << ")";
    distinct.insert(bitmap(*g));
  }
  EXPECT_EQ(distinct.size(), 10u);
  EXPECT_EQ(score_digit_glyph(10), nullptr);
  EXPECT_EQ(score_digit_glyph(-1), nullptr);
}

TEST(Fonts, TextGlyphLookup) {
  EXPECT_EQ(text_glyph('a').rows, text_glyph('A').rows);
  EXPECT_EQ(text_glyph('').rows, text_glyph('?').rows);  // DEL: not printable
  EXPECT_EQ(text_glyph('').rows, text_glyph('?').rows);
  EXPECT_EQ(text_glyph('\xD0').rows, text_glyph('?').rows);  // non-ASCII byte
  EXPECT_NE(text_glyph('O').rows, text_glyph('0').rows);
  // Every printable ASCII character has its own glyph (running text, names).
  for (int i = 0x20; i < 0x7F; ++i) {
    const char c = static_cast<char>(i);
    if (c >= 'a' && c <= 'z') continue;  // drawn as upper-case
    const Glyph& g = text_glyph(c);
    EXPECT_EQ(g.width, 5) << c;
    EXPECT_EQ(g.height, 7) << c;
    if (c != '?') EXPECT_NE(g.rows, text_glyph('?').rows) << c;
  }
}

TEST(Fonts, TinyGlyphs) {
  for (char c : std::string("0123456789-")) {
    const Glyph* g = tiny_glyph(c);
    ASSERT_NE(g, nullptr) << c;
    EXPECT_EQ(g->width, 3);
    EXPECT_EQ(g->height, 5);
  }
  ASSERT_NE(tiny_glyph(':'), nullptr);  // 1 px wide, for the match clock
  EXPECT_EQ(tiny_glyph(':')->width, 1);
  EXPECT_EQ(text_width("12:34", TextStyle::Tiny), 17);
  EXPECT_EQ(tiny_glyph('A'), nullptr);
}

TEST(Fonts, TextMetrics) {
  EXPECT_EQ(text_width("", TextStyle::Banner), 0);
  EXPECT_EQ(text_width("AB", TextStyle::Small), 11);
  EXPECT_EQ(text_width("SWITCH", TextStyle::Banner), 6 * 5 + 5 * 2);
  EXPECT_EQ(text_width("1-0", TextStyle::Tiny), 11);
  EXPECT_EQ(text_height(TextStyle::Small), 7);
  EXPECT_EQ(text_height(TextStyle::Banner), 14);
  EXPECT_EQ(text_height(TextStyle::Tiny), 5);
  // The longest fixed banner fits the panel.
  EXPECT_LE(text_width("MATCH PT", TextStyle::Banner), 64);
}

TEST(Fonts, BannerStyleDoublesHeight) {
  MemoryCanvas c(5, 14);
  EXPECT_EQ(draw_text(c, "T", 0, 0, kColorA, TextStyle::Banner), 5);
  EXPECT_EQ(c.to_ascii(),
            "#####\n#####\n"
            "..#..\n..#..\n..#..\n..#..\n..#..\n..#..\n..#..\n..#..\n..#..\n..#..\n..#..\n..#..\n");
}
