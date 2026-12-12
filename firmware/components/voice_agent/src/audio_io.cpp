// SPDX-License-Identifier: MIT
#include "voice_agent/audio_io.hpp"

#include <algorithm>
#include <memory>
#include <new>

#include "driver/i2s_std.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace beachref::voice {

namespace {

constexpr const char* kTag = "audio";
constexpr int kDefaultVolume = 100;
constexpr float kDefaultMicGainDb = 30.0f;

esp_codec_dev_handle_t dev(void* p) { return static_cast<esp_codec_dev_handle_t>(p); }

struct AsyncPlay {
  AudioIo* io;
  std::vector<int16_t> mono;
  uint32_t delay_ms;
};

void async_play_task(void* arg) {
  std::unique_ptr<AsyncPlay> job(static_cast<AsyncPlay*>(arg));
  if (job->delay_ms) vTaskDelay(pdMS_TO_TICKS(job->delay_ms));
  job->io->play(job->mono);
  job.reset();
  vTaskDelete(nullptr);
}

}  // namespace

bool AudioIo::begin(i2c_master_bus_handle_t bus, const AudioPins& pins) {
  if (ready()) return true;
  // I2S0 master, one clock for both directions (the codecs are slaves). The
  // TX channel sends silence when nothing is written (auto_clear).
  i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
  chan_cfg.auto_clear = true;
  i2s_chan_handle_t tx = nullptr;
  i2s_chan_handle_t rx = nullptr;
  esp_err_t err = i2s_new_channel(&chan_cfg, &tx, &rx);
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
  std_cfg.gpio_cfg.din = static_cast<gpio_num_t>(pins.din);
  for (i2s_chan_handle_t ch : {tx, rx}) {
    err = i2s_channel_init_std_mode(ch, &std_cfg);
    if (err == ESP_OK) err = i2s_channel_enable(ch);
    if (err != ESP_OK) {
      ESP_LOGE(kTag, "I2S %s: %s", ch == tx ? "TX" : "RX", esp_err_to_name(err));
      return false;
    }
  }

  audio_codec_i2s_cfg_t i2s_cfg = {};
  i2s_cfg.port = I2S_NUM_0;
  i2s_cfg.rx_handle = rx;
  i2s_cfg.tx_handle = tx;
  const audio_codec_data_if_t* data_if = audio_codec_new_i2s_data(&i2s_cfg);
  const audio_codec_gpio_if_t* gpio_if = audio_codec_new_gpio();
  if (!data_if || !gpio_if) {
    ESP_LOGE(kTag, "codec interfaces: out of memory");
    return false;
  }

  // Speaker: ES8311 DAC, I2S slave with MCLK, amplifier enable pin active high.
  audio_codec_i2c_cfg_t i2c_out = {};
  i2c_out.port = 0;
  i2c_out.addr = ES8311_CODEC_DEFAULT_ADDR;
  i2c_out.bus_handle = bus;
  const audio_codec_ctrl_if_t* ctrl_out = audio_codec_new_i2c_ctrl(&i2c_out);
  es8311_codec_cfg_t es8311 = {};
  es8311.ctrl_if = ctrl_out;
  es8311.gpio_if = gpio_if;
  es8311.codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC;
  es8311.pa_pin = static_cast<int16_t>(pins.pa_enable);
  es8311.pa_reverted = false;
  es8311.master_mode = false;
  es8311.use_mclk = true;
  es8311.hw_gain.pa_voltage = 5.0f;
  es8311.hw_gain.codec_dac_voltage = 3.3f;
  const audio_codec_if_t* out_if = ctrl_out ? es8311_codec_new(&es8311) : nullptr;
  if (!out_if) {
    ESP_LOGE(kTag, "ES8311 speaker codec not found at I2C 0x%02x", ES8311_CODEC_DEFAULT_ADDR >> 1);
    return false;
  }

  // Microphones: ES7210 ADC.
  audio_codec_i2c_cfg_t i2c_in = {};
  i2c_in.port = 0;
  i2c_in.addr = ES7210_CODEC_DEFAULT_ADDR;
  i2c_in.bus_handle = bus;
  const audio_codec_ctrl_if_t* ctrl_in = audio_codec_new_i2c_ctrl(&i2c_in);
  es7210_codec_cfg_t es7210 = {};
  es7210.ctrl_if = ctrl_in;
  const audio_codec_if_t* in_if = ctrl_in ? es7210_codec_new(&es7210) : nullptr;
  if (!in_if) {
    ESP_LOGE(kTag, "ES7210 mic ADC not found at I2C 0x%02x", ES7210_CODEC_DEFAULT_ADDR >> 1);
    return false;
  }

  esp_codec_dev_cfg_t out_cfg = {};
  out_cfg.dev_type = ESP_CODEC_DEV_TYPE_OUT;
  out_cfg.codec_if = out_if;
  out_cfg.data_if = data_if;
  esp_codec_dev_handle_t spk = esp_codec_dev_new(&out_cfg);
  esp_codec_dev_cfg_t in_cfg = {};
  in_cfg.dev_type = ESP_CODEC_DEV_TYPE_IN;
  in_cfg.codec_if = in_if;
  in_cfg.data_if = data_if;
  esp_codec_dev_handle_t mic = esp_codec_dev_new(&in_cfg);
  if (!spk || !mic) {
    ESP_LOGE(kTag, "codec devices: out of memory");
    return false;
  }

  esp_codec_dev_sample_info_t fs = {};
  fs.sample_rate = kSampleRate;
  fs.channel = kChannels;
  fs.bits_per_sample = 16;
  int rc = esp_codec_dev_open(spk, &fs);
  if (rc != ESP_CODEC_DEV_OK) {
    ESP_LOGE(kTag, "speaker open failed (%d)", rc);
    return false;
  }
  rc = esp_codec_dev_open(mic, &fs);
  if (rc != ESP_CODEC_DEV_OK) {
    ESP_LOGE(kTag, "mic open failed (%d)", rc);
    esp_codec_dev_close(spk);
    return false;
  }
  speaker_ = spk;
  mics_ = mic;
  set_volume(kDefaultVolume);
  set_mic_gain(kDefaultMicGainDb);
  ESP_LOGI(kTag, "ready: ES8311 speaker + ES7210 mics, %u Hz, %u ch, 16 bit", static_cast<unsigned>(kSampleRate),
           static_cast<unsigned>(kChannels));
  return true;
}

