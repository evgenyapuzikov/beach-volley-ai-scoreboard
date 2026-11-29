// SPDX-License-Identifier: MIT
//
// web_admin — the board's network side (ESP-IDF only): Wi-Fi manager with the
// open setup hotspot, captive-portal DNS, mDNS (beachref.local), SNTP, and the
// HTTP server that serves the embedded admin page and passes the REST API to
// admin_core. See docs/firmware.md ("Network").
#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include "admin_core/admin_core.hpp"

namespace beachref::web {

enum class LinkState { Connecting, Connected, Setup };

struct Deps {
  admin::MatchBackend* match = nullptr;
  /// Scroll a message on the panel (IP address, setup hotspot name).
  std::function<void(const std::string& text, uint32_t seconds)> show_text;
  /// Status pixel.
  std::function<void(LinkState state)> link_state;
};

/// Mounts storage, creates the admin core and starts Wi-Fi, DNS, mDNS, SNTP
/// and the HTTP server. NVS must be initialized. Returns false if a required
/// part failed (logged).
bool start(const Deps& deps);

/// Pass every tool result here (EngineHost tool listener), from any task:
/// finished matches go to history.
void on_tool_result(const std::string& result_json);

}  // namespace beachref::web
