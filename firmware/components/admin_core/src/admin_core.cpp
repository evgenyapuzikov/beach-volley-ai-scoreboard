// SPDX-License-Identifier: MIT
//
// Behaviour mirrors docs/rest_api.md and is pinned by the end-to-end tests in
// simulator/tests/test_admin_api.py (which run against this code through the
// simulator) plus tests/admin_core.
#include "admin_core/admin_core.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdlib>
#include <initializer_list>

#include "admin_core/crypto.hpp"
#include "admin_core/watch_ble.hpp"
#include "match_engine/json_reader.hpp"
#include "match_engine/json_writer.hpp"

namespace beachref::admin {

using json::JsonValue;
using json::JsonWriter;

namespace {

// Constant tables in flash (no heap or static constructors before app_main).
constexpr const char* kLanguages[] = {"en"};
constexpr const char* kCommentary[] = {"silent", "helpful", "trash_talk"};
constexpr const char* kProviders[] = {"gemini", "openrouter", "openrouter_audio", "openai", "anthropic", "groq"};
constexpr const char* kBrightnessModes[] = {"day", "sunset"};
// Score digits (display::DigitFont / DigitStyle names), default first.
constexpr const char* kDigitFonts[] = {"varsity", "classic"};
constexpr const char* kDigitStyles[] = {"bevel_3d", "bevel", "gradient", "shadow", "flat"};
constexpr const char* kSettingKeys[] = {"persona",           "language",        "commentary", "speech_rate",
                                        "volume",            "brightness_day",  "brightness_sunset",
                                        "brightness_mode",   "digit_font",      "digit_style"};
/// POST /match/{action} -> tool.
struct MatchAction {
  const char* action;
  const char* tool;
};
constexpr MatchAction kMatchActions[] = {
    {"start", "start_match"}, {"point", "add_point"},   {"undo", "undo_last_point"},
    {"swap", "swap_sides"},   {"sides", "set_sides"},   {"reset", "reset_match"},
    {"text", "show_text"},    {"timer", "start_timer"}, {"stop_timer", "stop_timer"}};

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
      if (!cur.empty()) parts.push_back(url_decode(cur, false));
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) parts.push_back(url_decode(cur, false));
  if (parts.empty()) parts.push_back("");
  return parts;
}

bool is_digits(const std::string& s) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) { return c >= '0' && c <= '9'; });
}

/// Integer JSON literal (no fraction / exponent), like Python's isinstance(v, int).
bool json_int(const JsonValue& v, int64_t* out) {
  if (!v.is(JsonValue::Type::Number)) return false;
  const std::string& t = v.text;
  std::size_t i = (!t.empty() && t[0] == '-') ? 1 : 0;
  if (i >= t.size() || t.size() > 12) return false;
  for (std::size_t j = i; j < t.size(); ++j)
    if (t[j] < '0' || t[j] > '9') return false;
  // 64-bit on every platform: `long` is 32-bit on the ESP32-S3 (and MSVC),
  // where strtol clamped a 12-digit value to 2147483647.
  *out = static_cast<int64_t>(std::strtoll(t.c_str(), nullptr, 10));
  return true;
}

/// For the tables above and lists of std::string.
template <class List>
std::string join(const List& items) {
  std::string s;
  for (const auto& item : items) {
    if (!s.empty()) s += ", ";
    s += item;
  }
  return s;
}

template <class List>
bool contains(const List& items, const std::string& s) {
  for (const auto& item : items)
    if (s == item) return true;
  return false;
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

template <class List>
void write_list(JsonWriter& w, const char* key, const List& items) {
  w.key(key).begin_array();
  for (const auto& s : items) w.value(std::string(s));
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
  // Bluetooth: board code (random once, then kept) and the paired watches.
  std::string text;
  JsonValue v;
  std::string why;
  int64_t code = -1;
  if (p_.store->get("board_code", &text) && json::parse_json(text, &v, &why)) json_int(v, &code);
  if (code < 0 || code > 9999) {
    uint8_t r[2] = {0, 0};
    p_.random->fill(r, sizeof r);
    code = ((r[0] << 8) | r[1]) % 10000;
    p_.store->set("board_code", std::to_string(code));
  }
  board_code_ = static_cast<uint16_t>(code);
  if (p_.store->get("tournament", &text) && !text.empty() && !tour_.from_json(text, &why)) tour_.clear();
  tour_released_ = p_.store->get("tournament_board", &text) && text == "true";
  // The board starts with an empty match: a game that was being played is
  // waiting again, and an undo cannot reopen the one before it.
  if (!p_.match->keeps_match() && tour_.detach()) save("tournament");
  if (p_.store->get("watches", &text) && json::parse_json(text, &v, &why) && v.is(JsonValue::Type::Array)) {
    for (const JsonValue& w : v.items) {
      const JsonValue* id = w.get("id");
      int64_t seen = 0;
      if (const JsonValue* s = w.get("seen")) json_int(*s, &seen);
      if (id && id->is(JsonValue::Type::String) && paired_.size() < kMaxPairedWatches)
        paired_.push_back({id->text, seen});
    }
  }
  std::string players;
  if (p_.store->get("players", &players) && !players.empty()) p_.match->players_load(players);
  p_.match->set_commentary(settings_.commentary);
  p_.match->set_brightness(brightness_percent());
  p_.match->set_volume(settings_.volume);
  p_.match->set_digit_look(settings_.digit_font, settings_.digit_style);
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
      int64_t n = 0;
      if (const JsonValue* x = v.get(k); x && json_int(*x, &n)) *out = static_cast<int>(n);
    };
    str("persona", &settings_.persona);
    str("language", &settings_.language);
    str("commentary", &settings_.commentary);
    str("brightness_mode", &settings_.brightness_mode);
    str("digit_font", &settings_.digit_font);
    str("digit_style", &settings_.digit_style);
    if (!contains(kDigitFonts, settings_.digit_font)) settings_.digit_font = kDigitFonts[0];
    if (!contains(kDigitStyles, settings_.digit_style)) settings_.digit_style = kDigitStyles[0];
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
      int64_t prio = 0;
      const JsonValue* pr = n.get("priority");
      if (ssid && ssid->is(JsonValue::Type::String) && pr && json_int(*pr, &prio))
        networks_.push_back({ssid->text, static_cast<int>(prio)});
    }
  }
  if (!p_.secrets->get("watch_token", &watch_token_)) watch_token_.clear();
  // History: a JSON array of summary objects. Re-split it into items by
  // tracking bracket depth (strings are escaped JSON, so braces inside them
  // are inside quotes).
  match_in_history_ = p_.store->get("history_open", &text) && text == "true";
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
  w.kv("digit_font", settings_.digit_font).kv("digit_style", settings_.digit_style);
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
  } else if (k == "tournament") {
    p_.store->set("tournament", tour_.to_json());
    p_.store->set("tournament_board", tour_released_ ? "true" : "false");
    ++tour_revision_;
    sync_tournament_history();
  } else if (k == "history") {
    std::string s = "[";
    for (std::size_t i = 0; i < history_.size(); ++i) s += (i ? "," : "") + history_[i];
    p_.store->set("history", s + "]");
    p_.store->set("history_open", match_in_history_ ? "true" : "false");
  }
}

