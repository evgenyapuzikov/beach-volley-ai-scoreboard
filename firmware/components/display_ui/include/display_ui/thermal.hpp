// SPDX-License-Identifier: MIT
//
// Overheat protection for the sealed scoreboard box. The SHTC3 on the board
// reads the temperature inside the enclosure; above `dim_start_c` the panel
// is dimmed so the LEDs (rated to +65 °C) and the ESP32-S3 module with octal
// PSRAM (also about +65 °C) cool down. Dimming follows a rising temperature
// at once and recovers only after the box cooled by `hysteresis_c`, so the
// brightness doesn't flicker around a threshold.
//
//   temperature   <= dim_start_c   55 °C   100 %
//                    -> low_c      62 °C   linear down to low_scale (25 %)
//                    -> limit_c    65 °C   linear down to floor_scale (10 %)
//                 >= limit_c               floor_scale, overheated (red status pixel)
//
// Thresholds are board temperatures; re-tune after measuring at bring-up.
#pragma once

#include <cstdint>

namespace beachref::display {

struct ThermalLimits {
  double dim_start_c = 55.0;
  double low_c = 62.0;
  double limit_c = 65.0;
  double low_scale = 0.25;
  double floor_scale = 0.10;
  double hysteresis_c = 3.0;
};

class ThermalGovernor {
 public:
  ThermalGovernor() = default;
  explicit ThermalGovernor(const ThermalLimits& limits) : l_(limits) {}

  /// Feed every new sensor reading.
  void update(double temperature_c);
  /// Brightness factor 0..1 to multiply the chosen brightness with.
  double scale() const { return scale_; }
  /// At or above the limit (cleared once `hysteresis_c` below it).
  bool overheated() const { return overheated_; }
  /// The factor for a temperature, without hysteresis.
  double target(double temperature_c) const;

 private:
  ThermalLimits l_;
  double scale_ = 1.0;
  bool overheated_ = false;
};

/// Panel brightness level (0..255) from the admin setting (percent, 0..100),
/// the overheat factor and the board's maximum level (Kconfig). Never 0 when
/// the setting is above 0.
uint8_t effective_brightness(int setting_pct, double thermal_scale, int max_level);

}  // namespace beachref::display
