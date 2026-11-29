// SPDX-License-Identifier: MIT
//
// The LED panel as the display task sees it. Two builds, one interface:
//   * hardware (default): esp-hub75 DMA driver, HUB75 1/8 scan (hub75_panel.cpp)
//   * CONFIG_BEACHREF_TARGET_QEMU: Espressif QEMU's virtual screen, each LED
//     drawn as a round dot (qemu_panel.cpp). QEMU emulates neither the LCD_CAM
//     peripheral nor HUB75, so this checks everything above the driver
//     (display task, EngineHost, brightness) but not panel timing or wiring.
#pragma once

#include <cstdint>

#include "display_ui/canvas.hpp"

namespace beachref::fw {

inline constexpr int kPanelWidth = 64;
inline constexpr int kPanelHeight = 32;

class Panel {
 public:
  virtual ~Panel() = default;
  /// Starts the output; false (logged) if it failed.
  virtual bool begin() = 0;
  virtual display::ICanvas& canvas() = 0;
  /// 0..255, as computed by display::effective_brightness().
  virtual void set_brightness(uint8_t level) = 0;
  virtual const char* name() const = 0;
};

/// The panel of this build.
Panel& board_panel();

}  // namespace beachref::fw
