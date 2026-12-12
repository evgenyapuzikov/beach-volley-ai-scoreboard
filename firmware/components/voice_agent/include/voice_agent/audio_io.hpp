// SPDX-License-Identifier: MIT
//
// AudioIo — the board's speaker and microphones (ESP-IDF only).
//
//   ESP32-S3 I2S0 (master, 16 kHz, 16 bit, stereo, duplex)
//     TX -> ES8311 codec -> amplifier (enable pin) -> 8 ohm speaker
//     RX <- ES7210 4-channel mic ADC <- the two onboard MEMS mics
//   Both codecs are set up over I2C with Espressif's esp_codec_dev drivers,
//   the same way as Waveshare's own example for this board.
//
// Play and record are blocking and may run at the same time (separate locks):
// the echo-cancellation check records while the speaker plays. Pins:
// main/board_pins.hpp.
#pragma once

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

#include "driver/i2c_master.h"

namespace beachref::voice {

struct AudioPins {
  int mclk, bclk, ws, dout, din, pa_enable;
};

class AudioIo {
 public:
  static constexpr uint32_t kSampleRate = 16000;
  static constexpr uint16_t kChannels = 2;  // as the I2S bus runs; play() takes mono

  /// Creates the I2S channels and both codec devices on `bus`, opens them and
  /// sets the volume / mic gain. False (logged) if a chip did not answer.
  bool begin(i2c_master_bus_handle_t bus, const AudioPins& pins);
  bool ready() const { return speaker_ != nullptr && mics_ != nullptr; }

  /// Plays 16 kHz mono samples to the end.
  bool play(const int16_t* mono, std::size_t samples);
  bool play(const std::vector<int16_t>& mono) { return play(mono.data(), mono.size()); }
  /// Plays in a short-lived task (returns at once); false if no task.
  bool play_async(std::vector<int16_t> mono, uint32_t delay_ms = 0);

  /// Records `frames` stereo frames (2 x int16 each) into `out`.
  bool record(int16_t* out, std::size_t frames);

  /// 0..100 (codec volume; 0 mutes).
  void set_volume(int percent);
  /// Mic gain in dB (ES7210 PGA, 0..37.5).
  void set_mic_gain(float db);

 private:
  void* speaker_ = nullptr;  // esp_codec_dev_handle_t
  void* mics_ = nullptr;
  std::mutex out_mu_;
  std::mutex in_mu_;
};

}  // namespace beachref::voice
