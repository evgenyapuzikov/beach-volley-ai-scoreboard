// SPDX-License-Identifier: MIT
#include "engine_host.hpp"

#include <cstdio>

#include "admin_core/admin_core.hpp"
#include "display_ui/renderer.hpp"
#include "esp_timer.h"
#include "voice_core/announcer.hpp"

namespace beachref::fw {

namespace {
uint64_t now_ms() { return static_cast<uint64_t>(esp_timer_get_time() / 1000); }
std::string status_name(Status st) { return st == Status::Ok ? std::string() : std::string(to_string(st)); }
}  // namespace

EngineHost::EngineHost(uint64_t now_ms, int max_brightness, const display::ThermalLimits& limits)
    : max_brightness_(max_brightness), thermal_(limits) {
  MatchConfig cfg;  // defaults: 21 points, best of 1, Team 1 vs Team 2
  engine_.start_match(cfg, now_ms);
}

bool EngineHost::call_demo_tool(const std::string& name, const std::string& args_json, uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  if (external_control_.load()) return false;
  voice::ToolResult r = dispatcher_.call(name, args_json, now_ms);
  ++revision_;
  if (r.ok && name == "start_match") {
    banners_.clear();
    demo_match_ = true;
  }
  banners_.update(display::make_display_model(engine_, device_), now_ms);
  return true;
}

voice::ToolResult EngineHost::run_tool_locked(const std::string& name, const std::string& args_json,
                                              uint64_t now_ms, bool real, bool* notify) {
  const Team winner = engine_.is_match_over() ? engine_.match_winner() : Team::A;
  // Taking over from the demo (a point, undo, new match or match change from a
  // watch, the admin page or voice) starts a real match first: default teams,
  // 0-0, announced and recorded. Questions (query_status, ...) leave the demo.
  const bool takes_over = name == "reset_match" || name == "add_point" || name == "undo_last_point" ||
                          name == "swap_sides" || name == "set_sides" || name == "change_settings" ||
                          name == "start_timeout";
  if (real && demo_match_ && takes_over) {
    engine_.start_match(MatchConfig{}, now_ms);
    banners_.clear();
    demo_match_ = false;
  }
  voice::ToolResult r = dispatcher_.call(name, args_json, now_ms);
  if (r.ok && (name == "start_match" || name == "reset_match")) banners_.clear();  // an old countdown too
  if (r.ok && real && name == "start_match") demo_match_ = false;
  // Remember who played once a match is decided (stats + name suggestions);
  // an undo of the winning point takes it back, so a re-won match counts once.
  if (r.ok && (name == "start_match" || name == "reset_match")) match_counted_ = false;
  const bool track_real = real && !demo_match_;
  if (track_real && r.ok && name == "undo_last_point" && match_counted_ && !engine_.is_match_over()) {
    players_.unrecord_match(engine_, winner);
    match_counted_ = false;
    r.json = admin::mark_match_reopened(r.json);  // the admin history drops the match too
  }
  if (track_real && r.ok && name == "add_point" && engine_.milestones().match_won) {
    players_.record_match(engine_, now_ms);
    match_counted_ = true;
  }
  if (r.has_message) banners_.show_message(r.message.text, r.message.seconds, now_ms);
  if (r.show_climate)
    banners_.show_climate(climate_.valid, climate_.temperature_c, climate_.humidity_pct, 8, now_ms);
  // Team timeout or break countdown; the whistle when it runs out follows
  // BannerDirector::timeouts_over() (snapshot()).
  if (r.timeout.start && r.timeout.is_break) banners_.start_break(r.timeout.seconds, now_ms);
  else if (r.timeout.start) banners_.start_timeout(r.timeout.has_team, r.timeout.team, r.timeout.seconds, now_ms);
  if (r.timeout.end) banners_.end_timeout();
  if (r.show_address) {  // the boot / connection text: IP and beachref.local once online
    boot_start_ms_ = now_ms;
    boot_until_ms_ = now_ms + kAddressScreenMs;
  }
  banners_.update(display::make_display_model(engine_, device_), now_ms);
  // Settings tools always reach the admin settings (they set the panel
  // brightness), and so does pairing: a new board pairs during its demo match.
  const bool setting = name == "change_brightness" || name == "set_commentary" || name == "pair_watch";
  *notify = r.ok && listener_ && (track_real || setting);
  ++revision_;  // pushes (watches, the admin page) rebuild at once
  return r;
}

std::string EngineHost::call_tool(const std::string& name, const std::string& args_json,
                                  uint64_t now_ms) {
  bool notify = false;
  std::vector<std::string> clips;
  // Demo matches (before anyone controls the board) stay out of the player
  // list and the match history.
  const bool real = external_control_.load();
  voice::ToolResult r;
  {
    std::lock_guard<std::mutex> lock(mu_);
    r = run_tool_locked(name, args_json, now_ms, real, &notify);
    if (r.ok && real && !demo_match_ && speech_) clips = voice::announce(name, engine_, policy_.level());
  }
  // Outside the lock: the listener may call back into this object.
  if (notify) listener_(r.json);
  if (!clips.empty()) speech_(clips);
  return r.json;
}

bool EngineHost::set_commands(const std::string& commands_json, std::string* error) {
  std::lock_guard<std::mutex> lock(mu_);
  voice::CommandSet set;
  if (!voice::CommandSet::parse(commands_json, &set, error)) return false;
  commands_ = std::move(set);
  router_ = std::make_unique<voice::CommandRouter>(commands_, engine_, dispatcher_);
  return true;
}

voice::ToolResult EngineHost::run_tournament_tool(const std::string& name) {
  voice::ToolResult r;
  r.json = tournament_tool_ ? tournament_tool_(name)
                            : R"({"ok":false,"tool":")" + name + R"(","error":"no tournament support"})";
  r.ok = r.json.rfind(R"({"ok":true)", 0) == 0;
  return r;
}

std::string EngineHost::llm_tool(const std::string& name, const std::string& args_json, uint64_t now_ms,
                                 std::vector<std::string>* clips) {
  external_control_.store(true);  // the AI referee takes over from the demo
  // The tournament's own tools (tools.json "handled_by": "tournament"); the
  // next game's start_match comes back through call_tool.
  if (admin::AdminCore::is_tournament_tool(name)) return run_tournament_tool(name).json;
  bool notify = false;
  voice::ToolResult r;
  {
    std::lock_guard<std::mutex> lock(mu_);
    r = run_tool_locked(name, args_json, now_ms, true, &notify);
    if (r.ok && !demo_match_)
      *clips = name == "query_status" ? voice::SpokenReply::score(engine_)  // asked for: at any level
                                      : voice::announce(name, engine_, policy_.level());
  }
  if (notify) listener_(r.json);
  return r.json;
}

voice::BoardSnapshot EngineHost::board_snapshot() {
  std::lock_guard<std::mutex> lock(mu_);
  return voice::BoardSnapshot::of(engine_);
}

voice::CommandRouter::Result EngineHost::voice_command(const std::string& id, double confidence,
                                                       uint64_t now_ms) {
  external_control_.store(true);  // a spoken command takes over from the demo
  std::vector<std::string> results;  // tool results for the listener
  voice::CommandRouter::Result out;
  {
    std::unique_lock<std::mutex> lock(mu_);
    if (!router_) {
      out.clips = {"say_again"};
      return out;
    }
    // Tools run through the same path as call_tool. The router's own reply
    // (clips) replaces voice::announce. Tournament tools are the admin
    // core's: they run without this lock (next_game starts the next match
    // through call_tool); their reply is built from their result alone.
    out = router_->handle(id, confidence, now_ms, [&](const std::string& tool, const std::string& args) {
      if (admin::AdminCore::is_tournament_tool(tool)) {
        lock.unlock();
        voice::ToolResult r = run_tournament_tool(tool);
        lock.lock();
        return r;
      }
      bool notify = false;
      voice::ToolResult r = run_tool_locked(tool, args, now_ms, true, &notify);
      if (notify) results.push_back(r.json);
      return r;
    });
  }
  for (const std::string& json : results) listener_(json);
  if (speech_ && !out.clips.empty()) speech_(out.clips);
  return out;
}

display::DisplayModel EngineHost::panel_model(uint64_t now_ms) {
  display::DisplayModel model = display::make_display_model(engine_, device_);
  model.digits = digits_;
  display::TournamentView view;
  if (tournament_on_board_) {
    model.game_label = display::tournament_game_label(tournament_);
    view = display::make_tournament_view(tournament_, model.phase == Phase::MatchOver);
  }
  tournament_screen_.set(view, now_ms);
  return model;
}

void EngineHost::set_tournament(const tournament::Tournament& t, bool on_board) {
  std::lock_guard<std::mutex> lock(mu_);
  tournament_ = t;
  tournament_on_board_ = on_board;
  ++revision_;
}

Snapshot EngineHost::snapshot(uint64_t now_ms) {
  std::unique_lock<std::mutex> lock(mu_);
  Snapshot s;
  s.model = panel_model(now_ms);
  banners_.update(s.model, now_ms);
  // A timeout or break ran out (the panel flashes TIME): the whistle.
  const bool whistle = banners_.timeouts_over() != whistles_;
  whistles_ = banners_.timeouts_over();
  s.banners = banners_;
  s.brightness = display::effective_brightness(brightness_pct_, thermal_.scale(), max_brightness_);
  s.boot_screen = now_ms < boot_until_ms_;
  if (s.boot_screen) {
    s.boot_text = boot_text_;
    s.boot_started_ms = boot_start_ms_;
  }
  if (now_ms < pairing_until_ms_) {
    s.pairing_left_s = static_cast<uint32_t>((pairing_until_ms_ - now_ms + 999) / 1000);
    s.pairing_board = pairing_board_;
  }
  s.tournament = tournament_screen_;
  lock.unlock();
  if (whistle && speech_) speech_({"whistle"});
  return s;
}

void EngineHost::set_pairing(const std::string& board, uint32_t seconds_left, uint64_t now_ms) {
  std::lock_guard<std::mutex> lock(mu_);
  pairing_board_ = board;
  pairing_until_ms_ = seconds_left ? now_ms + static_cast<uint64_t>(seconds_left) * 1000u : 0;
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
  user_error_ = status.error;
  device_.error = user_error_ || thermal_.overheated();
}

void EngineHost::set_climate(const voice::ClimateReading& reading) {
  std::lock_guard<std::mutex> lock(mu_);
  climate_ = reading;
  if (reading.valid) thermal_.update(reading.temperature_c);
  dispatcher_.set_climate(reading);
  device_.error = user_error_ || thermal_.overheated();  // red status pixel when too hot
}

int EngineHost::match_elapsed_s() {
  const uint64_t t = now_ms();
  std::lock_guard<std::mutex> lock(mu_);
  return static_cast<int>(display::match_clock_ms(display::make_display_model(engine_, device_), t) / 1000);
}

int EngineHost::timeout_seconds_left() {
  const uint64_t t = now_ms();
  std::lock_guard<std::mutex> lock(mu_);
  return banners_.timeout_running(t) && !banners_.break_running(t) ? static_cast<int>(banners_.timeout_seconds_left(t))
                                                                   : -1;
}

int EngineHost::break_seconds_left() {
  const uint64_t t = now_ms();
  std::lock_guard<std::mutex> lock(mu_);
  return banners_.break_running(t) ? static_cast<int>(banners_.timeout_seconds_left(t)) : -1;
}

void EngineHost::set_digit_look(const std::string& font, const std::string& style) {
  std::lock_guard<std::mutex> lock(mu_);
  display::parse_digit_font(font, &digits_.font);  // unknown names keep the current one
  display::parse_digit_style(style, &digits_.style);
}

void EngineHost::set_volume(int percent) {
  if (volume_) volume_(percent);  // no state here: the audio side keeps it
}

void EngineHost::set_brightness(int percent) {
  std::lock_guard<std::mutex> lock(mu_);
  brightness_pct_ = percent;
  dispatcher_.set_brightness_percent(percent);  // change_brightness steps from it
}

std::string EngineHost::climate_json() {
  std::lock_guard<std::mutex> lock(mu_);
  if (!climate_.valid) return "null";
  char buf[160];
  std::snprintf(buf, sizeof buf,
                R"({"temperature_c":%.1f,"humidity_pct":%.1f,"brightness_scale":%.2f,"overheated":%s})",
                climate_.temperature_c, climate_.humidity_pct, thermal_.scale(),
                thermal_.overheated() ? "true" : "false");
  return buf;
}

bool EngineHost::panel_frame(admin::PanelFrame* out) {
  display::FrameCopy f = frame_tap_.read(now_ms());  // starts the copying for the next ~10 s
  {
    std::lock_guard<std::mutex> lock(mu_);
    out->brightness = brightness_pct_ / 100.0 * thermal_.scale();
  }
  out->width = f.width;
  out->height = f.height;
  out->seq = f.seq;
  out->rgb = std::move(f.rgb);
  return true;
}

void EngineHost::set_wifi_state(display::WifiState state) {
  std::lock_guard<std::mutex> lock(mu_);
  device_.wifi = state;
}

void EngineHost::set_listening(bool listening) {
  std::lock_guard<std::mutex> lock(mu_);
  device_.listening = listening;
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
  if (t < pairing_until_ms_) {
    *screen = "pairing";
    return;
  }
  const display::DisplayModel model = panel_model(t);
  banners_.update(model, t);
  const display::Banner* b = banners_.current(t);
  if (b && display::is_overlay_banner(b->kind)) {
    *screen = "banner";
    *banner = display::banner_label(*b);
  } else if (tournament_screen_.active()) {
    *screen = tournament_screen_.name(t);
  } else if (model.phase == Phase::MatchOver) {
    *screen = "match_over";
  } else if (b) {
    *screen = "banner";
    *banner = display::banner_label(*b);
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
