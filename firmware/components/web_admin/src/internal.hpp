// SPDX-License-Identifier: MIT
//
// web_admin internals: the device implementations of admin_core's ports and
// the server pieces. Not part of the component's public API.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

#include "admin_core/admin_core.hpp"
#include "admin_core/watch_ble.hpp"
#include "admin_core/wifi_policy.hpp"
#include "esp_netif.h"
#include "esp_ota_ops.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "web_admin/web_admin.hpp"

namespace beachref::web {

inline constexpr const char* kTag = "web_admin";
inline constexpr const char* kStorageBase = "/storage";
/// Setup hotspot address. Not 192.168.4.1 (the esp_netif default): Android
/// treats a connectivity check that resolves to a private address as "no
/// internet" and never shows the sign-in page; 4.3.2.1 (as WLED uses) is
/// public-looking, so the check reaches our redirect.
inline constexpr uint8_t kSetupIp[4] = {4, 3, 2, 1};
inline constexpr const char* kSetupIpText = "4.3.2.1";
inline constexpr const char* kSetupUrl = "http://4.3.2.1/";
inline constexpr const char* kSetupNetText = "4.3.2.";  // clients' prefix (/24)

uint64_t now_ms();

// ---- storage (device_store.cpp) ----

/// Settings, PIN hash, Wi-Fi list, Garmin mapping in NVS (namespace "admin");
/// history and players as files on the LittleFS "storage" partition, which
/// has room for them (NVS is 24 KB).
class DeviceStore : public admin::Store {
 public:
  explicit DeviceStore(bool files_ok) : files_ok_(files_ok) {}
  bool get(const std::string& key, std::string* value) override;
  void set(const std::string& key, const std::string& value) override;

 private:
  bool files_ok_;
};

/// LLM key and Wi-Fi passwords in NVS (namespace "secrets"). Plain NVS until
/// hardware bring-up; then encrypted NVS (docs/firmware.md, known exception).
class NvsSecretStore : public admin::SecretStore {
 public:
  bool get(const std::string& key, std::string* value) override;
  void set(const std::string& key, const std::string& value) override;
  void erase(const std::string& key) override;
};

bool mount_storage();

// ---- clock / random (platform_ports.cpp) ----

class EspClock : public admin::Clock {
 public:
  uint64_t monotonic_ms() override { return now_ms(); }
  int64_t unix_seconds() override;  // 0 until SNTP set the time
};

class EspRandom : public admin::Random {
 public:
  void fill(uint8_t* buf, std::size_t len) override;
};

/// Runs `fn` (seconds of blocking hardware I/O: a recording, a Wi-Fi scan)
/// with the admin lock released when the calling task holds it for an API
/// request, so the watches and voice commands are not held up meanwhile. The
/// request's code only uses its own data around these calls.
void run_without_admin_lock(const std::function<void()>& fn);

// ---- diagnostics (diagnostics.cpp) ----

/// GET /api/v1/debug: version, uptime, last restart, memory, crash summary,
/// and the log lines captured by start_log_capture().
class EspDiagnostics : public admin::Diagnostics {
 public:
  explicit EspDiagnostics(const Deps& deps) : deps_(deps) {}
  std::string info_json() override;
  std::string log_text() override;
  bool clear_crash() override;
  bool has_audio() override { return deps_.has_audio && deps_.has_audio(); }
  bool play_test_sound(const std::string& name) override {
    bool ok = false;
    if (deps_.play_test_sound) run_without_admin_lock([&] { ok = deps_.play_test_sound(name); });
    return ok;
  }
  bool record_wav(int seconds, const std::string& sound, std::string* wav) override {
    bool ok = false;
    if (deps_.record_wav) run_without_admin_lock([&] { ok = deps_.record_wav(seconds, sound, wav); });
    return ok;
  }

 private:
  Deps deps_;
};

// ---- firmware updates (ota.cpp) ----

/// Writes uploaded firmware into the app slot that is not running
/// (esp_ota_*). Used from the HTTP server task only.
class EspUpdater : public admin::Updater {
 public:
  using ShowText = std::function<void(const std::string& text, uint32_t seconds)>;
  explicit EspUpdater(ShowText show_text) : show_text_(std::move(show_text)) {}
  std::string info_json() override;
  std::size_t max_image_size() override;
  bool begin(std::size_t size, std::string* error) override;
  bool write(const uint8_t* data, std::size_t len, std::string* error) override;
  bool finish(std::string* error) override;
  void abort() override;
  bool go_back(std::string* error) override;
  void restart_soon() override;

