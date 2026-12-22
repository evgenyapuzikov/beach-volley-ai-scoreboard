// SPDX-License-Identifier: MIT
#include "voice_agent/clip_player.hpp"

#include <algorithm>

#include "esp_log.h"
#include "psram_alloc/psram_alloc.hpp"

// Embedded by CMakeLists.txt (pack_clips.py over prompts/clips).
extern const uint8_t clip_pack_start[] asm("_binary_clips_bin_start");
extern const uint8_t clip_pack_end[] asm("_binary_clips_bin_end");

namespace beachref::voice {

namespace {
constexpr const char* kTag = "clips";
}

bool ClipPlayer::begin(AudioIo* audio) {
  audio_ = audio;
  std::string err;
  if (!pack_.open(clip_pack_start, static_cast<std::size_t>(clip_pack_end - clip_pack_start), &err)) {
    ESP_LOGE(kTag, "clip pack: %s", err.c_str());
    return false;
  }
  if (pack_.sample_rate() != AudioIo::kSampleRate) {
    ESP_LOGE(kTag, "clip pack is %u Hz, audio runs at %u Hz", static_cast<unsigned>(pack_.sample_rate()),
             static_cast<unsigned>(AudioIo::kSampleRate));
    return false;
  }
  // Stack in PSRAM: the task reads the clip pack through the cache, never
  // writes flash.
  if (xTaskCreatePinnedToCoreWithCaps(task_entry, "clips", 4096, this, 4, &task_, tskNO_AFFINITY,
                                      MALLOC_CAP_SPIRAM) != pdPASS) {
    ESP_LOGE(kTag, "cannot start the clip task");
    return false;
  }
  ESP_LOGI(kTag, "%u clips, %u KB", static_cast<unsigned>(pack_.count()),
           static_cast<unsigned>((clip_pack_end - clip_pack_start) / 1024));
  return true;
}

void ClipPlayer::say(const std::vector<std::string>& clips) {
  if (!task_ || clips.empty()) return;
  {
    std::lock_guard<std::mutex> lock(mu_);
    next_ = clips;
    next_pcm_.clear();
    has_next_ = true;
  }
  xTaskNotifyGive(task_);
}

void ClipPlayer::say_pcm(std::vector<int16_t> pcm, const std::vector<std::string>& then) {
  if (!task_ || (pcm.empty() && then.empty())) return;
  {
    std::lock_guard<std::mutex> lock(mu_);
    next_ = then;
    next_pcm_ = std::move(pcm);
    has_next_ = true;
  }
  xTaskNotifyGive(task_);
}

void ClipPlayer::task_entry(void* arg) { static_cast<ClipPlayer*>(arg)->run(); }

namespace {
constexpr std::size_t kPiece = 512;  // samples per play() call (32 ms)
}

void ClipPlayer::run() {
  mem::prefer_psram_for_this_task();
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    for (;;) {
      std::vector<std::string> clips;
      std::vector<int16_t> pcm;
      {
        std::lock_guard<std::mutex> lock(mu_);
        if (!has_next_) break;
        clips.swap(next_);
        pcm.swap(next_pcm_);
        has_next_ = false;
      }
      // In pieces, like the clips: play() holds the speaker, and a volume
      // change (admin page) waits for it.
      for (std::size_t at = 0; at < pcm.size(); at += kPiece)
        if (!audio_->play(pcm.data() + at, std::min(kPiece, pcm.size() - at))) break;
      for (const std::string& id : clips) play_clip(id);
    }
  }
}

void ClipPlayer::play_clip(const std::string& id) {
  ClipPack::Clip clip;
  if (!pack_.find(id, &clip)) {
    ESP_LOGW(kTag, "no clip \"%s\"", id.c_str());
    return;
  }
  int16_t buf[kPiece];
  for (std::size_t at = 0; at < clip.samples; at += kPiece) {
    const std::size_t n = std::min(kPiece, clip.samples - at);
    ClipPack::copy_samples(clip, at, n, buf);
    if (!audio_->play(buf, n)) return;
  }
}

}  // namespace beachref::voice
