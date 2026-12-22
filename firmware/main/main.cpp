// SPDX-License-Identifier: MIT
//
// BeachRef firmware entry point.
//
//   * EngineHost owns the match (pure match_engine + voice_core + display_ui).
//   * display task: ~30 fps snapshot -> render_frame -> panel (HUB75 on the
//     board, a virtual screen in QEMU: panel.hpp), and a copy for the admin
//     page's board view while it is open (display_ui/frame_tap.hpp).
//   * web_admin: Wi-Fi (saved networks, else the open setup hotspot), the
//     admin page and REST API (admin_core), captive DNS, beachref.local.
//   * demo task (CONFIG_BEACHREF_DEMO_MATCH): scores points so a freshly
//     flashed board shows the whole scoreboard; stops for good as soon as
//     anyone scores through the admin page or the watch app.
//   * I2C bus (codecs, later the SHTC3 sensor and the RTC), scanned at boot;
//     audio (voice_agent::AudioIo): speaker and mics, checked from the admin
//     page's Debug section. Wake word and voice follow in the next 4C steps.
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>
#include <vector>

#include "display_ui/frame_tap.hpp"
#include "display_ui/renderer.hpp"
#include "engine_host.hpp"
#include "sensors.hpp"
#include "match_engine/json_writer.hpp"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "nvs_flash.h"
#include "panel.hpp"
#include "psram_alloc/psram_alloc.hpp"
#include "sdkconfig.h"
#include "web_admin/web_admin.hpp"

#if !CONFIG_BEACHREF_TARGET_QEMU
#include "board_pins.hpp"
#include "driver/i2c_master.h"
#include "ble_watch/ble_watch.hpp"
#include "voice_agent/audio_io.hpp"
#include "voice_agent/clip_player.hpp"
#include "voice_agent/cloud_voice.hpp"
#include "voice_agent/listener.hpp"
#include "voice_core/pcm.hpp"
#endif

namespace {

using namespace beachref;
constexpr const char* kTag = "beachref";

uint64_t now_ms() { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }

std::atomic<bool> g_online{false};  // Wi-Fi connected (the AI referee needs it)

struct DisplayTaskArgs {
  fw::EngineHost* host;
  fw::Panel* panel;
};

/// No panel output (the panel failed to start): frames only reach the admin
/// page's board view.
class OffscreenPanel final : public fw::Panel {
 public:
  bool begin() override { return true; }
  display::ICanvas& canvas() override { return canvas_; }
  void set_brightness(uint8_t) override {}
  const char* name() const override { return "none (board view only)"; }

