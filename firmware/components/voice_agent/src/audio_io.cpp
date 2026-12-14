// SPDX-License-Identifier: MIT
#include "voice_agent/audio_io.hpp"

#include <algorithm>
#include <chrono>

#include "driver/i2s_std.h"
#include "driver/i2s_tdm.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"

namespace beachref::voice {

namespace {

constexpr const char* kTag = "audio";
constexpr int kDefaultVolume = 100;
constexpr float kDefaultMicGainDb = 30.0f;
// The echo reference (ES7210 input 3, TDM slot 1) is a line-level copy of the
// speaker signal: at mic gain it clips (measured: full scale at volume 70).
constexpr float kReferenceGainDb = 0.0f;

esp_codec_dev_handle_t dev(void* p) { return static_cast<esp_codec_dev_handle_t>(p); }

/// Everything begin() created, released on any failure (ok() keeps them).
struct Parts {
  i2s_chan_handle_t tx = nullptr, rx = nullptr;
  bool tx_on = false, rx_on = false;
  const audio_codec_data_if_t* data_if = nullptr;
  const audio_codec_gpio_if_t* gpio_if = nullptr;
  const audio_codec_ctrl_if_t* ctrl_out = nullptr;
  const audio_codec_ctrl_if_t* ctrl_in = nullptr;
  const audio_codec_if_t* out_if = nullptr;
  const audio_codec_if_t* in_if = nullptr;
  esp_codec_dev_handle_t spk = nullptr, mic = nullptr;
  bool spk_open = false;
  bool kept = false;

