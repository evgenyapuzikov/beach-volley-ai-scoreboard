// SPDX-License-Identifier: MIT
//
// What the board says by itself after a tool ran, whatever triggered it (the
// admin page, a watch, later voice): clip ids from prompts/clips.json, played
// by the board's clip player. Deterministic, from the engine only (the LLM
// never states scores from memory). Pure C++17.
#pragma once

#include <string>
#include <vector>

#include "match_engine/match_engine.hpp"
#include "voice_core/commentary.hpp"

namespace beachref::voice {

/// Clips to say after `tool` succeeded on `engine` (its state after the call):
///   add_point        [ace] + the score, the referee's way (SpokenReply::score:
///                    serving team first, set / match point, switch sides,
///                    technical timeout; set / match over with the result)
///   undo_last_point  "undone" + the score
///   swap_sides, set_sides             "sides switched"
///   start_match, reset_match          "new match"
/// Silent level: only side switches, technical timeouts and set / match over.
/// Anything else: nothing (the caller's own reply covers it).
std::vector<std::string> announce(const std::string& tool, const MatchEngine& engine, CommentaryLevel level);

}  // namespace beachref::voice
