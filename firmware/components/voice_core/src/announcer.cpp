// SPDX-License-Identifier: MIT
#include "voice_core/announcer.hpp"

#include "voice_core/local_commands.hpp"

namespace beachref::voice {

std::vector<std::string> announce(const std::string& tool, const MatchEngine& engine, CommentaryLevel level) {
  const bool silent = level == CommentaryLevel::Silent;
  if (tool == "add_point") {
    const Milestones& m = engine.milestones();
    std::vector<std::string> score = SpokenReply::score(engine);
    const bool over = engine.is_match_over() || engine.phase() == Phase::SetOver;
    if (silent) {
      if (over) return score;
      std::vector<std::string> out;
      if (m.side_switch_due) out.push_back("switch_sides");
      if (m.technical_timeout_due) out.push_back("timeout");
      return out;
    }
    if (m.ace) score.insert(score.begin(), "ace");
    return score;
  }
  if (silent) return {};
  if (tool == "undo_last_point") {
    std::vector<std::string> out{"undo"};
    const std::vector<std::string> score = SpokenReply::score(engine);
    out.insert(out.end(), score.begin(), score.end());
    return out;
  }
  if (tool == "swap_sides" || tool == "set_sides") return {"sides_switched"};
  if (tool == "start_match" || tool == "reset_match") return {"new_match"};
  return {};
}

}  // namespace beachref::voice
