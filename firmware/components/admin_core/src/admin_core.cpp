// SPDX-License-Identifier: MIT
//
// Behaviour mirrors docs/rest_api.md and is pinned by the end-to-end tests in
// simulator/tests/test_admin_api.py (which run against this code through the
// simulator) plus tests/admin_core.
#include "admin_core/admin_core.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <initializer_list>

#include "admin_core/crypto.hpp"
#include "match_engine/json_reader.hpp"
#include "match_engine/json_writer.hpp"

namespace beachref::admin {

using json::JsonValue;
using json::JsonWriter;

namespace {

const std::vector<std::string> kLanguages{"en"};
const std::vector<std::string> kCommentary{"silent", "helpful", "trash_talk"};
const std::vector<std::string> kProviders{"gemini", "openai", "groq"};
const std::vector<std::string> kBrightnessModes{"day", "sunset"};

// ---- small helpers -------------------------------------------------------------------

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

std::string trim(const std::string& s) {
  std::size_t b = 0, e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

std::string url_decode(const std::string& s, bool plus_is_space) {
  std::string out;
  for (std::size_t i = 0; i < s.size(); ++i) {
    std::string byte;
    if (s[i] == '%' && i + 2 < s.size() && crypto::from_hex(s.substr(i + 1, 2), &byte)) {
      out += byte;
      i += 2;
      continue;
    }
    out += (plus_is_space && s[i] == '+') ? ' ' : s[i];
  }
  return out;
}

std::map<std::string, std::string> parse_query(const std::string& q) {
  std::map<std::string, std::string> out;
  std::size_t start = 0;
  while (start <= q.size()) {
    const std::size_t amp = q.find('&', start);
    const std::string pair = q.substr(start, amp == std::string::npos ? std::string::npos : amp - start);
    if (!pair.empty()) {
      const std::size_t eq = pair.find('=');
      const std::string k = url_decode(pair.substr(0, eq), true);
      const std::string v = eq == std::string::npos ? "" : url_decode(pair.substr(eq + 1), true);
      if (!k.empty() && !out.count(k)) out[k] = v;
    }
    if (amp == std::string::npos) break;
    start = amp + 1;
  }
  return out;
}

std::vector<std::string> split_path(const std::string& route) {
  std::vector<std::string> parts;
  std::string cur;
  for (char c : route) {
    if (c == '/') {
      if (!cur.empty()) parts.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) parts.push_back(cur);
  if (parts.empty()) parts.push_back("");
  return parts;
}

bool is_digits(const std::string& s) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/// Integer JSON literal (no fraction / exponent), like Python's isinstance(v, int).
bool json_int(const JsonValue& v, long* out) {
  if (!v.is(JsonValue::Type::Number)) return false;
  const std::string& t = v.text;
  std::size_t i = (!t.empty() && t[0] == '-') ? 1 : 0;
  if (i >= t.size() || t.size() > 12) return false;
  for (std::size_t j = i; j < t.size(); ++j)
    if (t[j] < '0' || t[j] > '9') return false;
  *out = std::strtol(t.c_str(), nullptr, 10);
  return true;
}

/// Value as text, like Python's str() of a JSON scalar ("True" for true).
std::string scalar_text(const JsonValue& v) {
  switch (v.type) {
    case JsonValue::Type::String: return v.text;
    case JsonValue::Type::Number: return v.text;
    case JsonValue::Type::Bool: return v.boolean ? "True" : "False";
    default: return "";
  }
}

std::string join(const std::vector<std::string>& items) {
  std::string s;
  for (std::size_t i = 0; i < items.size(); ++i) s += (i ? ", " : "") + items[i];
  return s;
}

bool contains(const std::vector<std::string>& v, const std::string& s) {
  return std::find(v.begin(), v.end(), s) != v.end();
}

HttpResponse json_response(int status, std::string body) {
  HttpResponse r;
  r.status = status;
  r.body = std::move(body);
  return r;
}

HttpResponse error(int status, const std::string& message) {
  JsonWriter w;
  w.begin_object().kv("ok", false).kv("error", message).end_object();
  return json_response(status, std::move(w).str());
}

HttpResponse ok_empty() { return json_response(200, R"({"ok":true})"); }

/// `{"ok":true,<rest of obj>` for an object JSON text `{...}`.
std::string with_ok(const std::string& object_json) {
  if (object_json.size() < 2 || object_json.front() != '{') return R"({"ok":true})";
  if (object_json == "{}") return R"({"ok":true})";
  return std::string(R"({"ok":true,)") + object_json.substr(1);
}

/// Parses a request body that must be a JSON object ("" counts as {}).
bool body_object(const std::string& body, JsonValue* out, HttpResponse* err) {
  if (body.empty()) {
    out->type = JsonValue::Type::Object;
    return true;
  }
  std::string why;
  if (!json::parse_json(body, out, &why)) {
    *err = error(400, "body must be JSON");
    return false;
  }
  if (!out->is(JsonValue::Type::Object)) {
    *err = error(400, "body must be a JSON object");
    return false;
  }
  return true;
}

void write_list(JsonWriter& w, const char* key, const std::vector<std::string>& items) {
  w.key(key).begin_array();
  for (const std::string& s : items) w.value(s);
  w.end_array();
}

}  // namespace

std::string HttpRequest::header(const std::string& name) const {
  const std::string want = lower(name);
  for (const auto& h : headers)
    if (lower(h.first) == want) return h.second;
  return "";
}

// ---- construction & persistence ------------------------------------------------------------

AdminCore::AdminCore(const Ports& ports, Options options) : p_(ports), options_(std::move(options)) {
  load();
  std::string players;
  if (p_.store->get("players", &players) && !players.empty()) p_.match->players_load(players);
  p_.match->set_commentary(settings_.commentary);
  p_.match->set_brightness(brightness_percent());
}

int AdminCore::brightness_percent() const {
  return settings_.brightness_mode == "sunset" ? settings_.brightness_sunset : settings_.brightness_day;
}

void AdminCore::load() {
  std::string text;
  JsonValue v;
  std::string why;
  if (p_.store->get("pin", &text) && json::parse_json(text, &v, &why) && v.is(JsonValue::Type::Object))
    pin_json_ = text;
  if (p_.store->get("settings", &text) && json::parse_json(text, &v, &why)) {
    auto str = [&v](const char* k, std::string* out) {
      if (const JsonValue* x = v.get(k); x && x->is(JsonValue::Type::String)) *out = x->text;
    };
    auto num = [&v](const char* k, int* out) {
      long n = 0;
      if (const JsonValue* x = v.get(k); x && json_int(*x, &n)) *out = static_cast<int>(n);
    };
    str("persona", &settings_.persona);
    str("language", &settings_.language);
    str("commentary", &settings_.commentary);
    str("brightness_mode", &settings_.brightness_mode);
    if (const JsonValue* x = v.get("speech_rate"); x && x->is(JsonValue::Type::Number))
      settings_.speech_rate = std::strtod(x->text.c_str(), nullptr);
    num("volume", &settings_.volume);
    num("brightness_day", &settings_.brightness_day);
    num("brightness_sunset", &settings_.brightness_sunset);
  }
  if (p_.store->get("llm", &text) && json::parse_json(text, &v, &why)) {
    if (const JsonValue* x = v.get("provider"); x && x->is(JsonValue::Type::String)) llm_provider_ = x->text;
    if (const JsonValue* x = v.get("model"); x && x->is(JsonValue::Type::String)) llm_model_ = x->text;
  }
  if (p_.store->get("wifi", &text) && json::parse_json(text, &v, &why) && v.is(JsonValue::Type::Array)) {
    networks_.clear();
    for (const JsonValue& n : v.items) {
      const JsonValue* ssid = n.get("ssid");
      long prio = 0;
      const JsonValue* pr = n.get("priority");
      if (ssid && ssid->is(JsonValue::Type::String) && pr && json_int(*pr, &prio))
        networks_.push_back({ssid->text, static_cast<int>(prio)});
    }
  }
  if (!p_.secrets->get("watch_token", &watch_token_)) watch_token_.clear();
  if (p_.store->get("garmin", &text) && json::parse_json(text, &v, &why) && v.is(JsonValue::Type::Object)) {
    for (auto& kv : garmin_)
      if (const JsonValue* x = v.get(kv.first.c_str()); x && x->is(JsonValue::Type::String)) kv.second = x->text;
  }
  // History: a JSON array of summary objects. Re-split it into items by
  // tracking bracket depth (strings are escaped JSON, so braces inside them
  // are inside quotes).
  if (p_.store->get("history", &text) && json::parse_json(text, &v, &why) && v.is(JsonValue::Type::Array)) {
    history_.clear();
    int depth = 0;
    bool in_str = false, esc = false;
    std::size_t start = 0;
    for (std::size_t i = 0; i < text.size(); ++i) {
      const char c = text[i];
      if (in_str) {
        if (esc) esc = false;
        else if (c == '\\') esc = true;
        else if (c == '"') in_str = false;
        continue;
      }
      if (c == '"') in_str = true;
      else if (c == '{' || c == '[') {
        if (depth == 1 && c == '{') start = i;
        ++depth;
      } else if (c == '}' || c == ']') {
        --depth;
        if (depth == 1 && c == '}') history_.push_back(text.substr(start, i - start + 1));
      }
    }
  }
}

std::string AdminCore::settings_json() const {
  JsonWriter w;
  w.begin_object();
  w.kv("persona", settings_.persona).kv("language", settings_.language);
  w.kv("commentary", settings_.commentary).kv("speech_rate", settings_.speech_rate);
  w.kv("volume", settings_.volume).kv("brightness_day", settings_.brightness_day);
  w.kv("brightness_sunset", settings_.brightness_sunset).kv("brightness_mode", settings_.brightness_mode);
  w.end_object();
  return std::move(w).str();
}

std::string AdminCore::networks_json() const {
  JsonWriter w;
  w.begin_array();
  for (const SavedNetwork& n : networks_)
    w.begin_object().kv("ssid", n.ssid).kv("priority", n.priority).end_object();
  w.end_array();
  return std::move(w).str();
}

void AdminCore::save(const char* key) {
  const std::string k = key;
  if (k == "pin") {
    p_.store->set("pin", pin_json_.empty() ? "null" : pin_json_);
  } else if (k == "settings") {
    p_.store->set("settings", settings_json());
  } else if (k == "llm") {
    JsonWriter w;
    w.begin_object().kv("provider", llm_provider_).kv("model", llm_model_).end_object();
    p_.store->set("llm", std::move(w).str());
  } else if (k == "wifi") {
    p_.store->set("wifi", networks_json());
  } else if (k == "garmin") {
    JsonWriter w;
    w.begin_object();
    for (const auto& kv : garmin_) w.kv(kv.first.c_str(), kv.second);
    w.end_object();
    p_.store->set("garmin", std::move(w).str());
  } else if (k == "history") {
    std::string s = "[";
    for (std::size_t i = 0; i < history_.size(); ++i) s += (i ? "," : "") + history_[i];
    p_.store->set("history", s + "]");
  }
}

void AdminCore::save_players() { p_.store->set("players", p_.match->players_json()); }

void AdminCore::on_tool_result(const std::string& result_json) {
  JsonValue r;
  std::string why;
  if (!json::parse_json(result_json, &r, &why)) return;
  const JsonValue* ok = r.get("ok");
  const JsonValue* tool = r.get("tool");
  // Settings changed by voice are the same settings as on the admin page.
  if (ok && ok->boolean && tool && tool->is(JsonValue::Type::String)) {
    long n = 0;
    const JsonValue* b = r.get("brightness");
    if (tool->text == "change_brightness" && b && json_int(*b, &n) && n >= 5 && n <= 100) {
      (settings_.brightness_mode == "sunset" ? settings_.brightness_sunset : settings_.brightness_day) =
          static_cast<int>(n);
      p_.match->set_brightness(brightness_percent());
      save("settings");
      return;
    }
    const JsonValue* level = r.get("level");
    if (tool->text == "set_commentary" && level && level->is(JsonValue::Type::String) &&
        contains(kCommentary, level->text)) {
      settings_.commentary = level->text;
      save("settings");
      return;
    }
  }
  const JsonValue* events = r.get("events");
  const JsonValue* won = events ? events->get("match_won") : nullptr;
  if (!ok || !ok->boolean || !won || !won->boolean) return;
  std::string summary = p_.match->summary_json();
  const std::size_t close = summary.rfind('}');
  if (close == std::string::npos || close < 1) return;
  const bool empty = summary.find_first_not_of(" \t\r\n", 1) == close;
  summary.insert(close, std::string(empty ? "" : ",") + "\"finished_at\":" +
                            std::to_string(p_.clock->unix_seconds()));
  history_.insert(history_.begin(), summary);
  if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);
  save("history");
  save_players();
}

// ---- PIN & sessions ---------------------------------------------------------------------------

bool AdminCore::pin_matches(const std::string& pin) const {
  if (pin_json_.empty()) return false;
  JsonValue v;
  std::string why, salt;
  if (!json::parse_json(pin_json_, &v, &why)) return false;
  const JsonValue* s = v.get("salt");
  const JsonValue* h = v.get("hash");
  const JsonValue* it = v.get("iter");
  uint64_t iter = kPinIterations;
  if (!s || !h || !crypto::from_hex(s->text, &salt)) return false;
  if (it) it->as_u64(&iter);
  const std::string got = crypto::to_hex(crypto::pbkdf2_sha256(pin, salt, static_cast<uint32_t>(iter)));
  return crypto::equal_ct(got, h->text);
}

bool AdminCore::set_pin(const std::string& pin, std::string* why) {
  if (pin.size() < 4 || pin.size() > 8 || !is_digits(pin)) {
    *why = "PIN must be 4-8 digits";
    return false;
  }
  uint8_t salt[16];
  p_.random->fill(salt, sizeof salt);
  const std::string salt_bin(reinterpret_cast<const char*>(salt), sizeof salt);
  JsonWriter w;
  w.begin_object();
  w.kv("salt", crypto::to_hex(salt, sizeof salt));
  w.kv("hash", crypto::to_hex(crypto::pbkdf2_sha256(pin, salt_bin, kPinIterations)));
  w.kv("iter", static_cast<uint64_t>(kPinIterations));
  w.end_object();
  pin_json_ = std::move(w).str();
  sessions_.clear();  // log everyone out
  save("pin");
  return true;
}

bool AdminCore::session_valid(const HttpRequest& req, std::string* token) {
  const std::string cookie = req.header("Cookie");
  std::size_t start = 0;
  while (start < cookie.size()) {
    const std::size_t semi = cookie.find(';', start);
    const std::string part = trim(cookie.substr(start, semi == std::string::npos ? std::string::npos : semi - start));
    const std::size_t eq = part.find('=');
    if (eq != std::string::npos && part.substr(0, eq) == kSessionCookie) {
      const std::string value = part.substr(eq + 1);
      auto it = sessions_.find(value);
      if (it != sessions_.end()) {
        if (it->second > p_.clock->monotonic_ms()) {
          if (token) *token = value;
          return true;
        }
        sessions_.erase(it);
      }
    }
    if (semi == std::string::npos) break;
    start = semi + 1;
  }
  return false;
}

bool AdminCore::authorized(const HttpRequest& req) { return pin_json_.empty() || session_valid(req); }

HttpResponse AdminCore::login(const std::string& pin) {
  const uint64_t now = p_.clock->monotonic_ms();
  if (now < locked_until_ms_)
    return error(429, "too many attempts, retry in " + std::to_string((locked_until_ms_ - now + 999) / 1000) + " s");
  if (pin_json_.empty()) return error(409, "no PIN set");
  if (!pin_matches(pin)) {
    if (++failed_logins_ >= kMaxFailedLogins) {
      failed_logins_ = 0;
      locked_until_ms_ = now + kLockoutMs;
    }
    return error(401, "wrong PIN");
  }
  failed_logins_ = 0;
  uint8_t raw[32];
  p_.random->fill(raw, sizeof raw);
  const std::string token = crypto::base64url(raw, sizeof raw);
  sessions_[token] = now + kSessionTtlMs;
  HttpResponse r = ok_empty();
  r.headers.push_back({"Set-Cookie", std::string(kSessionCookie) + "=" + token + "; Max-Age=" +
                                         std::to_string(kSessionTtlMs / 1000) +
                                         "; Path=/; HttpOnly; SameSite=Strict"});
  return r;
}

// ---- request entry ------------------------------------------------------------------------------

HttpResponse AdminCore::handle(const HttpRequest& req) {
  const std::size_t q = req.target.find('?');
  const std::string path = url_decode(req.target.substr(0, q), false);
  const std::string query = q == std::string::npos ? "" : req.target.substr(q + 1);

  if ((req.method == "POST" || req.method == "PUT" || req.method == "DELETE") &&
      path != "/garmin-score" && !req.body.empty()) {
    std::string ctype = req.header("Content-Type");
    ctype = trim(ctype.substr(0, ctype.find(';')));
    if (ctype != "application/json") return error(415, "Content-Type must be application/json");
  }
  if (path == "/garmin-score") return garmin(req, query);
  if (path == "/watch") return watch(req);
  if (path.rfind("/api/v1/", 0) != 0) return error(404, "not found");
  return route(req, path.substr(8), query);
}

HttpResponse AdminCore::run_tool(const std::string& name, const std::string& args_json) {
  const std::string result = p_.match->tool(name, args_json.empty() ? "{}" : args_json);
  JsonValue r;
  std::string why;
  if (json::parse_json(result, &r, &why)) {
    const JsonValue* ok = r.get("ok");
    if (ok && !ok->boolean) {
      const JsonValue* e = r.get("error");
      const std::string msg = e ? e->text : "failed";
      const bool state = msg == "match_over" || msg == "nothing_to_undo" || msg == "invalid_state";
      return error(state ? 409 : 400, msg);
    }
  }
  return json_response(200, result);
}

HttpResponse AdminCore::route(const HttpRequest& req, const std::string& route_path, const std::string&) {
  const std::vector<std::string> parts = split_path(route_path);
  const std::string& head = parts[0];
  const std::string& m = req.method;

  JsonValue data;
  data.type = JsonValue::Type::Object;
  if (m == "POST" || m == "PUT") {
    HttpResponse err;
    if (!body_object(req.body, &data, &err)) return err;
  }
  auto str_field = [&data](const char* k, std::string* out) {
    const JsonValue* v = data.get(k);
    if (!v || !v->is(JsonValue::Type::String)) return false;
    *out = v->text;
    return true;
  };

  // ---- auth
  if (head == "auth") {
    const std::string sub = parts.size() > 1 ? parts[1] : "";
    if (m == "GET" && sub.empty() && parts.size() == 1) {
      const uint64_t now = p_.clock->monotonic_ms();
      JsonWriter w;
      w.begin_object().kv("ok", true).kv("pin_set", pin_set()).kv("authenticated", authorized(req));
      w.kv("locked_seconds", static_cast<uint64_t>(locked_until_ms_ > now ? (locked_until_ms_ - now) / 1000 : 0));
      w.end_object();
      return json_response(200, std::move(w).str());
    }
    if (m == "POST" && sub == "login") {
      std::string pin;
      str_field("pin", &pin);
      return login(pin);
    }
    if (m == "POST" && sub == "logout") {
      std::string token;
      if (session_valid(req, &token)) sessions_.erase(token);
      HttpResponse r = ok_empty();
      r.headers.push_back({"Set-Cookie", std::string(kSessionCookie) + "=; Max-Age=0; Path=/; HttpOnly; SameSite=Strict"});
      return r;
    }
    if (m == "PUT" && sub == "pin") {
      if (pin_set()) {
        if (!authorized(req)) return error(401, "PIN required");
        std::string current;
        if (!str_field("current_pin", &current) || !pin_matches(current)) return error(403, "current PIN is wrong");
      }
      std::string pin, why;
      str_field("pin", &pin);
      if (!set_pin(pin, &why)) return error(400, why);
      return login(pin);  // stay logged in
    }
    return error(404, "not found");
  }

  // ---- open: status, options, match, history/players reads
  if (head == "status" && m == "GET" && parts.size() == 1) {
    std::string screen, banner;
    p_.match->display_state(&screen, &banner);
    JsonWriter w;
    w.begin_object().kv("ok", true).key("status").raw_json(p_.match->status_json());
    w.kv("screen", screen).key("banner");
    if (banner.empty()) w.null(); else w.value(banner);
    w.key("climate").raw_json(p_.match->climate_json());
    w.end_object();
    return json_response(200, std::move(w).str());
  }
  if (head == "options" && m == "GET" && parts.size() == 1) {
    JsonWriter w;
    w.begin_object().kv("ok", true);
    write_list(w, "personas", options_.personas);
    write_list(w, "languages", kLanguages);
    write_list(w, "commentary", kCommentary);
    write_list(w, "providers", kProviders);
    write_list(w, "brightness_modes", kBrightnessModes);
    w.end_object();
    return json_response(200, std::move(w).str());
  }
  if (head == "match") {
    if (m == "GET" && parts.size() == 1)
      return json_response(200, R"({"ok":true,"match":)" + p_.match->state_json() + "}");
    if (m == "GET" && parts.size() == 2 && parts[1] == "summary")
      return json_response(200, R"({"ok":true,"summary":)" + p_.match->summary_json() + "}");
    if (m == "POST" && parts.size() == 2) {
      static const std::map<std::string, std::string> kActions{
          {"start", "start_match"}, {"point", "add_point"},   {"undo", "undo_last_point"},
          {"swap", "swap_sides"},   {"sides", "set_sides"},   {"reset", "reset_match"},
          {"text", "show_text"},     {"timer", "start_timer"}, {"stop_timer", "stop_timer"}};
      auto it = kActions.find(parts[1]);
      if (it != kActions.end()) return run_tool(it->second, req.body);
    }
    return error(404, "not found");
  }
  if (head == "history" && parts.size() == 1) {
    if (m == "GET") {
      std::string s = R"({"ok":true,"history":[)";
      for (std::size_t i = 0; i < history_.size(); ++i) s += (i ? "," : "") + history_[i];
      return json_response(200, s + "]}");
    }
    if (m == "DELETE") {
      if (!authorized(req)) return error(401, "PIN required");
      history_.clear();
      save("history");
      return ok_empty();
    }
  }
  if (head == "players") {
    if (m == "GET" && parts.size() == 1) return json_response(200, with_ok(p_.match->players_json()));
    std::string err;
    uint32_t id = 0;
    if (m == "POST" && parts.size() == 1) {
      std::string name;
      str_field("name", &name);
      err = p_.match->player_add(name, &id);
      if (err.empty()) {
        save_players();
        return json_response(200, R"({"ok":true,"id":)" + std::to_string(id) + "}");
      }
    } else if ((m == "PUT" || m == "DELETE") && parts.size() == 2 && is_digits(parts[1]) && parts[1].size() < 10) {
      if (!authorized(req)) return error(401, "PIN required");
      id = static_cast<uint32_t>(std::strtoul(parts[1].c_str(), nullptr, 10));
      if (m == "PUT") {
        std::string name;
        str_field("name", &name);
        err = p_.match->player_rename(id, name);
      } else {
        err = p_.match->player_remove(id);
      }
      if (err.empty()) {
        save_players();
        return ok_empty();
      }
    } else {
      return error(404, "not found");
    }
    return error(err == "not_found" ? 404 : 400, err);
  }

  // ---- protected configuration
  if (head == "settings" || head == "llm" || head == "wifi" || head == "garmin" || head == "watch") {
    if (!authorized(req)) return error(401, "PIN required");
  }

  // Watch / webhook token (write-only, like the LLM key).
  if (head == "watch" && parts.size() == 1 && (m == "GET" || m == "PUT")) {
    if (m == "PUT") {
      const JsonValue* t = data.get("token");
      if (!t || !t->is(JsonValue::Type::String) || !set_watch_token(t->text))
        return error(400, "\"token\" must be at most 64 printable ASCII characters without spaces (\"\" = no token)");
    }
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("token_set", !watch_token_.empty());
    w.kv("protocol", kWatchProtocolVersion).end_object();
    return json_response(200, std::move(w).str());
  }

  if (head == "settings" && parts.size() == 1) {
    if (m == "GET") return json_response(200, R"({"ok":true,"settings":)" + settings_json() + "}");
    if (m != "PUT") return error(404, "not found");
    static const std::vector<std::string> kKeys{"persona", "language", "commentary", "speech_rate",
                                                "volume", "brightness_day", "brightness_sunset", "brightness_mode"};
    for (const std::string& k : data.keys)
      if (!contains(kKeys, k)) return error(400, "unknown setting \"" + k + "\"");
    Settings s = settings_;
    auto one_of = [&data](const char* k, const std::vector<std::string>& allowed, std::string* out) -> std::string {
      const JsonValue* v = data.get(k);
      if (!v) return "";
      if (!v->is(JsonValue::Type::String) || !contains(allowed, v->text))
        return std::string("\"") + k + "\" must be one of " + join(allowed);
      *out = v->text;
      return "";
    };
    auto int_in = [&data](const char* k, long lo, long hi, int* out) -> std::string {
      const JsonValue* v = data.get(k);
      if (!v) return "";
      long n = 0;
      if (!json_int(*v, &n) || n < lo || n > hi)
        return std::string("\"") + k + "\" must be an integer " + std::to_string(lo) + ".." + std::to_string(hi);
      *out = static_cast<int>(n);
      return "";
    };
    for (const std::string& e : {one_of("persona", options_.personas, &s.persona),
                                 one_of("language", kLanguages, &s.language),
                                 one_of("commentary", kCommentary, &s.commentary),
                                 int_in("volume", 0, 100, &s.volume),
                                 int_in("brightness_day", 5, 100, &s.brightness_day),
                                 int_in("brightness_sunset", 5, 100, &s.brightness_sunset),
                                 one_of("brightness_mode", kBrightnessModes, &s.brightness_mode)})
      if (!e.empty()) return error(400, e);
    if (const JsonValue* v = data.get("speech_rate")) {
      const double rate = v->is(JsonValue::Type::Number) ? std::strtod(v->text.c_str(), nullptr) : -1;
      if (!v->is(JsonValue::Type::Number) || rate < 0.5 || rate > 2.0)
        return error(400, "\"speech_rate\" must be a number 0.5..2.0");
      s.speech_rate = rate;
    }
    settings_ = s;
    p_.match->set_commentary(settings_.commentary);
    p_.match->set_brightness(brightness_percent());
    save("settings");
    return json_response(200, R"({"ok":true,"settings":)" + settings_json() + "}");
  }

  if (head == "llm" && parts.size() == 1) {
    auto view = [this] {
      std::string key;
      const bool set = p_.secrets->get("llm_api_key", &key) && !key.empty();
      JsonWriter w;
      w.begin_object().kv("ok", true).kv("provider", llm_provider_).kv("model", llm_model_);
      w.kv("api_key_set", set).end_object();
      return json_response(200, std::move(w).str());
    };
    if (m == "GET") return view();
    if (m != "PUT") return error(404, "not found");
    for (const std::string& k : data.keys)
      if (k != "provider" && k != "model" && k != "api_key") return error(400, "unknown field \"" + k + "\"");
    std::string provider = llm_provider_, model = llm_model_;
    if (const JsonValue* v = data.get("provider")) {
      if (!v->is(JsonValue::Type::String) || !contains(kProviders, v->text))
        return error(400, "\"provider\" must be one of " + join(kProviders));
      provider = v->text;
    }
    if (const JsonValue* v = data.get("model")) {
      if (!v->is(JsonValue::Type::String) || v->text.empty() || v->text.size() > 64)
        return error(400, "\"model\" must be a string of 1..64 characters");
      model = v->text;
    }
    if (const JsonValue* v = data.get("api_key")) {
      if (!v->is(JsonValue::Type::String) || v->text.size() > 256)
        return error(400, "\"api_key\" must be a string (\"\" clears it)");
      const std::string key = trim(v->text);
      if (key.empty()) p_.secrets->erase("llm_api_key");
      else p_.secrets->set("llm_api_key", key);  // write-only: never returned
    }
    llm_provider_ = provider;
    llm_model_ = model;
    save("llm");
    return view();
  }

  if (head == "wifi") {
    if (m == "GET" && parts.size() == 1) {
      const WifiStatus st = p_.network->status(networks_);
      JsonWriter w;
      w.begin_object().kv("ok", true).key("status").begin_object();
      w.kv("mode", st.mode).key("connected_ssid");
      if (st.connected_ssid.empty()) w.null(); else w.value(st.connected_ssid);
      w.kv("ip", st.ip).kv("hostname", st.hostname).end_object();
      w.key("networks").begin_array();
      for (const SavedNetwork& n : networks_) {
        std::string pw;
        const bool has_pw = p_.secrets->get("wifi_pw:" + n.ssid, &pw) && !pw.empty();
        w.begin_object().kv("ssid", n.ssid).kv("priority", n.priority).kv("has_password", has_pw).end_object();
      }
      w.end_array().end_object();
      return json_response(200, std::move(w).str());
    }
    if (m == "GET" && parts.size() == 2 && parts[1] == "scan") {
      JsonWriter w;
      w.begin_object().kv("ok", true).key("networks").begin_array();
      for (const ScanResult& r : p_.network->scan())
        w.begin_object().kv("ssid", r.ssid).kv("rssi", r.rssi).kv("secure", r.secure).end_object();
      w.end_array().end_object();
      return json_response(200, std::move(w).str());
    }
    if (m == "POST" && parts.size() == 2 && parts[1] == "networks") {
      std::string ssid, pw;
      if (!str_field("ssid", &ssid) || ssid.empty() || ssid.size() > 32)
        return error(400, "\"ssid\" must be 1..32 characters");
      if (const JsonValue* v = data.get("password")) {
        if (!v->is(JsonValue::Type::String) || (!v->text.empty() && (v->text.size() < 8 || v->text.size() > 63)))
          return error(400, "\"password\" must be empty (open network) or 8..63 characters");
        pw = v->text;
      }
      long prio = 0;
      if (const JsonValue* v = data.get("priority"); v && (!json_int(*v, &prio) || prio < 0 || prio > 9))
        return error(400, "\"priority\" must be an integer 0..9");
      std::vector<SavedNetwork> next;
      for (const SavedNetwork& n : networks_)
        if (n.ssid != ssid) next.push_back(n);
      if (next.size() >= kMaxNetworks) return error(400, "at most 5 saved networks");
      next.push_back({ssid, static_cast<int>(prio)});
      std::stable_sort(next.begin(), next.end(),
                       [](const SavedNetwork& a, const SavedNetwork& b) { return a.priority > b.priority; });
      networks_ = std::move(next);
      if (pw.empty()) p_.secrets->erase("wifi_pw:" + ssid);
      else p_.secrets->set("wifi_pw:" + ssid, pw);  // write-only
      save("wifi");
      p_.network->networks_changed(networks_);
      return ok_empty();
    }
    if (m == "DELETE" && parts.size() == 3 && parts[1] == "networks") {
      const std::string& ssid = parts[2];
      auto it = std::find_if(networks_.begin(), networks_.end(),
                             [&ssid](const SavedNetwork& n) { return n.ssid == ssid; });
      if (it == networks_.end()) return error(404, "unknown network");
      networks_.erase(it);
      p_.secrets->erase("wifi_pw:" + ssid);
      save("wifi");
      p_.network->networks_changed(networks_);
      return ok_empty();
    }
    return error(404, "not found");
  }

  if (head == "garmin" && parts.size() == 1 && (m == "GET" || m == "PUT")) {
    auto view = [this] {
      JsonWriter w;
      w.begin_object().kv("ok", true).key("garmin").begin_object();
      for (const auto& kv : garmin_) w.kv(kv.first.c_str(), kv.second);
      w.end_object().end_object();
      return json_response(200, std::move(w).str());
    };
    if (m == "GET") return view();
    std::map<std::string, std::string> next = garmin_;
    for (const std::string& k : data.keys)
      if (!next.count(k)) return error(400, "unknown field \"" + k + "\"");
    for (const char* k : {"team_field", "home_field", "away_field"}) {
      if (const JsonValue* v = data.get(k)) {
        if (!v->is(JsonValue::Type::String) || v->text.empty() || v->text.size() > 32)
          return error(400, std::string("\"") + k + "\" must be 1..32 characters");
        next[k] = v->text;
      }
    }
    if (const JsonValue* v = data.get("home_team")) {
      if (!v->is(JsonValue::Type::String) || (v->text != "A" && v->text != "B"))
        return error(400, "\"home_team\" must be one of A, B");
      next["home_team"] = v->text;
    }
    garmin_ = std::move(next);
    save("garmin");
    return view();
  }

  return error(404, "not found");
}

// ---- Garmin webhook ---------------------------------------------------------------------------------

bool AdminCore::set_watch_token(const std::string& token) {
  if (token.size() > kMaxTokenLength) return false;
  for (char c : token)
    if (c <= ' ' || c > '~') return false;
  watch_token_ = token;
  if (watch_token_.empty()) p_.secrets->erase("watch_token");
  else p_.secrets->set("watch_token", watch_token_);
  return true;
}

bool AdminCore::token_ok(const HttpRequest& req, const std::string& query) const {
  if (watch_token_.empty()) return true;
  std::string given = req.header("X-BeachRef-Token");
  if (given.empty()) {
    const auto q = parse_query(query);
    const auto it = q.find("token");
    if (it != q.end()) given = it->second;
  }
  if (given.size() != watch_token_.size()) return false;
  unsigned diff = 0;  // same time for every wrong token of the right length
  for (std::size_t i = 0; i < given.size(); ++i)
    diff |= static_cast<unsigned>(given[i] ^ watch_token_[i]);
  return diff == 0;
}

HttpResponse AdminCore::garmin(const HttpRequest& req, const std::string& query) {
  if (!token_ok(req, query)) return error(401, "token required");
  if (req.method == "GET" && query.empty()) return error(400, "send a point, e.g. /garmin-score?team=A");
  if (req.method != "GET" && req.method != "POST") return error(405, "use GET or POST");

  // Payload: query string (GET), else JSON, else form-encoded body.
  std::map<std::string, std::string> payload;
  if (req.method == "GET") {
    payload = parse_query(query);
  } else if (!req.body.empty()) {
    JsonValue v;
    std::string why;
    if (json::parse_json(req.body, &v, &why)) {
      if (!v.is(JsonValue::Type::Object)) return error(400, "payload must be an object");
      for (std::size_t i = 0; i < v.keys.size(); ++i) payload[v.keys[i]] = scalar_text(v.items[i]);
    } else {
      payload = parse_query(req.body);
    }
  }
  const std::string home = garmin_["home_team"];
  const std::string away = home == "A" ? "B" : "A";

  if (payload.count("undo")) {
    const std::string u = lower(payload["undo"]);
    if (u == "1" || u == "true") return run_tool("undo_last_point", "{}");
  }
  const std::string& team_field = garmin_["team_field"];
  if (payload.count(team_field)) {
    const std::string raw = lower(trim(payload[team_field]));
    std::string team;
    if (raw == "a") team = "A";
    else if (raw == "b") team = "B";
    else if (raw == "1" || raw == "home") team = home;
    else if (raw == "2" || raw == "away") team = away;
    else return error(400, "unknown team \"" + payload[team_field] + "\"");
    return run_tool("add_point", R"({"team":")" + team + "\"}");
  }
  const std::string& hf = garmin_["home_field"];
  const std::string& af = garmin_["away_field"];
  if (payload.count(hf) && payload.count(af)) {
    char* end_h = nullptr;
    char* end_a = nullptr;
    const std::string hs = trim(payload[hf]), as = trim(payload[af]);
    const long h = std::strtol(hs.c_str(), &end_h, 10);
    const long a = std::strtol(as.c_str(), &end_a, 10);
    if (hs.empty() || as.empty() || *end_h || *end_a) return error(400, "home/away totals must be integers");
    JsonValue st;
    std::string why;
    if (!json::parse_json(p_.match->status_json(), &st, &why)) return error(500, "status unavailable");
    const JsonValue* score = st.get("score");
    const JsonValue* score_h = score ? score->get(home.c_str()) : nullptr;
    const JsonValue* score_a = score ? score->get(away.c_str()) : nullptr;
    long sh = 0, sa = 0;
    if (!score_h || !score_a || !json_int(*score_h, &sh) || !json_int(*score_a, &sa))
      return error(500, "status unavailable");
    const long dh = h - sh, da = a - sa;
    if (dh == 0 && da == 0) return json_response(200, R"({"ok":true,"changed":false})");
    if (dh == 1 && da == 0) return run_tool("add_point", R"({"team":")" + home + "\"}");
    if (dh == 0 && da == 1) return run_tool("add_point", R"({"team":")" + away + "\"}");
    if ((dh == -1 && da == 0) || (dh == 0 && da == -1)) return run_tool("undo_last_point", "{}");
    return error(409, "watch " + std::to_string(h) + "-" + std::to_string(a) + " does not follow board " +
                          std::to_string(sh) + "-" + std::to_string(sa));
  }
  return error(400, "unrecognized payload (see docs/garmin_payload.md)");
}

