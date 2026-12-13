// SPDX-License-Identifier: MIT
//
// Listener — the board's ears (ESP-IDF + ESP-SR, Phase 4C step 3).
//
//   feed task:   AudioIo (TDM: mic 1 + speaker reference) -> ESP-SR audio
//                front end: echo cancellation (so the board's own voice is not
//                heard), noise suppression, voice activity, wake word.
//   detect task: wake word ("Hi ESP", WakeNet; with
//                CONFIG_BEACHREF_MICRO_WAKE_WORD also microWakeWord, MicroWake)
//                or the BOOT button -> MultiNet
//                listens up to kListenMs for one phrase of prompts/commands.json
//                -> command(id, confidence); other speech (ended by ~0.8 s of
//                quiet) -> request(clip) for the AI referee. Then back to the
//                wake word.
//
// Models live in the "model" partition (srmodels.bin, flashed with the app).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "voice_agent/audio_io.hpp"
#include "voice_agent/micro_wake.hpp"
#include "voice_core/local_commands.hpp"

namespace beachref::voice {

class Listener {
 public:
  static constexpr int kListenMs = 6000;
  // Front-end chunks are 32 ms.
  // ~1 s after the wake word is not judged: the wake word's tail and the
  // chime's echo read as speech. Short phrases are board commands anyway.
  static constexpr int kSkipChunks = 30;
  static constexpr int kEndSilenceChunks = 25;  // ~0.8 s of quiet after speech ends the request
  static constexpr int kMinSpeechChunks = 6;    // ~0.2 s of unbroken speech: the request has started

  /// prompts/commands.json as embedded in the app.
  static std::string embedded_commands();

  struct Callbacks {
    std::function<void(bool listening)> listening;                          // wake -> true; done -> false
    std::function<void(const std::string& command_id, double confidence)> command;  // a phrase was heard
    /// Speech that is not a board phrase (16 kHz mono, at most kListenMs):
    /// for the AI referee. Unset: ignored.
    std::function<void(const std::vector<int16_t>& clip)> request;
  };

  /// Loads the models, registers every phrase of `commands` and starts the
  /// tasks. False (logged) on any failure; the board then works without voice.
  bool begin(AudioIo* audio, const CommandSet& commands, Callbacks callbacks, int boot_button_gpio);

 private:
  static void feed_entry(void* arg);
  static void detect_entry(void* arg);
  void feed_loop();
  void detect_loop();

  AudioIo* audio_ = nullptr;
  Callbacks cb_;
  int button_ = -1;
  std::atomic<int> fed_{0};  // chunks fed since the last heartbeat
  std::vector<std::string> ids_;  // MultiNet command id -> commands.json id
  const void* afe_ = nullptr;     // const esp_afe_sr_iface_t*
  void* afe_data_ = nullptr;      // esp_afe_sr_data_t*
  const void* mn_ = nullptr;      // esp_mn_iface_t*
  void* mn_data_ = nullptr;       // model_iface_data_t*
  std::unique_ptr<MicroWake> mww_;  // null: WakeNet only
};

}  // namespace beachref::voice
