// SPDX-License-Identifier: MIT
#include "voice_agent/listener.hpp"

#include <memory>

#include "driver/gpio.h"
#include "esp_afe_sr_models.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "psram_alloc/psram_alloc.hpp"
#include "esp_log.h"
#include "esp_mn_iface.h"
#include "esp_mn_models.h"
#include "esp_mn_speech_commands.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "model_path.h"
#include "sdkconfig.h"

namespace beachref::voice {

namespace {

constexpr const char* kTag = "listen";

const esp_afe_sr_iface_t* afe_if(const void* p) { return static_cast<const esp_afe_sr_iface_t*>(p); }
esp_afe_sr_data_t* afe_dat(void* p) { return static_cast<esp_afe_sr_data_t*>(p); }
const esp_mn_iface_t* mn_if(const void* p) { return static_cast<const esp_mn_iface_t*>(p); }
model_iface_data_t* mn_dat(void* p) { return static_cast<model_iface_data_t*>(p); }

}  // namespace

extern "C" const char _binary_commands_json_start[];
extern "C" const uint8_t _binary_hey_beach_ref_tflite_start[];

std::string Listener::embedded_commands() { return _binary_commands_json_start; }

bool Listener::begin(AudioIo* audio, const CommandSet& commands, Callbacks callbacks, int boot_button_gpio) {
  audio_ = audio;
  cb_ = std::move(callbacks);
  button_ = boot_button_gpio;

  srmodel_list_t* models = esp_srmodel_init("model");
  if (!models || models->num == 0) {
    ESP_LOGE(kTag, "no speech models in the \"model\" partition (flash srmodels.bin)");
    return false;
  }
  // "MR": one mic + the speaker reference (echo cancellation), as xiaozhi on
  // this board. Speech-recognition front end, models in PSRAM.
  afe_config_t* cfg = afe_config_init("MR", models, AFE_TYPE_SR, AFE_MODE_LOW_COST);
  if (!cfg) {
    ESP_LOGE(kTag, "audio front end config failed");
    return false;
  }
  cfg->memory_alloc_mode = AFE_MEMORY_ALLOC_MORE_PSRAM;
  // Wake word: our "Hey Beach Ref" (MicroWake below), not ESP-SR's WakeNet.
  // Off even when an older srmodels.bin in the "model" partition still holds
  // wn9_hiesp (a firmware update over Wi-Fi does not rewrite that partition).
  cfg->wakenet_init = false;
  // Speech detection ends a request after ~0.8 s of quiet. The default mode
  // heard room noise as speech (requests always ran to the time limit);
  // the board's own sound (the chime) is not speech.
  cfg->vad_mode = VAD_MODE_3;
  cfg->vad_mute_playback = true;
  cfg->afe_perferred_core = 1;
  cfg->afe_perferred_priority = 5;
  const esp_afe_sr_iface_t* afe = esp_afe_handle_from_config(cfg);
  esp_afe_sr_data_t* afe_data = afe ? afe->create_from_config(cfg) : nullptr;
  afe_config_free(cfg);
  if (!afe_data) {
    ESP_LOGE(kTag, "audio front end failed to start");
    return false;
  }

  char* mn_name = esp_srmodel_filter(models, ESP_MN_PREFIX, ESP_MN_ENGLISH);
  const esp_mn_iface_t* mn = mn_name ? esp_mn_handle_from_name(mn_name) : nullptr;
  model_iface_data_t* mn_data = mn ? mn->create(mn_name, kListenMs) : nullptr;
  // Without MultiNet the front end is of no use: give both back.
  auto give_back = [&] {
    if (mn_data) mn->destroy(mn_data);
    afe->destroy(afe_data);
    return false;
  };
  if (!mn_data) {
    ESP_LOGE(kTag, "no English command model (MultiNet)");
    return give_back();
  }
  if (mn->get_samp_chunksize(mn_data) != afe->get_fetch_chunksize(afe_data)) {
    ESP_LOGE(kTag, "chunk sizes differ: MultiNet %d, front end %d", mn->get_samp_chunksize(mn_data),
             afe->get_fetch_chunksize(afe_data));
    return give_back();
  }

  // Every phrase of prompts/commands.json; MultiNet ids index ids_.
  esp_mn_commands_alloc(mn, mn_data);
  esp_mn_commands_clear();
  for (const LocalCommand& c : commands.commands()) {
    const int id = static_cast<int>(ids_.size());
    ids_.push_back(c.id);
    for (const std::string& p : c.phrases) esp_mn_commands_add(id, p.c_str());
  }
  esp_mn_error_t* errors = esp_mn_commands_update();
  if (errors && errors->num > 0) {
    for (int i = 0; i < errors->num; ++i)
      ESP_LOGW(kTag, "phrase not accepted: \"%s\"", errors->phrases[i]->string);
  }

  if (button_ >= 0) {
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << button_;
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&io);
  }

