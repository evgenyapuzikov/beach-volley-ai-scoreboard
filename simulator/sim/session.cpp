// SPDX-License-Identifier: MIT
#include "session.hpp"

#include <vector>

#include "display_ui/canvas.hpp"
#include "display_ui/renderer.hpp"
// Internal engine helpers; the simulator is in-repo tooling (same as tests).
#include "json_reader.hpp"
#include "json_writer.hpp"

namespace beachref::sim {

using detail::JsonValue;
using detail::JsonWriter;
using display::WifiState;

std::string base64_encode(const std::string& bytes) {
  static const char* const kAlphabet =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  out.reserve((bytes.size() + 2) / 3 * 4);
  std::size_t i = 0;
  for (; i + 2 < bytes.size(); i += 3) {
    const uint32_t n = (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i])) << 16) |
                       (static_cast<uint32_t>(static_cast<uint8_t>(bytes[i + 1])) << 8) |
                       static_cast<uint8_t>(bytes[i + 2]);
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += kAlphabet[(n >> 6) & 63];
    out += kAlphabet[n & 63];
  }
  const std::size_t rest = bytes.size() - i;
  if (rest > 0) {
    uint32_t n = static_cast<uint32_t>(static_cast<uint8_t>(bytes[i])) << 16;
    if (rest == 2) n |= static_cast<uint32_t>(static_cast<uint8_t>(bytes[i + 1])) << 8;
    out += kAlphabet[(n >> 18) & 63];
    out += kAlphabet[(n >> 12) & 63];
    out += rest == 2 ? kAlphabet[(n >> 6) & 63] : '=';
    out += '=';
  }
  return out;
}

namespace {

std::string error(const std::string& msg) {
  JsonWriter w;
  w.begin_object().kv("ok", false).kv("error", msg).end_object();
  return std::move(w).str();
}

bool parse_int(const JsonValue& v, int* out) {
  if (!v.is(JsonValue::Type::Number)) return false;
  const std::string& t = v.text;
  std::size_t i = 0;
  const bool neg = !t.empty() && t[0] == '-';
  if (neg) i = 1;
  if (i >= t.size()) return false;
  long long n = 0;
  for (; i < t.size(); ++i) {
    if (t[i] < '0' || t[i] > '9') return false;  // no fractions/exponents
    n = n * 10 + (t[i] - '0');
    if (n > 1000000) return false;
  }
  *out = static_cast<int>(neg ? -n : n);
  return true;
}

/// Optional field helpers: absent -> true (unchanged); wrong type -> false.
bool opt_int(const JsonValue& req, const char* key, int* out) {
  const JsonValue* v = req.get(key);
  return !v || parse_int(*v, out);
}
bool opt_bool(const JsonValue& req, const char* key, bool* out) {
  const JsonValue* v = req.get(key);
  if (!v) return true;
  if (!v->is(JsonValue::Type::Bool)) return false;
  *out = v->boolean;
  return true;
}
bool opt_string(const JsonValue& req, const char* key, std::string* out) {
  const JsonValue* v = req.get(key);
  if (!v) return true;
  if (!v->is(JsonValue::Type::String)) return false;
  *out = v->text;
  return true;
}
bool opt_string_array(const JsonValue& req, const char* key, std::vector<std::string>* out) {
  const JsonValue* v = req.get(key);
  if (!v) return true;
  if (!v->is(JsonValue::Type::Array)) return false;
  std::vector<std::string> items;
  for (const JsonValue& item : v->items) {
    if (!item.is(JsonValue::Type::String)) return false;
    items.push_back(item.text);
  }
  *out = std::move(items);
  return true;
}
bool parse_team(const std::string& s, Team* out) {
  if (s == "A" || s == "a") *out = Team::A;
  else if (s == "B" || s == "b") *out = Team::B;
  else return false;
  return true;
}
bool parse_color(const std::string& s, uint32_t* out) {
  if (s.size() != 7 || s[0] != '#') return false;
  uint32_t v = 0;
  for (std::size_t i = 1; i < 7; ++i) {
    const char c = s[i];
    uint32_t d;
    if (c >= '0' && c <= '9') d = static_cast<uint32_t>(c - '0');
    else if (c >= 'a' && c <= 'f') d = static_cast<uint32_t>(c - 'a' + 10);
    else if (c >= 'A' && c <= 'F') d = static_cast<uint32_t>(c - 'A' + 10);
    else return false;
    v = (v << 4) | d;
  }
  *out = v;
  return true;
}

const char* status_error(Status s) { return to_string(s); }

}  // namespace

