// SPDX-License-Identifier: MIT
//
// Firmware updates over Wi-Fi (POST /api/v1/firmware, docs/rest_api.md):
// the checks on an uploaded app image and the upload's steps, as pure C++17.
// The flash side is the Updater port (device: esp_ota_*, web_admin/ota.cpp).
//
// An ESP-IDF app image starts with the image header (24 bytes), the first
// segment's header (8 bytes) and the app description (esp_app_desc_t, 256
// bytes: version, project name, build date, IDF version). The upload is
// checked on those first 288 bytes before anything is written to flash, so a
// wrong file (another project, another chip, not an app) never touches the
// spare slot. The image's own checksum and SHA-256 are verified by the
// device when the upload ends (esp_ota_end).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

namespace beachref::admin {

/// Where an app image is written: the slot that is not running.
/// Optional port; without it the firmware endpoints answer 404.
class Updater {
 public:
  virtual ~Updater() = default;
  /// JSON object for GET /api/v1/firmware (docs/rest_api.md): running
  /// version and slot, the other slot's firmware, max_size, can_go_back.
  virtual std::string info_json() = 0;
  /// Size of the spare slot in bytes (the largest image that fits).
  virtual std::size_t max_image_size() = 0;
  /// Starts writing an image of `size` bytes to the spare slot.
  virtual bool begin(std::size_t size, std::string* error) = 0;
  virtual bool write(const uint8_t* data, std::size_t len, std::string* error) = 0;
  /// Verifies the written image and makes it the one to boot next.
  virtual bool finish(std::string* error) = 0;
  /// Drops an unfinished image (the running firmware stays the boot choice).
  virtual void abort() = 0;
  /// Makes the other slot's firmware the one to boot next ("go back").
  virtual bool go_back(std::string* error) = 0;
  /// Restarts the board shortly, after the HTTP response has been sent.
  virtual void restart_soon() = 0;
};

/// What an app image says about itself.
struct AppImageInfo {
  std::string project;  // "beachref"
  std::string version;
  std::string date;  // build date and time, as the compiler wrote them
  std::string time;
  std::string idf;   // ESP-IDF version
  uint16_t chip_id = 0;
};

/// Bytes needed to check an image: image header, segment header, app description.
inline constexpr std::size_t kAppImageHeaderBytes = 24 + 8 + 256;
/// esp_chip_id_t of the ESP32-S3.
inline constexpr uint16_t kChipIdEsp32S3 = 9;
/// Our project name (firmware/CMakeLists.txt: project(beachref)).
inline constexpr const char* kFirmwareProject = "beachref";

/// Reads the image header and app description from the first
/// kAppImageHeaderBytes of an image. False with a reason a person can read
/// if it is not an ESP-IDF app image.
bool parse_app_image(const uint8_t* data, std::size_t len, AppImageInfo* out, std::string* error);

/// One upload: buffers the first bytes until the header can be checked
/// (ESP32-S3, project beachref), then starts the Updater and passes every
/// byte on. The destructor aborts an upload that did not finish.
class FirmwareUpload {
 public:
  enum class Result { Ok, BadImage, TooLarge, FlashError };

  explicit FirmwareUpload(Updater* updater) : updater_(updater) {}
  ~FirmwareUpload();
  FirmwareUpload(const FirmwareUpload&) = delete;
  FirmwareUpload& operator=(const FirmwareUpload&) = delete;

  /// `size`: the whole image (Content-Length).
  Result begin(std::size_t size);
  Result feed(const uint8_t* data, std::size_t len);
  /// All `size` bytes arrived: verify and select the new image.
  Result finish();
  /// Drops the upload (also done by the destructor if not finished).
  void abort();

  const std::string& error() const { return error_; }
  const AppImageInfo& info() const { return info_; }
  std::size_t received() const { return received_; }
  /// HTTP status for a result (200, 400, 413, 500).
  static int http_status(Result r);

 private:
  Result fail(Result r, std::string why);

  Updater* updater_;
  std::size_t size_ = 0;
  std::size_t received_ = 0;
  std::string head_;  // the first bytes, until checked
  bool started_ = false;   // updater_->begin() succeeded
  bool finished_ = false;
  bool failed_ = false;
  Result failure_ = Result::Ok;
  std::string error_;
  AppImageInfo info_;
};

}  // namespace beachref::admin
