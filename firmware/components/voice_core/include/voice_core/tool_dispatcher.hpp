// SPDX-License-Identifier: MIT
//
// ToolDispatcher — executes the LLM tool contract (prompts/tools.json) on the
// MatchEngine. The LLM only *requests* actions; every rule, the score and the
// rotation stay in the engine (CLAUDE.md invariant #1). Each result carries a
// fresh status and a deterministic `announcement` sentence so the LLM never
// has to remember or compute the score.
//
// Pure C++17, no platform headers, no exceptions.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "match_engine/json_reader.hpp"
#include "match_engine/match_engine.hpp"
#include "voice_core/commentary.hpp"

namespace beachref::voice {

/// Text the caller should show on the board (show_text tool).
struct TextMessage {
  std::string text;  // sanitized: printable ASCII, <= kMaxTextLength
  uint32_t seconds = 5;
};

struct ToolResult {
  bool ok = false;
  /// JSON object to hand back to the LLM as the function response:
  ///   {"ok":true,"tool":...,"status":{...},"announcement":"...",
  ///    "events":{...},"commentary":{...}}   (events/commentary: add_point)
  ///   {"ok":false,"tool":...,"error":"..."}
  std::string json;
  bool engine_changed = false;
  bool has_message = false;
  TextMessage message;
};

class ToolDispatcher {
 public:
  static constexpr std::size_t kMaxTextLength = 50;

  /// `policy` (optional) adds a commentary decision to add_point results.
  explicit ToolDispatcher(MatchEngine& engine, CommentaryPolicy* policy = nullptr)
      : engine_(engine), policy_(policy) {}

  /// `args` must be a JSON object; unknown keys are ignored.
  ToolResult call(const std::string& name, const json::JsonValue& args, uint64_t now_ms);
  /// Convenience: parses `args_json` first ("" means {}).
  ToolResult call(const std::string& name, const std::string& args_json, uint64_t now_ms);

  /// Names of the tools this dispatcher implements (must match tools.json).
  static const std::vector<std::string>& tool_names();

  /// Deterministic one-to-three sentence summary of the current state, e.g.
  /// "Sharks 12, Gulls 10. Kirill (Sharks) to serve. Switch sides."
  static std::string announcement(const MatchEngine& engine);

  /// Printable ASCII only (other bytes / UTF-8 sequences become '?'),
  /// trimmed, at most kMaxTextLength characters.
  static std::string sanitize_text(const std::string& text);

 private:
  MatchEngine& engine_;
  CommentaryPolicy* policy_;
};

}  // namespace beachref::voice
