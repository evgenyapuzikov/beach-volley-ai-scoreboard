// SPDX-License-Identifier: MIT
//
// microWakeWord decision logic (pure C++17, host-tested): turns the model's
// per-inference probabilities into "wake word heard". The model itself runs
// on the board (voice_agent::MicroWake, TensorFlow Lite Micro).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace beachref::voice {

/// Micro speech frontend output (0 .. ~670 per channel) to the int8 model
/// input. The models were trained on frontend values / 25.6, quantized from
/// 0.0 .. 26.0 onto -128 .. 127: round(value * 256 / 666) - 128, clamped.
int8_t wake_feature_to_int8(uint16_t frontend_value);

/// Settings of one wake word model (its manifest JSON, "micro" section).
struct WakeModelSettings {
  uint8_t cutoff = 247;   ///< probability_cutoff * 255 (0.97 -> 247)
  int window = 5;         ///< sliding_window_size: inferences averaged
  int cooloff = 33;       ///< inferences below the cutoff needed before a
                          ///< detection: after start and after each detection
                          ///< (33 x 30 ms ~ 1 s; no double triggers)
};

/// Sliding-window average of the model's uint8 probabilities; reports a
/// detection when the average reaches the cutoff, then cools off.
class WakeDetector {
 public:
  explicit WakeDetector(const WakeModelSettings& s = {});

  /// One inference result. True once per detection.
  bool push(uint8_t probability);
  /// Forget the history and the peak (e.g. after the board listened to a command).
  void reset();

  /// Current window average (0..255) and the highest single value since the
  /// last call to take_peak(), cool-off excluded: for logging and tuning.
  uint8_t average() const;
  uint8_t take_peak();

 private:
  WakeModelSettings s_;
  std::vector<uint8_t> recent_;
  std::size_t next_ = 0;
  int quiet_ = 0;  ///< inferences below the cutoff since the last reset
  uint8_t peak_ = 0;
};

}  // namespace beachref::voice
