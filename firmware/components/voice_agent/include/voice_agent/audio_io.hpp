// SPDX-License-Identifier: MIT
//
// AudioIo — the board's speaker and microphones (ESP-IDF only).
//
//   ESP32-S3 I2S0 (master, 16 kHz, 16 bit, duplex)
//     TX (standard I2S, mono) -> ES8311 codec -> amplifier (enable pin) -> speaker
//     RX (TDM, 4 slots)       <- ES7210 4-channel ADC: the two onboard MEMS
//                                mics plus a copy of the speaker signal (the
//                                echo canceller's reference)
//   The same setup as xiaozhi's board support for this board (BoxAudioCodec).
//   Both codecs are set up over I2C with Espressif's esp_codec_dev drivers,
//   the same way as Waveshare's own example for this board.
//
// Play and record are blocking and may run at the same time (separate locks):
// the echo-cancellation check records while the speaker plays. One task may
// own the input as a stream (the Listener, stream_read()); record() then
// copies the frames that stream reads instead of reading the I2S itself (two
// readers would split the frames, and the stream would starve the other).
// Pins: main/board_pins.hpp.
#pragma once

#include <cstddef>
#include <atomic>
#include <condition_variable>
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
  /// record() frames: the ES7210's 4 TDM slots in order (ADC inputs 1, 3, 2,
  /// 4). Measured on the board: slot 0 and 2 the mics, slot 1 the speaker
  /// reference, slot 3 unused.
  static constexpr uint16_t kInChannels = 4;
  static constexpr int kSlotMic1 = 0, kSlotReference = 1, kSlotMic2 = 2;

  /// Creates the I2S channels and both codec devices on `bus`, opens them and
  /// sets the volume / mic gain. False (logged) if a chip did not answer.
  bool begin(i2c_master_bus_handle_t bus, const AudioPins& pins);
  bool ready() const { return speaker_ != nullptr && mics_ != nullptr; }

  /// Plays 16 kHz mono samples to the end.
  bool play(const int16_t* mono, std::size_t samples);
  bool play(const std::vector<int16_t>& mono) { return play(mono.data(), mono.size()); }
  /// Plays on a worker task (one, created on first use, stack in PSRAM) and
  /// returns at once; false while an earlier one has not finished.
  bool play_async(std::vector<int16_t> mono, uint32_t delay_ms = 0);

  /// Records `frames` frames (kInChannels x int16 each) into `out`.
  bool record(int16_t* out, std::size_t frames);
  /// For the one task that reads the input continuously: like record(), and
  /// a record() running meanwhile gets a copy of these frames.
  bool stream_read(int16_t* out, std::size_t frames);

  /// 0..100 (codec volume; 0 mutes).
  void set_volume(int percent);
  /// Mic gain in dB (ES7210 PGA, 0..37.5); the reference input stays at 0 dB.
  void set_mic_gain(float db);

 private:
  void* speaker_ = nullptr;  // esp_codec_dev_handle_t
  void* mics_ = nullptr;
  bool read_i2s(int16_t* out, std::size_t frames);
  static void play_worker(void* self);

  // play_async(): one clip waiting or playing at a time.
  std::mutex job_mu_;
  bool job_busy_ = false;
  std::vector<int16_t> job_mono_;
  uint32_t job_delay_ms_ = 0;
  void* worker_ = nullptr;  // TaskHandle_t

  std::mutex out_mu_;
  std::mutex in_mu_;
  std::atomic<bool> streaming_{false};
  // A record() waiting for stream frames.
  std::mutex cap_mu_;
  std::condition_variable cap_cv_;
  int16_t* cap_out_ = nullptr;
  std::size_t cap_frames_ = 0, cap_done_ = 0;
};

}  // namespace beachref::voice
