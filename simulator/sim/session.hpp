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
//   Tool responses carry status, a deterministic "announcement" and, for
//   add_point, "events" + "commentary" (see voice_core/tool_dispatcher.hpp).
//   set_commentary {level: silent|helpful|trash_talk}
//   Player registry (match_engine/player_registry.hpp):
//     players                       -> {"players": <registry JSON>}
//     player_add {name}             -> {"id": N}
//     player_rename {id, name} | player_remove {id}
//     players_load {json: "<registry JSON as a string>"}   (restore persisted)
//   Finished matches are recorded in the registry automatically.
//   set_device {wifi?: connected|connecting|disconnected, listening?, error?}
//   boot {text?, seconds?}        show the boot marquee (seconds 0 = cancel)
//   status | state | summary      engine JSON (query_status / full / post-match)
//   frame                         {width, height, screen, banner, rgb(base64), status}
//   quit
// Responses: {"ok": true, ...} or {"ok": false, "error": "..."}.
// "now_ms" overrides the session clock (used by tests for determinism).
#pragma once

#include <cstdint>
#include <string>

#include "display_ui/banner_director.hpp"
#include "display_ui/display_model.hpp"
#include "match_engine/match_engine.hpp"
#include "match_engine/player_registry.hpp"
#include "voice_core/commentary.hpp"
#include "voice_core/tool_dispatcher.hpp"

namespace beachref::sim {

class Session {
 public:
  Session();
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
  std::string ok_with_status() const;

  MatchEngine engine_;
  voice::CommentaryPolicy policy_;
  voice::ToolDispatcher dispatcher_{engine_, &policy_};
  display::BannerDirector banners_;
  PlayerRegistry players_;
  display::DeviceStatus device_;
  std::string boot_text_ = "beachref.local 192.168.4.1";
  uint64_t boot_start_ms_ = 0;
  uint64_t boot_until_ms_ = 0;
  bool quit_ = false;
};

std::string base64_encode(const std::string& bytes);

}  // namespace beachref::sim
