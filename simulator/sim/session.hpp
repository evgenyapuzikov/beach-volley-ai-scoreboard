// SPDX-License-Identifier: MIT
//
// Simulator session: the real MatchEngine + display_ui renderer behind a
// line-based JSON protocol (one request object per line, one response object
// per line). Host-only tool code, not part of the firmware.
//
// Requests: {"cmd": "...", ...params, "now_ms"?: N}
//   start_match {win_points, best_of_sets, deciding_set_points, point_cap,
//                deciding_set_point_cap, win_by_two, side_switch_interval,
//                technical_timeout_enabled, technical_timeout_at,
//                team_a_name, team_a_players[], team_a_color "#RRGGBB",
//                team_b_name, team_b_players[], team_b_color, first_server_team}
//   add_point {team: "A"|"B", reason?: normal|ace|block|out|net}
//   undo_last_point | swap_sides | set_sides {left_team} | reset_match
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

namespace beachref::sim {

class Session {
 public:
  Session();

  /// Handles one request line; returns one response (without newline).
  std::string handle(const std::string& line, uint64_t clock_ms);
  bool quit_requested() const { return quit_; }

  const MatchEngine& engine() const { return engine_; }
  const display::DeviceStatus& device() const { return device_; }

 private:
  std::string frame_response(uint64_t now_ms);
  std::string ok_with_status() const;

  MatchEngine engine_;
  display::BannerDirector banners_;
  display::DeviceStatus device_;
  std::string boot_text_ = "beachref.local 192.168.4.1";
  uint64_t boot_start_ms_ = 0;
  uint64_t boot_until_ms_ = 0;
  bool quit_ = false;
};

std::string base64_encode(const std::string& bytes);

}  // namespace beachref::sim