 private:
  display::MemoryCanvas canvas_{fw::kPanelWidth, fw::kPanelHeight};
};

void display_task(void* arg) {
  auto* a = static_cast<DisplayTaskArgs*>(arg);
  mem::prefer_psram_for_this_task();  // the 30 fps snapshot copies (no flash access here)
  // Everything is drawn through the tee: the panel, plus a copy for the admin
  // page's board view while someone watches it (GET /api/v1/frame).
  static display::TeeCanvas canvas(a->panel->canvas(), a->host->frame_tap());
  const TickType_t period = pdMS_TO_TICKS(1000 / CONFIG_BEACHREF_FRAME_RATE);
  TickType_t last = xTaskGetTickCount();
  int applied_brightness = -1;
  for (;;) {
    const uint64_t t = now_ms();
    const fw::Snapshot s = a->host->snapshot(t);
    canvas.begin_frame(t);
    // Admin setting (day / sunset) x overheat dimming (display_ui/thermal.hpp).
    if (s.brightness != applied_brightness) {
      a->panel->set_brightness(s.brightness);
      applied_brightness = s.brightness;
    }
    const display::Banner* overlay = s.banners.current(t);
    if (s.boot_screen) {
      display::render_boot(canvas, s.boot_text, s.model.device, t - s.boot_started_ms);
      canvas.present();
    } else if (s.pairing_left_s > 0) {
      display::render_pairing(canvas, s.pairing_board, s.pairing_left_s, s.model.device, t);
    } else if (overlay && display::is_overlay_banner(overlay->kind)) {
      display::render_frame(canvas, s.model, s.banners, t);
    } else if (s.tournament.active()) {
      s.tournament.render(canvas, s.model, t);
      canvas.present();
    } else {
      display::render_frame(canvas, s.model, s.banners, t);
    }
    vTaskDelayUntil(&last, period);
  }
}

#if CONFIG_BEACHREF_DEMO_MATCH
void demo_task(void* arg) {
  auto* host = static_cast<fw::EngineHost*>(arg);
  if (!host->call_demo_tool("start_match",
                            R"({"team_a_name":"Sharks","team_a_players":["Kirill","Max"],)"
                            R"("team_b_name":"Gulls","team_b_players":["Olga","Ira"],"best_of_sets":3})",
                            now_ms())) {
    ESP_LOGI(kTag, "demo match stopped: the board is controlled by voice, a watch or the admin page");
    vTaskDeleteWithCaps(nullptr);
  }
  uint32_t rng = 0x2468ACEu;
  for (;;) {
    vTaskDelay(pdMS_TO_TICKS(2500));
    if (host->external_control()) {
      ESP_LOGI(kTag, "demo match stopped: the board is controlled by voice, a watch or the admin page");
      vTaskDeleteWithCaps(nullptr);
    }
    if (host->match_over()) {
      for (int i = 0; i < 20; ++i) {  // let the match-over screen show (~10 s)
        vTaskDelay(pdMS_TO_TICKS(500));
        if (host->external_control()) {
          ESP_LOGI(kTag, "demo match stopped: the board is controlled by voice, a watch or the admin page");
          vTaskDeleteWithCaps(nullptr);
        }
      }
      if (!host->call_demo_tool("reset_match", "{}", now_ms())) {
        ESP_LOGI(kTag, "demo match stopped: the board is controlled by voice, a watch or the admin page");
        vTaskDeleteWithCaps(nullptr);
      }
      continue;
    }
    rng = rng * 1664525u + 1013904223u;
    const bool team_a = (rng >> 16) % 100 < 52;
    const char* reason = ((rng >> 8) % 10 == 0) ? "ace" : "normal";
    char args[64];
    std::snprintf(args, sizeof args, R"({"team":"%s","reason":"%s"})", team_a ? "A" : "B", reason);
    if (!host->call_demo_tool("add_point", args, now_ms())) {
      ESP_LOGI(kTag, "demo match stopped: the board is controlled by voice, a watch or the admin page");
      vTaskDeleteWithCaps(nullptr);
    }
  }
}
#endif

#if !CONFIG_BEACHREF_TARGET_QEMU
// ---- I2C bus and audio ----------------------------------------------------------

voice::AudioIo g_audio;
voice::ClipPlayer g_clips;
voice::Listener g_listener;
voice::CloudVoice g_cloud;
std::string g_i2c_devices = "[]";  // JSON array of the addresses that answered

i2c_master_bus_handle_t start_i2c() {
  i2c_master_bus_config_t cfg = {};
  cfg.i2c_port = I2C_NUM_0;
  cfg.sda_io_num = static_cast<gpio_num_t>(board::kI2cSda);
  cfg.scl_io_num = static_cast<gpio_num_t>(board::kI2cScl);
  cfg.clk_source = I2C_CLK_SRC_DEFAULT;
  cfg.glitch_ignore_cnt = 7;
  cfg.flags.enable_internal_pullup = true;
  i2c_master_bus_handle_t bus = nullptr;
  const esp_err_t err = i2c_new_master_bus(&cfg, &bus);
  if (err != ESP_OK) {
    ESP_LOGE(kTag, "I2C bus: %s", esp_err_to_name(err));
    return nullptr;
  }
  // Which chips answer (expected: ES8311 0x18, ES7210 0x40, plus the RTC,
  // IMU and SHTC3 sensor): logged and shown in the admin page's Debug section.
  std::string list;
  std::string json = "[";
  for (uint16_t addr = 0x08; addr < 0x78; ++addr) {
    if (i2c_master_probe(bus, addr, 20) != ESP_OK) continue;
    char hex[8];
    std::snprintf(hex, sizeof hex, "0x%02x", addr);
    list += list.empty() ? hex : std::string(" ") + hex;
    json += std::string(json.size() > 1 ? "," : "") + "\"" + hex + "\"";
  }
  g_i2c_devices = json + "]";
  ESP_LOGI(kTag, "I2C devices: %s", list.empty() ? "none" : list.c_str());
  return bus;
}

std::vector<int16_t> test_sound(const std::string& name) {
  if (name == "tone") return voice::sine_tone(voice::AudioIo::kSampleRate, 1000.0, 800);
  return voice::referee_whistle(voice::AudioIo::kSampleRate);
}

bool g_clips_ready = false;
std::atomic<bool> g_startup_said{false};

/// "Beach Ref is on", once, at the saved volume: after the admin core has
/// loaded the settings (the speaker starts at 100 %). That is the first
/// network state (the Wi-Fi task) or the end of web::start, whichever is first.
/// ClipPlayer::say replaces what has not started yet, so the first network
/// line is said together with it, in one call.
void say_startup(const char* then = nullptr) {
  if (!g_clips_ready) return;
  const bool first = !g_startup_said.exchange(true);
  if (first && then) g_clips.say({"startup", then});
  else if (first) g_clips.say({"startup"});
  else if (then) g_clips.say({then});
}

/// What the board says when the network changes: connecting (first try
/// only), connected, lost, setup hotspot. Repeats of a state stay quiet.
void say_link_state(web::LinkState state) {
  static bool known = false;
  static web::LinkState last = web::LinkState::Connecting;
  if (known && state == last) {
    say_startup();
    return;
  }
  const bool was_connected = known && last == web::LinkState::Connected;
  known = true;
  last = state;
  switch (state) {
    case web::LinkState::Connecting: say_startup(was_connected ? "wifi_lost" : "wifi_connecting"); break;
    case web::LinkState::Connected: say_startup("wifi_connected"); break;
    case web::LinkState::Setup: say_startup("setup_hotspot"); break;
  }
}

/// Wake word ("Hey Beach Ref") or BOOT button -> one phrase of prompts/commands.json
/// -> the command router (same tools as the LLM, no network needed).
/// The watch link over Bluetooth LE (docs/watch_ble.md): bytes in and out
/// here, the rules in the admin core.
bool start_ble(fw::EngineHost& host) {
  ble::Port port;
  port.revision = [&host] { return host.revision(); };
  port.connected = [](int conn) { web::ble_connected(conn); };
  port.disconnected = [](int conn) { web::ble_disconnected(conn); };
  port.write = [](int conn, const uint8_t* data, std::size_t len) { return web::ble_write(conn, data, len); };
  port.state = [](int conn) { return web::ble_state(conn); };
  port.info = [](int conn) { return web::ble_info(conn); };
  port.set_board_code = [](uint16_t code) { web::ble_set_board_code(code); };
  port.pairing_open = [] { return web::ble_pairing_open(); };
  if (ble::start(std::move(port))) return true;
  ESP_LOGE(kTag, "Bluetooth off (see above): no watches");
  return false;
}

/// The AI referee: speech that is no board phrase goes to Gemini (key and
/// persona from the admin settings), its tools run here, the reply is spoken.
void start_cloud(fw::EngineHost& host) {
  voice::CloudVoice::Hooks h;
  h.config = [](voice::RefereeConfig* c, std::string* why) {
    admin::AdminCore::VoiceConfig v;
    if (!web::voice_config(&v)) {
      *why = "admin service not started";
      return false;
    }
    if (v.provider != "gemini") {
      *why = "provider \"" + v.provider + "\": on the board the AI referee needs Gemini (it hears the clip)";
      return false;
    }
    if (v.api_key.empty()) {
      *why = "no API key (admin page, AI referee)";
      return false;
    }
    c->api_key = v.api_key;
    c->models = v.model;
    c->language = v.language == "en" ? "English" : v.language;
    c->persona_style = voice::CloudVoice::persona_style(v.persona);
    c->system_prompt = voice::CloudVoice::embedded_system_prompt();
    c->tools_json = voice::CloudVoice::embedded_tools();
    return true;
  };
  h.online = [] { return g_online.load(); };
  h.snapshot = [&host] { return host.board_snapshot(); };
  h.exec = [&host](const std::string& name, const std::string& args, std::vector<std::string>* clips) {
    return host.llm_tool(name, args, now_ms(), clips);
  };
  h.say = [](const std::vector<std::string>& clips) { g_clips.say(clips); };
  h.say_pcm = [](std::vector<int16_t> pcm, const std::vector<std::string>& then) {
    g_clips.say_pcm(std::move(pcm), then);
  };
  h.show_text = [&host](const std::string& text) {
    json::JsonWriter w;
    w.begin_object().kv("text", text).kv("seconds", 8).end_object();
    std::vector<std::string> unused;
    host.llm_tool("show_text", std::move(w).str(), now_ms(), &unused);
  };
  h.busy = [&host](bool on) { host.set_listening(on); };
  g_cloud.begin(std::move(h));
}

void start_listener(fw::EngineHost& host) {
  std::string error;
  if (!host.set_commands(voice::Listener::embedded_commands(), &error)) {
    ESP_LOGE(kTag, "prompts/commands.json: %s", error.c_str());
    return;
  }
  voice::Listener::Callbacks cb;
  cb.listening = [&host](bool on) {
    host.set_listening(on);
    if (on) g_clips.say({"chime"});
  };
  cb.command = [&host](const std::string& id, double confidence) {
    // MultiNet reports a phrase only above its own detection threshold; its
    // scores (0.2..0.5 for clear speech) are not on the scale of
    // commands.json's min_confidence (tuned for Vosk), so a detection counts
    // as sure. The raw score is logged.
    const auto r = host.voice_command(id, 1.0, now_ms());
    ESP_LOGI(kTag, "heard \"%s\" (%.2f) -> %s (result %d)", id.c_str(), confidence,
             r.tool.empty() ? "-" : r.tool.c_str(), static_cast<int>(r.kind));
  };
  cb.request = [](const std::vector<int16_t>& clip) {
    if (g_cloud.submit(clip)) return;
    ESP_LOGW(kTag, "the AI referee is still busy with the last request");
    g_clips.say({"say_again"});
  };
  start_cloud(host);
  if (!g_listener.begin(&g_audio, host.commands(), std::move(cb), board::kBootButton)) {
    ESP_LOGE(kTag, "voice commands off (see above)");
  }
}

void start_audio(fw::EngineHost& host, web::Deps& deps) {
  i2c_master_bus_handle_t bus = start_i2c();
  // The clock chip first: the admin core reads the wall clock when it starts.
  fw::rtc_restore(bus);
  fw::start_sensors(bus, host);
  const voice::AudioPins pins{board::kI2sMclk, board::kI2sBclk, board::kI2sWs,
                              board::kI2sDout, board::kI2sDin,  board::kAudioPaEnable};
  if (!bus || !g_audio.begin(bus, pins)) {
    ESP_LOGE(kTag, "audio failed to start (see above); the board stays silent");
  } else if (g_clips.begin(&g_audio)) {
    g_clips_ready = true;  // "Beach Ref is on" waits for the saved volume (say_startup)
    // Scores and calls after every point / undo / new match (any source),
    // the whistle when a timeout or break runs out; the admin volume.
    host.set_speech_listener([](const std::vector<std::string>& clips) { g_clips.say(clips); });
    host.set_volume_listener([](int percent) { g_audio.set_volume(percent); });
    start_listener(host);
    auto panel_link_state = deps.link_state;
    deps.link_state = [panel_link_state](web::LinkState state) {
      if (panel_link_state) panel_link_state(state);
      say_link_state(state);
    };
  }
  deps.has_audio = [] { return g_audio.ready(); };
  deps.play_test_sound = [](const std::string& name) { return g_audio.play(test_sound(name)); };
  deps.record_wav = [](int seconds, const std::string& sound, std::string* wav) {
    const std::size_t frames = voice::AudioIo::kSampleRate * static_cast<std::size_t>(seconds);
    const std::size_t count = frames * voice::AudioIo::kInChannels;
    std::unique_ptr<int16_t, void (*)(void*)> buf(
        static_cast<int16_t*>(heap_caps_malloc(count * sizeof(int16_t), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)),
        heap_caps_free);
    if (!buf) return false;
    // The sound starts a moment in, so the recording has quiet first.
    if (!sound.empty()) g_audio.play_async(test_sound(sound), 500);
    if (!g_audio.record(buf.get(), frames)) return false;
    const auto lv = voice::channel_levels(buf.get(), count, voice::AudioIo::kInChannels);
    ESP_LOGI(kTag, "mic %d s%s, peak / rms per TDM slot: 0 %d/%.0f, 1 %d/%.0f, 2 %d/%.0f, 3 %d/%.0f", seconds,
             sound.empty() ? "" : (" with " + sound).c_str(), lv[0].peak, lv[0].rms, lv[1].peak, lv[1].rms,
             lv[2].peak, lv[2].rms, lv[3].peak, lv[3].rms);
    *wav = voice::wav_file(buf.get(), count, voice::AudioIo::kSampleRate, voice::AudioIo::kInChannels);
    return true;
  };
  deps.hardware_json = [] {
    return std::string(R"({"i2c":)") + g_i2c_devices + R"(,"audio":)" + (g_audio.ready() ? "true" : "false") +
           R"(,"climate_sensor":)" + (fw::climate_sensor_ok() ? "true" : "false") + R"(,"clock_chip":")" +
           fw::rtc_state() + "\"}";
  };
}
#endif

