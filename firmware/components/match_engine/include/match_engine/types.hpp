// SPDX-License-Identifier: MIT
//
// Plain value types shared by MatchEngine, its JSON serializers and callers.
//
// HARD RULE: this component must stay free of ESP-IDF / Arduino / FreeRTOS
// headers. It must also build with -fno-exceptions -fno-rtti (ESP-IDF
// defaults), so nothing in here throws.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace beachref {

/// Hard upper bounds keep MatchState trivially copyable (cheap undo snapshots,
/// no heap traffic per rally on the ESP32).
inline constexpr int kMaxSets = 5;
inline constexpr int kMaxPlayersPerTeam = 8;
inline constexpr int kServeStreakThreshold = 3;

enum class Team : uint8_t { A = 0, B = 1 };

constexpr Team other(Team t) { return t == Team::A ? Team::B : Team::A; }
constexpr int idx(Team t) { return static_cast<int>(t); }
/// Array index for per-team std::array members.
constexpr std::size_t slot(Team t) { return static_cast<std::size_t>(t); }
const char* to_string(Team t);  // "A" / "B"

enum class PointReason : uint8_t { Normal = 0, Ace, Block, Out, Net, kCount };
const char* to_string(PointReason r);  // "normal", "ace", ...
/// Parses the LLM tool-contract spelling. Unknown strings map to Normal.
PointReason point_reason_from_string(const std::string& s);

enum class Status : uint8_t {
  Ok = 0,
  InvalidConfig,   // start_match() rejected the configuration
  InvalidArgument, // e.g. player index out of range
  InvalidState,    // operation not allowed right now (e.g. change server mid-set)
  MatchOver,       // add_point() after the match has been decided
  NothingToUndo,
  NotFound,          // e.g. unknown player id
  CapacityExceeded,  // e.g. player registry full
};
const char* to_string(Status s);

enum class Phase : uint8_t {
  InProgress = 0,  // rallies are being played in the current set
  SetOver,         // set decided, next set not started (auto-starts on next point)
  MatchOver,
};
const char* to_string(Phase p);

struct TeamConfig {
  std::string name;
  std::vector<std::string> players;  // serving order; may be empty
  uint32_t color_rgb = 0;            // 0xRRGGBB, purely informational for UIs
};

struct MatchConfig {
  int win_points = 21;            // points to win a regular set
  bool win_by_two = true;
  int best_of_sets = 1;           // odd, 1..kMaxSets (1 or 3 in practice)
  int deciding_set_points = 15;   // target of the last set when best_of_sets > 1
  /// Point cap for regular sets; 0 = no cap. With win_by_two, the first team
  /// to reach the cap wins the set even with a 1-point lead (e.g. 21 capped
  /// at 23 -> 23-22 wins). Must be greater than win_points.
  int point_cap = 0;
  /// Same for the deciding set (its target is deciding_set_points); 0 = no cap.
  int deciding_set_point_cap = 0;
  /// Total points between court switches: kSideSwitchAuto (default) = 7
  /// for sets played to >= 21 points, otherwise 5 (FIVB beach rules);
  /// kNoSideSwitches (0) = the teams never switch; 1..255 = every N points,
  /// in every set.
  static constexpr int kSideSwitchAuto = -1;
  static constexpr int kNoSideSwitches = 0;
  int side_switch_interval = kSideSwitchAuto;
  /// Switch sides once per set, on the point that first brings either team
  /// to this score (tournament games: 6 in a game to 11); 0 = off. When set,
  /// side_switch_interval is not used. 0..255.
  int side_switch_at = 0;
  /// Swap the board orientation automatically on the point that makes a
  /// side switch due (undone together with that point).
  bool auto_swap_sides = true;
  bool technical_timeout_enabled = true;
  /// TTO is flagged when the set total reaches this value, in sets whose target
  /// is >= this value (i.e. 21-point sets, not the 15-point decider).
  int technical_timeout_at = 21;
  /// Players per team for teams entered without names (2 = 2v2): the server
  /// still rotates and the board shows the serving player's number.
  /// 0 = the size comes from the name lists. When set, a team that has names
  /// must list exactly this many. 0..kMaxPlayersPerTeam.
  int players_per_team = 0;
  /// Team timeouts per set and team (FIVB beach: 1); 0 = no limit.
  int timeouts_per_set = 1;
  TeamConfig team_a{"Team 1", {}, 0x00A0FFu};  // bright cyan-blue
  TeamConfig team_b{"Team 2", {}, 0xFF2020u};  // bright red
  Team first_server = Team::A;  // serving team of set 1 (sets then alternate)

