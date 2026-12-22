// SPDX-License-Identifier: MIT
#include "session.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <fstream>
#include <random>
#include <sstream>
#include <vector>

#include "admin_core/watch_ble.hpp"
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
/// Re-serializes a parsed value (numbers keep their literal text).
void write_value(JsonWriter& w, const JsonValue& v) {
  switch (v.type) {
    case JsonValue::Type::Null: w.null(); break;
    case JsonValue::Type::Bool: w.value(v.boolean); break;
    case JsonValue::Type::Number: w.raw_json(v.text); break;
    case JsonValue::Type::String: w.value(v.text); break;
    case JsonValue::Type::Array:
      w.begin_array();
      for (const JsonValue& item : v.items) write_value(w, item);
      w.end_array();
      break;
    case JsonValue::Type::Object:
      w.begin_object();
      for (std::size_t i = 0; i < v.items.size(); ++i) {
        w.key(v.keys[i].c_str());
        write_value(w, v.items[i]);
      }
      w.end_object();
      break;
  }
}

std::string to_text(const JsonValue& v) {
  JsonWriter w;
  write_value(w, v);
  return std::move(w).str();
}

// JsonValue back to text (saved tool arguments).
void write_json(JsonWriter& w, const JsonValue& v) {
  switch (v.type) {
    case JsonValue::Type::Null: w.null(); break;
    case JsonValue::Type::Bool: w.value(v.boolean); break;
    case JsonValue::Type::Number: w.raw_json(v.text); break;
    case JsonValue::Type::String: w.value(v.text); break;
    case JsonValue::Type::Array:
      w.begin_array();
      for (const JsonValue& item : v.items) write_json(w, item);
      w.end_array();
      break;
    case JsonValue::Type::Object:
      w.begin_object();
      for (std::size_t i = 0; i < v.items.size(); ++i) {
        w.key(v.keys[i].c_str());
        write_json(w, v.items[i]);
      }
      w.end_object();
      break;
  }
}

std::string json_text(const JsonValue& v) {
  JsonWriter w;
  write_json(w, v);
  return std::move(w).str();
}

JsonValue without_cmd_meta(const JsonValue& req) {
  JsonValue out;
  out.type = JsonValue::Type::Object;
  for (std::size_t i = 0; i < req.keys.size(); ++i) {
    const std::string& k = req.keys[i];
    if (k == "cmd" || k == "now_ms") continue;
    out.keys.push_back(k);
    out.items.push_back(req.items[i]);
  }
  return out;
}

// Tools that change the match: saved so the match survives a restart.
bool changes_match(const std::string& tool) {
  return tool == "start_match" || tool == "add_point" || tool == "undo_last_point" ||
         tool == "swap_sides" || tool == "set_sides" || tool == "reset_match" ||
         tool == "change_settings" || tool == "start_timeout";  // a team timeout is counted
  // (start_timer is not saved: a break does not survive a restart, like a timeout)
}

}  // namespace

// ---- admin state stores ------------------------------------------------------------

bool MemoryStore::get(const std::string& key, std::string* value) {
  auto it = values_.find(key);
  if (it == values_.end()) return false;
  *value = it->second;
  return true;
}

void MemoryStore::set(const std::string& key, const std::string& value) { values_[key] = value; }

FileStore::FileStore(std::string path) : path_(std::move(path)) {
  std::ifstream in(path_, std::ios::binary);
  if (!in) return;  // first run
  std::stringstream ss;
  ss << in.rdbuf();
  JsonValue root;
  std::string why;
  if (!json::parse_json(ss.str(), &root, &why) || !root.is(JsonValue::Type::Object)) {
    std::fprintf(stderr, "beachref_sim: ignoring unreadable state file %s (%s)\n", path_.c_str(), why.c_str());
    return;
  }
  for (std::size_t i = 0; i < root.keys.size(); ++i) values_[root.keys[i]] = to_text(root.items[i]);
}

