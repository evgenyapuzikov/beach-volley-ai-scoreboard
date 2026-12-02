// SPDX-License-Identifier: MIT
//
// PlayerRegistry — the list of known players kept across matches, so names
// can be reused later (admin UI pickers, voice name matching, "same teams as
// last time", per-player stats).
//
// Pure C++17 like MatchEngine: no platform headers, no exceptions. It does not
// persist itself; callers save to_json() (ESP32: NVS/LittleFS in Phase 4,
// host: a file) and restore it with from_json().
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "match_engine/types.hpp"

namespace beachref {

class MatchEngine;

struct Player {
  uint32_t id = 0;  // stable, never reused, > 0
  std::string name;
  uint32_t matches_played = 0;
  uint32_t matches_won = 0;
  uint64_t last_played_ms = 0;  // caller's clock, as passed to record_match()
};

class PlayerRegistry {
 public:
  static constexpr std::size_t kMaxPlayers = 64;
  static constexpr std::size_t kMaxNameLength = 32;  // bytes of UTF-8
  static constexpr int kFormatVersion = 1;

  /// Adds a player. Idempotent: if a player with the same name (ASCII
  /// case-insensitive, surrounding whitespace ignored) exists, returns Ok with
  /// that player's id. InvalidArgument for an empty/too long/control-char
  /// name, CapacityExceeded when full.
  Status add(const std::string& name, uint32_t* id = nullptr);
  /// InvalidArgument if the name is invalid or used by another player.
  Status rename(uint32_t id, const std::string& new_name);
  Status remove(uint32_t id);
  void clear();

  /// Lookup by name (ASCII case-insensitive, trimmed). nullptr if unknown.
  const Player* find(const std::string& name) const;
  const Player* get(uint32_t id) const;
  /// In the order players were added.
  const std::vector<Player>& players() const { return players_; }
  std::size_t size() const { return players_.size(); }

  /// Remembers every rostered name of `match` (adding unknown ones) and
  /// updates their stats: played +1, won +1 for the winning team if the match
  /// is over. Call once per match, when it ends or is abandoned. Names that
  /// cannot be stored (invalid, registry full) are skipped and reported by a
  /// non-Ok status; the others are still recorded.
  Status record_match(const MatchEngine& match, uint64_t now_ms);

  /// Takes back a record_match() of `match` that `winner` had won, when an
  /// undo of the winning point reopens it: played -1, won -1 for the winners
  /// (never below 0). Names stay in the registry. Call before the match is
  /// recorded again, so a re-won match counts once.
  void unrecord_match(const MatchEngine& match, Team winner);

  /// {"version":1,"next_id":N,"players":[{id,name,matches_played,...}]}
  std::string to_json() const;
  /// Replaces the registry with the parsed content. On any error the
  /// registry is left unchanged and InvalidArgument is returned.
  Status from_json(const std::string& text, std::string* error = nullptr);

  /// Trims surrounding ASCII whitespace.
  static std::string normalize_name(const std::string& name);
  static bool is_valid_name(const std::string& normalized);

 private:
  Player* find_mutable(const std::string& normalized);

  std::vector<Player> players_;
  uint32_t next_id_ = 1;
};

}  // namespace beachref
