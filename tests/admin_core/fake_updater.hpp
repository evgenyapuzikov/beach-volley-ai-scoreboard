// SPDX-License-Identifier: MIT
//
// Test helpers for firmware updates: an Updater that records what it got,
// and a builder for the first bytes of an ESP-IDF app image.
#pragma once

#include <cstdint>
#include <cstring>
#include <string>

#include "admin_core/firmware.hpp"

namespace beachref::admin::testing {

struct FakeUpdater : Updater {
  std::size_t max_size = 4096;
  std::string written;
  bool began = false, aborted = false, finished = false, restarts = false;
  bool fail_begin = false, fail_write = false, fail_finish = false, can_go_back = true;
  int went_back = 0;

  std::string info_json() override { return R"({"version":"1.0","running":"ota_0"})"; }
  std::size_t max_image_size() override { return max_size; }
  bool begin(std::size_t, std::string* error) override {
    if (fail_begin) {
      *error = "no spare slot";
      return false;
    }
    began = true;
    return true;
  }
  bool write(const uint8_t* data, std::size_t len, std::string* error) override {
    if (fail_write) {
      *error = "flash write failed";
      return false;
    }
    written.append(reinterpret_cast<const char*>(data), len);
    return true;
  }
  bool finish(std::string* error) override {
    if (fail_finish) {
      *error = "image checksum is wrong";
      return false;
    }
    finished = true;
    return true;
  }
  void abort() override { aborted = true; }
  bool go_back(std::string* error) override {
    if (!can_go_back) {
      *error = "no previous firmware";
      return false;
    }
    ++went_back;
    return true;
  }
  void restart_soon() override { restarts = true; }
};

/// An app image of `size` bytes (at least kAppImageHeaderBytes) with a valid
/// header and app description; the rest is a byte pattern.
inline std::string make_image(std::size_t size, const std::string& project = kFirmwareProject,
                              uint16_t chip = kChipIdEsp32S3, const std::string& version = "v1.2-3-gabc") {
  std::string img(size, '\0');
  for (std::size_t i = kAppImageHeaderBytes; i < size; ++i) img[i] = static_cast<char>(i * 7);
  img[0] = static_cast<char>(0xE9);
  img[1] = 4;  // segments
  img[12] = static_cast<char>(chip & 0xFF);
  img[13] = static_cast<char>(chip >> 8);
  const std::size_t d = 32;  // esp_app_desc_t
  const uint8_t magic[4] = {0x32, 0x54, 0xCD, 0xAB};
  std::memcpy(&img[d], magic, 4);
  std::memcpy(&img[d + 16], version.data(), version.size());
  std::memcpy(&img[d + 48], project.data(), project.size());
  std::memcpy(&img[d + 80], "12:34:56", 8);
  std::memcpy(&img[d + 96], "Dec  8 2026", 11);
  std::memcpy(&img[d + 112], "v6.1.1", 6);
  return img;
}

}  // namespace beachref::admin::testing
