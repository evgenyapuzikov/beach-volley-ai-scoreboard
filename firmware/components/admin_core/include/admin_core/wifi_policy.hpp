// SPDX-License-Identifier: MIT
//
// WifiPolicy — the board's Wi-Fi decisions, without any Wi-Fi: which saved
// network to try next, when to open the open "BeachRef-Setup" hotspot, when
// to close it again. The device Wi-Fi manager (web_admin) feeds it events and
// executes the actions it returns; host tests drive it with a fake clock.
//
//   boot         try saved networks (priority order) for `connect_window_ms`;
//                none works (or none saved) -> start the setup hotspot
//   connected    hotspot (if on) closes after `ap_linger_ms`, so the phone that
//                just added the network still gets its answer
//   link lost    same as boot: retry, hotspot after the window
//   hotspot on   a full failed pass waits `ap_retry_ms` before the next one,
//                and no retries while a phone is on the hotspot (retries move
//                the radio channel and would drop it); a networks change from
//                the admin page tries at once
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "admin_core/admin_core.hpp"

namespace beachref::admin {

struct WifiAction {
  enum class Kind { Connect, Disconnect, StartAp, StopAp };
  Kind kind;
  std::string ssid;  // Connect only
};

class WifiPolicy {
 public:
  struct Timing {
    uint64_t connect_window_ms = 15000;   // CLAUDE.md: hotspot after 15 s
    uint64_t attempt_timeout_ms = 12000;  // one esp_wifi_connect without an answer
    uint64_t ap_retry_ms = 60000;         // between passes while the hotspot is on
    uint64_t ap_linger_ms = 10000;        // hotspot stays after connecting
  };
  enum class State { Idle, Connecting, Connected };

  WifiPolicy() = default;
  explicit WifiPolicy(Timing timing) : t_(timing) {}

  std::vector<WifiAction> start(const std::vector<SavedNetwork>& networks, uint64_t now_ms);
  std::vector<WifiAction> networks_changed(const std::vector<SavedNetwork>& networks, uint64_t now_ms);
  std::vector<WifiAction> connected(const std::string& ssid, uint64_t now_ms);
  /// The current attempt failed, or an established link dropped.
  std::vector<WifiAction> connect_failed(uint64_t now_ms);
  /// Call about once a second. `ap_clients`: phones on the hotspot.
  std::vector<WifiAction> tick(uint64_t now_ms, int ap_clients);

  State state() const { return state_; }
  bool ap_active() const { return ap_; }
  /// SSID being tried or connected ("" when idle).
  const std::string& ssid() const { return ssid_; }

 private:
  void begin_round(uint64_t now_ms, std::vector<WifiAction>* out);
  void attempt(uint64_t now_ms, std::vector<WifiAction>* out);
  void next_attempt(uint64_t now_ms, std::vector<WifiAction>* out);
  void ensure_ap(std::vector<WifiAction>* out);

  Timing t_;
  std::vector<SavedNetwork> nets_;
  State state_ = State::Idle;
  bool ap_ = false;
  std::string ssid_;
  std::size_t index_ = 0;
  uint64_t window_end_ms_ = 0;
  uint64_t attempt_start_ms_ = 0;
  uint64_t next_retry_ms_ = 0;
  uint64_t ap_stop_at_ms_ = 0;  // 0 = not scheduled
};

}  // namespace beachref::admin
