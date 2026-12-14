// SPDX-License-Identifier: MIT
#include "admin_core/log_ring.hpp"

namespace beachref::admin {

LogRing::LogRing(char* buffer, std::size_t capacity) : buf_(buffer), cap_(buffer ? capacity : 0) {}

void LogRing::put(char c) {
  buf_[head_] = c;
  head_ = (head_ + 1) % cap_;
  if (size_ < cap_) ++size_;
}

void LogRing::append(const char* text, std::size_t len) {
  if (cap_ == 0 || !text) return;
  std::lock_guard<std::mutex> lock(mu_);
  // A colour code never spans two calls; one cut off at the end of a
  // shortened line must not swallow the next line.
  bool in_escape = false;
  std::size_t escape_len = 0;
  for (std::size_t i = 0; i < len; ++i) {
    const char c = text[i];
    if (in_escape) {  // ESC [ ... final letter (colour codes)
      if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || ++escape_len > kMaxEscape) in_escape = false;
      continue;
    }
    if (c == '\x1b') {
      in_escape = true;
      escape_len = 0;
      continue;
    }
    if (c == '\r' || c == '\0') continue;
    put(c);
  }
}

std::string LogRing::text() const {
  std::lock_guard<std::mutex> lock(mu_);
  std::string out;
  if (size_ == 0) return out;
  out.reserve(size_);
  const std::size_t start = (head_ + cap_ - size_) % cap_;
  for (std::size_t i = 0; i < size_; ++i) out += buf_[(start + i) % cap_];
  if (size_ == cap_) {
    // Wrapped: the first line is probably cut; start at the next whole one.
    const std::size_t nl = out.find('\n');
    out.erase(0, nl == std::string::npos ? out.size() : nl + 1);
  }
  return out;
}

void LogRing::clear() {
  std::lock_guard<std::mutex> lock(mu_);
  head_ = 0;
  size_ = 0;
}

}  // namespace beachref::admin
