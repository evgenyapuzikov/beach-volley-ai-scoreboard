// SPDX-License-Identifier: MIT
#include "engine_host.hpp"

#include "esp_timer.h"

namespace beachref::fw {

namespace {
uint64_t now_ms() { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }
std::string status_name(Status st) { return st == Status::Ok ? std::string() : std::string(to_string(st)); }
}  // namespace

EngineHost::EngineHost(uint64_t now_ms) {
  MatchConfig cfg;  // defaults: 21 points, best of 1, Team 1 vs Team 2
  engine_.start_match(cfg, now_ms);
}

std::string EngineHost::call_tool(const std::string& name, const std::string& args_json,
                                  uint64_t now_ms) {
  std::string json;
  bool ok = false;
  // Demo matches (before anyone controls the board) stay out of the player
  // list and the match history.
  const bool real = external_control_.load();
  {
    std::lock_guard<std::mutex> lock(mu_);
    const voice::ToolResult r = dispatcher_.call(name, args_json, now_ms);
    if (r.ok && name == "start_match") banners_.clear();
    // Remember who played once a match is decided (stats + name suggestions).
    if (real && r.ok && name == "add_point" && engine_.milestones().match_won)
      players_.record_match(engine_, now_ms);
    if (r.has_message) banners_.show_message(r.message.text, r.message.seconds, now_ms);
    banners_.update(display::make_display_model(engine_, device_), now_ms);
    json = r.json;
    ok = r.ok;
  }
  // Outside the lock: the listener may call back into this object.
  if (real && ok && listener_) listener_(json);
  return json;
}

Snapshot EngineHost::snapshot(uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  Snapshot s;
  s.model = display::make_display_model(engine_, device_);
  banners_.update(s.model, now_ms);
  s.banners = banners_;
  s.boot_screen = now_ms < boot_until_ms_;
  if (s.boot_screen) {
    s.boot_text = boot_text_;
    s.boot_started_ms = boot_start_ms_;
  }
  return s;
}

void EngineHost::show_boot_screen(const std::string& text, uint32_t seconds, uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  boot_text_ = text;
  boot_start_ms_ = now_ms;
  boot_until_ms_ = now_ms + static_cast<uint64_t>(seconds) * 1000u;
}

void EngineHost::set_device_status(const display::DeviceStatus& status) {
  std::lock_guard<std::mutex> lock(mu_);
  device_ = status;
}

void EngineHost::set_wifi_state(display::WifiState state) {
  std::lock_guard<std::mutex> lock(mu_);
  device_.wifi = state;
}

bool EngineHost::match_over() {
  std::lock_guard<std::mutex> lock(mu_);
  return engine_.is_match_over();
}

// ---- admin::MatchBackend ----------------------------------------------------------

std::string EngineHost::tool(const std::string& name, const std::string& args_json) {
  external_control_.store(true);
  return call_tool(name, args_json, now_ms());
}

std::string EngineHost::status_json() {
  std::lock_guard<std::mutex> lock(mu_);
  return engine_.status_json();
}

std::string EngineHost::state_json() {
  std::lock_guard<std::mutex> lock(mu_);
  return engine_.to_json();
}

std::string EngineHost::summary_json() {
  std::lock_guard<std::mutex> lock(mu_);
  return engine_.summary_json();
}

void EngineHost::display_state(std::string* screen, std::string* banner) {
  const uint64_t t = now_ms();
  std::lock_guard<std::mutex> lock(mu_);
  banner->clear();
  if (t < boot_until_ms_) {
    *screen = "boot";
    return;
  }
  const display::DisplayModel model = display::make_display_model(engine_, device_);
  banners_.update(model, t);
  if (model.phase == Phase::MatchOver) {
    *screen = "match_over";
  } else if (const display::Banner* b = banners_.current(t)) {
    *screen = "banner";
    *banner = b->kind == display::BannerKind::Message ? b->text : display::banner_text(b->kind);
  } else {
    *screen = "scoreboard";
  }
}

std::string EngineHost::players_json() {
  std::lock_guard<std::mutex> lock(mu_);
  return players_.to_json();
}

std::string EngineHost::player_add(const std::string& name, uint32_t* id) {
  std::lock_guard<std::mutex> lock(mu_);
  return status_name(players_.add(name, id));
}

std::string EngineHost::player_rename(uint32_t id, const std::string& name) {
  std::lock_guard<std::mutex> lock(mu_);
  return status_name(players_.rename(id, name));
}

std::string EngineHost::player_remove(uint32_t id) {
  std::lock_guard<std::mutex> lock(mu_);
  return status_name(players_.remove(id));
}

bool EngineHost::players_load(const std::string& json) {
  std::lock_guard<std::mutex> lock(mu_);
  std::string why;
  return players_.from_json(json, &why) == Status::Ok;
}

void EngineHost::set_commentary(const std::string& level) {
  voice::CommentaryLevel l = voice::CommentaryLevel::Helpful;
  if (!voice::parse_commentary_level(level, &l)) return;
  std::lock_guard<std::mutex> lock(mu_);
  policy_.set_level(l);
}

}  // namespace beachref::fw