  void ok() { kept = true; }
  ~Parts() {
    if (kept) return;
    if (spk_open) esp_codec_dev_close(spk);
    if (mic) esp_codec_dev_delete(mic);
    if (spk) esp_codec_dev_delete(spk);
    if (in_if) audio_codec_delete_codec_if(in_if);
    if (out_if) audio_codec_delete_codec_if(out_if);
    if (ctrl_in) audio_codec_delete_ctrl_if(ctrl_in);
    if (ctrl_out) audio_codec_delete_ctrl_if(ctrl_out);
    if (gpio_if) audio_codec_delete_gpio_if(gpio_if);
    if (data_if) audio_codec_delete_data_if(data_if);
    if (rx_on) i2s_channel_disable(rx);
    if (tx_on) i2s_channel_disable(tx);
    if (rx) i2s_del_channel(rx);  // the DMA buffers (~17 KB internal) go back
    if (tx) i2s_del_channel(tx);
  }
};

}  // namespace

bool AudioIo::begin(i2c_master_bus_handle_t bus, const AudioPins& pins) {
  if (ready()) return true;
  // I2S0 master, one clock for both directions (the codecs are slaves). TX
  // standard I2S to the ES8311, RX TDM with 4 slots from the ES7210. The TX
  // channel sends silence when nothing is written (auto_clear).
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear = true;
  Parts p;
  esp_err_t err = i2s_new_channel(&chan_cfg, &p.tx, &p.rx);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "I2S channels: %s", esp_err_to_name(err));
    return false;
  }
  i2s_std_config_t std_cfg = {};
  std_cfg.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(kSampleRate);
  std_cfg.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO);
  std_cfg.gpio_cfg.mclk = static_cast<gpio_num_t>(pins.mclk);
  std_cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(pins.bclk);
  std_cfg.gpio_cfg.ws = static_cast<gpio_num_t>(pins.ws);
  std_cfg.gpio_cfg.dout = static_cast<gpio_num_t>(pins.dout);
  std_cfg.gpio_cfg.din = I2S_GPIO_UNUSED;
  i2s_tdm_config_t tdm_cfg = {};
  tdm_cfg.clk_cfg = I2S_TDM_CLK_DEFAULT_CONFIG(kSampleRate);
  tdm_cfg.clk_cfg.bclk_div = 8;
  tdm_cfg.slot_cfg = I2S_TDM_PHILIPS_SLOT_DEFAULT_CONFIG(
      I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO,
      static_cast<i2s_tdm_slot_mask_t>(I2S_TDM_SLOT0 | I2S_TDM_SLOT1 | I2S_TDM_SLOT2 | I2S_TDM_SLOT3));
  tdm_cfg.gpio_cfg.mclk = static_cast<gpio_num_t>(pins.mclk);
  tdm_cfg.gpio_cfg.bclk = static_cast<gpio_num_t>(pins.bclk);
  tdm_cfg.gpio_cfg.ws = static_cast<gpio_num_t>(pins.ws);
  tdm_cfg.gpio_cfg.dout = I2S_GPIO_UNUSED;
  tdm_cfg.gpio_cfg.din = static_cast<gpio_num_t>(pins.din);
  err = i2s_channel_init_std_mode(p.tx, &std_cfg);
  if (err == ESP_OK) err = i2s_channel_init_tdm_mode(p.rx, &tdm_cfg);
  if (err == ESP_OK) p.tx_on = (err = i2s_channel_enable(p.tx)) == ESP_OK;
  if (err == ESP_OK) p.rx_on = (err = i2s_channel_enable(p.rx)) == ESP_OK;
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "I2S setup: %s", esp_err_to_name(err));
    return false;
  }

  audio_codec_i2s_cfg_t i2s_cfg = {};
  i2s_cfg.port = I2S_NUM_0;
  i2s_cfg.rx_handle = p.rx;
  i2s_cfg.tx_handle = p.tx;
  p.data_if = audio_codec_new_i2s_data(&i2s_cfg);
  p.gpio_if = audio_codec_new_gpio();
  if (!p.data_if || !p.gpio_if) {
    ESP_LOGE(kTag, "codec interfaces: out of memory");
    return false;
  }

  // Speaker: ES8311 DAC, I2S slave with MCLK, amplifier enable pin active high.
  audio_codec_i2c_cfg_t i2c_out = {};
  i2c_out.port = 0;
  i2c_out.addr = ES8311_CODEC_DEFAULT_ADDR;
  i2c_out.bus_handle = bus;
  p.ctrl_out = audio_codec_new_i2c_ctrl(&i2c_out);
  es8311_codec_cfg_t es8311 = {};
  es8311.ctrl_if = p.ctrl_out;
  es8311.gpio_if = p.gpio_if;
  es8311.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
  es8311.pa_pin = static_cast<int16_t>(pins.pa_enable);
  es8311.pa_reverted = false;
  es8311.master_mode = false;
  es8311.use_mclk = true;
  es8311.hw_gain.pa_voltage = 5.0f;
  es8311.hw_gain.codec_dac_voltage = 3.3f;
  p.out_if = p.ctrl_out ? es8311_codec_new(&es8311) : nullptr;
  if (!p.out_if) {
    ESP_LOGE(kTag, "ES8311 speaker codec not found at I2C 0x%02x", ES8311_CODEC_DEFAULT_ADDR >> 1);
    return false;
  }

  // Microphones: ES7210 ADC.
  audio_codec_i2c_cfg_t i2c_in = {};
  i2c_in.port = 0;
  i2c_in.addr = ES7210_CODEC_DEFAULT_ADDR;
  i2c_in.bus_handle = bus;
  p.ctrl_in = audio_codec_new_i2c_ctrl(&i2c_in);
  es7210_codec_cfg_t es7210 = {};
  es7210.ctrl_if = p.ctrl_in;
  es7210.mic_selected = ES7210_SEL_MIC1 | ES7210_SEL_MIC2 | ES7210_SEL_MIC3 | ES7210_SEL_MIC4;
  p.in_if = p.ctrl_in ? es7210_codec_new(&es7210) : nullptr;
  if (!p.in_if) {
    ESP_LOGE(kTag, "ES7210 mic ADC not found at I2C 0x%02x", ES7210_CODEC_DEFAULT_ADDR >> 1);
    return false;
  }

  esp_codec_dev_cfg_t out_cfg = {};
  out_cfg.dev_type = ESP_CODEC_DEV_TYPE_OUT;
  out_cfg.codec_if = p.out_if;
  out_cfg.data_if = p.data_if;
  p.spk = esp_codec_dev_new(&out_cfg);
  esp_codec_dev_cfg_t in_cfg = {};
  in_cfg.dev_type = ESP_CODEC_DEV_TYPE_IN;
  in_cfg.codec_if = p.in_if;
  in_cfg.data_if = p.data_if;
  p.mic = esp_codec_dev_new(&in_cfg);
  if (!p.spk || !p.mic) {
    ESP_LOGE(kTag, "codec devices: out of memory");
    return false;
  }

  esp_codec_dev_sample_info_t out_fs = {};
  out_fs.sample_rate = kSampleRate;
  out_fs.channel = 1;
  out_fs.bits_per_sample = 16;
  int rc = esp_codec_dev_open(p.spk, &out_fs);
  if (rc != ESP_CODEC_DEV_OK) {
    ESP_LOGE(kTag, "speaker open failed (%d)", rc);
    return false;
  }
  p.spk_open = true;
  esp_codec_dev_sample_info_t in_fs = {};
  in_fs.sample_rate = kSampleRate;
  in_fs.channel = kInChannels;
  in_fs.channel_mask = ESP_CODEC_DEV_MAKE_CHANNEL_MASK(0) | ESP_CODEC_DEV_MAKE_CHANNEL_MASK(1) |
                       ESP_CODEC_DEV_MAKE_CHANNEL_MASK(2) | ESP_CODEC_DEV_MAKE_CHANNEL_MASK(3);
  in_fs.bits_per_sample = 16;
  rc = esp_codec_dev_open(p.mic, &in_fs);
  if (rc != ESP_CODEC_DEV_OK) {
    ESP_LOGE(kTag, "mic open failed (%d)", rc);
    return false;
  }
  p.ok();  // kept for the board's lifetime
  speaker_ = p.spk;
  mics_ = p.mic;
  set_volume(kDefaultVolume);
  set_mic_gain(kDefaultMicGainDb);
  ESP_LOGI(kTag, "ready: ES8311 speaker (mono) + ES7210 (TDM, %u slots), %u Hz, 16 bit",
           static_cast<unsigned>(kInChannels), static_cast<unsigned>(kSampleRate));
  return true;
}

