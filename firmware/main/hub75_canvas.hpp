// SPDX-License-Identifier: MIT
//
// Hub75Canvas — display_ui's ICanvas on top of the esp-hub75 DMA driver.
// The only hardware-specific drawing code: everything else renders through
// ICanvas exactly as in the host tests and the simulator. With double
// buffering, present() swaps buffers atomically, so a frame never tears.
#pragma once

#include "display_ui/canvas.hpp"
#include "hub75.h"

namespace beachref::fw {

class Hub75Canvas final : public display::ICanvas {
 public:
  Hub75Canvas(Hub75Driver& driver, int width, int height, bool double_buffer)
      : driver_(driver), width_(width), height_(height), double_buffer_(double_buffer) {}

  int width() const override { return width_; }
  int height() const override { return height_; }

  void set_pixel(int x, int y, display::Rgb c) override {
    if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
    driver_.set_pixel(static_cast<uint16_t>(x), static_cast<uint16_t>(y), c.r, c.g, c.b);
  }

  void clear(display::Rgb c = display::kBlack) override {
    if (c.is_black()) {
      driver_.clear();
    } else {
      fill_rect(0, 0, width_, height_, c);
    }
  }

  void fill_rect(int x, int y, int w, int h, display::Rgb c) override {
    // Clip, then let the driver fill the rectangle in one call.
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > width_) w = width_ - x;
    if (y + h > height_) h = height_ - y;
    if (w <= 0 || h <= 0) return;
    driver_.fill(static_cast<uint16_t>(x), static_cast<uint16_t>(y), static_cast<uint16_t>(w),
                 static_cast<uint16_t>(h), c.r, c.g, c.b);
  }

  void present() override {
    if (double_buffer_) driver_.flip_buffer();
  }

 private:
  Hub75Driver& driver_;
  int width_;
  int height_;
  bool double_buffer_;
};

}  // namespace beachref::fw
