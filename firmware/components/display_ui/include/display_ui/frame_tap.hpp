// SPDX-License-Identifier: MIT
//
// FrameTap / TeeCanvas: a copy of what the panel shows, for the admin page's
// live board view (GET /api/v1/frame). It lets the board be watched without a
// panel (bring-up before the panel arrives) and remotely afterwards.
//
//   display task:  TeeCanvas tee(panel_canvas, tap);
//                  tee.begin_frame(now);  render_frame(tee, ...);  // present() publishes
//   HTTP task:     FrameCopy f = tap.read(now);
//
// Nobody watching costs nothing: the copy is drawn only while the frame was
// read in the last kIdleMs, and its buffers exist only then (about 12 KB). The tap is thread-safe (std::mutex); the canvas
// belongs to the display task.
//
// HARD RULE: no ESP-IDF / Arduino / FreeRTOS headers in this component.
#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>

#include "display_ui/canvas.hpp"

namespace beachref::display {

struct FrameCopy {
  int width = 0;
  int height = 0;
  /// Grows whenever the picture changes (0 = nothing published yet).
  uint32_t seq = 0;
  /// Row-major RGB bytes, width * height * 3 (as drawn, before brightness).
  std::string rgb;
};

class FrameTap {
 public:
  /// Frames are copied only this long after the last read().
  static constexpr uint64_t kIdleMs = 10000;

  FrameTap(int width = 64, int height = 32);

  /// The display task, at present(): stores the frame if it differs.
  void publish(const MemoryCanvas& frame);
  /// True while someone read a frame in the last kIdleMs.
  bool wanted(uint64_t now_ms) const;
  /// The latest frame (black before the first one); also marks the tap as
  /// wanted from now on.
  FrameCopy read(uint64_t now_ms);
  /// Frees the stored frame (nobody watches any more); the next publish
  /// stores a new one.
  void release();

 private:
  mutable std::mutex mu_;
  int width_;
  int height_;
  std::string rgb_;  // empty until published, and after release()
  uint32_t seq_ = 0;
  bool read_ = false;
  uint64_t last_read_ms_ = 0;
};

/// Draws on the panel canvas and, while the tap is wanted, on a copy in RAM
/// that present() publishes to the tap.
class TeeCanvas final : public ICanvas {
 public:
  TeeCanvas(ICanvas& target, FrameTap& tap);

  /// Call before drawing each frame: decides whether this frame is copied.
  void begin_frame(uint64_t now_ms);
  bool mirroring() const { return mirror_; }

  int width() const override { return target_.width(); }
  int height() const override { return target_.height(); }
  void set_pixel(int x, int y, Rgb c) override;
  void clear(Rgb c = kBlack) override;
  void fill_rect(int x, int y, int w, int h, Rgb c) override;
  void present() override;

 private:
  ICanvas& target_;
  FrameTap& tap_;
  std::unique_ptr<MemoryCanvas> copy_;  // only while mirroring
  bool mirror_ = false;
};

}  // namespace beachref::display