void log_memory(const char* when) {
  ESP_LOGI(kTag, "%s: internal free %u KB (largest block %u KB), PSRAM free %u KB", when,
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024),
           static_cast<unsigned>(heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}

}  // namespace

extern "C" void app_main(void) {
  // The objects built here (engine, admin core with the match history, voice
  // commands) live in PSRAM; internal RAM is kept for TLS, Wi-Fi, BLE and
  // DMA. The store does its flash access on an internal stack anyway.
  mem::prefer_psram_for_this_task();
  web::start_log_capture();  // first: the admin page's Debug section keeps the boot log too
  ESP_LOGI(kTag, "BeachRef firmware starting");
  web::log_boot_reason();
  log_memory("boot");

  // NVS: admin settings, PIN hash, Wi-Fi list and (plain until bring-up)
  // secrets; history and players live on LittleFS (web_admin).
  esp_err_t err = nvs_flash_init();
  if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
    ESP_ERROR_CHECK(nvs_flash_erase());
    err = nvs_flash_init();
  }
  ESP_ERROR_CHECK(err);

  static_assert(CONFIG_BEACHREF_THERMAL_LIMIT_C - 3 > CONFIG_BEACHREF_THERMAL_DIM_START_C,
                "BEACHREF_THERMAL_LIMIT_C must be at least BEACHREF_THERMAL_DIM_START_C + 4");
  display::ThermalLimits thermal;
  thermal.dim_start_c = CONFIG_BEACHREF_THERMAL_DIM_START_C;
  thermal.limit_c = CONFIG_BEACHREF_THERMAL_LIMIT_C;
  thermal.low_c = thermal.limit_c - 3;
  // SHTC3 sensor task: bring-up (I2C pins from the schematic); until then no
  // reading arrives and the panel is never dimmed for heat.
  static fw::EngineHost host(now_ms(), CONFIG_BEACHREF_BRIGHTNESS, thermal);
  host.show_boot_screen("BEACHREF", 4, now_ms());
  display::DeviceStatus device;
  device.wifi = display::WifiState::Connecting;
  host.set_device_status(device);

  // Network side first: it works even if the panel fails to start.
  // Every tool result reaches the admin core (match history).
  host.set_tool_listener([](const std::string& result) { web::on_tool_result(result); });
  host.set_tournament_tool([](const std::string& name) { return web::tournament_tool(name); });
  web::Deps deps;
  deps.match = &host;
  deps.show_text = [](const std::string& text, uint32_t seconds) {
    host.show_boot_screen(text, seconds, now_ms());
  };
  deps.pairing = [](const std::string& board, uint32_t seconds_left) {
    host.set_pairing(board, seconds_left, now_ms());
  };
  deps.tournament = [](const tournament::Tournament& t, bool on_board) { host.set_tournament(t, on_board); };
  deps.link_state = [](web::LinkState state) {
    g_online.store(state == web::LinkState::Connected);
    host.set_wifi_state(state == web::LinkState::Connected    ? display::WifiState::Connected
                        : state == web::LinkState::Connecting ? display::WifiState::Connecting
                                                              : display::WifiState::Disconnected);
  };
