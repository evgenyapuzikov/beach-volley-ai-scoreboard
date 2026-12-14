// SPDX-License-Identifier: MIT
//
// web_admin — the board's network side (ESP-IDF only): Wi-Fi manager with the
// open setup hotspot, captive-portal DNS, mDNS (beachref.local), SNTP, and the
// HTTP server that serves the embedded admin page and passes the REST API to
// admin_core. See docs/firmware.md ("Network").
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <mutex>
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
  /// Bluetooth pairing window changed (opened by the admin page or the
  /// pair_watch tool, closed by a point or the page): board name ("BR-4821")
  /// and seconds left (0 = closed). The panel shows the pairing screen.
  std::function<void(const std::string& board, uint32_t seconds_left)> pairing;
  /// The tournament changed (docs/tournament.md), also once at start: a copy
  /// for the panel, and whether its screens cover the scoreboard.
  std::function<void(const tournament::Tournament& t, bool on_board)> tournament;
  /// Audio check for the admin page's Debug section (admin::Diagnostics):
  /// whether the speaker and mics work, play a test sound, record a WAV.
  /// Empty: the board has no audio (QEMU).
  std::function<bool()> has_audio;
  std::function<bool(const std::string& sound)> play_test_sound;
  std::function<bool(int seconds, const std::string& sound, std::string* wav)> record_wav;
  /// Extra JSON object for GET /debug ("hardware"), e.g. the I2C scan; "null" if empty.
  std::function<std::string()> hardware_json;
};

/// Copies every log line into a 16 KB buffer in PSRAM for the admin page's
/// Debug section (the serial output is unchanged). Call first thing in
/// app_main so the boot log is kept too.
void start_log_capture();
/// Logs why the board restarted last time (crash, brownout, watchdog...) and
/// whether a crash dump is saved.
void log_boot_reason();

/// Mounts storage, creates the admin core and starts Wi-Fi, DNS, mDNS, SNTP
/// and the HTTP server. NVS must be initialized. Returns false if a required
/// part failed (logged). A new firmware (update over Wi-Fi) that cannot start
/// the network goes back to the previous one at once.
bool start(const Deps& deps);

/// After everything else has started (panel, Bluetooth): a new firmware goes
/// on its 60 s trial if the network and `others_ok` are fine, otherwise back
/// to the previous firmware. Once per boot; no effect on a confirmed one.
void start_firmware_trial(bool others_ok);

/// Held by the firmware updater around each of its flash accesses (admin
/// page, Settings -> Firmware update). The QEMU screen takes it while it
/// refreshes: QEMU faults on the screen device while the other core uses the
/// flash.
std::mutex& firmware_flash_lock();

/// Pass every tool result here (EngineHost tool listener), from any task:
/// finished matches go to history.
void on_tool_result(const std::string& result_json);

/// The tournament's own tools (next_game, tournament_status; tools.json
/// "handled_by": "tournament") -> AdminCore::tournament_tool, from any task
/// that holds no EngineHost lock (next_game starts the next match through it).
std::string tournament_tool(const std::string& name);

/// The AI referee settings (provider, model, key, persona, language) for the
/// voice service; false before start().
bool voice_config(admin::AdminCore::VoiceConfig* out);

/// The Bluetooth watch link (component ble_watch) -> AdminCore::ble_*, from
/// any task (docs/watch_ble.md). Before start(): no-ops / empty frames.
void ble_connected(int conn);
void ble_disconnected(int conn);
admin::AdminCore::BleFrame ble_write(int conn, const uint8_t* data, std::size_t len);
admin::AdminCore::BleFrame ble_state(int conn);
admin::AdminCore::BleFrame ble_info(int conn);
void ble_set_board_code(uint16_t code);
bool ble_pairing_open();

}  // namespace beachref::web