void FileStore::set(const std::string& key, const std::string& value) {
  MemoryStore::set(key, value);
  // Values are JSON texts written by AdminCore, embedded as members.
  std::string out = "{\n";
  bool first = true;
  for (const auto& kv : values_) {
    JsonWriter k;
    k.value(kv.first);
    out += (first ? "  " : ",\n  ") + std::move(k).str() + ": " + kv.second;
    first = false;
  }
  out += "\n}\n";
  const std::string tmp = path_ + ".tmp";
  {
    std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
    f << out;
    if (!f) {
      std::fprintf(stderr, "beachref_sim: cannot write %s\n", tmp.c_str());
      return;
    }
  }
  std::remove(path_.c_str());  // Windows rename does not replace
  if (std::rename(tmp.c_str(), path_.c_str()) != 0)
    std::fprintf(stderr, "beachref_sim: cannot replace %s\n", path_.c_str());
}

// ---- session --------------------------------------------------------------------------

Session::Session(admin::Store* store) {
  device_.wifi = WifiState::Connected;
  const admin::Ports ports{store ? store : &memory_store_, this, this, this, this, this, this};
  store_ = store;  // before AdminCore, which asks keeps_match()
  admin_ = std::make_unique<admin::AdminCore>(ports);
  restore_match();
}

void Session::record_match(const std::string& name, const JsonValue& args) {
  if (name == "start_match" || name == "reset_match") {
    std::vector<std::string> kept;
    if (name == "start_match") {
      match_start_args_ = json_text(args);
    } else {
      // A reset keeps changed settings and the sides: replay those from 0-0.
      for (const std::string& op : match_ops_)
        if (op.find(R"("tool":"change_settings")") != std::string::npos)
          kept.push_back(R"({"t":0,)" + op.substr(op.find("\"tool\"")));
      if (!kept.empty())  // a server chosen for a later set does not count
        kept.push_back(std::string(R"({"t":0,"tool":"change_settings","args":{"first_server_team":")") +
                       to_string(engine_.config().first_server) + R"("}})");
      kept.push_back(std::string(R"({"t":0,"tool":"set_sides","args":{"left_team":")") +
                     to_string(engine_.left_team()) + R"("}})");
    }
    match_ops_ = std::move(kept);
    match_started_unix_ = unix_seconds();
    match_start_ms_ = now_ms_;
  } else {
    JsonWriter w;
    w.begin_object().kv("t", now_ms_ - match_start_ms_).kv("tool", name);
    w.key("args");
    write_json(w, args);
    w.end_object();
    match_ops_.push_back(std::move(w).str());
  }
  save_match();
}

void Session::save_match() {
  if (!store_) return;
  std::string ops = "[";
  for (std::size_t i = 0; i < match_ops_.size(); ++i) ops += (i ? "," : "") + match_ops_[i];
  ops += "]";
  JsonWriter w;
  w.begin_object().kv("version", 1);
  w.kv("started_unix", static_cast<uint64_t>(match_started_unix_ > 0 ? match_started_unix_ : 0));
  w.key("start").raw_json(match_start_args_);
  w.key("ops").raw_json(ops);
  w.end_object();
  store_->set("match", std::move(w).str());
}

void Session::restore_match() {
  std::string text;
  if (!store_ || !store_->get("match", &text) || text.empty()) return;
  JsonValue m;
  std::string why;
  const JsonValue* start = nullptr;
  const JsonValue* ops = nullptr;
  uint64_t started = 0;
  if (!json::parse_json(text, &m, &why) || !(start = m.get("start")) || !start->is(JsonValue::Type::Object) ||
      !(ops = m.get("ops")) || !ops->is(JsonValue::Type::Array) || !m.get("started_unix") ||
      !m.get("started_unix")->as_u64(&started)) {
    std::fprintf(stderr, "beachref_sim: saved match ignored (unreadable)\n");
    return;
  }
  // Replay on a clock where the match started at 0; afterwards the session
  // clock continues from the wall time elapsed since the start.
  if (!dispatcher_.call("start_match", *start, 0).ok) {
    std::fprintf(stderr, "beachref_sim: saved match ignored (bad settings)\n");
    engine_ = MatchEngine{};
    return;
  }
  uint64_t last_t = 0;
  std::size_t replayed = 0;
  for (const JsonValue& op : ops->items) {
    const JsonValue* tool = op.get("tool");
    const JsonValue* args = op.get("args");
    uint64_t t = 0;
    if (!tool || !tool->is(JsonValue::Type::String) || !changes_match(tool->text) ||
        tool->text == "start_match" || tool->text == "reset_match" || !args ||
        !op.get("t") || !op.get("t")->as_u64(&t))
      break;  // keep what replayed so far
    if (!dispatcher_.call(tool->text, *args, t).ok) break;
    match_ops_.push_back(json_text(op));
    last_t = t;
    ++replayed;
  }
  policy_.reset();
  match_start_args_ = json_text(*start);
  match_started_unix_ = static_cast<int64_t>(started);
  match_start_ms_ = 0;
  const int64_t elapsed_s = unix_seconds() - match_started_unix_;
  const uint64_t elapsed_ms = elapsed_s > 0 ? static_cast<uint64_t>(elapsed_s) * 1000u : 0u;
  clock_offset_ms_ = elapsed_ms > last_t ? elapsed_ms : last_t;
  now_ms_ = clock_offset_ms_;
  match_counted_ = engine_.is_match_over();  // counted when it was won, before the restart
  std::fprintf(stderr, "beachref_sim: match restored (%zu of %zu actions)\n", replayed, ops->items.size());
}

