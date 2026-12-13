// SPDX-License-Identifier: MIT
//
// Referee — one cloud turn of the voice referee (Gemini REST API), the same
// loop as the desktop harness (simulator/voice/referee.py):
//
//   1. a fresh conversation every turn: system prompt (rules + persona), the
//      board status, the referee's last two replies (scores scrubbed) and the
//      player's request (the clip as audio, or text);
//   2. every requested tool runs on the owner's engine (Exec) and the results
//      go back, at most kMaxToolRounds rounds;
//   3. the final reply is checked against the engine (score guard): a score
//      the engine does not back replaces the reply with the engine's
//      announcement.
//
// The LLM never carries the score between turns (CLAUDE.md invariant #1).
// Speech for the reply: speak() asks a Gemini TTS model (16 kHz PCM out).
//
// Pure C++17: HTTP is a port (HttpPost), so the whole turn is host-tested.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

#include "match_engine/json_reader.hpp"
#include "match_engine/match_engine.hpp"

namespace beachref::voice {

/// What a turn needs to know about the board, read under the owner's lock.
struct BoardSnapshot {
  std::string status_json;  // MatchEngine::status_json()
  std::string team_a, team_b;
  int score_a = 0, score_b = 0, sets_a = 0, sets_b = 0;
  std::vector<std::pair<int, int>> finished_sets;  // (A, B) per finished set

  static BoardSnapshot of(const MatchEngine& engine);
};

struct HttpReply {
  int status = 0;  // HTTP status; 0 = no answer (network, timeout)
  std::string body;
};
/// POST `body` (JSON) to `url` with `headers`; false = no HTTP answer.
using HttpPost = std::function<bool(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                                    const std::string& body, HttpReply* reply)>;

struct RefereeConfig {
  std::string api_key;
  std::string models;      // comma-separated; "" = kDefaultModels
  std::string tts_models;  // comma-separated; "" = kDefaultTtsModels
  std::string voice = "Puck";  // the clips' voice (prompts/clips)
  std::string language = "English";
  std::string persona_style;
  std::string system_prompt;  // prompts/system_prompt.md ({team_a} {team_b} {language} {persona_style})
  std::string tools_json;     // prompts/tools.json
};

struct TurnResult {
  bool ok = false;     // the LLM answered (text may still be empty)
  std::string text;    // what to say
  bool guarded = false;  // the reply quoted a wrong score: replaced by the announcement
  std::vector<std::string> tools;  // tools that ran, in order
  std::string announcement;        // the last tool result's announcement ("" if none)
  std::string model;               // the model that answered
  std::string error;               // !ok: why
  int rounds = 0;
};

class Referee {
 public:
  static constexpr int kMaxToolRounds = 4;
  static constexpr std::size_t kMemoryTurns = 2;
  static constexpr const char* kDefaultModels = "gemini-3.5-flash-lite,gemini-flash-lite-latest,gemini-3.8-flash";
  static constexpr const char* kDefaultTtsModels =
      "gemini-3.1-flash-tts-preview,gemini-3.8-flash-lite-tts,gemini-2.5-flash-preview-tts";
  static constexpr const char* kApiBase = "https://generativelanguage.googleapis.com/v1beta/models/";

  using Snapshot = std::function<BoardSnapshot()>;
  /// Runs a tool on the board; returns its result JSON (ToolResult::json).
  using Exec = std::function<std::string(const std::string& name, const std::string& args_json)>;

  /// Parses tools.json; false (with `error`) if it is not usable.
  bool configure(const RefereeConfig& config, std::string* error);
  bool configured() const { return !tools_decl_.empty(); }

  /// One turn. `pcm16k`: the player's clip (16 kHz mono), or empty with
  /// `text` set instead.
  TurnResult turn(const std::vector<int16_t>& pcm16k, const std::string& text, const Snapshot& snapshot,
                  const Exec& exec, const HttpPost& http);

  /// Speech for `text`, as 16 kHz mono PCM. Tries each TTS model once (the
  /// free tier gives each its own small daily quota); the one that answered
  /// is tried first next time.
  bool speak(const std::string& text, const HttpPost& http, std::vector<int16_t>* pcm16k, std::string* error);

  /// Scores in `text` the engine does not back ("12-10", "12 to 10" pairs
  /// that are neither the score nor the sets nor a finished set; "<team> <n>"
  /// with n not that team's score). Clock times ("10:05") and "3-0 run" pass.
  static std::vector<std::string> score_violations(const std::string& text, const BoardSnapshot& board);
  /// `text` with those numbers replaced by "<score>" (for the memory).
  static std::string scrub_scores(const std::string& text, const BoardSnapshot& board);

  const std::vector<std::string>& memory() const { return memory_; }

 private:
  bool generate(std::vector<std::string>* models, const std::string& body, const HttpPost& http, json::JsonValue* resp,
                std::string* model, std::string* error) const;

  RefereeConfig cfg_;
  std::string tools_decl_;  // [{"functionDeclarations":[...]}]
  std::vector<std::string> models_, tts_models_;
  std::vector<std::string> memory_;
};

// ---- Helpers (public for tests) -------------------------------------------------------

std::string base64_encode(const uint8_t* data, std::size_t size);
bool base64_decode(const std::string& in, std::string* out);
/// Compact JSON text of a parsed value (numbers keep their literal).
std::string to_json_text(const json::JsonValue& v);

}  // namespace beachref::voice
