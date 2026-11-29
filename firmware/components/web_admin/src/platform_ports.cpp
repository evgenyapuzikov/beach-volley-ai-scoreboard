// SPDX-License-Identifier: MIT
#include <ctime>

#include "esp_random.h"
#include "esp_timer.h"
#include "internal.hpp"

namespace beachref::web {

uint64_t now_ms() { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }

int64_t EspClock::unix_seconds() {
  const std::time_t t = std::time(nullptr);
  // Before SNTP (or the RTC chip, bring-up) the clock starts at 1970.
  constexpr std::time_t kYear2025 = 1735689600;
  return t >= kYear2025 ? static_cast<int64_t>(t) : 0;
}

void EspRandom::fill(uint8_t* buf, std::size_t len) {
  // Hardware RNG; true random while the Wi-Fi/BT radio is on (it always is
  // when the admin API is reachable).
  esp_fill_random(buf, len);
}

}  // namespace beachref::web
