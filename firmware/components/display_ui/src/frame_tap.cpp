// SPDX-License-Identifier: MIT
#include "display_ui/frame_tap.hpp"

#include <cstddef>

namespace beachref::display {

FrameTap::FrameTap(int width, int height) : width_(width), height_(height) {}

void FrameTap::publish(const MemoryCanvas& frame) {
  if (frame.width() != width_ || frame.height() != height_) return;
  const std::vector<Rgb>& px = frame.pixels();
  std::lock_guard<std::mutex> lock(mu_);
  bool changed = rgb_.empty();
  if (changed) rgb_.assign(px.size() * 3, '\0');
  std::size_t i = 0;
  for (const Rgb& p : px) {
    const char r = static_cast<char>(p.r), g = static_cast<char>(p.g), b = static_cast<char>(p.b);
    if (rgb_[i] != r || rgb_[i + 1] != g || rgb_[i + 2] != b) {
      rgb_[i] = r;
      rgb_[i + 1] = g;
      rgb_[i + 2] = b;
      changed = true;
    }
    i += 3;
  }
  if (changed || seq_ == 0) ++seq_;
}

bool FrameTap::wanted(uint64_t now_ms) const {
  std::lock_guard<std::mutex> lock(mu_);
  // A read stamped after `now_ms` (another task) counts as recent.
  return read_ && (now_ms <= last_read_ms_ || now_ms - last_read_ms_ < kIdleMs);
}

FrameCopy FrameTap::read(uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  read_ = true;
  last_read_ms_ = now_ms;
  FrameCopy f;
  f.width = width_;
  f.height = height_;
  f.seq = seq_;
  f.rgb = rgb_.empty() ? std::string(static_cast<std::size_t>(width_ * height_ * 3), '\0') : rgb_;
  return f;
}

void FrameTap::release() {
  std::lock_guard<std::mutex> lock(mu_);
  if (rgb_.empty()) return;
  std::string().swap(rgb_);
  ++seq_;  // a read now gets black: a new picture
}

TeeCanvas::TeeCanvas(ICanvas& target, FrameTap& tap)
    : target_(target), tap_(tap) {}

void TeeCanvas::begin_frame(uint64_t now_ms) {
  mirror_ = tap_.wanted(now_ms);
  if (mirror_ && !copy_) {
    copy_ = std::make_unique<MemoryCanvas>(target_.width(), target_.height());
  } else if (!mirror_ && copy_) {  // nobody watches any more: give the memory back
    copy_.reset();
    tap_.release();
  }
}

void TeeCanvas::set_pixel(int x, int y, Rgb c) {
  target_.set_pixel(x, y, c);
  if (mirror_) copy_->set_pixel(x, y, c);
}

void TeeCanvas::clear(Rgb c) {
  target_.clear(c);
  if (mirror_) copy_->clear(c);
}

void TeeCanvas::fill_rect(int x, int y, int w, int h, Rgb c) {
  target_.fill_rect(x, y, w, h, c);
  if (mirror_) copy_->fill_rect(x, y, w, h, c);
}

void TeeCanvas::present() {
  target_.present();
  if (mirror_) tap_.publish(*copy_);
}

}  // namespace beachref::display
