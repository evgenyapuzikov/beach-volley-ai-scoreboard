// SPDX-License-Identifier: MIT
//
// Local voice commands: a fixed phrase list (prompts/commands.json) that the
// board recognizes on-device (ESP-SR MultiNet; Vosk in the desktop harness)
// and executes WITHOUT an LLM, through the same tool contract (tools.json).
// Fast, offline and free; anything else goes to the LLM.
//
//   recognizer --(command id, confidence)--> CommandRouter --(tool, args)--> owner's tool path
//                                                  '--> SpokenReply clip ids (offline speech)
//
// Pure C++17, no platform headers, no exceptions.
#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "match_engine/match_engine.hpp"
#include "voice_core/tool_dispatcher.hpp"

namespace beachref::voice {

struct LocalCommand {
  std::string id;
  std::vector<std::string> phrases;  // "POINT LEFT": upper-case letters and single spaces
  std::string tool;                  // tools.json name; empty for control commands
  std::string args_json = "{}";      // "left" / "right" values = the side of the board now
  bool confirm = false;              // runs only after a following CONFIRM
  std::string control;               // "confirm" | "cancel" | "repeat" | ""
  std::string say = "score";         // query_status reply: score | server | sets | time | timer;
                                     // tournament_status: standings | sits | game
};

class CommandSet {
 public:
  /// MultiNet limits (ESP32-S3 docs): at most 200 commands (phrases).
  static constexpr std::size_t kMaxPhrases = 200;
  static constexpr std::size_t kMaxPhraseLength = 63;

  /// Parses and validates prompts/commands.json: phrase alphabet, unique ids
  /// and phrases, known tools, object args, valid sides, one confirm and one
  /// cancel command when any command needs confirmation.
  static bool parse(const std::string& json, CommandSet* out, std::string* error);

  const std::vector<LocalCommand>& commands() const { return commands_; }
  const LocalCommand* find(const std::string& id) const;
  double min_confidence() const { return min_confidence_; }
  uint32_t confirm_ms() const { return confirm_ms_; }
  std::size_t phrase_count() const;

 private:
  std::vector<LocalCommand> commands_;
  double min_confidence_ = 0.7;
  uint32_t confirm_ms_ = 8000;
};

/// Clip ids (prompts/clips.json) for offline spoken replies. ESP-SR has no
/// English text-to-speech, so the board plays pre-recorded words.
class SpokenReply {
 public:
  /// 0 -> {"n0"}, 21 -> {"n20","n1"}, 105 -> {"n1","hundred","n5"}, -3 -> {"minus","n3"}.
  static std::vector<std::string> number(long n);
  /// The score the way a referee calls it: serving team first ("twelve ten",
  /// "twelve all"), then set/match point, switch sides, technical timeout. Set
  /// and match over: "set over" / "match over" with the winner's score first.
  static std::vector<std::string> score(const MatchEngine& engine);
  /// "inside the box, forty one degrees, thirty percent humidity" / "no sensor".
  static std::vector<std::string> climate(const ClimateReading& reading);
  /// "left serves, player two" (side of the board; the player when the team
  /// has 2+ players). After the match: the final score.
  static std::vector<std::string> server(const MatchEngine& engine);
  /// "sets, left one, right zero".
  static std::vector<std::string> sets(const MatchEngine& engine);
  /// "twelve minutes" since the match started (frozen once it is over).
  static std::vector<std::string> match_time(const MatchEngine& engine, uint64_t now_ms);
  /// "two minutes thirty seconds", "forty five seconds", "one minute".
  static std::vector<std::string> duration(long seconds);
  /// Tournament replies from a next_game / tournament_status result
  /// (docs/tournament.md, player numbers): `say` "pairing" (next_game: "game
  /// two, player five with player two on the left, ..."), "standings",
  /// "sits" or "game".
  static std::vector<std::string> tournament(const std::string& tool_json, const std::string& say);
  /// Every clip id these functions can produce for scores 0..max_number.
  static std::vector<std::string> vocabulary(long max_number);
};

class CommandRouter {
 public:
  struct Result {
    enum class Kind { Executed, AskConfirm, Cancelled, Rejected, Failed };
    Kind kind = Kind::Rejected;
    std::string command;               // command id ("" when rejected as unknown)
    std::string tool;                  // tool that ran (Executed / Failed)
    std::string args_json;             // its arguments, sides resolved to "A"/"B"
    std::string tool_json;             // the tool's JSON result
    std::vector<std::string> clips;    // what to say (SpokenReply ids)
  };
  /// Runs a tool through the owner's own path (banners, history), the same
  /// way an LLM tool call runs.
  using Exec = std::function<ToolResult(const std::string& tool, const std::string& args_json)>;

  CommandRouter(const CommandSet& commands, const MatchEngine& engine, const ToolDispatcher& dispatcher)
      : set_(commands), engine_(engine), dispatcher_(dispatcher) {}

  /// `confidence` 0..1 from the recognizer. Unknown ids and low confidence are
  /// Rejected with "say again" (the caller may hand the audio to the LLM
  /// instead).
  Result handle(const std::string& command_id, double confidence, uint64_t now_ms, const Exec& exec);

  static const char* to_string(Result::Kind kind);

 private:
  Result run(const LocalCommand& c, uint64_t now_ms, const Exec& exec);
  std::vector<std::string> reply(const LocalCommand& c, const ToolResult& t, uint64_t now_ms) const;

  std::array<int, 3> score_now() const;

  const CommandSet& set_;
  const MatchEngine& engine_;
  const ToolDispatcher& dispatcher_;
  std::string pending_;         // command waiting for CONFIRM
  uint64_t pending_until_ = 0;
  std::vector<std::string> last_clips_;  // for REPEAT
  std::array<int, 3> last_score_{};      // set and score they were said at
};

}  // namespace beachref::voice