bool AudioIo::play(const int16_t* mono, std::size_t samples) {
  if (!ready()) return false;
  std::lock_guard<std::mutex> lock(out_mu_);
  constexpr std::size_t kFrames = 256;
  int16_t buf[kFrames * 2];
  for (std::size_t at = 0; at < samples; at += kFrames) {
    const std::size_t n = std::min(kFrames, samples - at);
    for (std::size_t i = 0; i < n; ++i) buf[2 * i] = buf[2 * i + 1] = mono[at + i];
    if (esp_codec_dev_write(dev(speaker_), buf, static_cast<int>(n * 2 * sizeof(int16_t))) != ESP_CODEC_DEV_OK) {
      ESP_LOGW(kTag, "speaker write failed");
      return false;
    }
  }
  return true;
}

bool AudioIo::play_async(std::vector<int16_t> mono, uint32_t delay_ms) {
  if (!ready()) return false;
  auto* job = new (std::nothrow) AsyncPlay{this, std::move(mono), delay_ms};
  if (!job) return false;
  if (xTaskCreate(async_play_task, "play", 4096, job, 4, nullptr) != pdPASS) {
    delete job;
    return false;
  }
  return true;
}

bool AudioIo::record(int16_t* out, std::size_t frames) {
  if (!ready()) return false;
  std::lock_guard<std::mutex> lock(in_mu_);
  constexpr std::size_t kChunkFrames = 512;
  for (std::size_t at = 0; at < frames; at += kChunkFrames) {
    const std::size_t n = std::min(kChunkFrames, frames - at);
    if (esp_codec_dev_read(dev(mics_), out + at * kChannels, static_cast<int>(n * kChannels * sizeof(int16_t))) !=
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
}

}  // namespace beachref::voice