  // "Hey Beach Ref" (ours, models/train/README.md). Cutoff 0.95 from the
  // held-out real recordings: every wake word caught, no look-alike or talk
  // woke it (0.87 let "hey bitch" / "hey teach" through); window 5.
  // Interpreters and their bookkeeping in PSRAM; only the detect task uses them.
  const mem::PreferPsramScope in_psram;
  const std::size_t internal_before = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
  mww_ = std::make_unique<MicroWake>();
  WakeModelSettings beach_ref;
  beach_ref.cutoff = 242;  // 0.95
  if (!mww_->begin({{"Hey Beach Ref", _binary_hey_beach_ref_tflite_start, 28000, beach_ref}})) {
    ESP_LOGE(kTag, "wake word model not available; BOOT button only");
    mww_.reset();
  }
  ESP_LOGI(kTag, "microWakeWord took %d bytes of internal RAM",
           static_cast<int>(internal_before) - static_cast<int>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));

  afe_ = afe;
  afe_data_ = afe_data;
  mn_ = mn;
  mn_data_ = mn_data;
  // Feed on core 0 next to Wi-Fi (light), detect on core 1 (MultiNet is the
  // heavy part; the display task there is short).
  // Stacks in PSRAM: internal RAM is kept for Wi-Fi, TLS and DMA. Neither
  // task touches flash.
  if (xTaskCreatePinnedToCoreWithCaps(feed_entry, "sr_feed", 4096, this, 6, nullptr, 0, MALLOC_CAP_SPIRAM) != pdPASS ||
      xTaskCreatePinnedToCoreWithCaps(detect_entry, "sr_detect", 8192, this, 5, nullptr, 1, MALLOC_CAP_SPIRAM) !=
          pdPASS) {
    ESP_LOGE(kTag, "cannot start the listener tasks");
    return false;
  }
  ESP_LOGI(kTag, "listening for the wake word; %u commands; models: %s; free internal %u KB, PSRAM %u KB",
           static_cast<unsigned>(ids_.size()), mn_name,
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
  return true;
}

void Listener::feed_entry(void* arg) { static_cast<Listener*>(arg)->feed_loop(); }
void Listener::detect_entry(void* arg) { static_cast<Listener*>(arg)->detect_loop(); }

void Listener::feed_loop() {
  mem::prefer_psram_for_this_task();  // the mic buffers (~6 KB), copied out of the I2S driver
  const int frames = afe_if(afe_)->get_feed_chunksize(afe_dat(afe_data_));
  std::unique_ptr<int16_t[]> tdm(new int16_t[static_cast<std::size_t>(frames) * AudioIo::kInChannels]);
  std::unique_ptr<int16_t[]> mr(new int16_t[static_cast<std::size_t>(frames) * 2]);
  for (;;) {
    if (!audio_->stream_read(tdm.get(), static_cast<std::size_t>(frames))) {
      vTaskDelay(pdMS_TO_TICKS(100));
      continue;
    }
    for (int i = 0; i < frames; ++i) {
      mr[2 * i] = tdm[i * AudioIo::kInChannels + AudioIo::kSlotMic1];
      mr[2 * i + 1] = tdm[i * AudioIo::kInChannels + AudioIo::kSlotReference];
    }
    afe_if(afe_)->feed(afe_dat(afe_data_), mr.get());
    fed_.fetch_add(1, std::memory_order_relaxed);
  }
}

