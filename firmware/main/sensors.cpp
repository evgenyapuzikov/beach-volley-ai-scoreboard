// SPDX-License-Identifier: MIT
#include "sensors.hpp"

#include <sys/time.h>

#include <atomic>
#include <ctime>

#include "admin_core/board_chips.hpp"
#include "engine_host.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_sntp.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

namespace beachref::fw {

namespace chips = admin::chips;

namespace {

constexpr const char* kTag = "sensors";
constexpr uint32_t kBusHz = 100000;
constexpr int kTimeoutMs = 50;
constexpr TickType_t kPeriod = pdMS_TO_TICKS(10000);
constexpr int kFailuresBeforeInvalid = 3;  // ~30 s without a reading: no climate

i2c_master_dev_handle_t g_shtc3 = nullptr;
i2c_master_dev_handle_t g_rtc = nullptr;
EngineHost* g_host = nullptr;
std::atomic<const char*> g_rtc_state{"missing"};
std::atomic<bool> g_shtc3_ok{false};

i2c_master_dev_handle_t add_device(i2c_master_bus_handle_t bus, uint8_t address) {
  if (i2c_master_probe(bus, address, kTimeoutMs) != ESP_OK) return nullptr;
  i2c_device_config_t cfg = {};
  cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
  cfg.device_address = address;
  cfg.scl_speed_hz = kBusHz;
  i2c_master_dev_handle_t dev = nullptr;
  return i2c_master_bus_add_device(bus, &cfg, &dev) == ESP_OK ? dev : nullptr;
}

bool shtc3_command(uint16_t cmd) {
  const uint8_t b[2] = {static_cast<uint8_t>(cmd >> 8), static_cast<uint8_t>(cmd & 0xFF)};
  return i2c_master_transmit(g_shtc3, b, sizeof b, kTimeoutMs) == ESP_OK;
}

bool read_climate(double* t, double* rh) {
  if (!shtc3_command(chips::kShtc3Wakeup)) return false;
  // vTaskDelay(n) waits between n-1 and n ticks (it ends on a tick), so one
  // tick more than the time needed.
  vTaskDelay(pdMS_TO_TICKS(1) + 1);  // wake-up takes 240 us
  bool ok = shtc3_command(chips::kShtc3MeasureTFirst);
  uint8_t raw[6] = {};
  if (ok) {
    vTaskDelay(pdMS_TO_TICKS(chips::kShtc3MeasureMs) + 1);
    ok = i2c_master_receive(g_shtc3, raw, sizeof raw, kTimeoutMs) == ESP_OK && chips::shtc3_decode(raw, t, rh);
  }
  shtc3_command(chips::kShtc3Sleep);  // ~0.3 uA between readings
  return ok;
}

bool rtc_read(uint8_t reg, uint8_t* out, std::size_t len) {
  return i2c_master_transmit_receive(g_rtc, &reg, 1, out, len, kTimeoutMs) == ESP_OK;
}

void rtc_write_now() {
  const std::time_t now = std::time(nullptr);
  uint8_t buf[1 + chips::kRtcTimeBytes] = {chips::kRtcSeconds};
  if (!chips::rtc_encode(static_cast<int64_t>(now), buf + 1)) return;
  // Running, 24 h mode; the other Control_1 bits (load capacitance) stay.
  uint8_t ctl = 0;
  if (rtc_read(chips::kRtcControl1, &ctl, 1) && (ctl & 0x22)) {
    const uint8_t w[2] = {chips::kRtcControl1, static_cast<uint8_t>(ctl & ~0x22)};
    i2c_master_transmit(g_rtc, w, sizeof w, kTimeoutMs);
  }
  if (i2c_master_transmit(g_rtc, buf, sizeof buf, kTimeoutMs) == ESP_OK) {
    g_rtc_state.store("set from the internet");
    ESP_LOGI(kTag, "clock chip set from the internet time");
  } else {
    ESP_LOGW(kTag, "clock chip: write failed");
  }
}

void sensor_task(void* /*arg*/) {
  int failures = kFailuresBeforeInvalid;  // invalid until the first reading
  for (;;) {
    if (g_shtc3) {
      voice::ClimateReading r;
      if (read_climate(&r.temperature_c, &r.humidity_pct)) {
        r.valid = true;
        failures = 0;
        g_shtc3_ok.store(true);
        g_host->set_climate(r);
        ESP_LOGD(kTag, "box %.1f C, %.0f %% RH", r.temperature_c, r.humidity_pct);
      } else if (++failures == kFailuresBeforeInvalid) {
        ESP_LOGW(kTag, "SHTC3: no reading for %d tries", kFailuresBeforeInvalid);
        g_shtc3_ok.store(false);
        g_host->set_climate(voice::ClimateReading{});  // no climate, no dimming for heat
      }
    }
    // SNTP reports COMPLETED once per sync, then goes back to RESET.
    if (g_rtc && esp_sntp_get_sync_status() == SNTP_SYNC_STATUS_COMPLETED) rtc_write_now();
    vTaskDelay(kPeriod);
  }
}

}  // namespace

bool rtc_restore(i2c_master_bus_handle_t bus) {
  if (!bus) return false;
  if (!g_rtc) g_rtc = add_device(bus, chips::kRtcAddress);
  if (!g_rtc) {
    ESP_LOGW(kTag, "clock chip (PCF85063, 0x51) not found");
    return false;
  }
  uint8_t regs[chips::kRtcTimeBytes] = {};
  int64_t t = 0;
  if (!rtc_read(chips::kRtcSeconds, regs, sizeof regs) || !chips::rtc_decode(regs, &t)) {
    g_rtc_state.store("lost");
    ESP_LOGW(kTag, "clock chip lost the time (no coin cell?): history needs the internet time until it is set");
    return false;
  }
  timeval tv = {};
  tv.tv_sec = static_cast<time_t>(t);
  settimeofday(&tv, nullptr);
  g_rtc_state.store("kept");
  char text[32];
  const std::time_t now = tv.tv_sec;
  std::tm utc = {};
  gmtime_r(&now, &utc);
  std::strftime(text, sizeof text, "%Y-%m-%d %H:%M:%S", &utc);
  ESP_LOGI(kTag, "time from the clock chip: %s UTC", text);
  return true;
}

void start_sensors(i2c_master_bus_handle_t bus, EngineHost& host) {
  if (!bus) return;
  g_host = &host;
  g_shtc3 = add_device(bus, chips::kShtc3Address);
  if (!g_rtc) g_rtc = add_device(bus, chips::kRtcAddress);
  if (!g_shtc3) ESP_LOGW(kTag, "climate sensor (SHTC3, 0x70) not found: no box temperature, no overheat dimming");
  if (!g_shtc3 && !g_rtc) return;
  // Stack in PSRAM: I2C only, never flash.
  if (xTaskCreatePinnedToCoreWithCaps(sensor_task, "sensors", 3072, nullptr, 2, nullptr, tskNO_AFFINITY,
                                      MALLOC_CAP_SPIRAM) != pdPASS)
    ESP_LOGE(kTag, "cannot start the sensor task");
}

const char* rtc_state() { return g_rtc_state.load(); }
bool climate_sensor_ok() { return g_shtc3_ok.load(); }

}  // namespace beachref::fw
