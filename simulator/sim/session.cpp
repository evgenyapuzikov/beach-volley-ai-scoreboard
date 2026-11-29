// SPDX-License-Identifier: MIT
#include "session.hpp"

#include <vector>

#include "display_ui/canvas.hpp"
#include "display_ui/renderer.hpp"
#include "match_engine/json_reader.hpp"
#include "match_engine/json_writer.hpp"
#include "voice_core/tool_dispatcher.hpp"

namespace beachref::sim {

using json::JsonValue;
using json::JsonWriter;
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
  if (!json::parse_json(line, &req, &perr)) return error("bad JSON: " + perr);
  if (!req.is(JsonValue::Type::Object)) return error("request must be a JSON object");

  uint64_t now = clock_ms;
  if (const JsonValue* t = req.get("now_ms")) {
    if (!t->as_u64(&now)) return error("now_ms must be a non-negative integer");
  }
  const JsonValue* c = req.get("cmd");
  if (!c || !c->is(JsonValue::Type::String)) return error("missing \"cmd\"");
  const std::string& cmd = c->text;

  auto sync = [&] { banners_.update(display::make_display_model(engine_, device_), now); };
  // Match commands and the LLM tools share one implementation: voice::ToolDispatcher.
  auto run_tool = [&](const std::string& name, const JsonValue& args) {
    const voice::ToolResult r = dispatcher_.call(name, args, now);
    if (r.ok && name == "start_match") banners_.clear();
    // Remember who played once a match is decided (stats + name suggestions).
    if (r.ok && name == "add_point" && engine_.milestones().match_won)
      players_.record_match(engine_, now);
    if (r.has_message) banners_.show_message(r.message.text, r.message.seconds, now);
    sync();
    return r.json;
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

  // Direct form, e.g. {"cmd":"add_point","team":"A"} (extra keys are ignored).
  for (const std::string& tool : voice::ToolDispatcher::tool_names())
    if (cmd == tool) return run_tool(cmd, req);

  // LLM form: {"cmd":"tool","name":"add_point","args":{"team":"A"}}.
  if (cmd == "tool") {
    const JsonValue* n = req.get("name");
    if (!n || !n->is(JsonValue::Type::String)) return error("tool: missing \"name\"");
    JsonValue empty;
    empty.type = JsonValue::Type::Object;
    const JsonValue* args = req.get("args");
    return run_tool(n->text, args ? *args : empty);
  }

  if (cmd == "players") {
    JsonWriter w;
    w.begin_object().kv("ok", true).key("players").raw_json(players_.to_json()).end_object();
    return std::move(w).str();
  }
  if (cmd == "player_add" || cmd == "player_rename" || cmd == "player_remove") {
    std::string name;
    int id = 0;
    if (!opt_string(req, "name", &name) || !opt_int(req, "id", &id) || id < 0)
      return error(cmd + ": \"name\" must be a string and \"id\" a positive integer");
    Status st = Status::Ok;
    uint32_t new_id = 0;
    if (cmd == "player_add") st = players_.add(name, &new_id);
    else if (cmd == "player_rename") st = players_.rename(static_cast<uint32_t>(id), name);
    else st = players_.remove(static_cast<uint32_t>(id));
    if (st != Status::Ok) return error(to_string(st));
    JsonWriter w;
    w.begin_object().kv("ok", true);
    if (cmd == "player_add") w.kv("id", static_cast<uint64_t>(new_id));
    w.end_object();
    return std::move(w).str();
  }
  if (cmd == "players_load") {
    std::string text, why;
    if (!opt_string(req, "json", &text)) return error("players_load: \"json\" must be a string");
    if (players_.from_json(text, &why) != Status::Ok) return error("players_load: " + why);
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("count", static_cast<uint64_t>(players_.size())).end_object();
    return std::move(w).str();
  }

  if (cmd == "set_commentary") {
    std::string level;
    voice::CommentaryLevel l = voice::CommentaryLevel::Helpful;
    if (!opt_string(req, "level", &level) || !voice::parse_commentary_level(level, &l))
      return error("\"level\" must be silent|helpful|trash_talk");
    policy_.set_level(l);
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("level", voice::to_string(l)).end_object();
    return std::move(w).str();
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
      banner = b->kind == display::BannerKind::Message ? b->text.c_str()
                                                       : display::banner_text(b->kind);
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
