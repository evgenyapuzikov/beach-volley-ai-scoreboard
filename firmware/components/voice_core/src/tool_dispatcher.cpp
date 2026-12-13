// SPDX-License-Identifier: MIT
#include "voice_core/tool_dispatcher.hpp"

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <utility>

#include "match_engine/json_writer.hpp"

namespace beachref::voice {

using json::JsonValue;
using json::JsonWriter;

const std::vector<std::string>& ToolDispatcher::tool_names() {
  static const std::vector<std::string> kNames = {
      "start_match", "add_point",   "undo_last_point", "query_status",
      "swap_sides",  "set_sides",   "reset_match",     "show_text",
      "show_climate", "change_settings", "start_timeout", "end_timeout",
      "show_address", "set_commentary", "change_brightness", "start_timer", "stop_timer", "pair_watch"};
  return kNames;
}

const std::vector<std::string>& ToolDispatcher::owner_tool_names() {
  static const std::vector<std::string> kNames = {"next_game", "tournament_status"};
  return kNames;
}

namespace {

// ---- Argument helpers: absent -> true (unchanged); wrong type -> false ------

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
bool opt_int(const JsonValue& a, const char* key, int* out) {
  const JsonValue* v = a.get(key);
  return !v || parse_int(*v, out);
}
bool opt_bool(const JsonValue& a, const char* key, bool* out) {
  const JsonValue* v = a.get(key);
  if (!v) return true;
  if (!v->is(JsonValue::Type::Bool)) return false;
  *out = v->boolean;
  return true;
}
bool opt_string(const JsonValue& a, const char* key, std::string* out) {
  const JsonValue* v = a.get(key);
  if (!v) return true;
  if (!v->is(JsonValue::Type::String)) return false;
  *out = v->text;
  return true;
}
bool opt_string_array(const JsonValue& a, const char* key, std::vector<std::string>* out) {
  const JsonValue* v = a.get(key);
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
bool parse_point_reason(const std::string& s, PointReason* out) {
  for (int i = 0; i < static_cast<int>(PointReason::kCount); ++i) {
    const auto r = static_cast<PointReason>(i);
    if (s == to_string(r)) {
      *out = r;
      return true;
    }
  }
  return false;
}
bool check_keys(const JsonValue& a, std::initializer_list<const char*> allowed, std::string* bad) {
  for (const std::string& k : a.keys) {
    bool found = false;
    for (const char* ok : allowed)
      if (k == ok) {
        found = true;
        break;
      }
    if (!found) {
      *bad = k;
      return false;
    }
  }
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

// ---- Result builders -----------------------------------------------------------

ToolResult failure(const std::string& tool, const std::string& msg) {
  JsonWriter w;
  w.begin_object().kv("ok", false).kv("tool", tool).kv("error", msg).end_object();
  ToolResult r;
  r.json = std::move(w).str();
  return r;
}

void write_team_list(JsonWriter& w, const char* key, const std::array<bool, 2>& flags) {
  w.key(key).begin_array();
  if (flags[0]) w.value("A");
  if (flags[1]) w.value("B");
  w.end_array();
}

void write_events(JsonWriter& w, const Milestones& m) {
  w.key("events").begin_object();
  w.kv("side_out", m.side_out);
  w.kv("side_switch_due", m.side_switch_due);
  w.kv("technical_timeout_due", m.technical_timeout_due);
  w.kv("deuce", m.deuce);
  write_team_list(w, "set_point", m.set_point);
  write_team_list(w, "match_point", m.match_point);
  w.kv("set_won", m.set_won);
  w.kv("match_won", m.match_won);
  w.kv("ace", m.ace);
  w.kv("serve_streak", static_cast<int>(m.serve_streak));
  w.end_object();
}

std::string server_phrase(const MatchEngine& e) {
  const std::string& team = e.config().team(e.serving_team()).name;
  std::string player = e.current_server_name();
  // Unnamed players (players_per_team): the number shown on the board.
  if (player.empty() && e.team_size(e.serving_team()) >= 2)
    player = "player " + std::to_string(e.current_server_index() + 1);
  return player.empty() ? team : player + " (" + team + ")";
}

std::string side_switch_phrase(int interval, int at = 0) {
  if (at > 0) return "Sides switch once, when a team reaches " + std::to_string(at) + ".";
  return interval > 0 ? "Sides switch every " + std::to_string(interval) + " points."
                      : "No side switches.";
}

}  // namespace

std::string ToolDispatcher::announcement(const MatchEngine& e) {
  const MatchConfig& c = e.config();
  const std::string& a = c.team_a.name;
  const std::string& b = c.team_b.name;
  const Milestones& m = e.milestones();
  const std::string sets =
      " Sets: " + a + " " + std::to_string(e.sets_won(Team::A)) + ", " + b + " " +
      std::to_string(e.sets_won(Team::B)) + ".";

  if (e.is_match_over()) {
    const Team w = e.match_winner();
    const SetRecord& last = e.state().sets[static_cast<std::size_t>(e.current_set())];
    std::string s = c.team(w).name + " win the match";
    if (c.best_of_sets == 1)
      s += " " + std::to_string(last.score[slot(w)]) + "-" +
           std::to_string(last.score[slot(other(w))]) + "!";
    else
      s += ", " + std::to_string(e.sets_won(w)) + " sets to " +
           std::to_string(e.sets_won(other(w))) + "!";
    return s;
  }
  if (e.phase() == Phase::SetOver) {
    const SetRecord& s = e.state().sets[static_cast<std::size_t>(e.current_set())];
    const Team w = s.winner;
    return "Set " + std::to_string(e.current_set() + 1) + " to " + c.team(w).name + ", " +
           std::to_string(s.score[slot(w)]) + "-" + std::to_string(s.score[slot(other(w))]) +
           "." + sets + " " + server_phrase(e) + " serves first in the next set.";
  }

  std::string s = a + " " + std::to_string(e.score(Team::A)) + ", " + b + " " +
                  std::to_string(e.score(Team::B)) + ".";
  if (m.deuce) s += " Deuce.";
  const bool mp = m.match_point[0] || m.match_point[1];
  const auto& flags = mp ? m.match_point : m.set_point;
  const char* what = mp ? "Match point" : "Set point";
  if (flags[0] && flags[1]) s += std::string(" ") + what + " for both teams.";
  else if (flags[0]) s += std::string(" ") + what + " " + a + ".";
  else if (flags[1]) s += std::string(" ") + what + " " + b + ".";
  s += " " + server_phrase(e) + " to serve.";
  if (m.serve_streak >= kServeStreakThreshold && !e.current_server_name().empty())
    s += " " + e.current_server_name() + " has won " + std::to_string(m.serve_streak) +
         " points in a row on serve.";
  if (m.side_switch_due) s += " Switch sides.";
  if (m.technical_timeout_due) s += " Technical timeout.";
  return s;
}

std::string ToolDispatcher::duration_phrase(int seconds) {
  if (seconds < 0) seconds = 0;
  const int m = seconds / 60, s = seconds % 60;
  const auto unit = [](int n, const char* one) {
    return std::to_string(n) + " " + one + (n == 1 ? "" : "s");
  };
  if (m == 0) return unit(s, "second");
  if (s == 0) return unit(m, "minute");
  return unit(m, "minute") + " " + unit(s, "second");
}

std::string ToolDispatcher::sanitize_text(const std::string& text) {
  std::string out;
  for (std::size_t i = 0; i < text.size(); ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    if (c >= 0x20 && c < 0x7F) {
      out += static_cast<char>(c);
    } else if (c >= 0xC0) {  // start of a multi-byte UTF-8 sequence: one '?'
      out += '?';
      while (i + 1 < text.size() && (static_cast<unsigned char>(text[i + 1]) & 0xC0) == 0x80) ++i;
    } else if (c == '\t' || c == '\n' || c == '\r') {
      out += ' ';
    } else if (c < 0x80) {
      out += '?';  // other control characters
    }  // stray UTF-8 continuation bytes (0x80..0xBF) are dropped
  }
  std::size_t b = out.find_first_not_of(' ');
  if (b == std::string::npos) return {};
  std::size_t e = out.find_last_not_of(' ');
  out = out.substr(b, e - b + 1);
  if (out.size() > kMaxTextLength) out.resize(kMaxTextLength);
  return out;
}

std::string ToolDispatcher::climate_announcement(const ClimateReading& c) {
  if (!c.valid) return "The temperature sensor is not available.";
  const long t = std::lround(c.temperature_c);
  const long h = std::lround(c.humidity_pct);
  return "Inside the scoreboard box it is " + std::to_string(t) + " degrees Celsius and " +
         std::to_string(h) + " percent humidity. The air on court is cooler than that.";
}

ToolResult ToolDispatcher::call(const std::string& name, const std::string& args_json,
                                uint64_t now_ms) {
  JsonValue args;
  std::string err;
  if (args_json.find_first_not_of(" \t\r\n") == std::string::npos) {
    args.type = JsonValue::Type::Object;
  } else if (!json::parse_json(args_json, &args, &err)) {
    return failure(name, "arguments are not valid JSON: " + err);
  }
  return call(name, args, now_ms);
}

ToolResult ToolDispatcher::call(const std::string& name, const JsonValue& args, uint64_t now_ms) {
  if (!args.is(JsonValue::Type::Object)) return failure(name, "arguments must be a JSON object");

  Status status = Status::Ok;
  bool changed = false;
  bool with_events = false;
  ToolResult r;

  std::string unknown;
  auto reject_unknown = [&args, &unknown](std::initializer_list<const char*> allowed) {
    return !check_keys(args, allowed, &unknown);
  };

  if (name == "add_point") {
    if (reject_unknown({"team", "reason"})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    std::string team_s, reason_s = "normal";
    Team team = Team::A;
    PointReason reason = PointReason::Normal;
    if (!opt_string(args, "team", &team_s) || !parse_team(team_s, &team))
      return failure(name, "\"team\" must be \"A\" or \"B\"");
    if (!opt_string(args, "reason", &reason_s) || !parse_point_reason(reason_s, &reason))
      return failure(name, "\"reason\" must be \"normal\", \"ace\", \"block\", \"out\" or \"net\"");
    status = engine_.add_point(team, reason, now_ms).status;
    changed = status == Status::Ok;
    with_events = changed;
    if (changed) break_until_ms_ = 0;  // play resumed: the panel ends the countdown
  } else if (name == "undo_last_point") {
    if (reject_unknown({})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    status = engine_.undo_last_point();
    changed = status == Status::Ok;
  } else if (name == "query_status") {
    if (reject_unknown({})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    // read-only
  } else if (name == "swap_sides") {
    if (reject_unknown({})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    engine_.swap_sides();
    changed = true;
  } else if (name == "set_sides") {
    if (reject_unknown({"left_team"})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    std::string s;
    Team left = Team::A;
    if (!opt_string(args, "left_team", &s) || !parse_team(s, &left))
      return failure(name, "\"left_team\" must be \"A\" or \"B\"");
    engine_.set_left_team(left);
    changed = true;
  } else if (name == "reset_match") {
    if (reject_unknown({})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    engine_.reset_match(now_ms);
    if (policy_) policy_->reset();
    break_until_ms_ = 0;  // a new match ends a running break, as start_match
    changed = true;
  } else if (name == "start_match") {
    if (reject_unknown({"win_points", "best_of_sets", "deciding_set_points", "point_cap", "deciding_set_point_cap",
                        "side_switch_interval", "side_switch_at", "technical_timeout_at", "players_per_team",
                        "win_by_two", "auto_swap_sides", "technical_timeout_enabled", "team_a_name", "team_b_name",
                        "team_a_players", "team_b_players", "team_a_color", "team_b_color", "first_server_team"}))
      return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    MatchConfig cfg;
    std::string first = "A", color_a, color_b;
    const bool ok =
        opt_int(args, "win_points", &cfg.win_points) &&
        opt_int(args, "best_of_sets", &cfg.best_of_sets) &&
        opt_int(args, "deciding_set_points", &cfg.deciding_set_points) &&
        opt_int(args, "point_cap", &cfg.point_cap) &&
        opt_int(args, "deciding_set_point_cap", &cfg.deciding_set_point_cap) &&
        opt_int(args, "side_switch_interval", &cfg.side_switch_interval) &&
        opt_int(args, "side_switch_at", &cfg.side_switch_at) &&
        opt_int(args, "technical_timeout_at", &cfg.technical_timeout_at) &&
        opt_int(args, "players_per_team", &cfg.players_per_team) &&
        opt_bool(args, "win_by_two", &cfg.win_by_two) &&
        opt_bool(args, "auto_swap_sides", &cfg.auto_swap_sides) &&
        opt_bool(args, "technical_timeout_enabled", &cfg.technical_timeout_enabled) &&
        opt_string(args, "team_a_name", &cfg.team_a.name) &&
        opt_string(args, "team_b_name", &cfg.team_b.name) &&
        opt_string_array(args, "team_a_players", &cfg.team_a.players) &&
        opt_string_array(args, "team_b_players", &cfg.team_b.players) &&
        opt_string(args, "team_a_color", &color_a) && opt_string(args, "team_b_color", &color_b) &&
        opt_string(args, "first_server_team", &first);
    if (!ok) return failure(name, "start_match: a parameter has the wrong type");
    if (!parse_team(first, &cfg.first_server))
      return failure(name, "\"first_server_team\" must be \"A\" or \"B\"");
    // Contract: omit for the standard rule; 0 = no switches; N = every N points.
    if (args.get("side_switch_interval") && (cfg.side_switch_interval < 0 || cfg.side_switch_interval > 255))
      return failure(name, "\"side_switch_interval\" must be 0 (no side switches) or 1..255; omit it for the standard rule");
    if (!color_a.empty() && !parse_color(color_a, &cfg.team_a.color_rgb))
      return failure(name, "\"team_a_color\" must look like #RRGGBB");
    if (!color_b.empty() && !parse_color(color_b, &cfg.team_b.color_rgb))
      return failure(name, "\"team_b_color\" must look like #RRGGBB");
    std::string why;
    if (engine_.start_match(cfg, now_ms, &why) != Status::Ok) return failure(name, why);
    if (policy_) policy_->reset();
    break_until_ms_ = 0;  // a new match ends a running break (the owners clear its banner too)
    changed = true;
  } else if (name == "show_text") {
    if (reject_unknown({"text", "seconds"})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    std::string text;
    int seconds = 5;
    if (!opt_string(args, "text", &text) || !opt_int(args, "seconds", &seconds))
      return failure(name, "show_text: \"text\" must be a string and \"seconds\" an integer");
    const std::string clean = sanitize_text(text);
    if (clean.empty()) return failure(name, "show_text: \"text\" is empty");
    if (seconds < 2) seconds = 2;
    if (seconds > 30) seconds = 30;
    r.has_message = true;
    r.message.text = clean;
    r.message.seconds = static_cast<uint32_t>(seconds);
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("tool", name).kv("shown", clean);
    w.kv("truncated", clean.size() == kMaxTextLength && text.size() > kMaxTextLength);
    w.end_object();
    r.ok = true;
    r.json = std::move(w).str();
    return r;
  } else if (name == "show_climate") {
    if (reject_unknown({})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    r.show_climate = true;
    JsonWriter w;
    w.begin_object().kv("ok", true).kv("tool", name);
    w.key("climate");
    if (climate_.valid) {
      w.begin_object();
      w.kv("temperature_c", std::round(climate_.temperature_c * 10) / 10);
      w.kv("humidity_pct", std::round(climate_.humidity_pct * 10) / 10);
      w.kv("where", "inside the sealed scoreboard box");
      w.end_object();
    } else {
      w.null();
    }
    w.kv("announcement", climate_announcement(climate_));
    w.end_object();
    r.ok = true;
    r.json = std::move(w).str();
    return r;
  } else if (name == "change_settings") {
    if (reject_unknown({"win_points", "side_switch_interval", "side_switch_at", "best_of_sets", "players_per_team",
                        "first_server_team"}))
      return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    MatchConfig cfg = engine_.config();
    int win_points = cfg.win_points;
    std::string first;
    const bool ok = opt_int(args, "win_points", &win_points) &&
                    opt_int(args, "side_switch_interval", &cfg.side_switch_interval) &&
                    opt_int(args, "side_switch_at", &cfg.side_switch_at) &&
                    opt_int(args, "best_of_sets", &cfg.best_of_sets) &&
                    opt_int(args, "players_per_team", &cfg.players_per_team) &&
                    opt_string(args, "first_server_team", &first);
    if (!ok) return failure(name, "change_settings: a parameter has the wrong type");
    if (args.get("side_switch_interval") &&
        (cfg.side_switch_interval < MatchConfig::kSideSwitchAuto || cfg.side_switch_interval > 255))
      return failure(name, "\"side_switch_interval\" must be -1 (standard 7/5), 0 (no side switches) or 1..255");
    if (args.get("side_switch_at") && (cfg.side_switch_at < 0 || cfg.side_switch_at > 255))
      return failure(name, "\"side_switch_at\" must be 0 (off) or 1..255");
    // An interval replaces a one-time switch ("switch every five" after "at six").
    if (args.get("side_switch_interval") && !args.get("side_switch_at")) cfg.side_switch_at = 0;
    Team first_team = Team::A;
    if (!first.empty() && !parse_team(first, &first_team))
      return failure(name, "\"first_server_team\" must be \"A\" or \"B\"");
    if (!first.empty()) {
      const bool at_set_start =
          engine_.phase() == Phase::SetOver ||
          (engine_.phase() == Phase::InProgress && engine_.score(Team::A) == 0 && engine_.score(Team::B) == 0);
      if (!at_set_start)
        return failure(name, "the first server can only be chosen before the first point of a set");
    }
    if (args.get("win_points")) {
      const bool in_decider =
          (engine_.phase() == Phase::InProgress && engine_.is_deciding_set(engine_.current_set())) ||
          (engine_.phase() == Phase::SetOver && engine_.is_deciding_set(engine_.current_set() + 1));
      if (in_decider) {
        cfg.deciding_set_points = win_points;
        if (cfg.deciding_set_point_cap != 0 && cfg.deciding_set_point_cap <= cfg.deciding_set_points)
          cfg.deciding_set_point_cap = 0;
      } else {
        cfg.win_points = win_points;
        if (cfg.point_cap != 0 && cfg.point_cap <= cfg.win_points) cfg.point_cap = 0;
      }
    }
    std::string why;
    const Status s = engine_.update_config(cfg, &why);
    if (s != Status::Ok) return failure(name, why.empty() ? to_string(s) : why);
    if (!first.empty() && engine_.set_first_server(first_team) != Status::Ok)
      return failure(name, "the first server can only be chosen before the first point of a set");
    changed = true;
  } else if (name == "start_timeout") {
    if (reject_unknown({"team", "seconds"})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    std::string team_s;
    int seconds = kTimeoutSeconds;
    if (!opt_string(args, "team", &team_s) || !opt_int(args, "seconds", &seconds))
      return failure(name, "start_timeout: \"team\" must be a string and \"seconds\" an integer");
    if (seconds < kMinTimeoutSeconds || seconds > kMaxTimeoutSeconds)
      return failure(name, "\"seconds\" must be 10..120");
    if (!team_s.empty()) {
      if (!parse_team(team_s, &r.timeout.team)) return failure(name, "\"team\" must be \"A\" or \"B\"");
      r.timeout.has_team = true;
      const Status s = engine_.take_timeout(r.timeout.team);
      if (s == Status::CapacityExceeded)
        return failure(name, "no timeouts left for " + engine_.config().team(r.timeout.team).name + " in this set");
      if (s != Status::Ok) return failure(name, "a timeout is only possible during a set");
      changed = true;
    }
    r.timeout.start = true;
    r.timeout.seconds = static_cast<uint32_t>(seconds);
    break_until_ms_ = 0;  // the timeout replaces a running break on the panel
  } else if (name == "end_timeout" || name == "stop_timer") {
    if (reject_unknown({})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    r.timeout.end = true;
    break_until_ms_ = 0;
  } else if (name == "pair_watch") {
    if (reject_unknown({"seconds"})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    int seconds = kPairingSeconds;
    if (!opt_int(args, "seconds", &seconds)) return failure(name, "pair_watch: \"seconds\" must be an integer");
    if (seconds < 10 || seconds > 600) return failure(name, "\"seconds\" must be 10..600");
    r.pairing_seconds = seconds;
  } else if (name == "start_timer") {
    if (reject_unknown({"seconds"})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    int seconds = 0;
    if (!args.get("seconds") || !opt_int(args, "seconds", &seconds))
      return failure(name, "start_timer: \"seconds\" (integer) is required");
    if (seconds < kMinTimerSeconds || seconds > kMaxTimerSeconds)
      return failure(name, "\"seconds\" must be 10..600 (up to 10 minutes)");
    r.timeout.start = true;
    r.timeout.is_break = true;
    r.timeout.seconds = static_cast<uint32_t>(seconds);
    break_until_ms_ = now_ms + static_cast<uint64_t>(seconds) * 1000u;
  } else if (name == "show_address") {
    if (reject_unknown({})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    r.show_address = true;
  } else if (name == "change_brightness") {
    if (reject_unknown({"step", "percent"})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    int step = 0, percent = -1;
    if (!opt_int(args, "step", &step) || !opt_int(args, "percent", &percent))
      return failure(name, "change_brightness: \"step\" and \"percent\" must be integers");
    if (args.get("step") == nullptr && args.get("percent") == nullptr)
      return failure(name, "change_brightness: give \"step\" (e.g. 15 or -15) or \"percent\"");
    if (args.get("percent") && (percent < kMinBrightness || percent > kMaxBrightness))
      return failure(name, "\"percent\" must be 5..100");
    if (args.get("step") && (step < -100 || step > 100)) return failure(name, "\"step\" must be -100..100");
    int target = args.get("percent") ? percent : brightness_percent_ + step;
    target = std::max(kMinBrightness, std::min(kMaxBrightness, target));
    brightness_percent_ = target;
    r.brightness_percent = target;
  } else if (name == "set_commentary") {
    if (reject_unknown({"level"})) return failure(name, name + ": unknown parameter \"" + unknown + "\"");
    std::string level_s;
    CommentaryLevel level = CommentaryLevel::Helpful;
    if (!opt_string(args, "level", &level_s) || !parse_commentary_level(level_s, &level))
      return failure(name, "\"level\" must be \"silent\", \"helpful\" or \"trash_talk\"");
    if (!policy_) return failure(name, "commentary is not available");
    policy_->set_level(level);
  } else {
    return failure(name, "unknown tool \"" + name + "\"");
  }

  if (status != Status::Ok) return failure(name, to_string(status));

  JsonWriter w;
  w.begin_object().kv("ok", true).kv("tool", name);
  w.key("status").raw_json(engine_.status_json());
  std::string said = announcement(engine_);
  if (name == "change_settings") {
    const MatchConfig& c = engine_.config();
    const int active_set = (engine_.phase() == Phase::SetOver && engine_.current_set() + 1 < c.best_of_sets)
                               ? engine_.current_set() + 1
                               : engine_.current_set();
    const bool decider = engine_.is_deciding_set(active_set);
    said = (decider ? "Deciding set to " + std::to_string(engine_.set_target(active_set)) + " points."
                    : "Sets to " + std::to_string(c.win_points) + " points" +
                          (c.best_of_sets > 1 ? ", best of " + std::to_string(c.best_of_sets) : std::string(", one set")) +
                          ".") +
           " " + side_switch_phrase(engine_.side_switch_interval(active_set), c.side_switch_at) + " " + said;
    w.key("settings").begin_object();
    w.kv("win_points", c.win_points).kv("best_of_sets", c.best_of_sets);
    w.kv("side_switch_interval", engine_.side_switch_interval(active_set));
    w.kv("side_switch_at", c.side_switch_at);
    w.kv("players_per_team", c.players_per_team);
    if (c.best_of_sets > 1) w.kv("deciding_set_points", c.deciding_set_points);
    w.end_object();
  } else if (name == "start_timeout") {
    const std::string who = r.timeout.has_team ? " " + engine_.config().team(r.timeout.team).name : "";
    said = "Timeout" + who + ", " + std::to_string(r.timeout.seconds) + " seconds.";
    w.key("timeout").begin_object();
    w.key("team");
    if (r.timeout.has_team) w.value(to_string(r.timeout.team)); else w.null();
    w.kv("seconds", static_cast<int>(r.timeout.seconds));
    w.key("left");
    if (r.timeout.has_team) w.value(engine_.timeouts_left(r.timeout.team)); else w.null();
    w.end_object();
  } else if (name == "end_timeout" || name == "stop_timer") {
    said = "Play on. " + said;
  } else if (name == "pair_watch") {
    // The owner's admin core opens the window (AdminCore::on_tool_result).
    w.key("pairing").begin_object().kv("seconds", r.pairing_seconds).end_object();
    said = "Pairing is open for " + duration_phrase(r.pairing_seconds) +
           ". On the watch choose Find board, then this board's code on the panel.";
  } else if (name == "start_timer") {
    said = "Break, " + duration_phrase(static_cast<int>(r.timeout.seconds)) + ".";
    w.key("timer").begin_object().kv("seconds", static_cast<int>(r.timeout.seconds)).end_object();
  } else if (name == "query_status") {
    const uint32_t left = break_seconds_left(now_ms);
    w.key("timer_seconds_left").value(static_cast<int>(left));
    if (left > 0) said += " Break: " + duration_phrase(static_cast<int>(left)) + " left.";
  } else if (name == "show_address") {
    said = "The board's address is on the panel.";
  } else if (name == "change_brightness") {
    w.kv("brightness", r.brightness_percent);
    said = "Brightness " + std::to_string(r.brightness_percent) + " percent" +
           (r.brightness_percent == kMaxBrightness   ? " (maximum)."
            : r.brightness_percent == kMinBrightness ? " (minimum)."
                                                     : ".");
  } else if (name == "set_commentary") {
    w.kv("level", to_string(policy_->level()));
    said = std::string("Commentary: ") + to_string(policy_->level()) + ".";
  }
  w.kv("announcement", said);
  if (with_events) {
    write_events(w, engine_.milestones());
    if (policy_) {
      const CommentaryDecision d =
          policy_->on_point(engine_.milestones(), engine_.state().total_points);
      w.key("commentary").begin_object();
      w.kv("level", to_string(policy_->level()));
      w.kv("speak", d.speak).kv("banter", d.banter).kv("reason", d.reason);
      w.kv("instruction", d.instruction());
      w.end_object();
    }
  }
  w.end_object();
  r.ok = true;
  r.json = std::move(w).str();
  r.engine_changed = changed;
  return r;
}

}  // namespace beachref::voice
