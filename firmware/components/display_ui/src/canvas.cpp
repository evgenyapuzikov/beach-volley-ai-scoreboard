// SPDX-License-Identifier: MIT
#include "display_ui/canvas.hpp"

#include <cstddef>

namespace beachref::display {

MemoryCanvas::MemoryCanvas(int width, int height)
    : width_(width > 0 ? width : 0),
      height_(height > 0 ? height : 0),
      pixels_(static_cast<std::size_t>(width_) * static_cast<std::size_t>(height_)) {}

void MemoryCanvas::set_pixel(int x, int y, Rgb c) {
  if (x < 0 || y < 0 || x >= width_ || y >= height_) return;
  pixels_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
          static_cast<std::size_t>(x)] = c;
}

void MemoryCanvas::clear(Rgb c) {
  for (Rgb& p : pixels_) p = c;
}

Rgb MemoryCanvas::get(int x, int y) const {
  if (x < 0 || y < 0 || x >= width_ || y >= height_) return kBlack;
  return pixels_[static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) +
                 static_cast<std::size_t>(x)];
}

std::string MemoryCanvas::to_ascii() const {
  std::string out;
  out.reserve(static_cast<std::size_t>((width_ + 1) * height_));
  for (int y = 0; y < height_; ++y) {
    for (int x = 0; x < width_; ++x) out += get(x, y).is_black() ? '.' : '#';
    out += '\n';
  }
  return out;
}

std::string MemoryCanvas::to_rgb_bytes() const {
  std::string out;
  out.reserve(pixels_.size() * 3);
  for (const Rgb& p : pixels_) {
    out += static_cast<char>(p.r);
    out += static_cast<char>(p.g);
    out += static_cast<char>(p.b);
  }
  return out;
}

FrameStats frame_stats(const MemoryCanvas& canvas, double full_white_amps) {
  FrameStats s;
  const auto& px = canvas.pixels();
  if (px.empty()) return s;
  uint64_t drive = 0;
  for (const Rgb& p : px) {
    if (!p.is_black()) ++s.lit_pixels;
    drive += static_cast<uint64_t>(p.r) + p.g + p.b;
  }
  const double n = static_cast<double>(px.size());
  s.lit_fraction = static_cast<double>(s.lit_pixels) / n;
  s.drive_fraction = static_cast<double>(drive) / (3.0 * 255.0 * n);
  s.estimated_amps = s.drive_fraction * full_white_amps;
  return s;
}

}  // namespace beachref::display