 private:
  ShowText show_text_;
  const esp_partition_t* target_ = nullptr;
  esp_ota_handle_t handle_ = 0;
};

/// After an update the new firmware is on trial: confirmed 60 s after a
/// good start (`started_ok`: network and HTTP server up), or rolled back at
/// once if the start failed. Does nothing for confirmed firmware.
void confirm_firmware(bool started_ok);

// ---- admin core behind one lock (web_admin.cpp) ----

class AdminService {
 public:
  using PairingListener = std::function<void(const std::string& board, uint32_t seconds_left)>;

  AdminService(const admin::Ports& ports, admin::AdminOptions options) : core_(ports, std::move(options)) {}
  using TournamentListener = std::function<void(const tournament::Tournament& t, bool on_board)>;
  void set_pairing_listener(PairingListener listener) { pairing_listener_ = std::move(listener); }
  void set_tournament_listener(TournamentListener listener) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    tournament_listener_ = std::move(listener);
    tournament_reported_ = false;
    report_tournament();
  }
  admin::HttpResponse handle(const admin::HttpRequest& req) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    request_task_ = xTaskGetCurrentTaskHandle();
    admin::HttpResponse r = core_.handle(req);
    request_task_ = nullptr;
    report_pairing();
    report_tournament();
    return r;
  }
  // Bluetooth watch link (component ble_watch, through web::ble_*).
  void ble_connected(int conn) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    core_.ble_connected(conn);
  }
  void ble_disconnected(int conn) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    core_.ble_disconnected(conn);
  }
  admin::AdminCore::BleFrame ble_write(int conn, const uint8_t* data, std::size_t len) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    const admin::AdminCore::BleFrame f = core_.ble_write(conn, data, len);
    report_pairing();  // a PAIR may close the window
    report_tournament();
    return f;
  }
  admin::AdminCore::BleFrame ble_state(int conn) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    report_pairing();  // the window runs out by itself: the panel learns it here too
    return core_.ble_state(conn);
  }
  admin::AdminCore::BleFrame ble_info(int conn) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    return core_.ble_info(conn);
  }
  void set_board_code(uint16_t code) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    core_.set_board_code(code);
  }
  bool pairing_open() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    return core_.pairing_seconds_left() > 0;
  }
  admin::AdminCore::VoiceConfig voice_config() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    return core_.voice_config();
  }
  std::string tournament_tool(const std::string& name) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    std::string r = core_.tournament_tool(name);
    report_tournament();
    return r;
  }
  void on_tool_result(const std::string& json) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    core_.on_tool_result(json);
    report_pairing();
    report_tournament();
  }
  /// The streamed firmware upload (http_server.cpp): the checks and the
  /// answer under the lock, the upload itself outside it.
  bool firmware_upload_allowed(const admin::HttpRequest& head, admin::HttpResponse* refusal) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    return core_.firmware_upload_allowed(head, refusal);
  }
  admin::HttpResponse firmware_result(const admin::FirmwareUpload& upload, admin::FirmwareUpload::Result r) {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    return core_.firmware_result(upload, r);
  }
  std::vector<admin::SavedNetwork> saved_networks() {
    std::lock_guard<std::recursive_mutex> lock(mu_);
    return core_.saved_networks();
  }

  /// See run_without_admin_lock(): only the request's own task, which holds
  /// the lock once (handle()), lets it go.
  void run_unlocked(const std::function<void()>& fn) {
    if (request_task_ != xTaskGetCurrentTaskHandle()) {
      fn();
      return;
    }
    request_task_ = nullptr;
    mu_.unlock();
    fn();
    mu_.lock();
    request_task_ = xTaskGetCurrentTaskHandle();
  }

 private:
  /// Tells the panel when the pairing window opened or closed (it counts
  /// down by itself). Called with mu_ held; the listener takes the host's
  /// lock, the same order as every other admin -> host call.
  void report_pairing() {
    if (!pairing_listener_) return;
    const uint32_t left = core_.pairing_seconds_left();
    if (left > 0) {  // (re)opened or still open: refreshes the panel's deadline
      pairing_listener_(admin::ble::board_name(core_.board_code()), left);
      pairing_reported_ = true;
    } else if (pairing_reported_) {  // closed early (a point, the admin page)
      pairing_listener_(admin::ble::board_name(core_.board_code()), 0);
      pairing_reported_ = false;
    }
  }

  /// Gives the panel a copy of the tournament when it changed (same lock
  /// order as report_pairing).
  void report_tournament() {
    if (!tournament_listener_) return;
    if (tournament_reported_ && core_.tournament_revision() == tournament_revision_) return;
    tournament_revision_ = core_.tournament_revision();
    tournament_reported_ = true;
    tournament_listener_(core_.tournament(), core_.tournament_on_board());
  }

  // Recursive: a tool run by the API re-enters through on_tool_result.
  std::recursive_mutex mu_;
  std::atomic<TaskHandle_t> request_task_{nullptr};  // the task inside handle() (holds mu_ once)
  admin::AdminCore core_;
  PairingListener pairing_listener_;
  bool pairing_reported_ = false;
  TournamentListener tournament_listener_;
  bool tournament_reported_ = false;
  uint32_t tournament_revision_ = 0;
};

