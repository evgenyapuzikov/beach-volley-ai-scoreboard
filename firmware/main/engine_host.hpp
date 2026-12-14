// SPDX-License-Identifier: MIT
//
// EngineHost — the one owner of the match state on the device.
//
// The pure components (MatchEngine, ToolDispatcher, BannerDirector,
// PlayerRegistry) are not thread-safe and don't need to be: every task
// (display, demo, web admin, later voice) goes through this object, which
// serializes access with a mutex. Calls are short (no I/O under the lock).
// The display task takes a copy (Snapshot) and renders outside the lock.
//
// It is also the admin API's MatchBackend (admin_core). Every tool result,
// whatever triggered it (except the demo match), is passed to the tool
// listener after the lock is released (the admin core records finished
// matches in history).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "admin_core/admin_core.hpp"
#include "display_ui/banner_director.hpp"
#include "display_ui/display_model.hpp"
#include "display_ui/frame_tap.hpp"
#include "display_ui/thermal.hpp"
#include "display_ui/tournament_screen.hpp"
#include "match_engine/match_engine.hpp"
#include "match_engine/player_registry.hpp"
#include "voice_core/commentary.hpp"
#include "voice_core/local_commands.hpp"
#include "voice_core/referee.hpp"
#include "voice_core/tool_dispatcher.hpp"

namespace beachref::fw {

struct Snapshot {
  display::DisplayModel model;
  display::BannerDirector banners;  // small value type: queue + message
  bool boot_screen = false;
  std::string boot_text;
  uint64_t boot_started_ms = 0;
  uint32_t pairing_left_s = 0;  // Bluetooth pairing window open (docs/watch_ble.md)
  std::string pairing_board;    // "BR-4821"
  display::TournamentScreen tournament;  // active: covers the scoreboard (docs/tournament.md)
  uint8_t brightness = 0;  // panel level 0..255 (setting x overheat dimming)
};

class EngineHost : public admin::MatchBackend {
 public:
  using ToolListener = std::function<void(const std::string& result_json)>;
  /// Clip ids to say (prompts/clips.json); must only queue them (called from
  /// the display task too).
  using SpeechListener = std::function<void(const std::vector<std::string>& clips)>;

  /// `max_brightness`: panel level (0..255) for a 100 % setting (Kconfig).
  EngineHost(uint64_t now_ms, int max_brightness, const display::ThermalLimits& limits = {});
  EngineHost(const EngineHost&) = delete;
  EngineHost& operator=(const EngineHost&) = delete;

  /// Runs one LLM-contract tool (prompts/tools.json) and returns its JSON
  /// result. The single entry point for every way of changing the match.
  std::string call_tool(const std::string& name, const std::string& args_json, uint64_t now_ms);
  /// Runs a tool on behalf of the demo task; returns false without touching
  /// the engine if external control has already taken over. Never records players
  /// or match history.
  bool call_demo_tool(const std::string& name, const std::string& args_json, uint64_t now_ms);

  /// Set once at startup, before other tasks call tools.
  void set_tool_listener(ToolListener listener) { listener_ = std::move(listener); }
  /// Set once at startup: what the board says by itself (voice::announce
  /// after real tool calls, never for the demo match; the whistle when a
  /// timeout or break runs out).
  void set_speech_listener(SpeechListener listener) { speech_ = std::move(listener); }
  /// Set once at startup: runs the tournament's own tools (AdminCore::
  /// tournament_tool). Called without this object's lock held.
  void set_tournament_tool(std::function<std::string(const std::string&)> fn) { tournament_tool_ = std::move(fn); }
  /// The on-board command list (prompts/commands.json, voice::CommandSet).
  bool set_commands(const std::string& commands_json, std::string* error);
  const voice::CommandSet& commands() const { return commands_; }
  /// A phrase the on-board recognizer heard (command id from commands.json,
  /// confidence 0..1): runs it through voice::CommandRouter and says the
  /// router's reply. Marks external control (the demo stops).
  voice::CommandRouter::Result voice_command(const std::string& id, double confidence, uint64_t now_ms);
  /// A tool call of the AI referee (CloudVoice): like call_tool, but what the
  /// board would say for it goes to `clips` instead of the speaker (the
  /// referee speaks its own reply).
  std::string llm_tool(const std::string& name, const std::string& args_json, uint64_t now_ms,
                       std::vector<std::string>* clips);
  /// Score, sets and status for an AI referee turn.
  voice::BoardSnapshot board_snapshot();
  /// Set once at startup: the admin volume setting (0..100) changed.
  void set_volume_listener(std::function<void(int)> listener) { volume_ = std::move(listener); }

