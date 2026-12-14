// SPDX-License-Identifier: MIT
#include <cstdio>
#include <functional>
#include <memory>
#include <mutex>
#include <string>

#include "admin_core/crypto.hpp"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "esp_memory_utils.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "internal.hpp"
#include "nvs.h"
#include "psram_alloc/psram_alloc.hpp"

namespace beachref::web {

namespace {

constexpr const char* kAdminNs = "admin";
constexpr const char* kSecretsNs = "secrets";

/// Big values live in LittleFS: NVS strings are limited to ~4000 bytes (a
/// 4-player tournament of 8+ rounds is bigger).
bool is_file_key(const std::string& key) { return key == "history" || key == "players" || key == "tournament"; }

std::string file_path(const std::string& key) { return std::string(kStorageBase) + "/" + key + ".json"; }

/// NVS keys are at most 15 characters; longer ones ("wifi_pw:<ssid>") are
/// replaced by "h" + 14 hex digits of their SHA-256.
std::string nvs_key(const std::string& key) {
  if (key.size() <= 15) return key;
  return "h" + admin::crypto::to_hex(admin::crypto::sha256(key)).substr(0, 14);
}

bool nvs_read(const char* ns, const std::string& key, std::string* value) {
  nvs_handle_t h;
  if (nvs_open(ns, NVS_READONLY, &h) != ESP_OK) return false;  // namespace not created yet
  const std::string k = nvs_key(key);
  size_t len = 0;
  bool ok = nvs_get_str(h, k.c_str(), nullptr, &len) == ESP_OK && len > 0;
  if (ok) {
    std::string buf(len, '\0');
    ok = nvs_get_str(h, k.c_str(), buf.data(), &len) == ESP_OK;
    if (ok) {
      buf.resize(len - 1);  // drop the terminating NUL
      *value = std::move(buf);
    }
  }
  nvs_close(h);
  return ok;
}

void nvs_write(const char* ns, const std::string& key, const std::string* value) {
  nvs_handle_t h;
  esp_err_t err = nvs_open(ns, NVS_READWRITE, &h);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "nvs_open(%s): %s", ns, esp_err_to_name(err));
    return;
  }
  const std::string k = nvs_key(key);
  if (value) {
    err = nvs_set_str(h, k.c_str(), value->c_str());
  } else {
    err = nvs_erase_key(h, k.c_str());
    if (err == ESP_ERR_NVS_NOT_FOUND) err = ESP_OK;
  }
  if (err == ESP_OK) err = nvs_commit(h);
  if (err != ESP_OK) ESP_LOGE(kTag, "NVS %s/%s: %s", ns, k.c_str(), esp_err_to_name(err));
  nvs_close(h);
}

struct FileCloser {
  void operator()(FILE* f) const { std::fclose(f); }
};

/// Flash access (NVS, LittleFS) turns the flash cache off, and ESP-IDF
/// asserts if the calling task's stack is in PSRAM then. Tasks with PSRAM
/// stacks (the voice listener, the demo) reach the store through the admin
/// core, so their calls run on one worker task with an internal stack while
/// the caller waits. The worker is made once (at mount, while internal RAM
/// is plentiful) and kept: a task per call failed when internal RAM ran low
/// (during a cloud turn), dropping the write, and its freed stack waited for
/// the idle task, so a few writes in a row held several stacks at once.
std::mutex g_io_mu;  // one call at a time
const std::function<void()>* g_io_fn = nullptr;
SemaphoreHandle_t g_io_done = nullptr;
TaskHandle_t g_io_task = nullptr;

void io_task(void* /*arg*/) {
  mem::prefer_psram_for_this_task();  // values read from flash: C++ heap in PSRAM
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    (*g_io_fn)();
    xSemaphoreGive(g_io_done);
  }
}

/// Call with g_io_mu held.
bool start_io_worker_locked() {
  if (g_io_task) return true;
  if (!g_io_done) g_io_done = xSemaphoreCreateBinary();
  if (!g_io_done) return false;
  // Priority 5: as the voice listener's detect task, its busiest caller.
  return xTaskCreatePinnedToCore(io_task, "flash_io", 4096, nullptr, 5, &g_io_task, tskNO_AFFINITY) == pdPASS;
}