voice::ToolResult Session::run_tool(const std::string& name, const JsonValue& args) {
  if (admin::AdminCore::is_tournament_tool(name)) {  // the tournament's own tools (tools.json "handled_by")
    voice::ToolResult t;
    t.json = admin_->tournament_tool(name);
    t.ok = t.json.rfind(R"({"ok":true)", 0) == 0;
    return t;
  }
  const Team winner = engine_.is_match_over() ? engine_.match_winner() : Team::A;
  voice::ToolResult r = dispatcher_.call(name, args, now_ms_);
  if (r.ok && changes_match(name)) record_match(name, args);
  if (r.ok && (name == "start_match" || name == "reset_match")) banners_.clear();  // an old countdown too
  // Remember who played once a match is decided (stats + name suggestions);
  // an undo of the winning point takes it back, so a re-won match counts once.
  if (r.ok && (name == "start_match" || name == "reset_match")) match_counted_ = false;
  if (r.ok && name == "undo_last_point" && match_counted_ && !engine_.is_match_over()) {
    players_.unrecord_match(engine_, winner);
    match_counted_ = false;
    r.json = admin::mark_match_reopened(r.json);  // the admin history drops the match too
  }
  if (r.ok && name == "add_point" && engine_.milestones().match_won) {
    players_.record_match(engine_, now_ms_);
    match_counted_ = true;
  }
  if (r.has_message) banners_.show_message(r.message.text, r.message.seconds, now_ms_);
  if (r.show_climate)
    banners_.show_climate(climate_.valid, climate_.temperature_c, climate_.humidity_pct, 8, now_ms_);
  if (r.timeout.start && r.timeout.is_break) banners_.start_break(r.timeout.seconds, now_ms_);
  else if (r.timeout.start) banners_.start_timeout(r.timeout.has_team, r.timeout.team, r.timeout.seconds, now_ms_);
  if (r.timeout.end) banners_.end_timeout();
  if (r.show_address) {  // the boot text: the simulator's address (server.py sets it)
    boot_start_ms_ = now_ms_;
    boot_until_ms_ = now_ms_ + kAddressScreenMs;
  }
  banners_.update(display::make_display_model(engine_, device_), now_ms_);
  // Finished matches go to the admin history, whatever triggered the point.
  if (r.ok) admin_->on_tool_result(r.json);
  return r;
}

std::string Session::local_command(const JsonValue& req) {
  if (!router_) return error("local_command: no command list loaded (set_commands)");
  std::string id;
  double confidence = 1.0;
  if (!opt_string(req, "id", &id) || id.empty()) return error("local_command: \"id\" must be a string");
  if (const JsonValue* c = req.get("confidence")) {
    if (!c->is(JsonValue::Type::Number)) return error("local_command: \"confidence\" must be a number");
    confidence = std::strtod(c->text.c_str(), nullptr);
  }
  const voice::CommandRouter::Result r =
      router_->handle(id, confidence, now_ms_, [this](const std::string& tool, const std::string& args) {
        JsonValue a;
        std::string why;
        if (!json::parse_json(args, &a, &why)) a.type = JsonValue::Type::Object;
        return run_tool(tool, a);
      });
  JsonWriter w;
  w.begin_object().kv("ok", true).kv("kind", voice::CommandRouter::to_string(r.kind));
  w.kv("command", r.command).kv("tool", r.tool);
  w.key("args");
  if (r.args_json.empty()) w.null(); else w.raw_json(r.args_json);
  w.key("clips").begin_array();
  for (const std::string& c : r.clips) w.value(c);
  w.end_array();
  w.key("result");
  if (r.tool_json.empty()) w.null(); else w.raw_json(r.tool_json);
  w.end_object();
  return std::move(w).str();
}

