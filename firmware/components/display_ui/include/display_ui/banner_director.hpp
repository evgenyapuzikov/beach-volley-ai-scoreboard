// SPDX-License-Identifier: MIT
//
// BannerDirector — turns the milestones of each new point into a short queue
// of full-width banners (3–4 s each), in priority order:
//   SET WON > SWITCH > TIMEOUT > MATCH PT (LAST POINT) > SET PT > ACE!
// LAST POINT: match point for both teams (no two-point lead, or a cap):
// the next rally decides the match.
// A won match shows the match-over screen instead (no banner).
// A new point replaces the queue; an undo or reset clears it.
// Free-text messages (show_message, e.g. from the LLM's show_text tool) have
// the lowest priority: game banners cover them, and they keep their own timer.
// A team timeout countdown (start_timeout) covers everything; when it runs
// out a flashing TIME banner follows and timeouts_over() counts up (the owner
// plays the whistle). A new point or end_timeout() ends it without TIME.
// Time comes from the caller (ms, monotonic), so behaviour is deterministic.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "display_ui/display_model.hpp"

namespace beachref::display {

enum class BannerKind : uint8_t {
  SetWon, Switch, Timeout, MatchPoint, SetPoint, Ace, Message, Climate,
  Countdown,  // team timeout: big seconds left in the team's colour, score below
  Break,      // break timer: big m:ss left (grey-white), score below
  TimeUp,     // "TIME", flashing, after the countdown ran out
  LastPoint,  // "LAST" over "POINT": match point for both teams
};

/// Operator overlays (timeouts, break timers, messages, climate) cover
/// match-over and tournament status screens until they expire or are cleared.
inline bool is_overlay_banner(BannerKind kind) {
  return kind == BannerKind::Countdown || kind == BannerKind::Break || kind == BannerKind::TimeUp ||
         kind == BannerKind::Message || kind == BannerKind::Climate;
}

const char* banner_text(BannerKind kind);  // "SET WON", "SWITCH", ... ("" for Message/Climate)
uint32_t banner_duration_ms(BannerKind kind);

struct Banner {
  BannerKind kind = BannerKind::Switch;
  Team team = Team::A;      // whose colour to use (set/match point, ace, set won)
  bool both_teams = false;  // set/match point for both teams (cap or no win-by-two)
  uint64_t start_ms = 0;
  uint32_t duration_ms = 0;
  std::string text;  // Message: the running line; Climate: first line ("BOX 41C")
  std::string text2;  // Climate: second line ("RH 30%")
  int heat = 0;       // Climate: 0 normal, 1 warm (>= 45 C), 2 hot (>= 55 C)
};

/// What a banner says, as plain text (API "banner" field, logs):
/// "SWITCH", the message text, or "BOX 41C RH 30%".
std::string banner_label(const Banner& banner);

class BannerDirector {
 public:
  /// Call every frame (or after every engine change) with the latest model.
  void update(const DisplayModel& model, uint64_t now_ms);
  /// Free-text running line. Non-printable bytes become '?', text is capped
  /// at kMaxMessageLength. Shown for at least `min_seconds`, and long enough
  /// to scroll past once if it is wider than the panel. Replaces any earlier
  /// message.
  void show_message(const std::string& text, uint32_t min_seconds, uint64_t now_ms);
  static constexpr std::size_t kMaxMessageLength = 50;

  /// Static two-line temperature/humidity screen for `seconds` (on request
  /// only; never part of the scoreboard). Shares the slot of show_message:
  /// the newer one replaces the other. `valid` false shows dashes.
  void show_climate(bool valid, double temperature_c, double humidity_pct, uint32_t seconds,
                    uint64_t now_ms);
  static constexpr double kWarmC = 45.0;
  static constexpr double kHotC = 55.0;

  /// Team timeout countdown (`has_team` false: neutral colour). Replaces a
  /// running countdown (timeout or break).
  void start_timeout(bool has_team, Team team, uint32_t seconds, uint64_t now_ms);
  /// Break timer (e.g. between sets): full screen m:ss, 1 s .. 10 min.
  /// Shares the countdown slot with the timeout: same TIME banner, whistle
  /// counter and early end (a new point or end_timeout()).
  void start_break(uint32_t seconds, uint64_t now_ms);
  /// Ends the countdown (timeout or break) early: no TIME banner, no whistle.
  void end_timeout();
  /// A countdown of either kind is running.
  bool timeout_running(uint64_t now_ms) const;
  /// Seconds left, rounded up (0 when no countdown runs).
  uint32_t timeout_seconds_left(uint64_t now_ms) const;
  /// The running countdown is a break timer (not a team timeout).
  bool break_running(uint64_t now_ms) const {
    return timeout_running(now_ms) && countdown_.kind == BannerKind::Break;
  }
  const Banner* countdown() const { return has_countdown_ ? &countdown_ : nullptr; }
  /// How many countdowns have run out: the owner whistles when it grows.
  uint32_t timeouts_over() const { return timeouts_over_; }
  static constexpr uint32_t kTimeUpMs = 3000;

  /// The banner to show at `now_ms` (game banners first), or nullptr.
  const Banner* current(uint64_t now_ms) const;
  const std::vector<Banner>& queue() const { return queue_; }
  const Banner* message() const { return has_message_ ? &message_ : nullptr; }
  void clear() {
    queue_.clear();
    has_message_ = false;
    has_countdown_ = false;
    has_time_up_ = false;
  }

 private:
  void push(BannerKind kind, Team team, bool both, uint64_t* t);

  void expire_countdown(uint64_t now_ms);

  uint32_t last_seq_ = 0;
  bool has_countdown_ = false;
  Banner countdown_;
  bool has_time_up_ = false;
  Banner time_up_;
  uint32_t timeouts_over_ = 0;
  std::vector<Banner> queue_;
  bool has_message_ = false;
  Banner message_;
};

}  // namespace beachref::display
