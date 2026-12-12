// SPDX-License-Identifier: MIT
//
// ClipPlayer — says clip sequences (prompts/clips.json ids, e.g. {"n12",
// "n10", "set_point"}) from the clip pack embedded in the app, in its own task.
//
// One utterance plays at a time and is never cut off. While it plays, the
// newest request waits; a newer one replaces it (after two quick points only
// the latest score is called). Unknown ids are skipped with a warning.
#pragma once

#include <mutex>
#include <string>
#include <vector>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "voice_agent/audio_io.hpp"
#include "voice_core/clip_pack.hpp"

namespace beachref::voice {

class ClipPlayer {
 public:
  /// Opens the embedded pack and starts the task. False (logged) if the pack
  /// is broken or the task could not start.
  bool begin(AudioIo* audio);
  /// Queues an utterance (returns at once; any task).
  void say(const std::vector<std::string>& clips);
  const ClipPack& pack() const { return pack_; }

 private:
  static void task_entry(void* arg);
  void run();
  void play_clip(const std::string& id);

  AudioIo* audio_ = nullptr;
  ClipPack pack_;
  TaskHandle_t task_ = nullptr;
  std::mutex mu_;
  std::vector<std::string> next_;
  bool has_next_ = false;
};

}  // namespace beachref::voice
