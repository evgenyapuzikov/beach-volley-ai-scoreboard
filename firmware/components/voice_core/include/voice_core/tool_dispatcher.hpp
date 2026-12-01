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

/// Latest temperature/humidity reading of the board's SHTC3 sensor. It sits
/// inside the sealed enclosure, so it reads the box, not the air on court.
struct ClimateReading {
  bool valid = false;  // false: no sensor (simulator default, before bring-up)
  double temperature_c = 0;
  double humidity_pct = 0;
};

/// Text the caller should show on the board (show_text tool).
struct TextMessage {
  std::string text;  // sanitized: printable ASCII, <= kMaxTextLength
  uint32_t seconds = 5;
};

/// Team timeout countdown the caller runs on the panel (start_timeout /
/// end_timeout). The engine only counts timeouts; the clock is the caller's.
struct TimeoutRequest {
  bool start = false;
  bool end = false;
  bool has_team = false;  // false: plain "timeout", not counted, neutral colour
  Team team = Team::A;
  uint32_t seconds = 30;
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
  /// show_climate: the caller shows its latest ClimateReading on the panel.
  bool show_climate = false;
  /// start_timeout / end_timeout: the caller starts or ends the countdown.
  TimeoutRequest timeout;
  /// show_address: the caller shows its address screen (IP, beachref.local).
  bool show_address = false;
  /// change_brightness: the new panel brightness setting in percent (-1 =
  /// unchanged). The owner's admin settings store it (AdminCore::on_tool_result).
  int brightness_percent = -1;
};

class ToolDispatcher {
 public:
  static constexpr std::size_t kMaxTextLength = 50;
  /// Panel brightness setting range (admin brightness_day / brightness_sunset).
  static constexpr int kMinBrightness = 5;
  static constexpr int kMaxBrightness = 100;
  /// Team timeout length (FIVB beach: 30 s) and the allowed range.
  static constexpr int kTimeoutSeconds = 30;
  static constexpr int kMinTimeoutSeconds = 10;
  static constexpr int kMaxTimeoutSeconds = 120;

  /// `policy` (optional) adds a commentary decision to add_point results.
  explicit ToolDispatcher(MatchEngine& engine, CommentaryPolicy* policy = nullptr)
      : engine_(engine), policy_(policy) {}

  /// `args` must be a JSON object; unknown keys are ignored.
  ToolResult call(const std::string& name, const json::JsonValue& args, uint64_t now_ms);
  /// Convenience: parses `args_json` first ("" means {}).
  ToolResult call(const std::string& name, const std::string& args_json, uint64_t now_ms);

  /// The reading show_climate reports (the owner updates it on every new
  /// sensor reading).
  void set_climate(const ClimateReading& reading) { climate_ = reading; }
  const ClimateReading& climate() const { return climate_; }

  /// The brightness setting now in use (percent, day or sunset value); the
  /// owner keeps it current so change_brightness can step from it.
  void set_brightness_percent(int percent) { brightness_percent_ = percent; }
  int brightness_percent() const { return brightness_percent_; }

  /// Deterministic sentence for a reading, e.g. "Inside the scoreboard box it
  /// is 41 degrees Celsius and 30 percent humidity. The air on court is
  /// cooler than that."
  static std::string climate_announcement(const ClimateReading& reading);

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
  ClimateReading climate_;
  int brightness_percent_ = kMaxBrightness;
};

}  // namespace beachref::voice