bool AudioIo::play(const int16_t* mono, std::size_t samples) {
  if (!ready()) return false;
  std::lock_guard<std::mutex> lock(out_mu_);
  constexpr std::size_t kChunk = 512;
  for (std::size_t at = 0; at < samples; at += kChunk) {
    const std::size_t n = std::min(kChunk, samples - at);
    // esp_codec_dev takes a non-const buffer but only reads it.
    if (esp_codec_dev_write(dev(speaker_), const_cast<int16_t*>(mono + at), static_cast<int>(n * sizeof(int16_t))) !=
        ESP_CODEC_DEV_OK) {
      ESP_LOGW(kTag, "speaker write failed");
      return false;
    }
  }
  return true;
}

bool AudioIo::play_async(std::vector<int16_t> mono, uint32_t delay_ms) {
  if (!ready()) return false;
  std::lock_guard<std::mutex> lock(job_mu_);
  if (job_busy_) return false;
  if (!worker_) {
    // Stack in PSRAM: it only writes to I2S (no flash access).
    TaskHandle_t t = nullptr;
    if (xTaskCreatePinnedToCoreWithCaps(play_worker, "play", 4096, this, 4, &t, tskNO_AFFINITY, MALLOC_CAP_SPIRAM) !=
        pdPASS)
      return false;
    worker_ = t;
  }
  job_mono_ = std::move(mono);
  job_delay_ms_ = delay_ms;
  job_busy_ = true;
  xTaskNotifyGive(static_cast<TaskHandle_t>(worker_));
  return true;
}

void AudioIo::play_worker(void* self) {
  auto* io = static_cast<AudioIo*>(self);
  for (;;) {
    ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
    std::vector<int16_t> mono;
    uint32_t delay_ms = 0;
    {
      std::lock_guard<std::mutex> lock(io->job_mu_);
      mono.swap(io->job_mono_);
      delay_ms = io->job_delay_ms_;
    }
    if (delay_ms) vTaskDelay(pdMS_TO_TICKS(delay_ms));
    io->play(mono);
    std::lock_guard<std::mutex> lock(io->job_mu_);
    io->job_busy_ = false;
  }
}

bool AudioIo::record(int16_t* out, std::size_t frames) {
  if (!ready()) return false;
  if (!streaming_.load()) return read_i2s(out, frames);
  std::unique_lock<std::mutex> lock(cap_mu_);
  if (cap_out_) return false;  // one recording at a time
  cap_out_ = out;
  cap_frames_ = frames;
  cap_done_ = 0;
  const auto wait = std::chrono::milliseconds(1000 * frames / kSampleRate + 2000);
  const bool full = cap_cv_.wait_for(lock, wait, [&] { return cap_done_ >= cap_frames_; });
  cap_out_ = nullptr;
  return full;
}

bool AudioIo::stream_read(int16_t* out, std::size_t frames) {
  if (!ready()) return false;
  streaming_.store(true);
  if (!read_i2s(out, frames)) return false;
  std::lock_guard<std::mutex> lock(cap_mu_);
  if (cap_out_ && cap_done_ < cap_frames_) {
    const std::size_t n = std::min(frames, cap_frames_ - cap_done_);
    std::copy(out, out + n * kInChannels, cap_out_ + cap_done_ * kInChannels);
    cap_done_ += n;
    if (cap_done_ >= cap_frames_) cap_cv_.notify_all();
  }
  return true;
}

bool AudioIo::read_i2s(int16_t* out, std::size_t frames) {
  std::lock_guard<std::mutex> lock(in_mu_);
  constexpr std::size_t kChunkFrames = 512;
  for (std::size_t at = 0; at < frames; at += kChunkFrames) {
    const std::size_t n = std::min(kChunkFrames, frames - at);
    if (esp_codec_dev_read(dev(mics_), out + at * kInChannels, static_cast<int>(n * kInChannels * sizeof(int16_t))) !=
        ESP_CODEC_DEV_OK) {
      ESP_LOGW(kTag, "mic read failed");
      return false;
    }
  }
  return true;
}

void AudioIo::set_volume(int percent) {
  if (!speaker_) return;
  percent = std::clamp(percent, 0, 100);
  std::lock_guard<std::mutex> lock(out_mu_);
  esp_codec_dev_set_out_mute(dev(speaker_), percent == 0);
  esp_codec_dev_set_out_vol(dev(speaker_), percent);
}

void AudioIo::set_mic_gain(float db) {
  if (!mics_) return;
  std::lock_guard<std::mutex> lock(in_mu_);
  esp_codec_dev_set_in_gain(dev(mics_), db);
  // Gain masks use the ES7210's input numbers (bit 2 = input 3), not TDM slots.
  esp_codec_dev_set_in_channel_gain(dev(mics_), ESP_CODEC_DEV_MAKE_CHANNEL_MASK(2), kReferenceGainDb);
}

}  // namespace beachref::voice
