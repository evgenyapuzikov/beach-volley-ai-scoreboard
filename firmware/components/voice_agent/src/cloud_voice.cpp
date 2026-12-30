// SPDX-License-Identifier: MIT
#include "voice_agent/cloud_voice.hpp"

#include <algorithm>

#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "match_engine/json_reader.hpp"
#include "psram_alloc/psram_alloc.hpp"
#include "voice_core/loudness.hpp"

namespace beachref::voice {

namespace {

constexpr const char* kTag = "cloud";
constexpr int kTimeoutMs = 15000;         // one silent spell of the server
constexpr int64_t kTurnMs = 30000;        // the whole request: model, tools, answer
constexpr int64_t kSpeechMs = 20000;      // then its speech; clips and text otherwise

int64_t now_ms() { return esp_timer_get_time() / 1000; }

}  // namespace

extern "C" const char _binary_system_prompt_md_start[];
extern "C" const char _binary_tools_json_start[];
extern "C" const char _binary_personas_json_start[];

std::string CloudVoice::embedded_system_prompt() { return _binary_system_prompt_md_start; }
std::string CloudVoice::embedded_tools() { return _binary_tools_json_start; }

std::string CloudVoice::persona_style(const std::string& name) {
  json::JsonValue all;
  std::string err;
  if (!json::parse_json(_binary_personas_json_start, &all, &err)) return "";
  const json::JsonValue* p = all.get(name.c_str());
  const json::JsonValue* style = p && p->is(json::JsonValue::Type::Object) ? p->get("style") : nullptr;
  return style && style->is(json::JsonValue::Type::String) ? style->text : "";
}

// ---- HTTPS ------------------------------------------------------------------------------

namespace {

// One connection for the whole turn (LLM rounds and TTS go to the same
// host): a TLS handshake costs 1-2 s on the ESP32-S3. https_close() ends it.
esp_http_client_handle_t g_conn = nullptr;
// No request goes on past this (now_ms): with retries and three models a bad
// link would otherwise hold the referee for minutes. A late answer is dropped,
// so its tools never score a point long after it was asked for.
int64_t g_deadline_ms = 0;

/// Waits at most kTimeoutMs, never past the deadline; false once it passed.
bool limit_wait() {
  const int64_t left = g_deadline_ms - now_ms();
  if (left <= 0) return false;
  esp_http_client_set_timeout_ms(g_conn, static_cast<int>(std::min<int64_t>(left, kTimeoutMs)));
  return true;
}

void drop_connection() {
  if (!g_conn) return;
  esp_http_client_close(g_conn);
  esp_http_client_cleanup(g_conn);
  g_conn = nullptr;
}

/// One request on g_conn. False with *retry when a reused connection turned
/// out to be closed by the server (then a fresh one is worth a try).
bool post_once(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
               const std::string& body, HttpReply* reply, bool* retry) {
  const bool reused = g_conn != nullptr;
  *retry = false;
  if (!g_conn) {
    esp_http_client_config_t cfg = {};
    cfg.url = url.c_str();
    cfg.method = HTTP_METHOD_POST;
    cfg.timeout_ms = kTimeoutMs;
    cfg.crt_bundle_attach = esp_crt_bundle_attach;
    cfg.buffer_size = 4096;
    cfg.buffer_size_tx = 2048;
    cfg.keep_alive_enable = true;
    g_conn = esp_http_client_init(&cfg);
    if (!g_conn) return false;
  } else {
    esp_http_client_set_url(g_conn, url.c_str());
    esp_http_client_set_method(g_conn, HTTP_METHOD_POST);
  }
  if (!limit_wait()) {
    drop_connection();
    return false;
  }
  for (const auto& h : headers) esp_http_client_set_header(g_conn, h.first.c_str(), h.second.c_str());
  const esp_err_t err = esp_http_client_open(g_conn, static_cast<int>(body.size()));
  if (err != ESP_OK) {
    ESP_LOGW(kTag, "connect: %s", esp_err_to_name(err));
    drop_connection();
    *retry = reused;
    return false;
  }
  std::size_t sent = 0;
  while (sent < body.size() && limit_wait()) {
    const int n =
        esp_http_client_write(g_conn, body.data() + sent, static_cast<int>(std::min<std::size_t>(body.size() - sent, 4096)));
    if (n <= 0) break;
    sent += static_cast<std::size_t>(n);
  }
  if (sent != body.size() || !limit_wait() || esp_http_client_fetch_headers(g_conn) < 0) {
    drop_connection();
    *retry = reused;
    return false;
  }
  reply->status = esp_http_client_get_status_code(g_conn);
  while (limit_wait()) {  // straight into the reply (PSRAM), no buffer on the stack
    constexpr std::size_t kChunk = 2048;
    std::string& body_in = reply->body;
    const std::size_t had = body_in.size();
    body_in.resize(had + kChunk);
    const int n = esp_http_client_read(g_conn, &body_in[had], static_cast<int>(kChunk));
    body_in.resize(had + static_cast<std::size_t>(n > 0 ? n : 0));
    if (n <= 0) break;
  }
  // Keep the connection only when the answer was read to its end.
  if (!esp_http_client_is_complete_data_received(g_conn)) drop_connection();
  if (now_ms() >= g_deadline_ms) {
    ESP_LOGW(kTag, "answer too late, dropped");
    drop_connection();
    return false;
  }
  return reply->status > 0;
}

}  // namespace

bool https_post(const std::string& url, const std::vector<std::pair<std::string, std::string>>& headers,
                const std::string& body, HttpReply* reply) {
  for (int attempt = 0; attempt < 2; ++attempt) {
    reply->status = 0;
    reply->body.clear();
    bool retry = false;
    if (post_once(url, headers, body, reply, &retry)) return true;
    if (!retry) return false;
  }
  return false;
}

void https_close() { drop_connection(); }

// ---- Task -----------------------------------------------------------------------------

bool CloudVoice::begin(Hooks hooks) {
  hooks_ = std::move(hooks);
  // Stack in PSRAM: what the turn reads or writes in flash (the key, saved
  // settings, the match history) goes through the store's flash worker.
  if (xTaskCreatePinnedToCoreWithCaps(task_entry, "cloud", 8192, this, 3, nullptr, 0, MALLOC_CAP_SPIRAM) != pdPASS) {
    ESP_LOGE(kTag, "cannot start the cloud task");
    return false;
  }
  return true;
}

bool CloudVoice::submit(std::vector<int16_t> pcm16k) {
  std::lock_guard<std::mutex> lock(mu_);
  if (busy_ || has_pending_) return false;
  pending_ = std::move(pcm16k);
  has_pending_ = true;
  busy_ = true;
  cv_.notify_one();
  return true;
}

void CloudVoice::task_entry(void* arg) { static_cast<CloudVoice*>(arg)->run(); }

void CloudVoice::run() {
  mem::prefer_psram_for_this_task();  // the turn's JSON trees: many small objects
  for (;;) {
    std::vector<int16_t> pcm;
    {
      std::unique_lock<std::mutex> lock(mu_);
      cv_.wait(lock, [&] { return has_pending_; });
      pcm.swap(pending_);
      has_pending_ = false;
    }
    if (hooks_.busy) hooks_.busy(true);
    turn(std::move(pcm));
    https_close();
    if (hooks_.busy) hooks_.busy(false);
    busy_ = false;
  }
}

void CloudVoice::turn(std::vector<int16_t> pcm) {
  RefereeConfig cfg;
  std::string why;
  if (!hooks_.config(&cfg, &why)) {
    ESP_LOGW(kTag, "AI referee off: %s", why.c_str());
    hooks_.say({"say_again"});
    return;
  }
  if (!hooks_.online()) {
    hooks_.say({"no_internet"});
    return;
  }
  const std::string key = cfg.api_key + '\n' + cfg.models + '\n' + cfg.persona_style + '\n' + cfg.language;
  if (key != config_key_) {
    std::string err;
    if (!referee_.configure(cfg, &err)) {
      ESP_LOGE(kTag, "prompts: %s", err.c_str());
      hooks_.say({"say_again"});
      return;
    }
    config_key_ = key;
  }

  std::vector<std::string> clips;  // what the board would say for the last tool that had something
  const Referee::Exec exec = [&](const std::string& name, const std::string& args) {
    std::vector<std::string> c;
    std::string out = hooks_.exec(name, args, &c);
    if (!c.empty()) clips = std::move(c);
    ESP_LOGI(kTag, "tool %s %s", name.c_str(), args.c_str());
    return out;
  };
  const int64_t t0 = now_ms();
  g_deadline_ms = t0 + kTurnMs;
  const TurnResult r = referee_.turn(pcm, "", hooks_.snapshot, exec, https_post);
  const int64_t t1 = now_ms();
  if (!r.ok) {
    ESP_LOGW(kTag, "turn failed after %lld ms: %s", static_cast<long long>(t1 - t0), r.error.c_str());
    hooks_.say({"no_internet"});
    return;
  }
  ESP_LOGI(kTag, "%s, %lld ms, %d tool round(s)%s: \"%s\"", r.model.c_str(), static_cast<long long>(t1 - t0), r.rounds,
           r.guarded ? ", score guard" : "", r.text.c_str());
  if (!r.error.empty()) ESP_LOGW(kTag, "after the tools: %s", r.error.c_str());
  if (r.text.empty()) {
    if (!clips.empty()) hooks_.say(clips);
    else if (r.tools.empty()) hooks_.say({"say_again"});  // no answer at all (blocked, empty)
    return;
  }
  g_deadline_ms = t1 + kSpeechMs;
  std::vector<int16_t> speech;
  std::string err;
  if (referee_.speak(r.text, https_post, &speech, &err)) {
    const int64_t t2 = now_ms();
    make_loud(&speech);  // as loud as the clips
    ESP_LOGI(kTag, "speech %.1f s in %lld ms, made loud in %lld ms", static_cast<double>(speech.size()) / 16000.0,
             static_cast<long long>(t2 - t1), static_cast<long long>(now_ms() - t2));
    hooks_.say_pcm(std::move(speech), {});
    return;
  }
  ESP_LOGW(kTag, "no speech (%s): clips and running text instead", err.c_str());
  if (!clips.empty()) hooks_.say(clips);
  hooks_.show_text(r.text);
}

}  // namespace beachref::voice