std::string Session::http(const JsonValue& req) {
  admin::HttpRequest r;
  if (!opt_string(req, "method", &r.method) || !opt_string(req, "target", &r.target) ||
      !opt_string(req, "body", &r.body) || !opt_string(req, "client", &r.client_id) ||
      r.method.empty() || r.target.empty())
    return error("http: \"method\" and \"target\" must be strings, \"body\" a string");
  if (const JsonValue* h = req.get("headers")) {
    if (!h->is(JsonValue::Type::Array)) return error("http: \"headers\" must be [[name, value], ...]");
    for (const JsonValue& pair : h->items) {
      if (!pair.is(JsonValue::Type::Array) || pair.items.size() != 2 ||
          !pair.items[0].is(JsonValue::Type::String) || !pair.items[1].is(JsonValue::Type::String))
        return error("http: \"headers\" must be [[name, value], ...]");
      r.headers.push_back({pair.items[0].text, pair.items[1].text});
    }
  }
  const admin::HttpResponse resp = admin_->handle(r);
  JsonWriter w;
  w.begin_object().kv("ok", true).kv("status", resp.status).kv("content_type", resp.content_type);
  w.key("headers").begin_array();
  for (const auto& h : resp.headers) w.begin_array().value(h.first).value(h.second).end_array();
  w.end_array();
  w.kv("body", resp.body).end_object();
  return std::move(w).str();
}

// ---- admin ports ------------------------------------------------------------------------

std::string Session::tool(const std::string& name, const std::string& args_json) {
  JsonValue args;
  std::string why;
  if (!json::parse_json(args_json, &args, &why)) return error("bad arguments: " + why);
  return run_tool(name, args).json;
}

void Session::display_state(std::string* screen, std::string* banner) {
  banner->clear();
  if (now_ms_ < boot_until_ms_) {
    *screen = "boot";
    return;
  }
  if (admin_ && admin_->pairing_seconds_left() > 0) {
    *screen = "pairing";
    return;
  }
  const display::DisplayModel model = panel_model(now_ms_);
  banners_.update(model, now_ms_);
  const display::Banner* b = banners_.current(now_ms_);
  if (b && display::is_overlay_banner(b->kind)) {
    *screen = "banner";
    *banner = display::banner_label(*b);
  } else if (tournament_screen_.active()) {
    *screen = tournament_screen_.name(now_ms_);
  } else if (model.phase == Phase::MatchOver) {
    *screen = "match_over";
  } else if (b) {
    *screen = "banner";
    *banner = display::banner_label(*b);
  } else {
    *screen = "scoreboard";
  }
}

std::string Session::player_add(const std::string& name, uint32_t* id) {
  const Status st = players_.add(name, id);
  return st == Status::Ok ? "" : to_string(st);
}

std::string Session::player_rename(uint32_t id, const std::string& name) {
  const Status st = players_.rename(id, name);
  return st == Status::Ok ? "" : to_string(st);
}

std::string Session::player_remove(uint32_t id) {
  const Status st = players_.remove(id);
  return st == Status::Ok ? "" : to_string(st);
}

bool Session::players_load(const std::string& json) {
  std::string why;
  return players_.from_json(json, &why) == Status::Ok;
}

std::string Session::climate_json() {
  if (!climate_.valid) return "null";
  JsonWriter w;
  w.begin_object();
  w.kv("temperature_c", climate_.temperature_c).kv("humidity_pct", climate_.humidity_pct);
  w.kv("brightness_scale", thermal_.scale()).kv("overheated", thermal_.overheated());
  w.end_object();
  return std::move(w).str();
}

void Session::set_commentary(const std::string& level) {
  voice::CommentaryLevel l = voice::CommentaryLevel::Helpful;
  if (voice::parse_commentary_level(level, &l)) policy_.set_level(l);
}

bool Session::get(const std::string& key, std::string* value) {
  auto it = secrets_.find(key);
  if (it == secrets_.end()) return false;
  *value = it->second;
  return true;
}

void Session::set(const std::string& key, const std::string& value) { secrets_[key] = value; }