// ---- network link ----

/// The board's network link: Wi-Fi with the setup hotspot on the board
/// (wifi_manager.cpp), QEMU's emulated Ethernet in the QEMU build
/// (qemu_ethernet.cpp). Both are admin_core's Network port.
class Link : public admin::Network {
 public:
  virtual bool start(const std::vector<admin::SavedNetwork>& saved) = 0;
  /// The open setup hotspot is up (captive-portal redirects).
  virtual bool ap_active() { return false; }
};

// ---- Wi-Fi (wifi_manager.cpp, board build) ----

class WifiManager : public Link {
 public:
  enum class Ev : uint8_t { Start, GotIp, Disconnected, NetworksChanged, ScanDone };
  struct Event {
    Ev type;
    uint16_t reason;  // Disconnected: wifi_err_reason_t
    char text[20];    // GotIp: dotted IPv4
  };

  WifiManager(admin::SecretStore* secrets, const Deps& deps) : secrets_(secrets), deps_(deps) {}
  bool start(const std::vector<admin::SavedNetwork>& saved) override;

  admin::WifiStatus status(const std::vector<admin::SavedNetwork>& saved) override;
  std::vector<admin::ScanResult> scan() override;
  bool scanning() override;
  void networks_changed(const std::vector<admin::SavedNetwork>& saved) override;

  bool ap_active() override;
  /// The hotspot address, as the four bytes of the IPv4 address.
  void ap_address(uint8_t out[4]);

  void post(const Event& e);  // from the ESP event loop

 private:
  static void task_entry(void* self);
  void task();
  void handle(const Event& e);
  void execute(const std::vector<admin::WifiAction>& actions);
  void connect(const std::string& ssid);
  void set_ap(bool on);
  void collect_scan();

  admin::SecretStore* secrets_;
  Deps deps_;
  admin::WifiPolicy policy_;  // manager task only
  QueueHandle_t queue_ = nullptr;
  esp_netif_t* sta_netif_ = nullptr;
  esp_netif_t* ap_netif_ = nullptr;
  std::mutex radio_mu_;  // serializes esp_wifi calls (manager task vs scan start)
  std::atomic<bool> own_disconnect_{false};  // our esp_wifi_disconnect(), not the network's
  std::mutex mu_;        // guards the members below
  std::vector<admin::SavedNetwork> pending_;
  admin::WifiStatus status_;
  bool ap_ = false;
  bool connected_ = false;
  bool sntp_started_ = false;
  std::vector<admin::ScanResult> scan_results_;  // last finished scan
  bool scan_running_ = false;
  uint64_t scan_started_ms_ = 0;
  uint64_t scan_done_ms_ = 0;
};

// ---- QEMU Ethernet (qemu_ethernet.cpp, CONFIG_BEACHREF_TARGET_QEMU) ----

class QemuEthernet : public Link {
 public:
  explicit QemuEthernet(const Deps& deps) : deps_(deps) {}
  bool start(const std::vector<admin::SavedNetwork>& saved) override;
  admin::WifiStatus status(const std::vector<admin::SavedNetwork>& saved) override;
  std::vector<admin::ScanResult> scan() override { return {}; }  // no radio
  void on_got_ip(const char* ip);  // ESP event loop

 private:
  Deps deps_;
  std::mutex mu_;
  admin::WifiStatus status_;
  bool sntp_started_ = false;
};

// ---- captive DNS (dns_server.cpp, board build) ----

bool start_dns_server(WifiManager* wifi);

// ---- HTTP (http_server.cpp) ----

bool start_http_server(AdminService* admin, admin::MatchBackend* match, Link* link, admin::Updater* updater);

}  // namespace beachref::web
