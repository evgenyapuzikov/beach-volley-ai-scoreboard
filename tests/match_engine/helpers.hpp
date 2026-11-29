// SPDX-License-Identifier: MIT
#pragma once

#include <cctype>
#include <ostream>
#include <string>
#include <vector>

#include "match_engine/match_engine.hpp"

namespace beachref {
// Readable gtest failure output for engine enums (found via ADL).
inline void PrintTo(Status s, std::ostream* os) { *os << to_string(s); }
inline void PrintTo(Phase p, std::ostream* os) { *os << to_string(p); }
inline void PrintTo(Team t, std::ostream* os) { *os << to_string(t); }
}  // namespace beachref

namespace beachref::test {

inline MatchConfig make_config(std::vector<std::string> a = {"Anna", "Alex"},
                               std::vector<std::string> b = {"Boris", "Bea"}, int win_points = 21,
                               int best_of = 1) {
  MatchConfig c;
  c.win_points = win_points;
  c.best_of_sets = best_of;
  c.team_a.players = std::move(a);
  c.team_b.players = std::move(b);
  return c;
}

inline MatchEngine make_engine(const MatchConfig& c) {
  MatchEngine e;
  std::string err;
  const Status s = e.start_match(c, 0, &err);
  (void)s;
  return e;
}

/// Awards `n` consecutive points to `t`.
inline void add_points(MatchEngine& e, Team t, int n, PointReason r = PointReason::Normal) {
  for (int i = 0; i < n; ++i) e.add_point(t, r);
}

/// Drives the current set to exactly a:b without ending it prematurely, by
/// alternating points (caller must pick a reachable non-terminal or terminal score).
inline void play_to(MatchEngine& e, int a, int b) {
  while (e.score(Team::A) < a || e.score(Team::B) < b) {
    const bool give_a = e.score(Team::A) < a &&
                        (e.score(Team::B) >= b || e.score(Team::A) <= e.score(Team::B));
    e.add_point(give_a ? Team::A : Team::B);
  }
}

/// Wins the current set for `t` 21-0 style (target points straight).
inline void win_set(MatchEngine& e, Team t) {
  const int target = e.set_target(e.phase() == Phase::SetOver ? e.current_set() + 1 : e.current_set());
  add_points(e, t, target);
}

// ---------------------------------------------------------------------------
// Minimal strict JSON validator (RFC 8259 subset sufficient for our output).
// ---------------------------------------------------------------------------
class JsonValidator {
 public:
  static bool valid(const std::string& s) {
    JsonValidator v(s);
    v.ws();
    if (!v.value()) return false;
    v.ws();
    return v.i_ == s.size();
  }

 private:
  explicit JsonValidator(const std::string& s) : s_(s) {}
  bool eof() const { return i_ >= s_.size(); }
  char peek() const { return eof() ? '\0' : s_[i_]; }
  void ws() {
    while (!eof() && std::isspace(static_cast<unsigned char>(s_[i_]))) ++i_;
  }
  bool lit(const char* l) {
    const std::string L(l);
    if (s_.compare(i_, L.size(), L) != 0) return false;
    i_ += L.size();
    return true;
  }
  bool value() {
    switch (peek()) {
      case '{': return object();
      case '[': return array();
      case '"': return string();
      case 't': return lit("true");
      case 'f': return lit("false");
      case 'n': return lit("null");
      default: return number();
    }
  }
  bool object() {
    ++i_;
    ws();
    if (peek() == '}') return ++i_, true;
    for (;;) {
      ws();
      if (!string()) return false;
      ws();
      if (peek() != ':') return false;
      ++i_;
      ws();
      if (!value()) return false;
      ws();
      if (peek() == ',') { ++i_; continue; }
      if (peek() == '}') return ++i_, true;
      return false;
    }
  }
  bool array() {
    ++i_;
    ws();
    if (peek() == ']') return ++i_, true;
    for (;;) {
      ws();
      if (!value()) return false;
      ws();
      if (peek() == ',') { ++i_; continue; }
      if (peek() == ']') return ++i_, true;
      return false;
    }
  }
  bool string() {
    if (peek() != '"') return false;
    ++i_;
    while (!eof()) {
      const auto c = static_cast<unsigned char>(s_[i_++]);
      if (c == '"') return true;
      if (c < 0x20) return false;
      if (c == '\\') {
        if (eof()) return false;
        const char esc = s_[i_++];
        if (esc == 'u') {
          for (int k = 0; k < 4; ++k)
            if (eof() || !std::isxdigit(static_cast<unsigned char>(s_[i_++]))) return false;
        } else if (std::string("\"\\/bfnrt").find(esc) == std::string::npos) {
          return false;
        }
      }
    }
    return false;
  }
  bool number() {
    const size_t start = i_;
    if (peek() == '-') ++i_;
    if (!std::isdigit(static_cast<unsigned char>(peek()))) return false;
    if (peek() == '0') ++i_;
    else while (std::isdigit(static_cast<unsigned char>(peek()))) ++i_;
    if (peek() == '.') {
      ++i_;
      if (!std::isdigit(static_cast<unsigned char>(peek()))) return false;
      while (std::isdigit(static_cast<unsigned char>(peek()))) ++i_;
    }
    return i_ > start;
  }

  const std::string& s_;
  size_t i_ = 0;
};

inline bool contains(const std::string& haystack, const std::string& needle) {
  return haystack.find(needle) != std::string::npos;
}

}  // namespace beachref::test
