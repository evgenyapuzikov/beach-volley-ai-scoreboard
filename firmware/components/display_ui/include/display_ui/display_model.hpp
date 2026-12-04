// SPDX-License-Identifier: MIT
//
// DisplayModel — everything the panel shows, as plain values. Built from the
// MatchEngine with make_display_model(); renderer tests can also fill it in
// directly. The display never writes to the engine.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "display_ui/canvas.hpp"
#include "display_ui/fonts.hpp"
#include "match_engine/types.hpp"

namespace beachref {
class MatchEngine;
}

namespace beachref::display {

enum class WifiState : uint8_t { Disconnected, Connecting, Connected };

/// Device state shown by the top-corner status pixel (supplied by the
/// platform layer: Wi-Fi manager, voice agent, error handler).
struct DeviceStatus {
  WifiState wifi = WifiState::Disconnected;
  bool listening = false;  // microphone open after the wake word
  bool error = false;      // any fault worth flagging
};

struct TeamView {
  std::string name;
  Rgb color;
  int score = 0;  // current (or just-finished) set
  int sets = 0;
  int players = 0;  // roster size
};

struct DisplayModel {
  std::array<TeamView, 2> teams{};  // indexed by slot(Team)
  Team left_team = Team::A;
  Team serving_team = Team::A;  // serves the next rally (next set's server between sets)
  /// 1-based position of the next server in the serving team's roster
  /// (serving order); 0 when the team has no roster.
  int server_number = 0;
  int best_of_sets = 1;
  Phase phase = Phase::InProgress;
  Team winner = Team::A;  // valid when phase == MatchOver
  Milestones milestones{};
  /// Monotonic within a match, decreases on undo, 0 after reset; lets the
  /// banner logic detect "a new point happened".
  uint32_t point_seq = 0;
  Team last_point_team = Team::A;  // valid when point_seq > 0
  std::vector<std::array<int, 2>> finished_sets;  // [A, B] per finished set
  /// Match clock: runs from the engine's match start (start_match/reset)
  /// and stops at the last point once the match is over.
  uint64_t clock_start_ms = 0;
  bool clock_stopped = false;
  uint64_t clock_stop_ms = 0;
  DeviceStatus device{};
  /// Tournament game "7/15" (docs/tournament.md); the bottom centre
  /// alternates it with the match clock. Empty outside a tournament game.
  std::string game_label;
  /// Score digit font and style (admin settings "digit_font" / "digit_style";
  /// the board's owner sets it, default-constructed models draw Classic / Flat).
  DigitLook digits{};

  const TeamView& team(Team t) const { return teams[slot(t)]; }
  Team right_team() const { return other(left_team); }
};

/// Fallback when a configured team colour is black (invisible on the panel).
inline constexpr Rgb kDefaultTeamColor[2] = {Rgb::from_hex(0x00A0FF), Rgb::from_hex(0xFF2020)};
/// Maximum R+G+B channel sum for team score colours (keeps bright custom
/// colours such as #FFFFFF within the 1.5 A / 2.0 A panel power budget).
inline constexpr int kMaxTeamColorSum = 420;
Rgb clamp_team_color(Rgb c);

DisplayModel make_display_model(const MatchEngine& engine, const DeviceStatus& device = {});

}  // namespace beachref::display