// ---- Watch protocol (docs/watch_protocol.md) ------------------------------------------------

namespace {
int int_at(const JsonValue* v, int fallback) {
  long n = 0;
  return v && json_int(*v, &n) && n >= -1000000 && n <= 1000000 ? static_cast<int>(n) : fallback;
}
// "A", "B" or null from a ["A"] / ["B"] / ["A","B"] / [] list (both: "AB").
void team_list(JsonWriter& w, const char* key, const JsonValue* list) {
  std::string s;
  if (list && list->is(JsonValue::Type::Array))
    for (const JsonValue& t : list->items) s += t.text;
  w.key(key);
  if (s.empty()) w.null(); else w.value(s);
}
}  // namespace

std::string AdminCore::watch_state() {
  JsonValue st;
  std::string why;
  if (!json::parse_json(p_.match->status_json(), &st, &why)) st.type = JsonValue::Type::Object;
  auto pair = [&st](const char* obj, const char* team) {
    const JsonValue* o = st.get(obj);
    return int_at(o ? o->get(team) : nullptr, 0);
  };
  auto text = [](const JsonValue* v, const char* fallback) {
    return v && v->is(JsonValue::Type::String) ? v->text : std::string(fallback);
  };
  const JsonValue* teams = st.get("teams");
  const JsonValue* serving = st.get("serving");
  JsonWriter w;
  w.begin_object();
  w.kv("a", pair("score", "A")).kv("b", pair("score", "B"));
  w.kv("sa", pair("sets_won", "A")).kv("sb", pair("sets_won", "B"));
  w.kv("set", int_at(st.get("set_number"), 1)).kv("to", int_at(st.get("set_target"), 21));
  w.kv("srv", text(serving ? serving->get("team") : nullptr, "A"));
  w.kv("p", int_at(serving ? serving->get("player_index") : nullptr, -1) + 1);  // 0 = no player numbers
  w.kv("left", text(st.get("left_team"), "A"));
  w.kv("na", text(teams ? teams->get("A") : nullptr, "Team 1"));
  w.kv("nb", text(teams ? teams->get("B") : nullptr, "Team 2"));
  team_list(w, "sp", st.get("set_point"));
  team_list(w, "mp", st.get("match_point"));
  const JsonValue* sw = st.get("side_switch_due");
  w.kv("sw", sw && sw->is(JsonValue::Type::Bool) && sw->boolean);
  w.kv("ta", pair("timeouts", "A")).kv("tb", pair("timeouts", "B"));
  const int left = p_.match->timeout_seconds_left();
  w.key("tl");
  if (left >= 0) w.value(left); else w.null();
  const int break_left = p_.match->break_seconds_left();
  w.key("bt");
  if (break_left >= 0) w.value(break_left); else w.null();
  const int elapsed = p_.match->match_elapsed_s();
  w.key("el");
  if (elapsed >= 0) w.value(elapsed); else w.null();
  const JsonValue* winner = st.get("winner");
  w.key("win");
  if (winner && winner->is(JsonValue::Type::String)) w.value(winner->text); else w.null();
  // Match settings for the watch's menu (engine config: -1 = standard switches).
  JsonValue full;
  const JsonValue* cfg = nullptr;
  if (json::parse_json(p_.match->state_json(), &full, &why)) cfg = full.get("config");
  w.key("bo");
  if (const JsonValue* v = cfg ? cfg->get("best_of_sets") : nullptr) w.value(int_at(v, 1)); else w.null();
  w.key("si");
  if (const JsonValue* v = cfg ? cfg->get("side_switch_interval") : nullptr) w.value(int_at(v, -1)); else w.null();
  w.key("pp");
  if (const JsonValue* v = cfg ? cfg->get("players_per_team") : nullptr) w.value(int_at(v, 0)); else w.null();
  w.end_object();
  return std::move(w).str();
}