admin::WifiStatus Session::status(const std::vector<admin::SavedNetwork>& saved) {
  admin::WifiStatus s;
  if (saved.empty()) {
    s.ip = "4.3.2.1";
  } else {
    s.connected_ssid = saved.front().ssid;
    s.ip = "192.168.1.50";
  }
  return s;
}

std::vector<admin::ScanResult> Session::scan() {
  return {{"Phone hotspot", -48, true}, {"BeachBar-Guest", -67, false}, {"Kiosk-WiFi", -81, true}};
}

int64_t Session::unix_seconds() { return static_cast<int64_t>(std::time(nullptr)); }

void Session::fill(uint8_t* buf, std::size_t len) {
  std::random_device rd;
  for (std::size_t i = 0; i < len; ++i) buf[i] = static_cast<uint8_t>(rd() & 0xffu);
}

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

  uint64_t now = clock_ms + clock_offset_ms_;
  if (const JsonValue* t = req.get("now_ms")) {
    if (!t->as_u64(&now)) return error("now_ms must be a non-negative integer");
  }
  const JsonValue* c = req.get("cmd");
  if (!c || !c->is(JsonValue::Type::String)) return error("missing \"cmd\"");
  const std::string& cmd = c->text;

  now_ms_ = now;

  if (cmd == "frame") return frame_response(now);
  if (cmd == "http") return http(req);
  if (cmd == "admin_config") {
    admin::AdminOptions opts;
    if (const JsonValue* p = req.get("personas")) {
      if (!p->is(JsonValue::Type::Array)) return error("admin_config: \"personas\" must be an array");
      opts.personas.clear();
      for (const JsonValue& n : p->items) {
        if (!n.is(JsonValue::Type::String) || n.text.empty())
          return error("admin_config: \"personas\" must be non-empty strings");
        opts.personas.push_back(n.text);
      }
      if (opts.personas.empty()) opts.personas.push_back("classic");
    }
    admin_->set_options(std::move(opts));
    // Watch token from the environment (cloud demo): the simulator keeps
    // secrets in memory only, so the server passes it at every start.
    if (const JsonValue* t = req.get("watch_token")) {
      if (!t->is(JsonValue::Type::String) || !admin_->set_watch_token(t->text))
        return error("admin_config: \"watch_token\" must be at most 64 printable ASCII characters without spaces");
    }
    JsonWriter w;
    w.begin_object().kv("ok", true).end_object();
    return std::move(w).str();
  }
  if (cmd == "status") return ok_with_status();
  if (cmd == "state" || cmd == "summary") {
    JsonWriter w;
    w.begin_object().kv("ok", true).key(cmd.c_str());
    w.raw_json(cmd == "state" ? engine_.to_json() : engine_.summary_json());
    w.end_object();
    return std::move(w).str();
  }

  // Direct form, e.g. {"cmd":"add_point","team":"A"} (cmd / now_ms stripped).
  for (const std::string& tool : voice::ToolDispatcher::tool_names())
    if (cmd == tool) return run_tool(cmd, without_cmd_meta(req)).json;

  // LLM form: {"cmd":"tool","name":"add_point","args":{"team":"A"}}.
  if (cmd == "tool") {
    const JsonValue* n = req.get("name");
    if (!n || !n->is(JsonValue::Type::String)) return error("tool: missing \"name\"");
    JsonValue empty;
    empty.type = JsonValue::Type::Object;
    const JsonValue* args = req.get("args");
    return run_tool(n->text, args ? *args : empty).json;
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

  if (cmd == "set_device") {
    std::string wifi;
    if (!opt_string(req, "wifi", &wifi) || !opt_bool(req, "listening", &device_.listening) ||
        !opt_bool(req, "error", &device_.error))
      return error("set_device: a parameter has the wrong type");
    user_error_ = device_.error;
    sync_device_error();
    if (wifi == "connected") device_.wifi = WifiState::Connected;
    else if (wifi == "connecting") device_.wifi = WifiState::Connecting;
    else if (wifi == "disconnected") device_.wifi = WifiState::Disconnected;
    else if (!wifi.empty()) return error("\"wifi\" must be connected|connecting|disconnected");
    return ok_with_status();
  }

  if (cmd == "set_commands") {
    std::string text, why;
    voice::CommandSet set;
    if (!opt_string(req, "json", &text) || text.empty()) return error("set_commands: \"json\" must be a string");
    if (!voice::CommandSet::parse(text, &set, &why)) return error("set_commands: " + why);
    commands_ = std::move(set);
    router_ = std::make_unique<voice::CommandRouter>(commands_, engine_, dispatcher_);
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("commands", static_cast<uint64_t>(commands_.commands().size()));
    w.kv("phrases", static_cast<uint64_t>(commands_.phrase_count())).end_object();
    return std::move(w).str();
  }
  if (cmd == "local_command") return local_command(req);

  // Bluetooth watch link without a radio (tests): {"cmd":"ble","conn":1,
  // "write":"<hex>"} | "read":"state"|"info" | "disconnect":true -> {"frame"}.
  if (cmd == "ble") {
    int conn = 0;
    std::string write_hex, read;
    if (!opt_int(req, "conn", &conn) || !opt_string(req, "write", &write_hex) || !opt_string(req, "read", &read))
      return error("ble: \"conn\" must be an integer, \"write\" / \"read\" strings");
    if (const JsonValue* d = req.get("disconnect"); d && d->is(JsonValue::Type::Bool) && d->boolean) {
      admin_->ble_disconnected(conn);
      ble_conns_.erase(conn);
      return R"({"ok":true})";
    }
    if (ble_conns_.insert(conn).second) admin_->ble_connected(conn);
    admin::AdminCore::BleFrame f{};
    if (!write_hex.empty()) {
      std::vector<uint8_t> bytes;
      for (std::size_t i = 0; i + 1 < write_hex.size(); i += 2)
        bytes.push_back(static_cast<uint8_t>(std::strtoul(write_hex.substr(i, 2).c_str(), nullptr, 16)));
      const std::size_t paired_before = admin_->paired_watches().size();
      f = admin_->ble_write(conn, bytes.data(), bytes.size());
      if (admin_->paired_watches().size() > paired_before) banners_.show_message("WATCH PAIRED", 4, now_ms_);
    } else if (read == "info") {
      f = admin_->ble_info(conn);
    } else {
      f = admin_->ble_state(conn);
    }
    static const char* kHex = "0123456789abcdef";
    std::string hex;
    for (uint8_t b : f) {
      hex += kHex[b >> 4];
      hex += kHex[b & 0x0F];
    }
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("frame", hex).end_object();
    return std::move(w).str();
  }

  // The AI referee settings for server.py's voice service (internal: not in the
  // browser's command list, because it carries the write-only API key).
  if (cmd == "llm_config") {
    std::string provider, model, key;
    admin_->llm_config(&provider, &model, &key);
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("provider", provider).kv("model", model).kv("api_key", key).end_object();
    return std::move(w).str();
  }

  if (cmd == "set_climate") {
    const JsonValue* t = req.get("temperature_c");
    const JsonValue* h = req.get("humidity_pct");
    if (!t && !h) {
      climate_ = voice::ClimateReading{};  // no sensor fitted: start fresh, no dimming
      thermal_ = display::ThermalGovernor{};
    } else {
      if (!t || !h || !t->is(JsonValue::Type::Number) || !h->is(JsonValue::Type::Number))
        return error("set_climate: \"temperature_c\" and \"humidity_pct\" must be numbers (or send {} for no sensor)");
      climate_.valid = true;
      climate_.temperature_c = std::strtod(t->text.c_str(), nullptr);
      climate_.humidity_pct = std::strtod(h->text.c_str(), nullptr);
      thermal_.update(climate_.temperature_c);
    }
    dispatcher_.set_climate(climate_);
    sync_device_error();
    JsonWriter w;
    w.begin_object().kv("ok", true).key("climate").raw_json(climate_json()).end_object();
    return std::move(w).str();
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

display::DisplayModel Session::panel_model(uint64_t now_ms) {
  display::DisplayModel model = display::make_display_model(engine_, device_);
  model.digits = digits_;
  display::TournamentView view;
  if (admin_ && admin_->tournament_on_board()) {
    model.game_label = display::tournament_game_label(admin_->tournament());
    view = display::make_tournament_view(admin_->tournament(), model.phase == Phase::MatchOver);
  }
  tournament_screen_.set(view, now_ms);
  return model;
}

const char* Session::render_panel(display::MemoryCanvas& canvas, uint64_t now_ms, std::string* banner_out) {
  const char* screen = "scoreboard";
  std::string banner;
  bool has_banner = false;

  const display::DisplayModel model = panel_model(now_ms);
  banners_.update(model, now_ms);  // also when the boot screen covers it: timeouts run out
  const display::Banner* b = banners_.current(now_ms);
  const uint32_t pairing_left = admin_ ? admin_->pairing_seconds_left() : 0;
  if (now_ms < boot_until_ms_) {
    display::render_boot(canvas, boot_text_, device_, now_ms - boot_start_ms_);
    canvas.present();
    screen = "boot";
  } else if (pairing_left > 0) {
    display::render_pairing(canvas, admin::ble::board_name(admin_->board_code()), pairing_left, device_, now_ms);
    screen = "pairing";
  } else if (b && display::is_overlay_banner(b->kind)) {
    display::render_frame(canvas, model, banners_, now_ms);
    screen = "banner";
    banner = display::banner_label(*b);
    has_banner = true;
  } else if (tournament_screen_.active()) {
    tournament_screen_.render(canvas, model, now_ms);
    screen = tournament_screen_.name(now_ms);
  } else {
    display::render_frame(canvas, model, banners_, now_ms);
    if (model.phase == Phase::MatchOver) {
      screen = "match_over";
    } else if (b) {
      screen = "banner";
      banner = display::banner_label(*b);
      has_banner = true;
    }
  }
  *banner_out = has_banner ? banner : std::string();
  return screen;
}

std::string Session::frame_response(uint64_t now_ms) {
  display::MemoryCanvas canvas(display::layout::kWidth, display::layout::kHeight);
  std::string banner;
  const char* screen = render_panel(canvas, now_ms, &banner);
  const bool has_banner = !banner.empty();
  const uint32_t pairing_left = admin_ ? admin_->pairing_seconds_left() : 0;

  JsonWriter w;
  w.begin_object();
  w.kv("ok", true);
  w.kv("width", canvas.width());
  w.kv("height", canvas.height());
  w.kv("screen", screen);
  w.key("banner");
  if (has_banner) w.value(banner); else w.null();
  // What the real panel would emit: admin brightness x overheat dimming.
  std::string rgb = canvas.to_rgb_bytes();
  const double scale = brightness();
  if (scale < 0.999)
    for (char& c : rgb)
      c = static_cast<char>(static_cast<uint8_t>(std::lround(static_cast<uint8_t>(c) * scale)));
  w.kv("rgb", base64_encode(rgb));
  w.kv("brightness", scale);
  w.key("climate").raw_json(climate_json());
  // Team timeout or break countdown ("break":true), and how many have run out (the page whistles
  // when this grows).
  w.key("timeout");
  if (const display::Banner* t = banners_.countdown(); t && banners_.timeout_running(now_ms)) {
    w.begin_object().key("team");
    if (t->both_teams) w.null(); else w.value(to_string(t->team));
    w.kv("seconds_left", static_cast<int>(banners_.timeout_seconds_left(now_ms)));
    if (t->kind == display::BannerKind::Break) w.kv("break", true);  // break timer, not a team timeout
    w.end_object();
  } else {
    w.null();
  }
  w.kv("timeouts_over", static_cast<int>(banners_.timeouts_over()));
  w.key("pairing");
  if (pairing_left > 0) {
    w.begin_object().kv("board", admin::ble::board_name(admin_->board_code()));
    w.kv("seconds_left", static_cast<int>(pairing_left)).end_object();
  } else {
    w.null();
  }
  w.key("status").raw_json(engine_.status_json());
  w.end_object();
  return std::move(w).str();
}

bool Session::panel_frame(admin::PanelFrame* out) {
  display::MemoryCanvas canvas(display::layout::kWidth, display::layout::kHeight);
  std::string banner;
  render_panel(canvas, now_ms_, &banner);
  std::string rgb = canvas.to_rgb_bytes();
  if (frame_seq_ == 0 || rgb != last_frame_rgb_) {
    last_frame_rgb_ = rgb;
    ++frame_seq_;
  }
  out->width = canvas.width();
  out->height = canvas.height();
  out->seq = frame_seq_;
  out->brightness = brightness();
  out->rgb = std::move(rgb);
  return true;
}

std::string Session::info_json() {
  JsonWriter w;
  w.begin_object().kv("version", "simulator").kv("uptime_s", now_ms_ / 1000).kv("reset_reason", "power_on");
  w.key("heap").null().key("crash").null().end_object();
  return std::move(w).str();
}

}  // namespace beachref::sim