#if !CONFIG_BEACHREF_TARGET_QEMU
  start_audio(host, deps);
  log_memory("after audio start");
#endif
  if (!web::start(deps)) ESP_LOGE(kTag, "network start incomplete (see log above); the scoreboard keeps running");
#if !CONFIG_BEACHREF_TARGET_QEMU
  say_startup();
#endif
  log_memory("after network start");

  fw::Panel* panel = &fw::board_panel();
  bool started_ok = true;  // panel and Bluetooth: a new firmware must start them too
  if (!panel->begin()) {
    started_ok = false;
    // Keep drawing anyway: the admin page's board view still shows the board.
    ESP_LOGE(kTag, "%s failed to start (see log above); drawing for the admin page's board view only",
             panel->name());
    static OffscreenPanel offscreen;
    panel = &offscreen;
  }
  ESP_LOGI(kTag, "panel: %s", panel->name());
  log_memory("after panel start");
  // Bluetooth after the panel: the panel's DMA descriptors need internal RAM
  // the BLE controller would otherwise take.
#if !CONFIG_BEACHREF_TARGET_QEMU
  started_ok = start_ble(host) && started_ok;
  log_memory("after Bluetooth start");
#endif
  // A new firmware (update over Wi-Fi) is confirmed after 60 s only if it
  // started everything; otherwise the previous one comes back.
  web::start_firmware_trial(started_ok);

  static DisplayTaskArgs display_args{&host, panel};
  // Core 1: keep rendering away from Wi-Fi (core 0).
  // Stacks in PSRAM (internal RAM is short; neither task writes flash).
  xTaskCreatePinnedToCoreWithCaps(display_task, "display", 6144, &display_args, 5, nullptr, 1, MALLOC_CAP_SPIRAM);

#if CONFIG_BEACHREF_DEMO_MATCH
  xTaskCreatePinnedToCoreWithCaps(demo_task, "demo", 6144, &host, 3, nullptr, tskNO_AFFINITY, MALLOC_CAP_SPIRAM);
  ESP_LOGI(kTag, "demo match running (CONFIG_BEACHREF_DEMO_MATCH)");
#endif
}
