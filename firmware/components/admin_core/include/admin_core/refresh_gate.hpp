// SPDX-License-Identifier: MIT
//
// When a pushed view of the match (the watches' Bluetooth State frames, the
// admin page's live status) must be rebuilt: at once after a state change,
// otherwise once per period (the match clock, timeout and break countdowns,
// and anything that changed without a revision). Building that view means
// JSON from the engine under its lock, so the push loops ask this first
// instead of rebuilding on every poll.

#pragma once

#include <cstdint>

namespace beachref::admin {

class RefreshGate {
 public:
  explicit RefreshGate(uint64_t period_ms = 1000) : period_ms_(period_ms) {}

  /// True when the view is due: the first call, a new `revision`
  /// (MatchBackend::revision), `period_ms` since the last rebuild, or a clock
  /// that went back. Remembers the rebuild when true.
  bool due(uint32_t revision, uint64_t now_ms) {
    if (started_ && revision == revision_ && now_ms >= last_ms_ && now_ms - last_ms_ < period_ms_) return false;
    started_ = true;
    revision_ = revision;
    last_ms_ = now_ms;
    return true;
  }

 private:
  uint64_t period_ms_;
  bool started_ = false;
  uint32_t revision_ = 0;
  uint64_t last_ms_ = 0;
};

}  // namespace beachref::admin