void AdminCore::save_players() { p_.store->set("players", p_.match->players_json()); }

std::string mark_match_reopened(const std::string& result_json) {
  const std::size_t close = result_json.rfind('}');
  if (close == std::string::npos) return result_json;
  const bool empty = result_json.find_first_not_of(" \t\r\n", result_json.find('{') + 1) == close;
  return result_json.substr(0, close) + (empty ? "" : ",") + "\"match_reopened\":true" + result_json.substr(close);
}

void AdminCore::on_tool_result(const std::string& result_json) {
  JsonValue r;
  std::string why;
  if (!json::parse_json(result_json, &r, &why)) return;
  // A tournament game is kept in the tournament's own history entry, not as
  // a match of its own (the player registry still counts it).
  const bool tournament_game = tournament_on_board() && tour_.phase() == tournament::Phase::Playing;
  sync_tournament(r);
  const JsonValue* ok = r.get("ok");
  const JsonValue* tool = r.get("tool");
  // Settings changed by voice are the same settings as on the admin page.
  if (ok && ok->boolean && tool && tool->is(JsonValue::Type::String)) {
    int64_t n = 0;
    // Bluetooth pairing window (pair_watch); a point means play started: close it.
    if (tool->text == "pair_watch") {
      const JsonValue* pairing = r.get("pairing");
      const JsonValue* secs = pairing ? pairing->get("seconds") : nullptr;
      open_pairing(secs && json_int(*secs, &n) && n >= 10 && n <= 600 ? static_cast<uint32_t>(n) : kPairingSeconds);
      return;
    }
    if (tool->text == "add_point") close_pairing();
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
  if (ok && ok->boolean && tool && (tool->text == "start_match" || tool->text == "reset_match") &&
      match_in_history_) {
    match_in_history_ = false;
    save("history");
  }
  // An undo of the winning point reopened the match (the owner took it back
  // from the player registry): its entry goes until it is won again.
  const JsonValue* reopened = r.get("match_reopened");
  if (reopened && reopened->boolean) {
    if (match_in_history_) {
      // The newest match entry (a tournament entry may have come after it).
      for (auto it = history_.begin(); it != history_.end(); ++it)
        if (it->rfind(R"({"type":"tournament",)", 0) != 0) {
          history_.erase(it);
          break;
        }
      match_in_history_ = false;
      save("history");
    }
    save_players();
    return;
  }
  const JsonValue* events = r.get("events");
  const JsonValue* won = events ? events->get("match_won") : nullptr;
  if (!ok || !ok->boolean || !won || !won->boolean) return;
  if (tournament_game) {
    save_players();
    return;
  }
  std::string summary = p_.match->summary_json();
  const std::size_t close = summary.rfind('}');
  if (close == std::string::npos || close < 1) return;
  const bool empty = summary.find_first_not_of(" \t\r\n", 1) == close;
  summary.insert(close, std::string(empty ? "" : ",") + "\"finished_at\":" +
                            std::to_string(p_.clock->unix_seconds()));
  history_.insert(history_.begin(), summary);
  if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);
  match_in_history_ = true;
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

uint64_t AdminCore::lockout_remaining_ms(const std::string& client, uint64_t now) const {
  const auto it = login_attempts_.find(client);
  if (it != login_attempts_.end())
    return now < it->second.locked_until_ms ? it->second.locked_until_ms - now : 0;
  if (login_attempts_.size() < kMaxLockoutClients) return 0;
  // Every slot holds a locked client: forgetting one would give it new tries,
  // so an unknown client waits for the first lock to end.
  uint64_t soonest = UINT64_MAX;
  for (const auto& e : login_attempts_) {
    if (now >= e.second.locked_until_ms) return 0;
    soonest = std::min(soonest, e.second.locked_until_ms - now);
  }
  return soonest;
}

void AdminCore::record_pin_failure(const std::string& client, uint64_t now) {
  for (auto it = login_attempts_.begin(); it != login_attempts_.end();) {
    const bool locked = now < it->second.locked_until_ms;
    const bool decayed = now >= it->second.last_fail_ms + kFailDecayMs;
    if (!locked && decayed) it = login_attempts_.erase(it);
    else ++it;
  }
  auto it = login_attempts_.find(client);
  if (it == login_attempts_.end() && login_attempts_.size() >= kMaxLockoutClients) {
    auto oldest = std::min_element(login_attempts_.begin(), login_attempts_.end(),
                                   [now](const auto& a, const auto& b) {
                                     const bool a_locked = now < a.second.locked_until_ms;
                                     const bool b_locked = now < b.second.locked_until_ms;
                                     if (a_locked != b_locked) return !a_locked;
                                     if (a.second.last_fail_ms != b.second.last_fail_ms)
                                       return a.second.last_fail_ms < b.second.last_fail_ms;
                                     return a.second.locked_until_ms < b.second.locked_until_ms;
                                   });
    if (oldest != login_attempts_.end()) login_attempts_.erase(oldest);
  }
  LoginAttempts& a = login_attempts_[client];
  if (a.failed > 0 && now >= a.last_fail_ms + kFailDecayMs) a.failed = 0;
  a.last_fail_ms = now;
  if (++a.failed >= kMaxFailedLogins) {
    a.failed = 0;
    a.locked_until_ms = now + kLockoutMs;
  }
}

void AdminCore::clear_pin_failures(const std::string& client) { login_attempts_.erase(client); }

HttpResponse AdminCore::issue_session(uint64_t now) {
  for (auto it = sessions_.begin(); it != sessions_.end();) {
    if (it->second <= now) it = sessions_.erase(it);
    else ++it;
  }
  while (sessions_.size() >= kMaxSessions) {
    auto oldest = std::min_element(sessions_.begin(), sessions_.end(),
                                   [](const auto& a, const auto& b) { return a.second < b.second; });
    if (oldest == sessions_.end()) break;
    sessions_.erase(oldest);
  }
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

HttpResponse AdminCore::login(const std::string& client, const std::string& pin) {
  const uint64_t now = p_.clock->monotonic_ms();
  if (const uint64_t rem = lockout_remaining_ms(client, now))
    return error(429, "too many attempts, retry in " + std::to_string((rem + 999) / 1000) + " s");
  if (pin_json_.empty()) return error(409, "no PIN set");
  if (!pin_matches(pin)) {
    record_pin_failure(client, now);
    return error(401, "wrong PIN");
  }
  clear_pin_failures(client);
  return issue_session(now);
}

// ---- request entry ------------------------------------------------------------------------------

HttpResponse AdminCore::handle(const HttpRequest& req) {
  const std::size_t q = req.target.find('?');
  const std::string raw_path = req.target.substr(0, q);
  const std::string query = q == std::string::npos ? "" : req.target.substr(q + 1);

  if (raw_path == "/api/v1/firmware" && req.method == "POST") {  // a binary body, not JSON
    HttpResponse refusal;
    if (!firmware_upload_allowed(req, &refusal)) return refusal;
    FirmwareUpload upload(p_.updater);
    const auto* data = reinterpret_cast<const uint8_t*>(req.body.data());
    FirmwareUpload::Result r = upload.begin(req.body.size());
    if (r == FirmwareUpload::Result::Ok) r = upload.feed(data, req.body.size());
    if (r == FirmwareUpload::Result::Ok) r = upload.finish();
    return firmware_result(upload, r);
  }
  if (req.method == "POST" || req.method == "PUT" || req.method == "DELETE") {
    std::string ctype = req.header("Content-Type");
    ctype = lower(trim(ctype.substr(0, ctype.find(';'))));
    if (ctype != "application/json") return error(415, "Content-Type must be application/json");
  }
  if (url_decode(raw_path, false) == "/watch") return watch(req);
  if (raw_path.rfind("/api/v1/", 0) != 0) return error(404, "not found");
  return route(req, raw_path.substr(8), query);
}

bool AdminCore::firmware_upload_allowed(const HttpRequest& head, HttpResponse* refusal) {
  std::string ctype = head.header("Content-Type");
  ctype = lower(trim(ctype.substr(0, ctype.find(';'))));
  if (!p_.updater) {
    *refusal = error(404, "firmware updates need the board");
  } else if (ctype != "application/octet-stream") {
    *refusal = error(415, "Content-Type must be application/octet-stream");
  } else if (!pin_set()) {
    // Without a PIN anyone on the setup hotspot could install their own code.
    *refusal = error(403, "set an admin PIN first: firmware updates need one");
  } else if (!session_valid(head)) {
    *refusal = error(401, "PIN required");
  } else {
    return true;
  }
  return false;
}

HttpResponse AdminCore::firmware_result(const FirmwareUpload& upload, FirmwareUpload::Result r) {
  if (r != FirmwareUpload::Result::Ok) return error(FirmwareUpload::http_status(r), upload.error());
  const AppImageInfo& info = upload.info();
  JsonWriter w;
  w.begin_object().kv("ok", true).kv("version", info.version).kv("built", info.date + " " + info.time);
  w.kv("idf", info.idf).kv("restarting", true).end_object();
  p_.updater->restart_soon();
  return json_response(200, std::move(w).str());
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

HttpResponse AdminCore::route(const HttpRequest& req, const std::string& route_path, const std::string& query) {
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
      const uint64_t rem = lockout_remaining_ms(req.client_id, now);
      JsonWriter w;
      w.begin_object().kv("ok", true).kv("pin_set", pin_set()).kv("authenticated", authorized(req));
      w.kv("locked_seconds", static_cast<uint64_t>(rem / 1000));
      w.end_object();
      return json_response(200, std::move(w).str());
    }
    if (parts.size() > 2) return error(404, "not found");
    if (m == "POST" && sub == "login") {
      std::string pin;
      str_field("pin", &pin);
      return login(req.client_id, pin);
    }
    if (m == "POST" && sub == "logout") {
      std::string token;
      if (session_valid(req, &token)) sessions_.erase(token);
      HttpResponse r = ok_empty();
      r.headers.push_back({"Set-Cookie", std::string(kSessionCookie) + "=; Max-Age=0; Path=/; HttpOnly; SameSite=Strict"});
      return r;
    }
    if (m == "PUT" && sub == "pin") {
      const uint64_t now = p_.clock->monotonic_ms();
      if (pin_set()) {
        if (!authorized(req)) return error(401, "PIN required");
        if (const uint64_t rem = lockout_remaining_ms(req.client_id, now))
          return error(429, "too many attempts, retry in " + std::to_string((rem + 999) / 1000) + " s");
        std::string current;
        if (!str_field("current_pin", &current) || !pin_matches(current)) {
          record_pin_failure(req.client_id, now);
          return error(403, "current PIN is wrong");
        }
      }
      std::string pin, why;
      str_field("pin", &pin);
      if (!set_pin(pin, &why)) return error(400, why);
      login_attempts_.clear();
      return issue_session(now);  // stay logged in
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
  if (head == "frame" && m == "GET" && parts.size() == 1) {
    // The panel's picture for the page's board view. ?since=<seq>: only
    // "unchanged" while the picture is the same (polling stays cheap).
    PanelFrame f;
    if (!p_.match->panel_frame(&f)) return error(404, "no panel frame on this board");
    const auto q = parse_query(query);
    const auto since = q.find("since");
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("seq", static_cast<uint64_t>(f.seq));
    if (since != q.end() && since->second == std::to_string(f.seq)) {
      w.kv("unchanged", true).end_object();
      return json_response(200, std::move(w).str());
    }
    w.kv("width", f.width).kv("height", f.height);
    w.key("brightness");
    if (f.brightness < 0) w.null(); else w.value(f.brightness);
    w.kv("rgb", crypto::base64(reinterpret_cast<const uint8_t*>(f.rgb.data()), f.rgb.size()));
    w.end_object();
    return json_response(200, std::move(w).str());
  }
  if (head == "debug") {
    if (!p_.diagnostics) return error(404, "no diagnostics on this board");
    if (!authorized(req)) return error(401, "PIN required");
    if (m == "GET" && parts.size() == 1) {
      JsonWriter w;
      w.begin_object().kv("ok", true).key("info").raw_json(p_.diagnostics->info_json());
      w.kv("log", p_.diagnostics->log_text()).end_object();
      return json_response(200, std::move(w).str());
    }
    if (m == "DELETE" && parts.size() == 2 && parts[1] == "crash") {
      if (!p_.diagnostics->clear_crash()) return error(404, "no crash report");
      return ok_empty();
    }
    // Audio check. Both block the API while they run (a few seconds).
    if (parts.size() == 2 && (parts[1] == "sound" || parts[1] == "mic")) {
      if (!p_.diagnostics->has_audio()) return error(404, "no audio on this board");
      if (parts[1] == "sound" && m == "POST") {
        std::string sound = "whistle";
        if (const JsonValue* s = data.get("sound")) {  // the body, parsed above
          if (!s->is(JsonValue::Type::String)) return error(400, "sound must be a string");
          sound = s->text;
        }
        if (sound != "whistle" && sound != "tone") return error(400, "sound must be whistle or tone");
        if (!p_.diagnostics->play_test_sound(sound)) return error(500, "playing failed (see the log)");
        return ok_empty();
      }
      if (parts[1] == "mic" && m == "GET") {
        int seconds = 3;
        const auto q = parse_query(query);
        if (const auto it = q.find("seconds"); it != q.end()) {
          const std::string& s = it->second;
          if (s.size() != 1 || s[0] < '1' || s[0] > '5') return error(400, "seconds must be 1..5");
          seconds = s[0] - '0';
        }
        std::string sound;  // optional: play it meanwhile (speaker echo check)
        if (const auto it = q.find("sound"); it != q.end()) {
          sound = it->second;
          if (sound != "whistle" && sound != "tone") return error(400, "sound must be whistle or tone");
        }
        HttpResponse r;
        if (!p_.diagnostics->record_wav(seconds, sound, &r.body)) return error(500, "recording failed (see the log)");
        r.content_type = "audio/wav";
        r.headers.push_back({"Content-Disposition", "attachment; filename=\"beachref-mic.wav\""});
        return r;
      }
      return error(405, "method not allowed");
    }
    return error(404, "not found");
  }
  if (head == "firmware") {
    if (!p_.updater) return error(404, "firmware updates need the board");
    if (!authorized(req)) return error(401, "PIN required");
    if (m == "GET" && parts.size() == 1) {
      JsonWriter w;
      w.begin_object().kv("ok", true).kv("pin_set", pin_set()).key("firmware").raw_json(p_.updater->info_json());
      w.end_object();
      return json_response(200, std::move(w).str());
    }
    if (m == "POST" && parts.size() == 2 && parts[1] == "go-back") {
      if (!pin_set()) return error(403, "set an admin PIN first: firmware updates need one");
      std::string why;
      if (!p_.updater->go_back(&why)) return error(409, why);
      p_.updater->restart_soon();
      return json_response(200, R"({"ok":true,"restarting":true})");
    }
    return error(404, "not found");
  }
  if (head == "options" && m == "GET" && parts.size() == 1) {
    JsonWriter w;
    w.begin_object().kv("ok", true);
    write_list(w, "personas", options_.personas);
    write_list(w, "languages", kLanguages);
    write_list(w, "commentary", kCommentary);
    write_list(w, "providers", kProviders);
    write_list(w, "brightness_modes", kBrightnessModes);
    write_list(w, "digit_fonts", kDigitFonts);
    write_list(w, "digit_styles", kDigitStyles);
    w.end_object();
    return json_response(200, std::move(w).str());
  }
  if (head == "match") {
    if (m == "GET" && parts.size() == 1)
      return json_response(200, R"({"ok":true,"match":)" + p_.match->state_json() + "}");
    if (m == "GET" && parts.size() == 2 && parts[1] == "summary")
      return json_response(200, R"({"ok":true,"summary":)" + p_.match->summary_json() + "}");
    if (m == "POST" && parts.size() == 2) {
      for (const MatchAction& a : kMatchActions)
        if (parts[1] == a.action) return run_tool(a.tool, req.body);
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
      match_in_history_ = false;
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
  // The tournament: "next game" is open like the score controls; starting,
  // reordering, corrections and ending need the PIN.
  if (head == "tournament") {
    const bool open = (m == "GET" && parts.size() == 1) || (m == "POST" && parts.size() == 2 && parts[1] == "next");
    if (!open && !authorized(req)) return error(401, "PIN required");
    return tournament_api(req, parts, data);
  }

  if (head == "settings" || head == "llm" || head == "wifi" || head == "watch" || head == "watches") {
    if (!authorized(req)) return error(401, "PIN required");
  }

  // Paired Bluetooth watches and the pairing window (docs/watch_ble.md).
  if (head == "watches") {
    int64_t seconds = kPairingSeconds;
    if (const JsonValue* s = data.get("seconds"); s && (!json_int(*s, &seconds) || seconds < 10 || seconds > 600))
      return error(400, "\"seconds\" must be 10..600");
    return watches_api(req, parts, std::to_string(seconds));
  }

  // Watch token (write-only, like the LLM key).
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
    for (const std::string& k : data.keys)
      if (!contains(kSettingKeys, k)) return error(400, "unknown setting \"" + k + "\"");
    Settings s = settings_;
    auto one_of = [&data](const char* k, const auto& allowed, std::string* out) -> std::string {
      const JsonValue* v = data.get(k);
      if (!v) return "";
      if (!v->is(JsonValue::Type::String) || !contains(allowed, v->text))
        return std::string("\"") + k + "\" must be one of " + join(allowed);
      *out = v->text;
      return "";
    };
    auto int_in = [&data](const char* k, int64_t lo, int64_t hi, int* out) -> std::string {
      const JsonValue* v = data.get(k);
      if (!v) return "";
      int64_t n = 0;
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
                                 one_of("brightness_mode", kBrightnessModes, &s.brightness_mode),
                                 one_of("digit_font", kDigitFonts, &s.digit_font),
                                 one_of("digit_style", kDigitStyles, &s.digit_style)})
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
    p_.match->set_volume(settings_.volume);
    p_.match->set_digit_look(settings_.digit_font, settings_.digit_style);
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
      if (v->text != provider) model.clear();  // another provider: its default model unless one is given
      provider = v->text;
    }
    if (const JsonValue* v = data.get("model")) {
      if (!v->is(JsonValue::Type::String) || v->text.size() > 64)
        return error(400, "\"model\" must be a string of 0..64 characters (\"\" = the provider's default)");
      model = trim(v->text);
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
      w.end_array().kv("scanning", p_.network->scanning()).end_object();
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
      int64_t prio = 0;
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

  return error(404, "not found");
}

// ---- Watch token ------------------------------------------------------------------------------------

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

// ---- Tournament (docs/tournament.md) -----------------------------------------------------------

namespace {
const tournament::Game* find_game(const tournament::Tournament& t, int number) {
  for (const tournament::Game& g : t.games())
    if (g.number == number) return &g;
  return nullptr;
}

std::string tournament_response(const tournament::Tournament& t) {
  return R"({"ok":true,"tournament":)" + t.to_json() + "}";
}

std::string player(int n) { return "player " + std::to_string(n); }

/// "Player 5 with player 2 on the left, player 1 with player 3 on the right.
/// Player 5 serves. Player 4 sits out."
std::string pairing_sentence(const tournament::Pairing& p) {
  std::string s = "P" + player(p.left[0]).substr(1) + " with " + player(p.left[1]) + " on the left, " +
                  player(p.right[0]) + " with " + player(p.right[1]) + " on the right. Player " +
                  std::to_string(p.server) + " serves.";
  if (p.sits) s += " Player " + std::to_string(p.sits) + " sits out.";
  return s;
}

std::string wins(int n) { return std::to_string(n) + (n == 1 ? " win" : " wins"); }

/// "Player 3 leads with 2 wins." / "Players 3 and 4 lead with 1 win." / "".
std::string leader_sentence(const tournament::Tournament& t) {
  const auto st = t.standings();
  if (st.empty() || st[0].played == 0) return "";
  std::vector<int> top;
  for (const tournament::Standing& s : st)
    if (s.place == 1) top.push_back(s.player);
  std::string who;
  for (std::size_t i = 0; i < top.size(); ++i)
    who += (i == 0 ? "" : i + 1 == top.size() ? " and " : ", ") + std::to_string(top[i]);
  return (top.size() == 1 ? "Player " + who + " leads" : "Players " + who + " lead") + " with " + wins(st[0].wins) +
         ".";
}

std::string signed_diff(int d) { return (d > 0 ? "+" : "") + std::to_string(d); }
}  // namespace

std::string AdminCore::tournament_tool(const std::string& name) {
  using tournament::Phase;
  auto fail = [&name](const std::string& why) {
    JsonWriter w;
    w.begin_object().kv("ok", false).kv("tool", name).kv("error", why).end_object();
    return std::move(w).str();
  };
  std::string text;
  if (name == "next_game") {
    std::string why;
    if (tour_.phase() == Phase::None) return fail("no tournament (start one on the admin page)");
    if (!next_game(&why)) return fail(why);
    const tournament::Pairing p = tour_.pairing();
    text = "Game " + std::to_string(p.game) + ". " + pairing_sentence(p);
  } else if (name == "tournament_status") {
    const tournament::Pairing p = tour_.pairing();
    const std::string of = std::to_string(p.game) + " of " + std::to_string(tour_.games().size());
    switch (tour_.phase()) {
      case Phase::None: return fail("no tournament (start one on the admin page)");
      case Phase::Waiting: text = "Next: game " + of + ". " + pairing_sentence(p); break;
      case Phase::Playing:
        text = "Game " + of + " is on.";
        if (p.sits) text += " Player " + std::to_string(p.sits) + " sits out.";
        break;
      case Phase::Finished: text = "Tournament over."; break;
    }
    if (tour_.phase() == Phase::Finished) {
      for (const tournament::Standing& s : tour_.standings())
        text += " Place " + std::to_string(s.place) + ": " + player(s.player) + ", " + wins(s.wins) + ", " +
                signed_diff(s.diff) + ".";
    } else if (const std::string lead = leader_sentence(tour_); !lead.empty()) {
      text += " " + lead;
    }
  } else {
    return fail("unknown tool");
  }
  JsonWriter w;
  w.begin_object().kv("ok", true).kv("tool", name).kv("announcement", text);
  w.key("tournament").raw_json(tour_.to_json());
  w.end_object();
  return std::move(w).str();
}

void AdminCore::sync_tournament(const JsonValue& result) {
  if (tour_.phase() == tournament::Phase::None) return;
  const JsonValue* tool = result.get("tool");
  const std::string name = tool && tool->is(JsonValue::Type::String) ? tool->text : "";
  // An ordinary match on the board (not "next game"), or a reset between
  // games: the tournament steps aside and records nothing from it.
  if (!starting_game_ && (name == "start_match" ||
                          (name == "reset_match" && tour_.phase() != tournament::Phase::Playing))) {
    const bool changed = tour_.detach();
    if (changed || !tour_released_) {
      tour_released_ = true;
      save("tournament");
    }
    return;
  }
  const JsonValue* ok = result.get("ok");
  if (tour_released_ || !ok || !ok->boolean) return;
  const JsonValue* st = result.get("status");
  if (!st) return;
  const JsonValue* phase = st->get("phase");
  const JsonValue* score = st->get("score");
  if (!phase || !score) return;
  int64_t a = 0, b = 0;
  if (const JsonValue* x = score->get("A")) json_int(*x, &a);
  if (const JsonValue* x = score->get("B")) json_int(*x, &b);
  const bool over = phase->text == "match_over";
  if (name == "add_point" && !over && tour_.phase() != tournament::Phase::Playing) {
    // Points between games: an ordinary match is being played (nobody said
    // "next game"). Not when this is only the late result of a point before
    // the winning one: the board's own match is over then.
    JsonValue now;
    std::string why;
    const JsonValue* now_phase = json::parse_json(p_.match->status_json(), &now, &why) ? now.get("phase") : nullptr;
    if (now_phase && now_phase->text == "match_over") return;
    tour_.detach();
    tour_released_ = true;
    save("tournament");
    return;
  }
  if (tour_.update(over, static_cast<int>(a), static_cast<int>(b), name == "undo_last_point")) save("tournament");
}

int AdminCore::tournament_history_index() const {
  if (tour_.phase() == tournament::Phase::None) return -1;
  const std::string type = R"({"type":"tournament",)";
  const std::string at = "\"started_at\":" + std::to_string(tour_.settings().started_at) + ",";
  for (std::size_t i = 0; i < history_.size(); ++i)
    if (history_[i].compare(0, type.size(), type) == 0 && history_[i].find(at) != std::string::npos)
      return static_cast<int>(i);
  return -1;
}

void AdminCore::sync_tournament_history() {
  int played = 0;
  for (const tournament::Game& g : tour_.games()) played += g.played ? 1 : 0;
  const bool keep = tour_.phase() == tournament::Phase::Finished && played > 0;
  const int at = tournament_history_index();
  if (!keep && at < 0) return;
  if (!keep) {
    history_.erase(history_.begin() + at);
  } else {
    // {"type":"tournament", <the tournament JSON>, "finished_at": ...}
    const std::string t = tour_.to_json();
    std::string entry = R"({"type":"tournament",)" + t.substr(1, t.size() - 2) +
                        ",\"finished_at\":" + std::to_string(p_.clock->unix_seconds()) + "}";
    if (at >= 0) {
      history_[static_cast<std::size_t>(at)] = std::move(entry);  // a correction: same place
    } else {
      history_.insert(history_.begin(), std::move(entry));
      if (history_.size() > kMaxHistory) history_.resize(kMaxHistory);
    }
  }
  save("history");
}

bool AdminCore::next_game(std::string* error) {
  if (tour_.phase() != tournament::Phase::Waiting) {
    if (error) *error = tour_.phase() == tournament::Phase::Playing ? "a game is in progress" : "no game waiting";
    return false;
  }
  JsonValue r;
  std::string why;
  starting_game_ = true;
  const std::string result = p_.match->tool("start_match", tour_.start_match_args());
  starting_game_ = false;
  if (!json::parse_json(result, &r, &why) || !r.get("ok") || !r.get("ok")->boolean) {
    if (error) *error = "the scoreboard did not start the game";
    return false;
  }
  tour_.begin_game();
  tour_released_ = false;
  save("tournament");
  return true;
}

HttpResponse AdminCore::tournament_api(const HttpRequest& req, const std::vector<std::string>& parts,
                                       const JsonValue& data) {
  const std::string& m = req.method;
  std::string why;
  if (parts.size() == 1 && m == "GET") return json_response(200, tournament_response(tour_));
  if (parts.size() == 1 && m == "POST") {  // start
    tournament::Settings s;
    const JsonValue* f = data.get("format");
    if (f && (!f->is(JsonValue::Type::String) || (f->text != "tunis" && f->text != "rounds")))
      return error(400, "\"format\" must be tunis or rounds");
    s.format = f && f->text == "rounds" ? tournament::Format::Rounds4 : tournament::Format::Tunis5;
    const JsonValue* names = data.get("names");
    if (!names || !names->is(JsonValue::Type::Array)) return error(400, "\"names\" must be a list of player names");
    for (const JsonValue& n : names->items) {
      if (!n.is(JsonValue::Type::String)) return error(400, "\"names\" must be strings");
      s.names.push_back(trim(n.text));
    }
    struct IntField {
      const char* key;
      int* out;
    };
    const IntField int_fields[] = {{"win_points", &s.win_points}, {"switch_at", &s.switch_at}, {"rounds", &s.rounds}};
    for (const IntField& field : int_fields) {
      if (const JsonValue* v = data.get(field.key)) {
        int64_t n = 0;
        if (!json_int(*v, &n)) return error(400, std::string("\"") + field.key + "\" must be an integer");
        *field.out = static_cast<int>(n);
      }
    }
    // Names its history entry: unique even when the clock is not set yet
    // (or within one second), so a new tournament never replaces an old entry.
    s.started_at = static_cast<uint64_t>(std::max<int64_t>(0, p_.clock->unix_seconds()));
    if (tour_.phase() != tournament::Phase::None)
      s.started_at = std::max(s.started_at, tour_.settings().started_at + 1);
    tournament::Tournament next;
    if (!next.start(s, &why)) return error(400, why);
    if (tour_.phase() == tournament::Phase::Waiting || tour_.phase() == tournament::Phase::Playing) {
      tour_.end();  // replaced before its end: its games played stay in history
      sync_tournament_history();
    }
    tour_ = std::move(next);
    tour_released_ = false;
    save("tournament");
    return json_response(200, tournament_response(tour_));
  }
  if (parts.size() == 1 && m == "DELETE") {  // end (standings over the games played)
    tour_.end();
    tour_released_ = false;
    save("tournament");
    return json_response(200, tournament_response(tour_));
  }
  if (parts.size() == 2 && parts[1] == "next" && m == "POST") {
    if (!next_game(&why)) return error(409, why);
    return json_response(200, tournament_response(tour_));
  }
  if (parts.size() == 2 && parts[1] == "order" && m == "POST") {  // play a given game next
    int64_t n = 0;
    const JsonValue* g = data.get("game");
    if (!g || !json_int(*g, &n)) return error(400, "\"game\" must be a game number");
    if (!tour_.play_next(static_cast<int>(n), &why)) return error(409, why);
    tour_released_ = false;
    save("tournament");
    return json_response(200, tournament_response(tour_));
  }
  if (parts.size() == 3 && parts[1] == "games" && m == "PUT") {  // correct a result
    char* end = nullptr;
    const long n = std::strtol(parts[2].c_str(), &end, 10);
    if (!end || *end) return error(404, "no such game");
    const JsonValue* unplayed = data.get("unplayed");
    const bool reset = unplayed && unplayed->is(JsonValue::Type::Bool) && unplayed->boolean;
    int64_t s0 = 0, s1 = 0;
    if (!reset) {
      const JsonValue* sc = data.get("score");
      if (!sc || !sc->is(JsonValue::Type::Array) || sc->items.size() != 2 || !json_int(sc->items[0], &s0) ||
          !json_int(sc->items[1], &s1))
        return error(400, "\"score\" must be [points of the first pair, points of the second pair]");
    }
    if (!tour_.correct(static_cast<int>(n), static_cast<int>(s0), static_cast<int>(s1), reset, &why))
      return error(why == "no such game" ? 404 : 409, why);
    save("tournament");
    return json_response(200, tournament_response(tour_));
  }
  return error(404, "not found");
}

// ---- Bluetooth watch link (docs/watch_ble.md) ------------------------------------------------

void AdminCore::llm_config(std::string* provider, std::string* model, std::string* api_key) {
  *provider = llm_provider_;
  *model = llm_model_;
  if (!p_.secrets->get("llm_api_key", api_key)) api_key->clear();
}

AdminCore::VoiceConfig AdminCore::voice_config() {
  VoiceConfig c;
  llm_config(&c.provider, &c.model, &c.api_key);
  c.persona = settings_.persona;
  c.language = settings_.language;
  return c;
}

void AdminCore::set_board_code(uint16_t code) {
  board_code_ = static_cast<uint16_t>(code % 10000);
  p_.store->set("board_code", std::to_string(board_code_));
}

void AdminCore::ble_connected(int conn) { ble_conns_[conn] = BleConn{}; }

void AdminCore::ble_disconnected(int conn) { ble_conns_.erase(conn); }

void AdminCore::open_pairing(uint32_t seconds) {
  pairing_until_ms_ = p_.clock->monotonic_ms() + static_cast<uint64_t>(seconds) * 1000u;
}

void AdminCore::close_pairing() { pairing_until_ms_ = 0; }

uint32_t AdminCore::pairing_seconds_left() {
  const uint64_t now = p_.clock->monotonic_ms();
  return now < pairing_until_ms_ ? static_cast<uint32_t>((pairing_until_ms_ - now + 999) / 1000) : 0;
}

std::vector<std::string> AdminCore::paired_watches() const {
  std::vector<std::string> ids;
  for (const PairedWatch& w : paired_) ids.push_back(w.id);
  return ids;
}

void AdminCore::save_paired() {
  JsonWriter w;
  w.begin_array();
  for (const PairedWatch& p : paired_)
    w.begin_object().kv("id", p.id).kv("seen", static_cast<uint64_t>(p.last_seen > 0 ? p.last_seen : 0)).end_object();
  w.end_array();
  p_.store->set("watches", std::move(w).str());
}

void AdminCore::forget_watch_seq(const std::string& id) {
  ble_watch_seqs_.erase(std::remove_if(ble_watch_seqs_.begin(), ble_watch_seqs_.end(),
                                       [&id](const WatchSeq& s) { return s.id == id; }),
                        ble_watch_seqs_.end());
  ble_seqs_.erase(id);
}

AdminCore::BleFrame AdminCore::ble_write(int conn, const uint8_t* data, std::size_t len) {
  BleConn& c = ble_conns_[conn];
  ble::Intent in;
  if (!ble::decode_intent(data, len, &in)) {
    c.result = ble::kError;
    c.error = ble::kBadFrame;
    return ble_state(conn);
  }
  const int64_t now_s = p_.clock->unix_seconds();
  if (in.op == ble::kHello || in.op == ble::kPair) {
    const std::string id = "ble-" + ble::watch_id_hex(in.watch_id);
    c.id = id;
    auto hello_reply = [this, conn, &c, &in]() {
      c.ack = in.seq;
      const BleFrame reply = ble_state(conn);
      c.ack = 0;  // broadcast State frames must not re-echo the handshake tag
      return reply;
    };
    auto it = std::find_if(paired_.begin(), paired_.end(), [&id](const PairedWatch& w) { return w.id == id; });
    if (in.op == ble::kPair && it == paired_.end()) {
      if (pairing_seconds_left() == 0) {
        c.paired = false;
        c.result = ble::kError;
        c.error = ble::kPairingClosed;
        return hello_reply();
      }
      if (paired_.size() >= kMaxPairedWatches) {
        c.paired = false;
        c.result = ble::kError;
        c.error = ble::kTooManyWatches;
        return hello_reply();
      }
      paired_.push_back({id, now_s});
      forget_watch_seq(id);  // a fresh pairing starts its seq again
      it = paired_.end() - 1;
    }
    c.paired = it != paired_.end();
    if (c.paired) {
      it->last_seen = now_s;
      save_paired();
      if (!ble_seqs_.count(id)) forget_watch_seq(id);  // board restarted: the watch's seq is the truth
    }
    c.result = c.paired ? ble::kOk : ble::kError;
    c.error = c.paired ? ble::kNoError : ble::kNotPaired;
    return hello_reply();
  }
  if (!c.paired) {
    c.ack = in.seq;
    c.result = ble::kError;
    c.error = ble::kNotPaired;
    return ble_state(conn);
  }
  // Widen the 16-bit seq: newer = 1..32767 ahead (it wraps); else a retry.
  uint32_t wide = in.seq;
  if (in.op != ble::kSync) {
    auto s = ble_seqs_.find(c.id);
    if (s == ble_seqs_.end()) {
      ble_seqs_[c.id] = {in.seq, in.seq};
    } else {
      const auto ahead = static_cast<uint16_t>(in.seq - s->second.last16);
      if (ahead >= 1 && ahead <= 32767) {
        s->second.wide += ahead;
        s->second.last16 = in.seq;
      }
      wide = s->second.wide;  // a retry gets the last applied value: answered as dup
    }
  }
  const HttpResponse r = watch_body(ble::watch_request(in, c.id, wide), &ble_watch_seqs_);
  JsonValue reply;
  std::string why;
  const bool parsed = json::parse_json(r.body, &reply, &why);
  if (in.op != ble::kSync) c.ack = in.seq;
  if (r.status != 200 || !parsed) {
    c.result = ble::kError;
    c.error = ble::kBadFrame;
  } else if (const JsonValue* d = reply.get("dup"); d && d->is(JsonValue::Type::Bool) && d->boolean) {
    c.result = ble::kDup;
    c.error = ble::kNoError;
  } else if (const JsonValue* ok = reply.get("ok"); ok && ok->is(JsonValue::Type::Bool) && !ok->boolean) {
    const JsonValue* e = reply.get("error");
    c.result = ble::kError;
    c.error = ble::error_code(e && e->is(JsonValue::Type::String) ? e->text : "failed");
  } else {
    c.result = ble::kOk;
    c.error = ble::kNoError;
  }
  for (PairedWatch& w : paired_)
    if (w.id == c.id) w.last_seen = now_s;  // in memory; saved at the next HELLO
  return ble_state(conn);
}

AdminCore::BleFrame AdminCore::ble_state(int conn) {
  const std::string s = watch_state();
  if (s != ble_last_state_) {
    ble_last_state_ = s;
    ++ble_counter_;
  }
  const auto it = ble_conns_.find(conn);
  const BleConn c = it != ble_conns_.end() ? it->second : BleConn{};
  return ble::encode_state(s, c.ack, static_cast<ble::Result>(c.result), static_cast<ble::ErrorCode>(c.error),
                           ble_counter_);
}

AdminCore::BleFrame AdminCore::ble_info(int conn) {
  JsonValue st;
  std::string why;
  std::string na = "Team 1", nb = "Team 2";
  const std::string state = watch_state();
  if (json::parse_json(state, &st, &why)) {
    if (const JsonValue* a = st.get("na"); a && a->is(JsonValue::Type::String)) na = a->text;
    if (const JsonValue* b = st.get("nb"); b && b->is(JsonValue::Type::String)) nb = b->text;
  }
  const auto it = ble_conns_.find(conn);
  const bool paired = it != ble_conns_.end() && it->second.paired;
  return ble::encode_info(board_code_, pairing_seconds_left() > 0, paired, na, nb, ble::tournament_info(state));
}

std::string AdminCore::watches_json() {
  JsonWriter w;
  w.begin_object().kv("ok", true).kv("board", ble::board_name(board_code_)).kv("board_code", static_cast<int>(board_code_));
  w.key("pairing").begin_object();
  const uint32_t left = pairing_seconds_left();
  w.kv("open", left > 0).kv("seconds_left", static_cast<int>(left)).end_object();
  w.key("watches").begin_array();
  for (const PairedWatch& p : paired_) {
    bool connected = false;
    for (const auto& kv : ble_conns_) connected = connected || (kv.second.paired && kv.second.id == p.id);
    w.begin_object().kv("id", p.id).kv("last_seen", static_cast<uint64_t>(p.last_seen > 0 ? p.last_seen : 0));
    w.kv("connected", connected).end_object();
  }
  w.end_array().end_object();
  return std::move(w).str();
}

HttpResponse AdminCore::watches_api(const HttpRequest& req, const std::vector<std::string>& parts,
                                    const std::string& seconds) {
  const std::string& m = req.method;
  if (parts.size() == 1 && m == "GET") return json_response(200, watches_json());
  if (parts.size() == 2 && parts[1] == "pair") {
    if (m == "POST") {
      open_pairing(static_cast<uint32_t>(std::strtoul(seconds.c_str(), nullptr, 10)));
      return json_response(200, watches_json());
    }
    if (m == "DELETE") {
      close_pairing();
      return json_response(200, watches_json());
    }
  }
  if (parts.size() == 2 && m == "DELETE") {
    const std::string& id = parts[1];
    auto it = std::find_if(paired_.begin(), paired_.end(), [&id](const PairedWatch& w) { return w.id == id; });
    if (it == paired_.end()) return error(404, "no such watch");
    paired_.erase(it);
    save_paired();
    forget_watch_seq(id);
    for (auto& kv : ble_conns_)
      if (kv.second.id == id) kv.second.paired = false;  // its open connection can no longer score
    return json_response(200, watches_json());
  }
  return error(404, "not found");
}

// ---- Watch protocol (docs/watch_protocol.md) ------------------------------------------------

namespace {
int int_at(const JsonValue* v, int fallback) {
  int64_t n = 0;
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
  w.key("sat");  // one switch per set at this team score (0 = off; then "si" applies)
  if (const JsonValue* v = cfg ? cfg->get("side_switch_at") : nullptr) w.value(int_at(v, 0)); else w.null();
  w.key("pp");
  if (const JsonValue* v = cfg ? cfg->get("players_per_team") : nullptr) w.value(int_at(v, 0)); else w.null();
  // Tournament (docs/tournament.md): game "7/15", waiting for "next game",
  // players of team A and team B ("13|25") in the game on the board (or the
  // next one before it starts). Null outside a tournament.
  w.key("tg");
  const bool on = tournament_on_board() && tour_.phase() != tournament::Phase::Finished;
  if (on) {
    const tournament::Pairing p = tour_.pairing();
    w.value(std::to_string(p.game) + "/" + std::to_string(tour_.games().size()));
    w.kv("tq", tour_.phase() == tournament::Phase::Waiting);
    std::array<int, 2> a = p.left, b = p.right;
    const int shown = tour_.phase() == tournament::Phase::Waiting ? tour_.last_finished() : 0;
    if (const tournament::Game* g = shown ? find_game(tour_, shown) : nullptr) {  // its result is on the board
      const auto l = static_cast<std::size_t>(g->left_pair);
      a = g->pairs[l];
      b = g->pairs[1 - l];
      if (a[1] == g->first_server) std::swap(a[0], a[1]);
    }
    w.kv("tp", std::to_string(a[0]) + std::to_string(a[1]) + "|" + std::to_string(b[0]) + std::to_string(b[1]));
  } else {
    w.null();
    w.key("tq").null();
    w.key("tp").null();
  }
  w.end_object();
  return std::move(w).str();
}

HttpResponse AdminCore::watch(const HttpRequest& req) {
  const std::size_t q = req.target.find('?');
  if (!token_ok(req, q == std::string::npos ? "" : req.target.substr(q + 1))) return error(401, "token required");
  if (req.method != "POST") return error(405, "use POST with a JSON body (docs/watch_protocol.md)");
  return watch_body(req.body, &watch_seqs_);
}

HttpResponse AdminCore::watch_body(const std::string& body, std::vector<WatchSeq>* seqs) {
  JsonValue data;
  HttpResponse err;
  if (!body_object(body, &data, &err)) return err;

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
    return error(400, "\"do\" missing (point, undo, timeout, end_timeout, timer, stop_timer, new_match, settings, next_game, sync)");
  action = d->text;
  if (const JsonValue* t = data.get("team")) {
    if (!t->is(JsonValue::Type::String) || (t->text != "A" && t->text != "B"))
      return error(400, "\"team\" must be \"A\" or \"B\"");
    team = t->text;
  }
  int64_t seq = 0;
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
    int64_t seconds = 0;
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
    for (const char* k : {"win_points", "best_of_sets", "side_switch_interval", "side_switch_at", "players_per_team"}) {
      if (const JsonValue* v = data.get(k)) {
        int64_t n = 0;
        const int64_t lo = std::string(k) == "side_switch_interval" ? -1 : 0;
        if (!json_int(*v, &n) || n < lo || n > 255)
          return error(400, std::string("\"") + k + "\" must be " + std::to_string(lo) + "..255");
        a.kv(k, static_cast<int>(n));
      }
    }
    if (!team.empty()) a.kv("first_server_team", team);
    a.end_object();
    args = std::move(a).str();
    if (args == "{}") return error(400, "\"settings\" needs at least one setting");
  } else if (action == "next_game") {
    tool = "next_game";  // tournament: the waiting game starts
  } else if (action != "sync") {
    return error(400, "unknown \"do\" \"" + action + "\" (point, undo, timeout, end_timeout, timer, stop_timer, new_match, settings, next_game, sync)");
  }

  // A retried request (same or older seq from this watch) is not applied again.
  bool dup = false, ok = true;
  std::string why;
  if (needs_seq) {
    const uint64_t now = p_.clock->monotonic_ms();
    auto it = std::find_if(seqs->begin(), seqs->end(), [&id](const WatchSeq& s) { return s.id == id; });
    dup = it != seqs->end() && static_cast<uint64_t>(seq) <= it->seq;
    if (!dup) {
      const std::string result = is_tournament_tool(tool) ? tournament_tool(tool) : p_.match->tool(tool, args);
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
      if (it == seqs->end()) {
        if (seqs->size() >= kMaxWatches)
          seqs->erase(std::min_element(seqs->begin(), seqs->end(),
                                       [](const WatchSeq& a, const WatchSeq& b) { return a.used_ms < b.used_ms; }));
        seqs->push_back({id, 0, 0});
        it = seqs->end() - 1;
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
