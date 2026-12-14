// SPDX-License-Identifier: MIT
//
// LogRing — the last few KB of the board's log, for the admin page's Debug
// section (GET /api/v1/debug), so a closed box can still be diagnosed over
// Wi-Fi. The firmware feeds it every log line (esp_log_set_vprintf); the
// memory is the caller's (PSRAM on the board).
//
// Keeps whole lines: when full, the oldest lines go. ANSI colour codes and
// carriage returns are dropped (a code is complete within one append()).
// Thread-safe (a mutex: not for interrupts or before the scheduler runs).
//
// HARD RULE: pure C++17, no ESP-IDF / FreeRTOS headers.
#pragma once

#include <cstddef>
#include <mutex>
#include <string>

namespace beachref::admin {

class LogRing {
 public:
  /// `buffer` of `capacity` bytes must outlive the ring.
  LogRing(char* buffer, std::size_t capacity);
  LogRing(const LogRing&) = delete;
  LogRing& operator=(const LogRing&) = delete;

  void append(const char* text, std::size_t len);
  void append(const std::string& text) { append(text.data(), text.size()); }
  /// Complete lines, oldest first (a line still being written is included).
  std::string text() const;
  void clear();

 private:
  void put(char c);

  static constexpr std::size_t kMaxEscape = 16;  // longer: not a colour code, stop skipping

  mutable std::mutex mu_;
  char* buf_;
  std::size_t cap_;
  std::size_t head_ = 0;  // next write position
  std::size_t size_ = 0;  // bytes stored (<= cap_)
};

}  // namespace beachref::admin
