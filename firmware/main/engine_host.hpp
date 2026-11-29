// SPDX-License-Identifier: MIT
//
// EngineHost — the one owner of the match state on the device.
//
// The pure components (MatchEngine, ToolDispatcher, BannerDirector) are not
// thread-safe and don't need to be: every task (display, demo, later web,
// voice, Garmin) goes through this object, which serializes access with a
// mutex. Calls are short (no I/O under the lock). The display task takes a
// copy (Snapshot) and renders outside the lock.
#pragma once

#include <cstdint>
#include <mutex>
#include <string>

#include "display_ui/banner_director.hpp"
#include "display_ui/display_model.hpp"
#include "match_engine/match_engine.hpp"
#include "voice_core/commentary.hpp"
#include "voice_core/tool_dispatcher.hpp"

namespace beachref::fw {

struct Snapshot {
  display::DisplayModel model;
  display::BannerDirector banners;  // small value type: queue + message
  bool boot_screen = false;
  std::string boot_text;
  uint64_t boot_started_ms = 0;
};

class EngineHost {
 public:
  explicit EngineHost(uint64_t now_ms);
  EngineHost(const EngineHost&) = delete;
  EngineHost& operator=(const EngineHost&) = delete;

  /// Runs one LLM-contract tool (prompts/tools.json) and returns its JSON
  /// result. The single entry point for every way of changing the match.
  std::string call_tool(const std::string& name, const std::string& args_json, uint64_t now_ms);

  /// Copy of everything the display needs at `now_ms` (also advances the
  /// banner queue, which is driven by the point counter).
  Snapshot snapshot(uint64_t now_ms);

  void show_boot_screen(const std::string& text, uint32_t seconds, uint64_t now_ms);
  void set_device_status(const display::DeviceStatus& status);

  bool match_over();

 private:
  std::mutex mu_;
  MatchEngine engine_;
  voice::CommentaryPolicy policy_;
  voice::ToolDispatcher dispatcher_{engine_, &policy_};
  display::BannerDirector banners_;
  display::DeviceStatus device_;
  std::string boot_text_;
  uint64_t boot_start_ms_ = 0;
  uint64_t boot_until_ms_ = 0;
};

}  // namespace beachref::fw
