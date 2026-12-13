// SPDX-License-Identifier: MIT
//
// CloudVoice — the AI referee on the board (ESP-IDF, Phase 4C step 4).
//
//   Listener (wake word, no local command matched) -> submit(clip)
//   -> task "cloud": voice::Referee::turn over HTTPS (Gemini REST API, tools
//      run on the board through Hooks::exec) -> Referee::speak (Gemini TTS)
//   -> ClipPlayer plays the reply.
//
// Fallbacks: TTS fails or is out of quota -> the score clips of the tools
// that ran plus the reply as running text on the panel; no network / API
// error -> "No internet. Try a board command."; no key or a provider the
// board cannot use -> "Say again?" (logged).
//
// The turn logic itself is voice_core (host-tested); this is the transport
// (https_post) and the task.
#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "voice_core/referee.hpp"

namespace beachref::voice {

/// POST over HTTPS (esp_http_client, certificate bundle). Matches HttpPost.
/// The connection stays open for the next request (one cloud task only)
/// until https_close().
bool https_post(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                const std::string& body, HttpReply* reply);
void https_close();

class CloudVoice {
 public:
  struct Hooks {
    /// The current settings as a RefereeConfig; false + why when the AI
    /// referee cannot run (no key, provider not supported on the board).
    std::function<bool(RefereeConfig* config, std::string* why)> config;
    std::function<bool()> online;
    Referee::Snapshot snapshot;
    /// Runs a tool; `clips` gets what the board would say for it.
    std::function<std::string(const std::string& name, const std::string& args, std::vector<std::string>* clips)> exec;
    std::function<void(const std::vector<std::string>& clips)> say;
    std::function<void(std::vector<int16_t> pcm, const std::vector<std::string>& then)> say_pcm;
    std::function<void(const std::string& text)> show_text;
    std::function<void(bool busy)> busy;  // the status pixel while a turn runs
  };

  /// prompts/ files as embedded in the app.
  static std::string embedded_system_prompt();
  static std::string embedded_tools();
  /// The "style" of prompts/personas/<name>.json ("" if unknown).
  static std::string persona_style(const std::string& name);

  bool begin(Hooks hooks);
  /// Queues a clip (16 kHz mono) for a turn; false while one runs.
  bool submit(std::vector<int16_t> pcm16k);
  bool busy() const { return busy_.load(); }

 private:
  static void task_entry(void* arg);
  void run();
  void turn(std::vector<int16_t> pcm);

  Hooks hooks_;
  Referee referee_;
  std::string config_key_;  // what referee_ was configured with
  std::mutex mu_;
  std::condition_variable cv_;
  std::vector<int16_t> pending_;
  bool has_pending_ = false;
  std::atomic<bool> busy_{false};
};

}  // namespace beachref::voice
