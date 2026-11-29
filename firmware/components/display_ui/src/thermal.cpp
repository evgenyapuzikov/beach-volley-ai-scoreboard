// SPDX-License-Identifier: MIT
#include "display_ui/thermal.hpp"

#include <algorithm>
#include <cmath>

namespace beachref::display {

double ThermalGovernor::target(double t) const {
  if (t <= l_.dim_start_c) return 1.0;
  if (t < l_.low_c) {
    const double f = (t - l_.dim_start_c) / (l_.low_c - l_.dim_start_c);
    return 1.0 - f * (1.0 - l_.low_scale);
  }
  if (t < l_.limit_c) {
    const double f = (t - l_.low_c) / (l_.limit_c - l_.low_c);
    return l_.low_scale - f * (l_.low_scale - l_.floor_scale);
  }
  return l_.floor_scale;
}

void ThermalGovernor::update(double t) {
  if (std::isnan(t)) return;
  const double down = target(t);
  if (down < scale_) {
    scale_ = down;  // hotter: dim at once
  } else {
    const double up = target(t + l_.hysteresis_c);  // cooler: only after the hysteresis
    if (up > scale_) scale_ = up;
  }
  if (t >= l_.limit_c) {
    overheated_ = true;
  } else if (t < l_.limit_c - l_.hysteresis_c) {
    overheated_ = false;
  }
}

uint8_t effective_brightness(int setting_pct, double thermal_scale, int max_level) {
  if (setting_pct <= 0 || max_level <= 0) return 0;
  const double pct = std::min(setting_pct, 100) / 100.0;
  const double scale = std::clamp(thermal_scale, 0.0, 1.0);
  const long level = std::lround(std::min(max_level, 255) * pct * scale);
  return static_cast<uint8_t>(std::clamp(level, 1L, 255L));
}

}  // namespace beachref::display
