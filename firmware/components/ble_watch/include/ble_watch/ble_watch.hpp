// SPDX-License-Identifier: MIT
//
// ble_watch — the board's Bluetooth LE peripheral for the Garmin watch app
// (ESP-IDF + NimBLE, Phase 4C step 5). Protocol: docs/watch_ble.md.
//
//   advertising   name "BR-4821" + the service UUID; scan response:
//                 manufacturer data 0xFFFF + flags (bit 0 = pairing open)
//   GATT service  c4365b71-...: Intent (write), State (read, notify),
//                 Info (read); 20-byte frames
//   connections   up to kMaxConnections watches at a time
//
// The rules and the frames are admin_core's (AdminCore::ble_*, host-tested);
// this component only moves bytes between the radio and the Port.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>

namespace beachref::ble {

using Frame = std::array<uint8_t, 20>;

struct Port {
  std::function<void(int conn)> connected;
  std::function<void(int conn)> disconnected;
  /// An Intent write; returns that connection's State frame with the ack.
  std::function<Frame(int conn, const uint8_t* data, std::size_t len)> write;
  std::function<Frame(int conn)> state;
  /// Changes with the match (admin::MatchBackend::revision): State frames
  /// are rebuilt at once then, otherwise once a second. Optional.
  std::function<uint32_t()> revision;
  std::function<Frame(int conn)> info;
  /// The four-digit board code, set once from the Bluetooth address.
  std::function<void(uint16_t code)> set_board_code;
  std::function<bool()> pairing_open;
};

inline constexpr int kMaxConnections = 3;

/// Starts the controller, NimBLE and the notify task. False (logged) on
/// failure; the board then works without watches.
bool start(Port port);

}  // namespace beachref::ble
