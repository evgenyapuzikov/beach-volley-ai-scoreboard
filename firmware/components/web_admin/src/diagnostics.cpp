// SPDX-License-Identifier: MIT
//
// Board diagnostics for the admin page's Debug section (GET /api/v1/debug):
// the last log lines (copied from every ESP_LOG through esp_log_set_vprintf),
// app version, uptime, the reason of the last restart, memory, and the summary
// of a saved crash dump (CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH). The full dump is
// read over USB: `idf.py coredump-info` (docs/firmware.md, "Debugging").
#include <cinttypes>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>

#include "admin_core/log_ring.hpp"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.hpp"
#include "match_engine/json_writer.hpp"
#include "sdkconfig.h"
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
#include "esp_core_dump.h"
#endif

namespace beachref::web {

using json::JsonWriter;

namespace {

constexpr std::size_t kLogBytes = 16 * 1024;
admin::LogRing* g_ring = nullptr;
vprintf_like_t g_serial = nullptr;  // the previous output (UART / USB console)
constexpr uintptr_t kRingStackNeed = 1536;  // line buffer + vsnprintf, with margin

/// Whether this log call may also go to the ring: a task (not an interrupt,
/// the scheduler running: LogRing takes a mutex) with stack to spare for
/// the line buffer and vsnprintf. Otherwise the line only goes to serial.
bool ring_ok() {
  if (xTaskGetSchedulerState() != taskSCHEDULER_RUNNING || xPortInIsrContext()) return false;
  const StackType_t* start = xTaskGetStackStart(nullptr);
  if (!start) return false;
  uint8_t here = 0;
  const uintptr_t sp = reinterpret_cast<uintptr_t>(&here);
  const uintptr_t low = reinterpret_cast<uintptr_t>(start);  // the stack grows down to here
  return sp > low && sp - low > kRingStackNeed;
}

int capture_vprintf(const char* fmt, va_list args) {
  if (g_ring && ring_ok()) {
    char line[192];  // small: log calls come from tasks with small stacks
    va_list copy;
    va_copy(copy, args);
    const int n = std::vsnprintf(line, sizeof line, fmt, copy);
    va_end(copy);
    if (n > 0) {
      const std::size_t len = static_cast<std::size_t>(n) < sizeof line ? static_cast<std::size_t>(n) : sizeof line - 1;
      g_ring->append(line, len);
      if (static_cast<std::size_t>(n) >= sizeof line) g_ring->append("...\n", 4);
    }
  }
  return g_serial ? g_serial(fmt, args) : std::vprintf(fmt, args);
}

const char* reset_reason_name(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "power_on";
    case ESP_RST_EXT: return "external_pin";
    case ESP_RST_SW: return "software";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT: return "interrupt_watchdog";
    case ESP_RST_TASK_WDT: return "task_watchdog";
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_DEEPSLEEP: return "deep_sleep";
    case ESP_RST_BROWNOUT: return "brownout";
    case ESP_RST_SDIO: return "sdio";
    case ESP_RST_USB: return "usb";
    case ESP_RST_JTAG: return "jtag";
    case ESP_RST_EFUSE: return "efuse";
    case ESP_RST_PWR_GLITCH: return "power_glitch";
    case ESP_RST_CPU_LOCKUP: return "cpu_lockup";
    default: return "unknown";
  }
}

std::string hex32(uint32_t v) {
  char b[12];
  std::snprintf(b, sizeof b, "0x%08" PRIx32, v);
  return b;
}

/// The saved crash dump's summary as JSON, or "null" if there is none.
std::string crash_json() {
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
  if (esp_core_dump_image_check() != ESP_OK) return "null";
  static esp_core_dump_summary_t summary;  // ~200 bytes: off the HTTP task's stack
  JsonWriter w;
  w.begin_object();
  if (esp_core_dump_get_summary(&summary) == ESP_OK) {
    w.kv("task", std::string(summary.exc_task, strnlen(summary.exc_task, sizeof summary.exc_task)));
    w.kv("pc", hex32(summary.exc_pc));
    w.key("backtrace").begin_array();
    for (uint32_t i = 0; i < summary.exc_bt_info.depth && i < 16; ++i) w.value(hex32(summary.exc_bt_info.bt[i]));
    w.end_array();
    w.kv("backtrace_corrupted", summary.exc_bt_info.corrupted);
  }
  char reason[96] = {};
  if (esp_core_dump_get_panic_reason(reason, sizeof reason) == ESP_OK) w.kv("reason", reason);
  w.end_object();
  return std::move(w).str();
#else
  return "null";
#endif
}

}  // namespace

void start_log_capture() {
  if (g_ring) return;
  // PSRAM: internal SRAM stays free for TLS, audio AEC and wake word.
  void* mem = heap_caps_malloc(kLogBytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  std::size_t size = kLogBytes;
  if (!mem) {
    size = 4 * 1024;  // no PSRAM (QEMU, or a PSRAM fault): a smaller log
    mem = heap_caps_malloc(size, MALLOC_CAP_8BIT);
  }
  if (!mem) return;
  static admin::LogRing ring(static_cast<char*>(mem), size);
  g_ring = &ring;
  g_serial = esp_log_set_vprintf(capture_vprintf);
}

std::string EspDiagnostics::info_json() {
  const esp_app_desc_t* app = esp_app_get_description();
  JsonWriter w;
  w.begin_object();
  w.kv("version", app->version).kv("idf", app->idf_ver);
  w.kv("built", std::string(app->date) + " " + app->time);
  w.kv("uptime_s", static_cast<uint64_t>(esp_timer_get_time() / 1000000));
  w.kv("reset_reason", reset_reason_name(esp_reset_reason()));
  w.key("heap").begin_object();
  w.kv("internal_free", static_cast<uint64_t>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)));
  w.kv("internal_min_free", static_cast<uint64_t>(heap_caps_get_minimum_free_size(MALLOC_CAP_INTERNAL)));
  w.kv("internal_largest", static_cast<uint64_t>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL)));
  w.kv("psram_free", static_cast<uint64_t>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM)));
  w.end_object();
  w.key("crash").raw_json(crash_json());
  const std::string hw = deps_.hardware_json ? deps_.hardware_json() : std::string();
  w.key("hardware").raw_json(hw.empty() ? "null" : hw);
  w.end_object();
  return std::move(w).str();
}

std::string EspDiagnostics::log_text() { return g_ring ? g_ring->text() : std::string(); }

bool EspDiagnostics::clear_crash() {
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
  if (esp_core_dump_image_check() != ESP_OK) return false;
  return esp_core_dump_image_erase() == ESP_OK;
#else
  return false;
#endif
}

void log_boot_reason() {
  const esp_reset_reason_t r = esp_reset_reason();
  if (r == ESP_RST_POWERON || r == ESP_RST_SW) {
    ESP_LOGI(kTag, "last restart: %s", reset_reason_name(r));
  } else {
    ESP_LOGW(kTag, "last restart: %s", reset_reason_name(r));
  }
#if CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH
  if (esp_core_dump_image_check() == ESP_OK)
    ESP_LOGW(kTag, "a crash dump is saved: admin page, Settings, Debug; or `idf.py coredump-info` over USB");
#endif
}

}  // namespace beachref::web
