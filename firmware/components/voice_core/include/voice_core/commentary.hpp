// SPDX-License-Identifier: MIT
//
// CommentaryPolicy — decides, deterministically, how much the voice referee
// may say after each point. The LLM gets the decision as an instruction; it
// never decides on its own when to joke (CLAUDE.md §5.C "Banter & Commentary
// Cooldown"). Pure C++17, no platform headers.
#pragma once

#include <cstdint>
#include <string>

#include "match_engine/types.hpp"

namespace beachref::voice {

enum class CommentaryLevel : uint8_t {
  Silent,     // speak only for side switches, timeouts, set/match won
  Helpful,    // score + server after every point; banter at key moments
  TrashTalk,  // score + server; banter at key moments and every few points
};
const char* to_string(CommentaryLevel level);  // "silent" | "helpful" | "trash_talk"
bool parse_commentary_level(const std::string& s, CommentaryLevel* out);

struct CommentaryDecision {
  bool speak = false;   // say something without being asked
  bool banter = false;  // a joke / encouragement / playful roast is allowed
  const char* reason = "";
  /// One-line instruction for the LLM, derived from the fields above.
  std::string instruction() const;
};

class CommentaryPolicy {
 public:
  /// Minimum points between two banter lines.
  static constexpr uint32_t kHelpfulMinGap = 2;      // key moments only
  static constexpr uint32_t kTrashTalkCooldown = 3;  // plus key moments

  explicit CommentaryPolicy(CommentaryLevel level = CommentaryLevel::Helpful) : level_(level) {}

  /// Call once per new point with the engine's milestones and point counter
  /// (MatchState::total_points). Undo/reset (a smaller counter) rewinds the
  /// cooldown. Explicit player requests ("roast Kirill") bypass the policy.
  CommentaryDecision on_point(const Milestones& m, uint32_t point_seq);

  CommentaryLevel level() const { return level_; }
  void set_level(CommentaryLevel level) { level_ = level; }
  void reset() { has_banter_ = false; last_banter_seq_ = 0; }

 private:
  CommentaryLevel level_;
  bool has_banter_ = false;
  uint32_t last_banter_seq_ = 0;
};

}  // namespace beachref::voice
