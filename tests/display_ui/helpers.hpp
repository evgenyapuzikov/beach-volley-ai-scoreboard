// SPDX-License-Identifier: MIT
#pragma once

#include <gtest/gtest.h>

#include <cstdlib>
#include <fstream>
#include <sstream>
#include <string>

#include "display_ui/banner_director.hpp"
#include "display_ui/canvas.hpp"
#include "display_ui/display_model.hpp"
#include "display_ui/renderer.hpp"
#include "match_engine/helpers.hpp"
#include "match_engine/match_engine.hpp"

namespace beachref::display::test {

inline const Rgb kColorA = kDefaultTeamColor[0];
inline const Rgb kColorB = kDefaultTeamColor[1];

/// Model for direct renderer tests (no engine involved).
inline DisplayModel model(int score_a, int score_b, Team serving = Team::A, int best_of = 1,
                          Team left = Team::A, int sets_a = 0, int sets_b = 0) {
  DisplayModel m;
  m.teams[0] = TeamView{"Team 1", kColorA, score_a, sets_a};
  m.teams[1] = TeamView{"Team 2", kColorB, score_b, sets_b};
  m.serving_team = serving;
  m.best_of_sets = best_of;
  m.left_team = left;
  return m;
}

/// Returns true if every lit pixel lies inside one of the given rectangles.
struct Rect {
  int x, y, w, h;
  bool contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

inline bool only_lit_inside(const MemoryCanvas& c, std::initializer_list<Rect> allowed,
                            std::string* where = nullptr) {
  for (int y = 0; y < c.height(); ++y)
    for (int x = 0; x < c.width(); ++x) {
      if (c.get(x, y).is_black()) continue;
      bool ok = false;
      for (const Rect& r : allowed) ok = ok || r.contains(x, y);
      if (!ok) {
        if (where) *where = "(" + std::to_string(x) + "," + std::to_string(y) + ")";
        return false;
      }
    }
  return true;
}

inline int count_color(const MemoryCanvas& c, Rgb color, Rect r) {
  int n = 0;
  for (int y = r.y; y < r.y + r.h; ++y)
    for (int x = r.x; x < r.x + r.w; ++x) n += c.get(x, y) == color ? 1 : 0;
  return n;
}

inline int count_lit(const MemoryCanvas& c, Rect r) {
  int n = 0;
  for (int y = r.y; y < r.y + r.h; ++y)
    for (int x = r.x; x < r.x + r.w; ++x) n += c.get(x, y).is_black() ? 0 : 1;
  return n;
}

// ---- Golden frames ----------------------------------------------------------
// Stored as ASCII art in tests/display_ui/golden/<name>.txt. Regenerate with
// BEACHREF_UPDATE_GOLDEN=1 and review the diff before committing.

inline std::string read_file(const std::string& path, bool* ok) {
  std::ifstream f(path, std::ios::binary);
  *ok = static_cast<bool>(f);
  std::stringstream ss;
  ss << f.rdbuf();
  std::string s = ss.str();
  std::string out;
  for (char ch : s)
    if (ch != '\r') out += ch;
  return out;
}

inline ::testing::AssertionResult matches_golden(const std::string& name,
                                                 const MemoryCanvas& canvas) {
  const std::string path = std::string(BEACHREF_GOLDEN_DIR) + "/" + name + ".txt";
  const std::string actual = canvas.to_ascii();
  const char* update = std::getenv("BEACHREF_UPDATE_GOLDEN");
  if (update && *update && std::string(update) != "0") {
    std::ofstream f(path, std::ios::binary);
    f << actual;
    return ::testing::AssertionSuccess() << "updated " << path;
  }
  bool ok = false;
  const std::string expected = read_file(path, &ok);
  if (!ok)
    return ::testing::AssertionFailure()
           << "missing golden " << path << " (run with BEACHREF_UPDATE_GOLDEN=1)\n"
           << actual;
  if (expected == actual) return ::testing::AssertionSuccess();

  // Side-by-side expected | actual, '!' marking differing rows.
  std::istringstream e(expected), a(actual);
  std::string le, la, msg = "frame differs from " + path + "\n  expected" +
                            std::string(58, ' ') + "actual\n";
  while (true) {
    const bool more_e = static_cast<bool>(std::getline(e, le));
    const bool more_a = static_cast<bool>(std::getline(a, la));
    if (!more_e && !more_a) break;
    if (!more_e) le.clear();
    if (!more_a) la.clear();
    msg += (le == la ? "  " : "! ") + le + "  " + la + "\n";
  }
  return ::testing::AssertionFailure() << msg;
}

}  // namespace beachref::display::test
