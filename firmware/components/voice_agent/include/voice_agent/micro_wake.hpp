// SPDX-License-Identifier: MIT
//
// MicroWake — microWakeWord on the board (ESP-IDF, TensorFlow Lite Micro).
//
// 16 kHz mono audio (the cleaned output of the ESP-SR front end) -> micro
// speech frontend: 40 spectrogram features per 10 ms (30 ms windows, the
// settings every microWakeWord model was trained with) -> each streaming
// model (int8 in, uint8 probability out, one inference per `stride` feature
// slices) -> voice::WakeDetector (sliding average, cutoff, cool-off).
//
// Models are .tflite files embedded in the app (models/README.md).
#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "voice_core/wake_detector.hpp"

namespace beachref::voice {

class MicroWake {
 public:
  struct Model {
    std::string name;        ///< "Hey Beach Ref"
    const uint8_t* tflite;   ///< embedded model
    std::size_t arena_size;  ///< tensor_arena_size from the manifest (probed upwards)
    WakeModelSettings settings;
  };

  MicroWake();
  ~MicroWake();
  MicroWake(const MicroWake&) = delete;
  MicroWake& operator=(const MicroWake&) = delete;

  /// Sets up the frontend and every model (arenas in PSRAM). False (logged)
  /// when nothing could be loaded.
  bool begin(const std::vector<Model>& models);

  /// Feeds audio; returns the name of a wake word heard in it, else nullptr.
  const char* feed(const int16_t* pcm, std::size_t samples);

  /// Forget the models' recent history (after the board listened).
  void reset();

  /// Highest probability per model since the last call ("Hey Beach Ref 0.42, ..."),
  /// the highest of them (0..255) in *max, and the average inference time in
  /// microseconds: for the log.
  std::string take_peaks(uint8_t* max);
  uint32_t take_inference_us();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace beachref::voice
