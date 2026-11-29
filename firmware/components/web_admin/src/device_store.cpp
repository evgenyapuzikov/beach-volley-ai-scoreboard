// SPDX-License-Identifier: MIT
#include <cstdio>
#include <memory>
#include <string>

#include "admin_core/crypto.hpp"
#include "esp_littlefs.h"
#include "esp_log.h"
#include "internal.hpp"
#include "nvs.h"

namespace beachref::web {

namespace {

constexpr const char* kAdminNs = "admin";
constexpr const char* kSecretsNs = "secrets";

bool is_file_key(const std::string& key) { return key == "history" || key == "players"; }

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

}  // namespace

bool mount_storage() {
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

bool DeviceStore::get(const std::string& key, std::string* value) {
  if (!is_file_key(key)) return nvs_read(kAdminNs, key, value);
  if (!files_ok_) return false;
  std::unique_ptr<FILE, FileCloser> f(std::fopen(file_path(key).c_str(), "rb"));
  if (!f) return false;
  std::string out;
  char buf[512];
  size_t n;
  while ((n = std::fread(buf, 1, sizeof buf, f.get())) > 0) out.append(buf, n);
  *value = std::move(out);
  return true;
}

void DeviceStore::set(const std::string& key, const std::string& value) {
  if (!is_file_key(key)) {
    if (value.size() > 3900) ESP_LOGW(kTag, "setting %s is %u bytes (NVS string limit 4000)", key.c_str(),
                                      static_cast<unsigned>(value.size()));
    nvs_write(kAdminNs, key, &value);
    return;
  }
  if (!files_ok_) return;
  // Write a temporary file, then rename: a power cut keeps the old version.
  const std::string path = file_path(key);
  const std::string tmp = path + ".tmp";
  {
    std::unique_ptr<FILE, FileCloser> f(std::fopen(tmp.c_str(), "wb"));
    if (!f || std::fwrite(value.data(), 1, value.size(), f.get()) != value.size()) {
      ESP_LOGE(kTag, "cannot write %s", tmp.c_str());
      return;
    }
  }
  if (std::rename(tmp.c_str(), path.c_str()) != 0) ESP_LOGE(kTag, "cannot replace %s", path.c_str());
}

bool NvsSecretStore::get(const std::string& key, std::string* value) { return nvs_read(kSecretsNs, key, value); }

void NvsSecretStore::set(const std::string& key, const std::string& value) { nvs_write(kSecretsNs, key, &value); }

void NvsSecretStore::erase(const std::string& key) { nvs_write(kSecretsNs, key, nullptr); }

}  // namespace beachref::web
