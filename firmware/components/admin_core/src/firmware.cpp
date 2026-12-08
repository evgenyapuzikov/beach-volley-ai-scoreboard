// SPDX-License-Identifier: MIT
#include "admin_core/firmware.hpp"

#include <algorithm>
#include <cstring>
#include <utility>

namespace beachref::admin {

namespace {

constexpr uint8_t kImageMagic = 0xE9;           // esp_image_header_t.magic
constexpr uint32_t kAppDescMagic = 0xABCD5432;  // esp_app_desc_t.magic_word
constexpr std::size_t kChipIdOffset = 12;       // esp_image_header_t.chip_id
constexpr std::size_t kAppDescOffset = 24 + 8;  // after image + segment header

uint32_t le32(const uint8_t* p) {
  return static_cast<uint32_t>(p[0]) | static_cast<uint32_t>(p[1]) << 8 | static_cast<uint32_t>(p[2]) << 16 |
         static_cast<uint32_t>(p[3]) << 24;
}

/// A fixed-size, NUL-padded text field; non-printable bytes make it invalid.
bool text_field(const uint8_t* p, std::size_t size, std::string* out) {
  std::size_t n = 0;
  while (n < size && p[n] != 0) ++n;
  for (std::size_t i = 0; i < n; ++i)
    if (p[i] < 0x20 || p[i] > 0x7E) return false;
  out->assign(reinterpret_cast<const char*>(p), n);
  return true;
}

}  // namespace

bool parse_app_image(const uint8_t* data, std::size_t len, AppImageInfo* out, std::string* error) {
  if (len < kAppImageHeaderBytes) {
    *error = "file too small for a firmware image";
    return false;
  }
  if (data[0] != kImageMagic) {
    *error = "not a firmware image (use beachref.bin from the build, not a merged or ELF file)";
    return false;
  }
  const uint8_t* desc = data + kAppDescOffset;
  if (le32(desc) != kAppDescMagic) {
    *error = "not an app image (no app description)";
    return false;
  }
  AppImageInfo info;
  info.chip_id = static_cast<uint16_t>(data[kChipIdOffset] | data[kChipIdOffset + 1] << 8);
  // esp_app_desc_t: magic, secure_version, reserv1[2], version[32],
  // project_name[32], time[16], date[16], idf_ver[32], ...
  if (!text_field(desc + 16, 32, &info.version) || !text_field(desc + 48, 32, &info.project) ||
      !text_field(desc + 80, 16, &info.time) || !text_field(desc + 96, 16, &info.date) ||
      !text_field(desc + 112, 32, &info.idf)) {
    *error = "damaged app description";
    return false;
  }
  *out = std::move(info);
  return true;
}

// ---- FirmwareUpload ------------------------------------------------------------------------

FirmwareUpload::~FirmwareUpload() { abort(); }

void FirmwareUpload::abort() {
  if (started_ && !finished_) updater_->abort();
  started_ = false;
}

FirmwareUpload::Result FirmwareUpload::fail(Result r, std::string why) {
  abort();
  failed_ = true;
  failure_ = r;
  error_ = std::move(why);
  return r;
}

FirmwareUpload::Result FirmwareUpload::begin(std::size_t size) {
  size_ = size;
  if (size < kAppImageHeaderBytes) return fail(Result::BadImage, "file too small for a firmware image");
  const std::size_t max = updater_->max_image_size();
  if (size > max)
    return fail(Result::TooLarge, "image is " + std::to_string(size) + " bytes, the slot holds " +
                                      std::to_string(max));
  return Result::Ok;
}

FirmwareUpload::Result FirmwareUpload::feed(const uint8_t* data, std::size_t len) {
  if (failed_) return failure_;
  if (len > size_ - received_) return fail(Result::BadImage, "more data than announced");
  received_ += len;
  if (!started_) {
    const std::size_t take = std::min(len, kAppImageHeaderBytes - head_.size());
    head_.append(reinterpret_cast<const char*>(data), take);
    data += take;
    len -= take;
    if (head_.size() < kAppImageHeaderBytes) return Result::Ok;
    const auto* h = reinterpret_cast<const uint8_t*>(head_.data());
    std::string why;
    if (!parse_app_image(h, head_.size(), &info_, &why)) return fail(Result::BadImage, why);
    if (info_.chip_id != kChipIdEsp32S3)
      return fail(Result::BadImage, "image is for another chip (id " + std::to_string(info_.chip_id) + "), not the ESP32-S3");
    if (info_.project != kFirmwareProject)
      return fail(Result::BadImage, "image is \"" + info_.project + "\", not BeachRef firmware");
    if (!updater_->begin(size_, &why)) return fail(Result::FlashError, why);
    started_ = true;
    if (!updater_->write(h, head_.size(), &why)) return fail(Result::FlashError, why);
    head_.clear();
    head_.shrink_to_fit();
  }
  std::string why;
  if (len > 0 && !updater_->write(data, len, &why)) return fail(Result::FlashError, why);
  return Result::Ok;
}

FirmwareUpload::Result FirmwareUpload::finish() {
  if (failed_) return failure_;
  if (received_ != size_ || !started_) return fail(Result::BadImage, "upload incomplete");
  std::string why;
  if (!updater_->finish(&why)) {
    finished_ = true;  // the updater dropped it itself
    return fail(Result::BadImage, why.empty() ? "image failed verification" : why);
  }
  finished_ = true;
  return Result::Ok;
}

int FirmwareUpload::http_status(Result r) {
  switch (r) {
    case Result::Ok: return 200;
    case Result::BadImage: return 400;
    case Result::TooLarge: return 413;
    default: return 500;
  }
}

}  // namespace beachref::admin
