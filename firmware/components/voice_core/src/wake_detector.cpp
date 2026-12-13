// SPDX-License-Identifier: MIT
#include "voice_core/wake_detector.hpp"

#include <algorithm>

namespace beachref::voice {

int8_t wake_feature_to_int8(uint16_t frontend_value) {
  const int32_t v = (static_cast<int32_t>(frontend_value) * 256 + 333) / 666 - 128;
  return static_cast<int8_t>(std::clamp<int32_t>(v, -128, 127));
}

WakeDetector::WakeDetector(const WakeModelSettings& s) : s_(s) {
  s_.window = std::max(1, s_.window);
  s_.cooloff = std::max(0, s_.cooloff);
  recent_.assign(static_cast<std::size_t>(s_.window), 0);
}

void WakeDetector::reset() {
  std::fill(recent_.begin(), recent_.end(), uint8_t{0});
  next_ = 0;
  quiet_ = 0;
  peak_ = 0;
}

uint8_t WakeDetector::average() const {
  unsigned sum = 0;
  for (uint8_t p : recent_) sum += p;
  return static_cast<uint8_t>(sum / recent_.size());
}

uint8_t WakeDetector::take_peak() {
  const uint8_t p = peak_;
  peak_ = 0;
  return p;
}

bool WakeDetector::push(uint8_t probability) {
  recent_[next_] = probability;
  next_ = (next_ + 1) % recent_.size();
  // While cooling off the model may still answer audio from before (its
  // streaming state); that is not worth logging.
  if (quiet_ >= s_.cooloff) peak_ = std::max(peak_, probability);
  if (probability < s_.cutoff) {
    if (quiet_ < s_.cooloff) ++quiet_;
    return false;
  }
  if (quiet_ < s_.cooloff || average() < s_.cutoff) return false;
  reset();
  return true;
}

}  // namespace beachref::voice
