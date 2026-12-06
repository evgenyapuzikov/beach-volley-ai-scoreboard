// SPDX-License-Identifier: MIT
//
// Hardware panel: LYSONLED P5 64x32, 1/8 scan, on the board's HUB75 port.
#include "sdkconfig.h"

#if !CONFIG_BEACHREF_TARGET_QEMU

#include "board_pins.hpp"
#include "hub75.h"
#include "hub75_canvas.hpp"
#include "panel.hpp"

namespace beachref::fw {

namespace {

Hub75Config panel_config() {
  Hub75Config config{};
  config.panel_width = kPanelWidth;
  config.panel_height = kPanelHeight;
#if CONFIG_BEACHREF_SCAN_1_8_32PX_INTERLEAVED
  config.scan_wiring = Hub75ScanWiring::SCAN_1_8_32PX_INTERLEAVED;
#elif CONFIG_BEACHREF_SCAN_STANDARD
  config.scan_wiring = Hub75ScanWiring::STANDARD_TWO_SCAN;
#else
  config.scan_wiring = Hub75ScanWiring::SCAN_1_8_32PX_FULL;
#endif
#if CONFIG_BEACHREF_SHIFT_FM6126A
  config.shift_driver = Hub75ShiftDriver::FM6126A;
#else
  config.shift_driver = Hub75ShiftDriver::GENERIC;
#endif
  config.double_buffer = true;
  config.pins.r1 = board::kHub75R1;
  config.pins.g1 = board::kHub75G1;
  config.pins.b1 = board::kHub75B1;
  config.pins.r2 = board::kHub75R2;
  config.pins.g2 = board::kHub75G2;
  config.pins.b2 = board::kHub75B2;
  config.pins.a = board::kHub75A;
  config.pins.b = board::kHub75B;
  config.pins.c = board::kHub75C;
  // 1/8 scan has 8 row addresses (0..7): only A..C change. D stays driven low
  // on purpose (not -1): many 1/8-scan panels tie HUB75 pin 12 (D) to GND, and
  // an unset pin would leave the board's buffer input floating, possibly
  // driving pin 12 high into that GND. STANDARD (1/16 scan) does toggle D.
  config.pins.d = board::kHub75D;
  config.pins.e = -1;  // pin 8 (E): only 64-row panels use it
  config.pins.lat = board::kHub75Lat;
  config.pins.oe = board::kHub75Oe;
  config.pins.clk = board::kHub75Clk;
  return config;
}

class Hub75Panel final : public Panel {
 public:
  Hub75Panel() : driver_(panel_config()), canvas_(driver_, kPanelWidth, kPanelHeight, /*double_buffer=*/true) {}
  bool begin() override { return driver_.begin(); }
  display::ICanvas& canvas() override { return canvas_; }
  void set_brightness(uint8_t level) override { driver_.set_brightness(level); }
  const char* name() const override { return "HUB75"; }

 private:
  Hub75Driver driver_;
  Hub75Canvas canvas_;
};

}  // namespace

Panel& board_panel() {
  static Hub75Panel panel;
  return panel;
}

}  // namespace beachref::fw

#endif  // !CONFIG_BEACHREF_TARGET_QEMU