Session::Session() { device_.wifi = WifiState::Connected; }

std::string Session::ok_with_status() const {
  JsonWriter w;
  w.begin_object().kv("ok", true).key("status").raw_json(engine_.status_json()).end_object();
  return std::move(w).str();
}

std::string Session::handle(const std::string& line, uint64_t clock_ms) {
  JsonValue req;
  std::string perr;
  if (!detail::parse_json(line, &req, &perr)) return error("bad JSON: " + perr);
  if (!req.is(JsonValue::Type::Object)) return error("request must be a JSON object");

  uint64_t now = clock_ms;
  if (const JsonValue* t = req.get("now_ms")) {
    if (!t->as_u64(&now)) return error("now_ms must be a non-negative integer");
  }
  const JsonValue* c = req.get("cmd");
  if (!c || !c->is(JsonValue::Type::String)) return error("missing \"cmd\"");
  const std::string& cmd = c->text;

  auto sync = [&] { banners_.update(display::make_display_model(engine_, device_), now); };
  auto from_status = [&](Status s) {
    sync();
    return s == Status::Ok ? ok_with_status() : error(status_error(s));
  };

  if (cmd == "frame") return frame_response(now);
  if (cmd == "status") return ok_with_status();
  if (cmd == "state" || cmd == "summary") {
    JsonWriter w;
    w.begin_object().kv("ok", true).key(cmd.c_str());
    w.raw_json(cmd == "state" ? engine_.to_json() : engine_.summary_json());
    w.end_object();
    return std::move(w).str();
  }

  if (cmd == "add_point") {
    std::string team_s, reason_s = "normal";
    Team team = Team::A;
    if (!opt_string(req, "team", &team_s) || !parse_team(team_s, &team))
      return error("\"team\" must be \"A\" or \"B\"");
    if (!opt_string(req, "reason", &reason_s)) return error("\"reason\" must be a string");
    return from_status(engine_.add_point(team, point_reason_from_string(reason_s), now).status);
  }
  if (cmd == "undo_last_point") return from_status(engine_.undo_last_point());
  if (cmd == "swap_sides") {
    engine_.swap_sides();
    return from_status(Status::Ok);
  }
  if (cmd == "set_sides") {
    std::string s;
    Team left = Team::A;
    if (!opt_string(req, "left_team", &s) || !parse_team(s, &left))
      return error("\"left_team\" must be \"A\" or \"B\"");
    engine_.set_left_team(left);
    return from_status(Status::Ok);
  }
  if (cmd == "reset_match") {
    engine_.reset_match(now);
    return from_status(Status::Ok);
  }

  if (cmd == "start_match") {
    MatchConfig cfg;
    std::string first = "A", color_a, color_b;
    const bool ok =
        opt_int(req, "win_points", &cfg.win_points) &&
        opt_int(req, "best_of_sets", &cfg.best_of_sets) &&
        opt_int(req, "deciding_set_points", &cfg.deciding_set_points) &&
        opt_int(req, "point_cap", &cfg.point_cap) &&
        opt_int(req, "deciding_set_point_cap", &cfg.deciding_set_point_cap) &&
        opt_int(req, "side_switch_interval", &cfg.side_switch_interval) &&
        opt_int(req, "technical_timeout_at", &cfg.technical_timeout_at) &&
        opt_bool(req, "win_by_two", &cfg.win_by_two) &&
        opt_bool(req, "technical_timeout_enabled", &cfg.technical_timeout_enabled) &&
        opt_string(req, "team_a_name", &cfg.team_a.name) &&
        opt_string(req, "team_b_name", &cfg.team_b.name) &&
        opt_string_array(req, "team_a_players", &cfg.team_a.players) &&
        opt_string_array(req, "team_b_players", &cfg.team_b.players) &&
        opt_string(req, "team_a_color", &color_a) && opt_string(req, "team_b_color", &color_b) &&
        opt_string(req, "first_server_team", &first);
    if (!ok) return error("start_match: a parameter has the wrong type");
    if (!parse_team(first, &cfg.first_server))
      return error("\"first_server_team\" must be \"A\" or \"B\"");
    if (!color_a.empty() && !parse_color(color_a, &cfg.team_a.color_rgb))
      return error("\"team_a_color\" must look like #RRGGBB");
    if (!color_b.empty() && !parse_color(color_b, &cfg.team_b.color_rgb))
      return error("\"team_b_color\" must look like #RRGGBB");
    std::string why;
    if (engine_.start_match(cfg, now, &why) != Status::Ok) return error(why);
    banners_.clear();
    return from_status(Status::Ok);
  }

  if (cmd == "set_device") {
    std::string wifi;
    if (!opt_string(req, "wifi", &wifi) || !opt_bool(req, "listening", &device_.listening) ||
        !opt_bool(req, "error", &device_.error))
      return error("set_device: a parameter has the wrong type");
    if (wifi == "connected") device_.wifi = WifiState::Connected;
    else if (wifi == "connecting") device_.wifi = WifiState::Connecting;
    else if (wifi == "disconnected") device_.wifi = WifiState::Disconnected;
    else if (!wifi.empty()) return error("\"wifi\" must be connected|connecting|disconnected");
    return ok_with_status();
  }

  if (cmd == "boot") {
    int seconds = 6;
    if (!opt_string(req, "text", &boot_text_) || !opt_int(req, "seconds", &seconds) ||
        seconds < 0 || seconds > 3600)
      return error("boot: \"text\" must be a string and \"seconds\" 0..3600");
    boot_start_ms_ = now;
    boot_until_ms_ = now + static_cast<uint64_t>(seconds) * 1000u;
    return ok_with_status();
  }

  if (cmd == "quit") {
    quit_ = true;
    JsonWriter w;
    w.begin_object().kv("ok", true).end_object();
    return std::move(w).str();
  }

  return error("unknown cmd \"" + cmd + "\"");
}

std::string Session::frame_response(uint64_t now_ms) {
  display::MemoryCanvas canvas(display::layout::kWidth, display::layout::kHeight);
  const char* screen = "scoreboard";
  const char* banner = nullptr;

  if (now_ms < boot_until_ms_) {
    display::render_boot(canvas, boot_text_, device_, now_ms - boot_start_ms_);
    canvas.present();
    screen = "boot";
  } else {
    const display::DisplayModel model = display::make_display_model(engine_, device_);
    banners_.update(model, now_ms);
    display::render_frame(canvas, model, banners_, now_ms);
    if (model.phase == Phase::MatchOver) {
      screen = "match_over";
    } else if (const display::Banner* b = banners_.current(now_ms)) {
      screen = "banner";
      banner = display::banner_text(b->kind);
    }
  }

  JsonWriter w;
  w.begin_object();
  w.kv("ok", true);
  w.kv("width", canvas.width());
  w.kv("height", canvas.height());
  w.kv("screen", screen);
  w.key("banner");
  if (banner) w.value(banner); else w.null();
  w.kv("rgb", base64_encode(canvas.to_rgb_bytes()));
  w.key("status").raw_json(engine_.status_json());
  w.end_object();
  return std::move(w).str();
}

}  // namespace beachref::sim