  const TeamConfig& team(Team t) const { return t == Team::A ? team_a : team_b; }
};

struct SetRecord {
  std::array<uint16_t, 2> score{0, 0};
  Team first_server = Team::A;
  Team winner = Team::A;  // valid only if finished
  bool finished = false;
  uint64_t start_ms = 0;
  uint64_t end_ms = 0;
  std::array<uint8_t, 2> timeouts{0, 0};  // team timeouts taken in this set
  uint8_t target = 0;  // rules the set was won under (valid only if finished):
  uint8_t cap = 0;     // the settings may change for the next sets
};

/// Everything that is announced/displayed as a consequence of the latest
/// point. Recomputed after every point and restored verbatim by undo.
struct Milestones {
  bool side_out = false;               // last point changed the serving team
  bool side_switch_due = false;        // teams must switch court sides now
  bool technical_timeout_due = false;  // TTO reached on the last point
  bool deuce = false;  // tied at (target-1)+ with win-by-two, unless the next point hits the cap
  std::array<bool, 2> set_point{false, false};    // team can win the set next rally
  std::array<bool, 2> match_point{false, false};  // ...and with it the match
  bool set_won = false;
  bool match_won = false;
  bool ace = false;                    // last point was recorded as an ace
  uint16_t serve_streak = 0;           // current server's run if >= threshold, else 0
};

struct ServeRun {
  Team team = Team::A;
  int8_t player = -1;  // -1 when the team has no roster
  uint8_t set_index = 0;
  uint16_t length = 0;
};

/// Complete, trivially copyable snapshot of the scoring state. The undo log
/// stores one of these per point, so undo is an exact restore.
struct MatchState {
  Phase phase = Phase::InProgress;
  uint8_t current_set = 0;  // 0-based
  std::array<SetRecord, kMaxSets> sets{};
  std::array<uint8_t, 2> sets_won{0, 0};

  Team serving_team = Team::A;
  /// Index into the roster of the player currently/last serving for each
  /// team in this set; -1 = team has not served yet in this set.
  std::array<int8_t, 2> server_index{-1, -1};
  /// Roster index each team starts its serving order with in this set.
  std::array<uint8_t, 2> starting_server{0, 0};
  uint16_t serve_run = 0;  // consecutive points won by the current server

  Milestones milestones{};
  ServeRun longest_run{};
  std::array<std::array<uint16_t, static_cast<int>(PointReason::kCount)>, 2> reason_counts{};
  uint32_t total_points = 0;
  uint64_t last_event_ms = 0;
};

/// One immutable entry of the event log.
struct PointEvent {
  uint32_t seq = 0;  // 1-based across the match
  uint8_t set_index = 0;
  Team team = Team::A;  // point winner
  PointReason reason = PointReason::Normal;
  Team serving_team = Team::A;  // who served this rally
  int8_t server = -1;           // roster index of the rally's server
  std::array<uint16_t, 2> score_after{0, 0};
  bool side_out = false;
  bool auto_swapped = false;  // this point swapped the board (auto_swap_sides)
  uint64_t timestamp_ms = 0;
};

struct PointResult {
  Status status = Status::Ok;
  Milestones milestones{};  // state after the point (empty on error)
};

}  // namespace beachref
