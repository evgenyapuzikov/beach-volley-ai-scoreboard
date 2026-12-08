// SPDX-License-Identifier: MIT
//
// QEMU panel: the 64x32 frame drawn on Espressif QEMU's virtual screen
// (espressif/esp_lcd_qemu_rgb), 10x10 screen pixels per LED with a round dot,
// like the 5 mm P5 module seen up close. Brightness scales the colours (the
// real panel dims by PWM). Only built with CONFIG_BEACHREF_TARGET_QEMU.
#include "sdkconfig.h"

#if CONFIG_BEACHREF_TARGET_QEMU

#include <algorithm>
#include <array>
#include <cstring>
#include <mutex>

#include "esp_lcd_panel_ops.h"
#include "esp_lcd_qemu_rgb.h"
#include "esp_log.h"
#include "panel.hpp"
#include "web_admin/web_admin.hpp"

namespace beachref::fw {

namespace {

constexpr const char* kTag = "qemu_panel";
constexpr int kCell = 10;  // screen pixels per LED
constexpr int kScreenW = kPanelWidth * kCell;
constexpr int kScreenH = kPanelHeight * kCell;

/// Pixels of one LED cell that belong to the round dot (diameter ~8 px).
constexpr std::array<std::array<bool, kCell>, kCell> dot_mask() {
  std::array<std::array<bool, kCell>, kCell> m{};
  for (int y = 0; y < kCell; ++y)
    for (int x = 0; x < kCell; ++x) {
      const int dx = 2 * x - (kCell - 1), dy = 2 * y - (kCell - 1);  // doubled offsets from the centre
      m[static_cast<size_t>(y)][static_cast<size_t>(x)] = dx * dx + dy * dy <= 64;  // radius 4 px
    }
  return m;
}
constexpr auto kDot = dot_mask();

class QemuCanvas final : public display::ICanvas {
 public:
  int width() const override { return kPanelWidth; }
  int height() const override { return kPanelHeight; }
  void set_pixel(int x, int y, display::Rgb c) override {
    if (x < 0 || y < 0 || x >= kPanelWidth || y >= kPanelHeight) return;
    leds_[static_cast<size_t>(y * kPanelWidth + x)] = c;
  }
  void clear(display::Rgb c = display::kBlack) override { leds_.fill(c); }
  void present() override;

  esp_lcd_panel_handle_t panel = nullptr;
  uint32_t* fb = nullptr;      // kScreenW x kScreenH, 0xAARRGGBB
  uint32_t scale_256 = 256;    // brightness, 256 = full

 private:
  std::array<display::Rgb, kPanelWidth * kPanelHeight> leds_{};
};

void QemuCanvas::present() {
  if (!fb) return;
  // QEMU faults on the virtual screen's registers when this runs while the
  // other core uses the flash for a firmware update (LoadStorePIFAddrError
  // at 0x21000014), so the refresh and the updater's flash accesses take
  // turns. QEMU only: the HUB75 driver needs no such lock.
  std::lock_guard<std::mutex> lock(web::firmware_flash_lock());
  constexpr uint32_t kOff = 0xFF0C0C0Cu;  // unlit LED: barely visible, shows the pitch
  for (int ly = 0; ly < kPanelHeight; ++ly) {
    for (int lx = 0; lx < kPanelWidth; ++lx) {
      const display::Rgb c = leds_[static_cast<size_t>(ly * kPanelWidth + lx)];
      const uint32_t r = c.r * scale_256 >> 8, g = c.g * scale_256 >> 8, b = c.b * scale_256 >> 8;
      const uint32_t on = 0xFF000000u | r << 16 | g << 8 | b;
      const uint32_t px = (r | g | b) ? on : kOff;
      for (int y = 0; y < kCell; ++y) {
        uint32_t* row = fb + static_cast<size_t>((ly * kCell + y) * kScreenW + lx * kCell);
        for (int x = 0; x < kCell; ++x) row[x] = kDot[static_cast<size_t>(y)][static_cast<size_t>(x)] ? px : 0xFF000000u;
      }
    }
  }
  esp_lcd_rgb_qemu_refresh(panel);
}

class QemuPanel final : public Panel {
 public:
  bool begin() override {
    esp_lcd_rgb_qemu_config_t cfg{};
    cfg.width = kScreenW;
    cfg.height = kScreenH;
    cfg.bpp = RGB_QEMU_BPP_32;
    void* fb = nullptr;
    if (esp_lcd_new_rgb_qemu(&cfg, &canvas_.panel) != ESP_OK || esp_lcd_panel_reset(canvas_.panel) != ESP_OK ||
        esp_lcd_panel_init(canvas_.panel) != ESP_OK ||
        esp_lcd_rgb_qemu_get_frame_buffer(canvas_.panel, &fb) != ESP_OK || !fb) {
      ESP_LOGE(kTag, "QEMU virtual screen not available (run with idf.py qemu --graphics)");
      return false;
    }
    canvas_.fb = static_cast<uint32_t*>(fb);
    ESP_LOGI(kTag, "virtual panel %dx%d LEDs on a %dx%d screen", kPanelWidth, kPanelHeight, kScreenW, kScreenH);
    return true;
  }
  display::ICanvas& canvas() override { return canvas_; }
  void set_brightness(uint8_t level) override {
    // Kconfig BEACHREF_BRIGHTNESS is "100 %" on the real panel; show it as full colour here.
    const int full = std::max(1, CONFIG_BEACHREF_BRIGHTNESS);
    canvas_.scale_256 = static_cast<uint32_t>(std::min(256, level * 256 / full));
  }
  const char* name() const override { return "QEMU virtual screen"; }

 private:
  QemuCanvas canvas_;
};

}  // namespace

Panel& board_panel() {
  static QemuPanel panel;
  return panel;
}

}  // namespace beachref::fw

#endif  // CONFIG_BEACHREF_TARGET_QEMU
