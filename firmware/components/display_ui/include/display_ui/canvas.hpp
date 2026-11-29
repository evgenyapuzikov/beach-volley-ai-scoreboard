// SPDX-License-Identifier: MIT
//
// ICanvas — the only drawing surface display_ui knows about. On the device it
// wraps the HUB75 DMA panel driver (Phase 4); on the host, MemoryCanvas keeps
// the pixels in RAM for tests and the simulator.
//
// HARD RULE: no ESP-IDF / Arduino / FreeRTOS headers in this component, and it
// must build with -fno-exceptions -fno-rtti.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace beachref::display {

struct Rgb {
  uint8_t r = 0;
  uint8_t g = 0;
  uint8_t b = 0;

  static constexpr Rgb from_hex(uint32_t rgb) {
    return Rgb{static_cast<uint8_t>((rgb >> 16) & 0xFFu), static_cast<uint8_t>((rgb >> 8) & 0xFFu),
               static_cast<uint8_t>(rgb & 0xFFu)};
  }
  constexpr uint32_t to_hex() const {
    return (static_cast<uint32_t>(r) << 16) | (static_cast<uint32_t>(g) << 8) | b;
  }
  constexpr bool is_black() const { return r == 0 && g == 0 && b == 0; }
  friend constexpr bool operator==(Rgb x, Rgb y) { return x.r == y.r && x.g == y.g && x.b == y.b; }
  friend constexpr bool operator!=(Rgb x, Rgb y) { return !(x == y); }
};

inline constexpr Rgb kBlack{0, 0, 0};

class ICanvas {
 public:
  virtual ~ICanvas() = default;

  virtual int width() const = 0;
  virtual int height() const = 0;
  /// Must silently ignore coordinates outside the canvas.
  virtual void set_pixel(int x, int y, Rgb c) = 0;
  virtual void clear(Rgb c = kBlack) = 0;
  /// Pushes the finished frame to the panel (double-buffer flip on device).
  virtual void present() {}

  /// Default implementation via set_pixel(); drivers may override.
  virtual void fill_rect(int x, int y, int w, int h, Rgb c) {
    for (int yy = y; yy < y + h; ++yy)
      for (int xx = x; xx < x + w; ++xx) set_pixel(xx, yy, c);
  }
};

/// Plain framebuffer canvas for host tests and the simulator.
class MemoryCanvas final : public ICanvas {
 public:
  MemoryCanvas(int width = 64, int height = 32);

  int width() const override { return width_; }
  int height() const override { return height_; }
  void set_pixel(int x, int y, Rgb c) override;
  void clear(Rgb c = kBlack) override;
  void present() override { ++present_count_; }

  /// Black for coordinates outside the canvas.
  Rgb get(int x, int y) const;
  const std::vector<Rgb>& pixels() const { return pixels_; }  // row-major
  int present_count() const { return present_count_; }

  /// One line per row, '.' for black and '#' for any lit pixel.
  std::string to_ascii() const;
  /// Raw RGB bytes, row-major (width*height*3), e.g. for the simulator.
  std::string to_rgb_bytes() const;

 private:
  int width_;
  int height_;
  std::vector<Rgb> pixels_;
  int present_count_ = 0;
};

/// Power-relevant statistics of a frame.
struct FrameStats {
  int lit_pixels = 0;
  double lit_fraction = 0.0;    // lit_pixels / (width*height)
  double drive_fraction = 0.0;  // sum of channel levels / (3*255*width*height)
  double estimated_amps = 0.0;  // drive_fraction * full_white_amps
};

/// `full_white_amps`: panel current with every LED at full white (LYSONLED P5
/// 64x32 module: ~8.2 A). The estimate assumes current proportional to the
/// channel level and ignores driver gamma/brightness scaling; recalibrate on
/// real hardware.
FrameStats frame_stats(const MemoryCanvas& canvas, double full_white_amps = 8.2);

}  // namespace beachref::display
