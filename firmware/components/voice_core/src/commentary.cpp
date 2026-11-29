// SPDX-License-Identifier: MIT
#include "voice_core/commentary.hpp"

#include <initializer_list>

namespace beachref::voice {

const char* to_string(CommentaryLevel level) {
  switch (level) {
    case CommentaryLevel::Silent: return "silent";
    case CommentaryLevel::Helpful: return "helpful";
    case CommentaryLevel::TrashTalk: return "trash_talk";
  }
  return "helpful";
}

bool parse_commentary_level(const std::string& s, CommentaryLevel* out) {
  for (CommentaryLevel l :
       {CommentaryLevel::Silent, CommentaryLevel::Helpful, CommentaryLevel::TrashTalk}) {
    if (s == to_string(l)) {
      *out = l;
      return true;
    }
  }
  return false;
}

std::string CommentaryDecision::instruction() const {
  if (!speak) return "Stay silent unless a player speaks to you.";
  if (!banter) return "Announce the score and the server in one short sentence. No jokes.";
  return std::string("Announce the score and the server, then add one short line of banter (") +
         reason + ").";
}

namespace {
/// The most notable thing about the point, or nullptr for a routine point.
const char* key_moment(const Milestones& m) {
  if (m.match_won) return "match won";
  if (m.set_won) return "set won";
  if (m.match_point[0] || m.match_point[1]) return "match point";
  if (m.set_point[0] || m.set_point[1]) return "set point";
  if (m.side_switch_due) return "side switch";
  if (m.technical_timeout_due) return "technical timeout";
  if (m.serve_streak >= kServeStreakThreshold) return "serve streak";
  if (m.ace) return "ace";
  return nullptr;
}
bool must_speak(const Milestones& m) {
  return m.side_switch_due || m.technical_timeout_due || m.set_won || m.match_won;
}
}  // namespace

CommentaryDecision CommentaryPolicy::on_point(const Milestones& m, uint32_t point_seq) {
  if (has_banter_ && point_seq <= last_banter_seq_) has_banter_ = false;  // undo / reset
  const uint32_t since = has_banter_ ? point_seq - last_banter_seq_ : point_seq;
  const char* key = key_moment(m);

  CommentaryDecision d;
  switch (level_) {
    case CommentaryLevel::Silent:
      d.speak = must_speak(m);
      d.reason = d.speak ? key : "silent mode";
      break;
    case CommentaryLevel::Helpful:
      d.speak = true;
      d.banter = key && (m.match_won || since >= kHelpfulMinGap);
      d.reason = d.banter ? key : (key ? "banter cooldown" : "routine point");
      break;
    case CommentaryLevel::TrashTalk:
      d.speak = true;
      if (key && (m.match_won || since >= kHelpfulMinGap)) {
        d.banter = true;
        d.reason = key;
      } else if (since >= kTrashTalkCooldown) {
        d.banter = true;
        d.reason = "cooldown expired";
      } else {
        d.reason = "banter cooldown";
      }
      break;
  }
  if (d.banter) {
    has_banter_ = true;
    last_banter_seq_ = point_seq;
  }
  return d;
}

}  // namespace beachref::voice