HttpResponse AdminCore::watch(const HttpRequest& req) {
  const std::size_t q = req.target.find('?');
  if (!token_ok(req, q == std::string::npos ? "" : req.target.substr(q + 1))) return error(401, "token required");
  if (req.method != "POST") return error(405, "use POST with a JSON body (docs/watch_protocol.md)");
  JsonValue data;
  HttpResponse err;
  if (!body_object(req.body, &data, &err)) return err;

  const int version = int_at(data.get("v"), -1);
  if (version != kWatchProtocolVersion) return error(400, "unsupported protocol version (\"v\" must be 1)");
  std::string id = "watch", action, team;
  if (const JsonValue* v = data.get("id")) {
    if (!v->is(JsonValue::Type::String) || v->text.empty() || v->text.size() > 32)
      return error(400, "\"id\" must be 1..32 characters");
    id = v->text;
  }
  const JsonValue* d = data.get("do");
  if (!d || !d->is(JsonValue::Type::String))
    return error(400, "\"do\" missing (point, undo, timeout, end_timeout, timer, stop_timer, new_match, settings, sync)");
  action = d->text;
  if (const JsonValue* t = data.get("team")) {
    if (!t->is(JsonValue::Type::String) || (t->text != "A" && t->text != "B"))
      return error(400, "\"team\" must be \"A\" or \"B\"");
    team = t->text;
  }
  long seq = 0;
  const bool needs_seq = action != "sync";
  if (needs_seq && (!data.get("seq") || !json_int(*data.get("seq"), &seq) || seq < 1))
    return error(400, "\"seq\" must be a positive integer");

  std::string tool, args = "{}";
  if (action == "point") {
    if (team.empty()) return error(400, "\"point\" needs \"team\"");
    tool = "add_point";
    args = R"({"team":")" + team + "\"}";
  } else if (action == "undo") {
    tool = "undo_last_point";
  } else if (action == "timeout") {
    tool = "start_timeout";
    if (!team.empty()) args = R"({"team":")" + team + "\"}";
  } else if (action == "end_timeout") {
    tool = "end_timeout";
  } else if (action == "timer") {  // break timer, e.g. between sets
    long seconds = 0;
    const JsonValue* s = data.get("seconds");
    if (!s || !json_int(*s, &seconds) || seconds < 10 || seconds > 600)
      return error(400, "\"timer\" needs \"seconds\" 10..600");
    tool = "start_timer";
    args = R"({"seconds":)" + std::to_string(seconds) + "}";
  } else if (action == "stop_timer") {
    tool = "stop_timer";
  } else if (action == "new_match") {
    tool = "reset_match";  // same teams and settings, 0-0 (like the voice "new match")
  } else if (action == "settings") {
    // Like the voice "play to fifteen": the change_settings tool and its rules.
    tool = "change_settings";
    JsonWriter a;
    a.begin_object();
    for (const char* k : {"win_points", "best_of_sets", "side_switch_interval", "players_per_team"}) {
      if (const JsonValue* v = data.get(k)) {
        long n = 0;
        if (!json_int(*v, &n) || n < 0 || n > 255) return error(400, std::string("\"") + k + "\" must be 0..255");
        a.kv(k, static_cast<int>(n));
      }
    }
    if (!team.empty()) a.kv("first_server_team", team);
    a.end_object();
    args = std::move(a).str();
    if (args == "{}") return error(400, "\"settings\" needs at least one setting");
  } else if (action != "sync") {
    return error(400, "unknown \"do\" \"" + action + "\" (point, undo, timeout, end_timeout, timer, stop_timer, new_match, settings, sync)");
  }

  // A retried request (same or older seq from this watch) is not applied again.
  bool dup = false, ok = true;
  std::string why;
  if (needs_seq) {
    const uint64_t now = p_.clock->monotonic_ms();
    auto it = std::find_if(watch_seqs_.begin(), watch_seqs_.end(), [&id](const WatchSeq& s) { return s.id == id; });
    dup = it != watch_seqs_.end() && static_cast<uint64_t>(seq) <= it->seq;
    if (!dup) {
      const std::string result = p_.match->tool(tool, args);
      JsonValue r;
      std::string perr;
      if (json::parse_json(result, &r, &perr)) {
        const JsonValue* rok = r.get("ok");
        ok = rok && rok->boolean;
        if (!ok) {
          const JsonValue* e = r.get("error");
          why = e && e->is(JsonValue::Type::String) ? e->text : "failed";
        }
      } else {
        ok = false;
        why = "failed";
      }
      if (it == watch_seqs_.end()) {
        if (watch_seqs_.size() >= kMaxWatches)
          watch_seqs_.erase(std::min_element(watch_seqs_.begin(), watch_seqs_.end(),
                                             [](const WatchSeq& a, const WatchSeq& b) { return a.used_ms < b.used_ms; }));
        watch_seqs_.push_back({id, 0, 0});
        it = watch_seqs_.end() - 1;
      }
      it->seq = static_cast<uint64_t>(seq);
    }
    it->used_ms = now;
  }

  JsonWriter w;
  w.begin_object().kv("ok", ok).kv("v", kWatchProtocolVersion);
  if (needs_seq) w.kv("seq", static_cast<uint64_t>(seq)).kv("dup", dup);
  if (!ok) w.kv("error", why);
  w.key("s").raw_json(watch_state());
  w.end_object();
  // Processed requests are 200 even when the action failed ("ok": false):
  // the watch always gets the board's state to resync from.
  return json_response(200, std::move(w).str());
}

}  // namespace beachref::admin