  /// Copy of everything the display needs at `now_ms` (also advances the
  /// banner queue, which is driven by the point counter).
  Snapshot snapshot(uint64_t now_ms);

  void show_boot_screen(const std::string& text, uint32_t seconds, uint64_t now_ms);
  /// Bluetooth pairing window (from the admin core): the panel shows PAIR and
  /// the board name while it is open; 0 seconds closes it.
  void set_pairing(const std::string& board, uint32_t seconds_left, uint64_t now_ms);
  /// The tournament changed (from the admin core): the panel's pairing,
  /// result and final screens, and the game number on the scoreboard.
  void set_tournament(const tournament::Tournament& t, bool on_board);
  void set_device_status(const display::DeviceStatus& status);
  void set_wifi_state(display::WifiState state);
  /// Microphone open after the wake word / button (cyan status pixel pulse).
  void set_listening(bool listening);
  /// New SHTC3 reading (sensor task, bring-up). Drives show_climate and the
  /// overheat dimming; `valid` false = sensor failed (the last dimming stays:
  /// safer than full brightness in a box that may still be hot).
  void set_climate(const voice::ClimateReading& reading);

  bool match_over();
  /// True once anything but the demo task changed the match (admin page,
  /// Garmin, later voice): the demo stops for good.
  bool external_control() const { return external_control_.load(); }
  /// For other control paths that call call_tool() directly (voice, 4C).
  void mark_external_control() { external_control_.store(true); }

  // ---- admin::MatchBackend (called from the web admin task) ----
  std::string tool(const std::string& name, const std::string& args_json) override;
  std::string status_json() override;
  uint32_t revision() override { return revision_.load(); }
  std::string state_json() override;
  std::string summary_json() override;
  void display_state(std::string* screen, std::string* banner) override;
  std::string players_json() override;
  std::string player_add(const std::string& name, uint32_t* id) override;
  std::string player_rename(uint32_t id, const std::string& name) override;
  std::string player_remove(uint32_t id) override;
  bool players_load(const std::string& json) override;
  void set_commentary(const std::string& level) override;
  void set_brightness(int percent) override;
  void set_volume(int percent) override;
  void set_digit_look(const std::string& font, const std::string& style) override;
  int timeout_seconds_left() override;
  int break_seconds_left() override;
  int match_elapsed_s() override;
  std::string climate_json() override;
  /// The admin page's live board view (GET /api/v1/frame): the display task
  /// draws through a TeeCanvas on frame_tap().
  bool panel_frame(admin::PanelFrame* out) override;
  display::FrameTap& frame_tap() { return frame_tap_; }

 private:
  display::FrameTap frame_tap_;  // own lock: never taken together with mu_
  std::mutex mu_;
  MatchEngine engine_;
  voice::CommentaryPolicy policy_;
  voice::ToolDispatcher dispatcher_{engine_, &policy_};
  display::BannerDirector banners_;
  PlayerRegistry players_;
  bool demo_match_ = false;     // the match on the board started as a demo
  bool match_counted_ = false;  // the match on the board is in players_ (won)
  display::DeviceStatus device_;
  static constexpr uint64_t kAddressScreenMs = 15000;  // show_address tool
  std::string boot_text_;
  std::string pairing_board_;
  uint64_t pairing_until_ms_ = 0;
  tournament::Tournament tournament_;
  bool tournament_on_board_ = false;
  display::TournamentScreen tournament_screen_;
  /// Model with the tournament game number; updates tournament_screen_.
  /// Called with mu_ held.
  display::DisplayModel panel_model(uint64_t now_ms);
  uint64_t boot_start_ms_ = 0;
  uint64_t boot_until_ms_ = 0;
  /// call_tool's body, mu_ held. `notify`: pass r.json to the listener
  /// (after unlocking).
  voice::ToolResult run_tool_locked(const std::string& name, const std::string& args_json, uint64_t now_ms,
                                    bool real, bool* notify);
  voice::CommandSet commands_;
  std::unique_ptr<voice::CommandRouter> router_;
  ToolListener listener_;
  SpeechListener speech_;
  std::function<void(int)> volume_;
  std::function<std::string(const std::string&)> tournament_tool_;
  voice::ToolResult run_tournament_tool(const std::string& name);
  uint32_t whistles_ = 0;  // banners_.timeouts_over() already whistled
  int max_brightness_;
  int brightness_pct_ = 100;
  display::DigitLook digits_ = display::kBoardDigitLook;  // admin settings digit_font / digit_style
  bool user_error_ = false;
  voice::ClimateReading climate_;
  display::ThermalGovernor thermal_;
  std::atomic<bool> external_control_{false};
  std::atomic<uint32_t> revision_{0};  // MatchBackend::revision
};

}  // namespace beachref::fw
