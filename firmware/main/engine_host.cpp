// SPDX-License-Identifier: MIT
#include "engine_host.hpp"

namespace beachref::fw {

EngineHost::EngineHost(uint64_t now_ms) {
  MatchConfig cfg;  // defaults: 21 points, best of 1, Team 1 vs Team 2
  engine_.start_match(cfg, now_ms);
}

std::string EngineHost::call_tool(const std::string& name, const std::string& args_json,
                                  uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  const voice::ToolResult r = dispatcher_.call(name, args_json, now_ms);
  if (r.ok && name == "start_match") banners_.clear();
  if (r.has_message) banners_.show_message(r.message.text, r.message.seconds, now_ms);
  banners_.update(display::make_display_model(engine_, device_), now_ms);
  return r.json;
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

bool EngineHost::match_over() {
  std::lock_guard<std::mutex> lock(mu_);
  return engine_.is_match_over();
}

}  // namespace beachref::fw
