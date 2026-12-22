// SPDX-License-Identifier: MIT
//
// Simulator session: the real MatchEngine + display_ui renderer behind a
// line-based JSON protocol (one request object per line, one response object
// per line). Host-only tool code, not part of the firmware.
//
// Requests: {"cmd": "...", ...params, "now_ms"?: N}
//   LLM tools (prompts/tools.json), executed by voice::ToolDispatcher, either
//   directly — {"cmd":"add_point","team":"A"} — or as
//   {"cmd":"tool","name":"add_point","args":{"team":"A"}}:
//     start_match {..., team_a_color/team_b_color "#RRGGBB" (simulator extra)}
//     add_point {team, reason?} | undo_last_point | query_status | swap_sides
//     set_sides {left_team} | reset_match | show_text {text, seconds?}
//     change_settings {win_points?, side_switch_interval?, best_of_sets?, players_per_team?,
//                      first_server_team?} | start_timeout {team?, seconds?} | end_timeout
//     show_address (boot text for 15 s) | set_commentary {level} | show_climate
//     pair_watch {seconds?} (Bluetooth pairing window; the panel shows PAIR)
//   Bluetooth watch link without a radio (docs/watch_ble.md, tests):
//     ble {conn, write: "<hex>"} | {conn, read: "state"|"info"} | {conn, disconnect: true}
//                                   -> {"frame": "<20 bytes hex>"}
//   Tool responses carry status, a deterministic "announcement" and, for
//   add_point, "events" + "commentary" (see voice_core/tool_dispatcher.hpp).
//   Player registry (match_engine/player_registry.hpp):
//     players                       -> {"players": <registry JSON>}
//     player_add {name}             -> {"id": N}
//     player_rename {id, name} | player_remove {id}
//     players_load {json: "<registry JSON as a string>"}   (restore persisted)
//   Finished matches are recorded in the registry automatically.
//   set_device {wifi?: connected|connecting|disconnected, listening?, error?}
//   Local voice commands (prompts/commands.json, voice_core/local_commands.hpp):
//     set_commands {json: "<commands.json text>"}       load the phrase list (server.py does)
//     local_command {id, confidence?}  -> {"kind": executed|ask_confirm|cancelled|rejected|failed,
//                                          "command", "tool", "args", "clips": [...], "result"}
//   set_climate {temperature_c, humidity_pct} | {}   fake SHTC3 reading ({} = no sensor);
//                                 drives show_climate and the overheat dimming
//   boot {text?, seconds?}        show the boot marquee (seconds 0 = cancel)
//   Admin REST API (firmware/components/admin_core, the same code as the board):
//     http {method, target, headers?: [[name, value], ...], body?: "..."}
//       -> {"ok": true, "status": N, "content_type", "headers": [[..]], "body": "..."}
//     admin_config {personas: [...], watch_token?}  persona names offered by /api/v1/options;
//                                   watch/webhook token (secrets are memory-only here)
//   status | state | summary      engine JSON (query_status / full / post-match)
//   frame                         {width, height, screen, banner, rgb(base64), status,
//                                  brightness (0..1, applied to rgb), climate,
//                                  timeout: null | {team: "A"|"B"|null, seconds_left},
//                                  timeouts_over: countdowns run out so far (whistle)}
//   quit
// Responses: {"ok": true, ...} or {"ok": false, "error": "..."}.
// "now_ms" overrides the session clock (used by tests for determinism).
//
// The match in progress survives restarts: with a store (--state FILE) the
// start settings and every successful match-changing tool call (add_point,
// undo_last_point, swap_sides, set_sides, reset_match, change_settings,
// start_timeout) are saved under the
// key "match" and replayed through the engine on start, so score, rotation,
// sides, undo history and the match clock (wall time since the start) come
// back. Banners and commentary state are not restored.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include "admin_core/admin_core.hpp"
#include "display_ui/banner_director.hpp"
#include "display_ui/display_model.hpp"
#include "display_ui/renderer.hpp"
#include "display_ui/thermal.hpp"
#include "display_ui/tournament_screen.hpp"
#include "match_engine/match_engine.hpp"
#include "match_engine/player_registry.hpp"
#include "voice_core/commentary.hpp"
#include "voice_core/local_commands.hpp"
#include "voice_core/tool_dispatcher.hpp"

namespace beachref::sim {

/// Admin state kept in memory (default) ...
class MemoryStore : public admin::Store {
 public:
  bool get(const std::string& key, std::string* value) override;
  void set(const std::string& key, const std::string& value) override;

 protected:
  std::map<std::string, std::string> values_;
};

/// ... or in a JSON file, one member per key, rewritten atomically on every
/// change (simulator --state FILE). Secrets never go here.
class FileStore : public MemoryStore {
 public:
  explicit FileStore(std::string path);
  void set(const std::string& key, const std::string& value) override;

