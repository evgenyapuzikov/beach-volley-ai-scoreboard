// SPDX-License-Identifier: MIT
//
// MatchEngine — the deterministic single source of truth for a beach
// volleyball match. Voice/LLM, the watch app, web admin and display all go
// through this class; none of them keep their own copy of the score.
//
// Determinism: the engine never reads a clock. Callers pass a monotonic
// timestamp (ms) into mutating calls; it is used only for durations in the
// summary. Pure C++17, no exceptions, no RTTI, no platform headers.
#pragma once

#include <string>
#include <vector>

#include "match_engine/types.hpp"

namespace beachref {

class MatchEngine {
 public:
  /// Starts with a default match (21 points, 1 set, Team 1 vs Team 2, A serves).
  MatchEngine();

  // ---- Lifecycle ---------------------------------------------------------

  /// Validates `config` and starts a fresh match at 0-0. On failure the
  /// current match is left untouched and `error` (if given) explains why.
  Status start_match(const MatchConfig& config, uint64_t now_ms = 0,
                     std::string* error = nullptr);

  /// Back to 0-0 of set 1 with the same configuration. Clears the undo log
  /// (a reset itself is not undoable). Keeps the display side orientation.
  void reset_match(uint64_t now_ms = 0);

  /// Changes the settings of the running match ("play to 15", "switch every
  /// 5"). Before the first point any setting may change (the match restarts
  /// at 0-0 with the same sides and clock). After it only win_points,
  /// deciding_set_points, the caps, side_switch_interval, side_switch_at,
  /// auto_swap_sides, the technical timeout and timeouts_per_set may change, plus
  /// best_of_sets while no set is finished; the current set must not already be
  /// won under the new rules. Side switches keep counting the set total (the
  /// next one is at the next multiple of the new interval). Not undoable: undo
  /// only reverts points. InvalidConfig / InvalidState with `error` otherwise.
  Status update_config(const MatchConfig& config, std::string* error = nullptr);

  /// Moves from Phase::SetOver into the next set. Called implicitly by
  /// add_point(), so explicit use is only needed to change the first server
  /// before the first rally of the new set.
  Status start_next_set(uint64_t now_ms = 0);

  // ---- Rallies -----------------------------------------------------------

  PointResult add_point(Team team, PointReason reason = PointReason::Normal,
                        uint64_t now_ms = 0);

  /// Exactly reverts the last point: score, sets, serving team, rotation,
  /// streaks, milestones and set boundaries.
  Status undo_last_point();
  bool can_undo() const { return !history_.empty(); }

  // ---- Team timeouts ---------------------------------------------------------

  /// Counts a team timeout in the current set (the countdown itself is the
  /// caller's: the engine never reads a clock). InvalidState between sets or
  /// after the match; CapacityExceeded when the team has none left. Undo
  /// keeps timeouts taken after the undone point.
  Status take_timeout(Team team);
  int timeouts_taken(Team t) const;
  /// Timeouts the team may still take this set; -1 = no limit.
  int timeouts_left(Team t) const;

  // ---- Serve configuration (only at 0-0 of a set, or between sets) ------------

  /// Chooses which team serves first in the current set and, optionally,
  /// which roster player starts that team's order. Between sets (set over,
  /// match not over) it starts the next set at 0-0 with that team serving.
  Status set_first_server(Team team, int player_index = 0);
  /// Chooses which roster player starts `team`'s serving order this set.
  Status set_starting_server(Team team, int player_index);

  // ---- Display orientation ---------------------------------------------------

  // Which team is drawn on the left of the board. With
  // MatchConfig::auto_swap_sides the engine swaps it on the point that makes a
  // side switch due, and undoing that point swaps it back. Manual control
  // below only changes orientation: score, serve, rotation, milestones and the
  // undo log are untouched, undo never reverts a manual swap, and it is
  // allowed in any phase (even after the match).

  /// Toggles orientation (e.g. "switch sides" button / swap_sides tool).
  void swap_sides() { left_team_ = other(left_team_); }
  /// Absolute, idempotent variant ("Blue is on the left"): safe to repeat if a
  /// voice command or webhook is delivered twice.
  void set_left_team(Team team) { left_team_ = team; }
  Team left_team() const { return left_team_; }
  Team right_team() const { return other(left_team_); }

  // ---- Queries -----------------------------------------------------------

  const MatchConfig& config() const { return config_; }
  const MatchState& state() const { return state_; }
  const Milestones& milestones() const { return state_.milestones; }
  const std::vector<PointEvent>& events() const { return events_; }

  Phase phase() const { return state_.phase; }
  int current_set() const { return state_.current_set; }  // 0-based
  int score(Team t) const;  // current set
  int sets_won(Team t) const { return state_.sets_won[slot(t)]; }
  /// Team serving the next rally. Between sets (Phase::SetOver) this is the
  /// next set's first server, so board and voice never show a stale server.
  Team serving_team() const;
  /// Roster index of the player serving the next rally (-1 if no roster).
  int current_server_index() const;
  /// Name of the player serving next; empty if the team has no roster or
  /// its players have no names (MatchConfig::players_per_team).
  std::string current_server_name() const;
  /// Players in a team: the names listed, else MatchConfig::players_per_team
  /// (0 = no roster: no rotation, no player numbers).
  int team_size(Team t) const;

  int sets_to_win() const { return config_.best_of_sets / 2 + 1; }
  bool is_deciding_set(int set_index) const;
  int set_target(int set_index) const;
  /// Point cap of a set (0 = uncapped).
  int set_cap(int set_index) const;
  /// Effective interval for a set: 0 = no side switches.
  int side_switch_interval(int set_index) const;
  /// Rallies left until the next side switch in the current set; -1 when the
  /// match has no side switches (JSON: null).
  int points_until_side_switch() const;
  bool is_match_over() const { return state_.phase == Phase::MatchOver; }
  /// Winner of the match; only meaningful when is_match_over().
  Team match_winner() const;

  uint64_t start_ms() const { return start_ms_; }
  uint64_t duration_ms() const;

  // ---- Serialization (see json.cpp) --------------------------------------

  /// Complete current state (config + scores + serve + milestones).
  std::string to_json() const;
  /// Compact answer for the `query_status` LLM tool.
  std::string status_json() const;
  /// Post-match summary: per-set progression, serve runs, durations, stats.
  std::string summary_json() const;

  static bool validate_config(const MatchConfig& config, std::string* error);

 private:
  struct HistoryEntry {
    MatchState before;
  };

  void begin_set(int set_index, Team first_server, uint64_t now_ms);
  void advance_rotation(Team t);
  /// Default first server of the set after the current one: the team that
  /// received first in the current set.
  Team next_set_first_server() const;
  Milestones compute_milestones(bool side_out, PointReason reason) const;

  MatchConfig config_{};
  MatchState state_{};
  std::vector<HistoryEntry> history_;  // parallel to events_
  std::vector<PointEvent> events_;
  Team left_team_ = Team::A;
  uint64_t start_ms_ = 0;
};

}  // namespace beachref