void start_io_worker() {
  std::lock_guard<std::mutex> lock(g_io_mu);
  if (!start_io_worker_locked()) ESP_LOGE(kTag, "flash worker: no internal memory for its task");
}

void with_internal_stack(const std::function<void()>& fn) {
  int probe = 0;
  if (!esp_ptr_external_ram(&probe)) {
    fn();
    return;
  }
  std::lock_guard<std::mutex> lock(g_io_mu);
  if (!start_io_worker_locked()) {
    ESP_LOGE(kTag, "flash access skipped: no internal memory for its task");
    return;
  }
  g_io_fn = &fn;
  xTaskNotifyGive(g_io_task);
  xSemaphoreTake(g_io_done, portMAX_DELAY);
  g_io_fn = nullptr;
}

}  // namespace

bool mount_storage() {
  start_io_worker();
  esp_vfs_littlefs_conf_t conf{};
  conf.base_path = kStorageBase;
  conf.partition_label = "storage";
  conf.format_if_mount_failed = true;  // first boot: empty partition
  const esp_err_t err = esp_vfs_littlefs_register(&conf);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "LittleFS mount failed (%s): history and players are not kept", esp_err_to_name(err));
    return false;
  }
  size_t total = 0, used = 0;
  esp_littlefs_info(conf.partition_label, &total, &used);
  ESP_LOGI(kTag, "LittleFS %s: %u KB used of %u KB", kStorageBase, static_cast<unsigned>(used / 1024),
           static_cast<unsigned>(total / 1024));
  return true;
}

namespace {

bool file_read(const std::string& key, std::string* value) {
  std::unique_ptr<FILE, FileCloser> f(std::fopen(file_path(key).c_str(), "rb"));
  if (!f) return false;
  std::string out;
  char buf[512];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f.get())) > 0) out.append(buf, n);
  *value = std::move(out);
  return true;
}

/// Writes a temporary file, then renames it: a power cut or a full partition
/// keeps the old version.
bool file_write(const std::string& key, const std::string& value) {
  const std::string path = file_path(key);
  const std::string tmp = path + ".tmp";
  FILE* f = std::fopen(tmp.c_str(), "wb");
  bool ok = f && std::fwrite(value.data(), 1, value.size(), f) == value.size();
  if (f && std::fclose(f) != 0) ok = false;  // the last block is written by fclose
  if (!ok) {
    ESP_LOGE(kTag, "cannot write %s", tmp.c_str());
    std::remove(tmp.c_str());
    return false;
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) {
    ESP_LOGE(kTag, "cannot replace %s", path.c_str());
    std::remove(tmp.c_str());  // no orphan .tmp; the old version stays
    return false;
  }
  return true;
}

}  // namespace

bool DeviceStore::get(const std::string& key, std::string* value) {
  bool ok = false;
  with_internal_stack([&] {
    if (!is_file_key(key)) {
      ok = nvs_read(kAdminNs, key, value);
      return;
    }
    if (!files_ok_) return;
    ok = file_read(key, value);
    // Before 4C step 6 the tournament was kept in NVS (too small for long ones).
    if (!ok && key == "tournament") ok = nvs_read(kAdminNs, key, value);
  });
  return ok;
}

void DeviceStore::set(const std::string& key, const std::string& value) {
  with_internal_stack([&] {
    if (!is_file_key(key)) {
      if (value.size() > 3900) ESP_LOGW(kTag, "setting %s is %u bytes (NVS string limit 4000)", key.c_str(),
                                        static_cast<unsigned>(value.size()));
      nvs_write(kAdminNs, key, &value);
      return;
    }
    if (!files_ok_) return;
    if (file_write(key, value) && key == "tournament") {
      std::string old;
      if (nvs_read(kAdminNs, key, &old)) nvs_write(kAdminNs, key, nullptr);  // the file replaces it
    }
  });
}

bool NvsSecretStore::get(const std::string& key, std::string* value) {
  bool ok = false;
  with_internal_stack([&] { ok = nvs_read(kSecretsNs, key, value); });
  return ok;
}

void NvsSecretStore::set(const std::string& key, const std::string& value) {
  with_internal_stack([&] { nvs_write(kSecretsNs, key, &value); });
}

void NvsSecretStore::erase(const std::string& key) {
  with_internal_stack([&] { nvs_write(kSecretsNs, key, nullptr); });
}

}  // namespace beachref::web