 private:
  std::string path_;
};

class Session : private admin::MatchBackend,
                private admin::SecretStore,
                private admin::Network,
                private admin::Clock,
                private admin::Random,
                private admin::Diagnostics {
 public:
  /// `store` holds the admin state; nullptr keeps it in memory.
  explicit Session(admin::Store* store = nullptr);
  Session(const Session&) = delete;  // dispatcher_ refers to engine_/policy_
  Session& operator=(const Session&) = delete;

  /// Handles one request line; returns one response (without newline).
  std::string handle(const std::string& line, uint64_t clock_ms);
  bool quit_requested() const { return quit_; }

  const MatchEngine& engine() const { return engine_; }
  const display::DeviceStatus& device() const { return device_; }
  const voice::CommentaryPolicy& commentary() const { return policy_; }
  const display::BannerDirector& banners() const { return banners_; }
  const PlayerRegistry& players() const { return players_; }

 private:
  std::string frame_response(uint64_t now_ms);
  /// Draws what the panel shows at `now_ms`; returns the screen name and sets
  /// `banner` to the banner label ("" if none).
  const char* render_panel(display::MemoryCanvas& canvas, uint64_t now_ms, std::string* banner);
  std::string ok_with_status() const;
  voice::ToolResult run_tool(const std::string& name, const json::JsonValue& args);
  std::string local_command(const json::JsonValue& req);
  std::string http(const json::JsonValue& req);
  void record_match(const std::string& name, const json::JsonValue& args);
  void save_match();
  void restore_match();

  // admin::MatchBackend
  std::string tool(const std::string& name, const std::string& args_json) override;
  std::string status_json() override { return engine_.status_json(); }
  bool keeps_match() override { return store_ != nullptr; }  // restore_match()
  std::string state_json() override { return engine_.to_json(); }
  std::string summary_json() override { return engine_.summary_json(); }
  void display_state(std::string* screen, std::string* banner) override;
  std::string players_json() override { return players_.to_json(); }
  std::string player_add(const std::string& name, uint32_t* id) override;
  std::string player_rename(uint32_t id, const std::string& name) override;
  std::string player_remove(uint32_t id) override;
  bool players_load(const std::string& json) override;
  void set_commentary(const std::string& level) override;
  void set_brightness(int percent) override {
    brightness_pct_ = percent;
    dispatcher_.set_brightness_percent(percent);  // change_brightness steps from it
  }
  void set_digit_look(const std::string& font, const std::string& style) override {
    display::parse_digit_font(font, &digits_.font);  // unknown names keep the current one
    display::parse_digit_style(style, &digits_.style);
  }
  std::string climate_json() override;
  int timeout_seconds_left() override {
    return banners_.timeout_running(now_ms_) && !banners_.break_running(now_ms_)
               ? static_cast<int>(banners_.timeout_seconds_left(now_ms_))
               : -1;
  }
  int break_seconds_left() override {
    return banners_.break_running(now_ms_) ? static_cast<int>(banners_.timeout_seconds_left(now_ms_)) : -1;
  }
  int match_elapsed_s() override {
    return static_cast<int>(display::match_clock_ms(display::make_display_model(engine_, device_), now_ms_) / 1000);
  }
  bool panel_frame(admin::PanelFrame* out) override;
  // admin::Diagnostics: the board's Debug section; the simulator logs to its terminal.
  std::string info_json() override;
  std::string log_text() override { return "Simulator: the log is in the terminal that runs server.py.\n"; }
  bool clear_crash() override { return false; }
  // admin::SecretStore (memory only in the simulator)
  bool get(const std::string& key, std::string* value) override;
  void set(const std::string& key, const std::string& value) override;
  void erase(const std::string& key) override { secrets_.erase(key); }
  // admin::Network (canned answers)
  admin::WifiStatus status(const std::vector<admin::SavedNetwork>& saved) override;
  std::vector<admin::ScanResult> scan() override;
  // admin::Clock / admin::Random
  uint64_t monotonic_ms() override { return now_ms_; }
  int64_t unix_seconds() override;
  /// The panel's model at `now_ms`, with the tournament game number, and the
  /// tournament screen brought up to date.
  display::DisplayModel panel_model(uint64_t now_ms);
  void fill(uint8_t* buf, std::size_t len) override;

  MatchEngine engine_;
  voice::CommentaryPolicy policy_;
  voice::ToolDispatcher dispatcher_{engine_, &policy_};
  display::BannerDirector banners_;
  display::TournamentScreen tournament_screen_;  // pairing / result / final (docs/tournament.md)
  PlayerRegistry players_;
  bool match_counted_ = false;  // the match on the board is in players_ (won)
  display::DeviceStatus device_;
  static constexpr uint64_t kAddressScreenMs = 15000;  // show_address tool
  std::string boot_text_ = "beachref.local 192.168.4.1";
  uint64_t boot_start_ms_ = 0;
  uint64_t boot_until_ms_ = 0;
  bool quit_ = false;
  uint64_t now_ms_ = 0;  // clock of the request being handled
  void sync_device_error() { device_.error = user_error_ || thermal_.overheated(); }
  double brightness() const { return brightness_pct_ / 100.0 * thermal_.scale(); }

  voice::ClimateReading climate_;
  voice::CommandSet commands_;
  std::unique_ptr<voice::CommandRouter> router_;  // after set_commands
  display::ThermalGovernor thermal_;
  int brightness_pct_ = 100;  // admin setting (day / sunset)
  display::DigitLook digits_ = display::kBoardDigitLook;  // admin settings digit_font / digit_style
  bool user_error_ = false;   // set_device error flag
  std::string last_frame_rgb_;  // panel_frame(): seq grows when the picture changes
  uint32_t frame_seq_ = 0;

  // Saved match (see above): replayed by restore_match().
  admin::Store* store_ = nullptr;
  std::string match_start_args_ = "{}";  // start_match arguments (JSON text)
  int64_t match_started_unix_ = 0;
  uint64_t match_start_ms_ = 0;
  std::vector<std::string> match_ops_;   // {"t", "tool", "args"} JSON texts
  uint64_t clock_offset_ms_ = 0;         // keeps the restored clock running

  MemoryStore memory_store_;
  std::map<std::string, std::string> secrets_;
  std::set<int> ble_conns_;                  // "ble" test command connections
  std::unique_ptr<admin::AdminCore> admin_;  // last: uses everything above
};

std::string base64_encode(const std::string& bytes);

}  // namespace beachref::sim
