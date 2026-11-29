// SPDX-License-Identifier: MIT
//
// BannerDirector — turns the milestones of each new point into a short queue
// of full-width banners (3–4 s each), in priority order:
//   SET WON > SWITCH > TIMEOUT > MATCH PT > SET PT > ACE!
// A won match shows the match-over screen instead (no banner).
// A new point replaces the queue; an undo or reset clears it.
// Time comes from the caller (ms, monotonic), so behaviour is deterministic.
#pragma once

#include <cstdint>
#include <vector>

#include "display_ui/display_model.hpp"

namespace beachref::display {

enum class BannerKind : uint8_t { SetWon, Switch, Timeout, MatchPoint, SetPoint, Ace };

const char* banner_text(BannerKind kind);  // "SET WON", "SWITCH", ...
uint32_t banner_duration_ms(BannerKind kind);

struct Banner {
  BannerKind kind = BannerKind::Switch;
  Team team = Team::A;      // whose colour to use (set/match point, ace, set won)
  bool both_teams = false;  // set/match point for both teams (cap or no win-by-two)
  uint64_t start_ms = 0;
  uint32_t duration_ms = 0;
};

class BannerDirector {
 public:
  /// Call every frame (or after every engine change) with the latest model.
  void update(const DisplayModel& model, uint64_t now_ms);
  /// The banner to show at `now_ms`, or nullptr.
  const Banner* current(uint64_t now_ms) const;
  const std::vector<Banner>& queue() const { return queue_; }
  void clear() { queue_.clear(); }

 private:
  void push(BannerKind kind, Team team, bool both, uint64_t* t);

  uint32_t last_seq_ = 0;
  std::vector<Banner> queue_;
};

}  // namespace beachref::display
