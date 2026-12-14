// SPDX-License-Identifier: MIT
//
// Firmware updates over Wi-Fi (docs/firmware.md, "Update over Wi-Fi"): the
// admin page uploads beachref.bin into the app slot that is not running
// (ota_0 / ota_1), the board restarts into it, and the new firmware has to
// prove itself: it is confirmed once it has run for a minute after starting
// the network, the panel and Bluetooth (start_firmware_trial ->
// confirm_firmware); if one of them fails, it goes back at once. A crash, a watchdog reset or a power cut before
// that makes the bootloader start the previous firmware again
// (CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE). The checks on the upload itself
// are admin_core's (FirmwareUpload, host-tested).
#include <mutex>
#include <string>

#include "esp_app_desc.h"
#include "esp_log.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "internal.hpp"
#include "match_engine/json_writer.hpp"

namespace beachref::web {

using json::JsonWriter;

namespace {

std::mutex g_flash_mu;  // firmware_flash_lock(): every flash access of the updater

constexpr uint64_t kConfirmAfterUs = 60ull * 1000 * 1000;
constexpr uint64_t kRestartAfterUs = 1500ull * 1000;  // the HTTP answer goes out first

const char* state_name(const esp_partition_t* p) {
  esp_ota_img_states_t st;
  if (esp_ota_get_state_partition(p, &st) != ESP_OK) return "usb";  // flashed over USB, no OTA record
  switch (st) {
    case ESP_OTA_IMG_NEW: return "new";
    case ESP_OTA_IMG_PENDING_VERIFY: return "pending_verify";
    case ESP_OTA_IMG_VALID: return "valid";
    case ESP_OTA_IMG_INVALID: return "invalid";
    case ESP_OTA_IMG_ABORTED: return "aborted";
    default: return "undefined";
  }
}

bool failed_state(const esp_partition_t* p) {
  esp_ota_img_states_t st;
  return esp_ota_get_state_partition(p, &st) == ESP_OK && (st == ESP_OTA_IMG_INVALID || st == ESP_OTA_IMG_ABORTED);
}

void write_app(JsonWriter& w, const esp_partition_t* p, const esp_app_desc_t& d) {
  w.begin_object().kv("slot", p->label).kv("version", d.version);
  w.kv("built", std::string(d.date) + " " + d.time).kv("state", state_name(p)).end_object();
}

std::string err_text(const char* what, esp_err_t err) { return std::string(what) + ": " + esp_err_to_name(err); }

void restart_now(void*) {
  ESP_LOGW(kTag, "restarting into the selected firmware");
  esp_restart();
}

void confirm_now(void*) {
  std::lock_guard<std::mutex> lock(g_flash_mu);  // writes otadata; an upload may be running
  if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
    ESP_LOGI(kTag, "new firmware confirmed: it stays after the next restart");
  } else {
    ESP_LOGE(kTag, "could not confirm the new firmware");
  }
}

esp_timer_handle_t g_restart_timer = nullptr;
esp_timer_handle_t g_confirm_timer = nullptr;

/// One timer per purpose, created on first use and reused (never leaked); a
/// timer that is already running stays as it is.
void start_timer(esp_timer_handle_t& timer, esp_timer_cb_t cb, const char* name, uint64_t after_us) {
  if (!timer) {
    esp_timer_create_args_t args{};
    args.callback = cb;
    args.name = name;
    if (esp_timer_create(&args, &timer) != ESP_OK) timer = nullptr;
  }
  if (timer && esp_timer_is_active(timer)) return;
  if (!timer || esp_timer_start_once(timer, after_us) != ESP_OK) {
    ESP_LOGE(kTag, "timer %s failed; running it now", name);
    cb(nullptr);
  }
}

}  // namespace

std::string EspUpdater::info_json() {
  std::lock_guard<std::mutex> lock(g_flash_mu);
  const esp_partition_t* running = esp_ota_get_running_partition();
  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
  JsonWriter w;
  w.begin_object().key("running");
  write_app(w, running, *esp_app_get_description());
  w.key("other");
  esp_app_desc_t d;
  if (other && esp_ota_get_partition_description(other, &d) == ESP_OK) {
    write_app(w, other, d);
  } else {
    w.null();
  }
  w.kv("can_go_back", other && esp_ota_get_partition_description(other, &d) == ESP_OK && !failed_state(other));
  w.kv("max_size", static_cast<uint64_t>(other ? other->size : 0));
  w.end_object();
  return std::move(w).str();
}

std::size_t EspUpdater::max_image_size() {
  std::lock_guard<std::mutex> lock(g_flash_mu);
  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
  return other ? other->size : 0;
}