void Listener::detect_loop() {
  mem::prefer_psram_for_this_task();  // commands run tools (JSON) from here
  const esp_afe_sr_iface_t* afe = afe_if(afe_);
  esp_afe_sr_data_t* data = afe_dat(afe_data_);
  const esp_mn_iface_t* mn = mn_if(mn_);
  model_iface_data_t* mn_data = mn_dat(mn_data_);
  bool listening = false;
  bool button_was_down = false;
  // What the player says after the wake word (cleaned by the front end), for
  // the AI referee when no on-board phrase matches.
  std::vector<int16_t> clip;
  clip.reserve(static_cast<std::size_t>(AudioIo::kSampleRate) * kListenMs / 1000);
  int chunks = 0, speech_run = 0, silence_chunks = 0;
  bool spoke = false;  // a run of kMinSpeechChunks speech chunks was heard
  auto start = [&](const char* why) {
    ESP_LOGI(kTag, "%s: listening", why);
    listening = true;
    clip.clear();
    chunks = speech_run = silence_chunks = 0;
    spoke = false;
    if (mww_) mww_->reset();
    mn->clean(mn_data);
    if (cb_.listening) cb_.listening(true);
  };
  auto stop = [&]() {
    listening = false;
    if (cb_.listening) cb_.listening(false);
  };
  // Heartbeat every 10 minutes: is audio flowing, does the front end hear speech?
  int fetched = 0;
  int speech = 0;
  int mww_chunks = 0;
  constexpr int64_t kBeatUs = 600 * 1000000LL;
  int64_t next_beat = esp_timer_get_time() + kBeatUs;
  for (;;) {
    afe_fetch_result_t* res = afe->fetch(data);
    if (esp_timer_get_time() >= next_beat) {
      ESP_LOGI(kTag, "last 10 min: %d chunks fed, %d fetched, %d with speech", fed_.exchange(0), fetched, speech);
      if (mww_) ESP_LOGI(kTag, "microWakeWord: %u us per inference", static_cast<unsigned>(mww_->take_inference_us()));
      fetched = speech = 0;
      next_beat += kBeatUs;
    }
    if (!res || res->ret_value == ESP_FAIL) continue;
    ++fetched;
    if (res->vad_state == VAD_SPEECH) ++speech;
    const bool button_down = button_ >= 0 && gpio_get_level(static_cast<gpio_num_t>(button_)) == 0;
    if (!listening && button_down && !button_was_down) start("button");
    button_was_down = button_down;
    if (!listening) {
      const char* heard = nullptr;
      if (mww_) {
        heard = mww_->feed(res->data, static_cast<std::size_t>(res->data_size) / sizeof(int16_t));
        // For tuning: what the models thought, about every 2 s when it was
        // more than a little.
        if (++mww_chunks >= 64) {
          mww_chunks = 0;
          uint8_t peak = 0;
          const std::string peaks = mww_->take_peaks(&peak);
          if (peak >= 77)  // 0.30
            ESP_LOGI(kTag, "microWakeWord peaks: %s (%u us per inference)", peaks.c_str(),
                     static_cast<unsigned>(mww_->take_inference_us()));
        }
      }
      if (heard) {
        ESP_LOGI(kTag, "microWakeWord: \"%s\"", heard);
        start("wake word");
      }
      continue;
    }
    // Collect the clip; speech (a run of kMinSpeechChunks: the chime's
    // echo or a click is shorter) then kEndSilenceChunks of quiet ends it.
    const std::size_t n = static_cast<std::size_t>(res->data_size) / sizeof(int16_t);
    if (clip.size() + n <= clip.capacity()) clip.insert(clip.end(), res->data, res->data + n);
    if (++chunks > kSkipChunks) {
      if (res->vad_state == VAD_SPEECH) {
        if (++speech_run >= kMinSpeechChunks) spoke = true;
        silence_chunks = 0;
      } else {
        speech_run = 0;
        if (spoke) ++silence_chunks;
      }
    }
    auto to_cloud = [&](const char* why) {
      stop();
      if (spoke && cb_.request) {
        ESP_LOGI(kTag, "no board command (%s): %.1f s to the AI referee", why,
                 static_cast<double>(clip.size()) / AudioIo::kSampleRate);
        cb_.request(clip);
      } else {
        ESP_LOGI(kTag, "no command heard");
      }
    };
    const esp_mn_state_t st = mn->detect(mn_data, res->data);
    if (st == ESP_MN_STATE_DETECTED) {
      esp_mn_results_t* r = mn->get_results(mn_data);
      const int id = r->num > 0 ? r->command_id[0] : -1;
      const double prob = r->num > 0 ? static_cast<double>(r->prob[0]) : 0.0;
      stop();
      if (id >= 0 && static_cast<std::size_t>(id) < ids_.size()) {
        ESP_LOGI(kTag, "heard \"%s\" (%s, %.2f)", r->string, ids_[static_cast<std::size_t>(id)].c_str(), prob);
        if (cb_.command) cb_.command(ids_[static_cast<std::size_t>(id)], prob);
      }
    } else if (st == ESP_MN_STATE_TIMEOUT) {
      to_cloud("time up");
    } else if (silence_chunks >= kEndSilenceChunks) {
      to_cloud("end of speech");
    }
  }
}

}  // namespace beachref::voice