bool EspUpdater::begin(std::size_t size, std::string* error) {
  std::lock_guard<std::mutex> lock(g_flash_mu);
  target_ = esp_ota_get_next_update_partition(nullptr);
  if (!target_) {
    *error = "no spare app slot (partition table without ota_0 / ota_1)";
    return false;
  }
  const esp_err_t err = esp_ota_begin(target_, OTA_WITH_SEQUENTIAL_WRITES, &handle_);
  if (err == ESP_ERR_OTA_ROLLBACK_INVALID_STATE) {
    *error = "the running firmware is still checking itself (1 minute after a restart); retry then";
    return false;
  }
  if (err != ESP_OK) {
    *error = err_text("cannot start the update", err);
    return false;
  }
  ESP_LOGI(kTag, "firmware upload: %u bytes into %s", static_cast<unsigned>(size), target_->label);
  if (show_text_) show_text_("UPDATE", 60);
  return true;
}

bool EspUpdater::write(const uint8_t* data, std::size_t len, std::string* error) {
  std::lock_guard<std::mutex> lock(g_flash_mu);
  const esp_err_t err = esp_ota_write(handle_, data, len);
  if (err != ESP_OK) *error = err_text("flash write failed", err);
  return err == ESP_OK;
}

bool EspUpdater::finish(std::string* error) {
  std::lock_guard<std::mutex> lock(g_flash_mu);
  esp_err_t err = esp_ota_end(handle_);  // checks the image's checksum and SHA-256; frees the handle
  handle_ = 0;
  if (err == ESP_ERR_OTA_VALIDATE_FAILED) {
    *error = "image failed verification (damaged upload?)";
  } else if (err != ESP_OK) {
    *error = err_text("cannot finish the update", err);
  } else if ((err = esp_ota_set_boot_partition(target_)) != ESP_OK) {
    *error = err_text("cannot select the new firmware", err);
  }
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "firmware upload failed: %s", error->c_str());
    if (show_text_) show_text_("UPDATE FAILED", 8);
    return false;
  }
  ESP_LOGI(kTag, "firmware upload complete; %s boots next", target_->label);
  return true;
}

void EspUpdater::abort() {
  std::lock_guard<std::mutex> lock(g_flash_mu);
  if (handle_) esp_ota_abort(handle_);
  handle_ = 0;
  ESP_LOGW(kTag, "firmware upload aborted; the running firmware stays");
  if (show_text_) show_text_("UPDATE FAILED", 8);
}

bool EspUpdater::go_back(std::string* error) {
  std::lock_guard<std::mutex> lock(g_flash_mu);
  const esp_partition_t* other = esp_ota_get_next_update_partition(nullptr);
  esp_app_desc_t d;
  if (!other || esp_ota_get_partition_description(other, &d) != ESP_OK) {
    *error = "no previous firmware on the board";
    return false;
  }
  if (failed_state(other)) {
    *error = "the other firmware failed its check earlier; upload a fixed one";
    return false;
  }
  const esp_err_t err = esp_ota_set_boot_partition(other);
  if (err != ESP_OK) {
    *error = err_text("cannot select the previous firmware", err);
    return false;
  }
  ESP_LOGW(kTag, "going back to %s (%s)", d.version, other->label);
  return true;
}

void EspUpdater::restart_soon() {
  if (show_text_) show_text_("RESTART", 10);
  start_timer(g_restart_timer, restart_now, "ota_restart", kRestartAfterUs);
}

std::mutex& firmware_flash_lock() { return g_flash_mu; }

void confirm_firmware(bool started_ok) {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t st;
  if (esp_ota_get_state_partition(running, &st) != ESP_OK || st != ESP_OTA_IMG_PENDING_VERIFY) {
    if (const esp_partition_t* bad = esp_ota_get_last_invalid_partition()) {
      esp_app_desc_t d;
      const bool known = esp_ota_get_partition_description(bad, &d) == ESP_OK;
      ESP_LOGW(kTag, "an update (%s in %s) failed its check; this is the previous firmware",
               known ? d.version : "?", bad->label);
    }
    return;
  }
  if (!started_ok) {
    ESP_LOGE(kTag, "new firmware could not start everything (network, panel, Bluetooth): going back to the previous one");
    esp_ota_mark_app_invalid_rollback_and_reboot();
    return;  // only if there is nothing to go back to
  }
  ESP_LOGW(kTag, "new firmware on trial: confirmed in 60 s unless the board restarts before");
  start_timer(g_confirm_timer, confirm_now, "ota_confirm", kConfirmAfterUs);
}

}  // namespace beachref::web
