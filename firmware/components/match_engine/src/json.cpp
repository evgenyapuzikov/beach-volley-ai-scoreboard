// SPDX-License-Identifier: MIT
//
// Dependency-free JSON serialization for MatchEngine. Output is compact,
// UTF-8 passthrough, with RFC 8259 escaping of quotes, backslashes and
// control characters.
#include <cstdio>
#include <initializer_list>
#include <map>
#include <string>
#include <utility>

#include "match_engine/match_engine.hpp"

namespace beachref {
namespace {

class JsonWriter {
 public:
  JsonWriter& begin_object() { return open('{'); }
  JsonWriter& end_object() { return close('}'); }
  JsonWriter& begin_array() { return open('['); }
  JsonWriter& end_array() { return close(']'); }

  JsonWriter& key(const char* k) {
    comma();
    write_string(k);
    out_ += ':';
    after_key_ = true;
    return *this;
  }

  JsonWriter& value(const std::string& s) { return value(s.c_str()); }
  JsonWriter& value(const char* s) {
    comma();
    write_string(s);
    return *this;
  }
  JsonWriter& value(bool b) { return raw(b ? "true" : "false"); }
  JsonWriter& value(int v) { return raw(std::to_string(v)); }
  JsonWriter& value(unsigned v) { return raw(std::to_string(v)); }
  JsonWriter& value(uint64_t v) { return raw(std::to_string(v)); }
  JsonWriter& null() { return raw("null"); }

  template <typename T>
  JsonWriter& kv(const char* k, const T& v) {
    key(k);
    return value(v);
  }

  std::string str() && { return std::move(out_); }

 private:
  JsonWriter& open(char c) {
    comma();
    out_ += c;
    first_ = true;
    return *this;
  }
  JsonWriter& close(char c) {
    out_ += c;
    first_ = false;
    return *this;
  }
  JsonWriter& raw(const std::string& s) {
    comma();
    out_ += s;
    return *this;
  }
  void comma() {
    if (after_key_) {
      after_key_ = false;
      first_ = false;
      return;
    }
    if (!first_ && !out_.empty()) out_ += ',';
    first_ = false;
  }
  void write_string(const char* s) {
    out_ += '"';
    for (const char* p = s; *p; ++p) {
      const auto c = static_cast<unsigned char>(*p);
      switch (c) {
        case '"': out_ += "\\\""; break;
        case '\\': out_ += "\\\\"; break;
        case '\n': out_ += "\\n"; break;
        case '\r': out_ += "\\r"; break;
        case '\t': out_ += "\\t"; break;
        default:
          if (c < 0x20) {
            char buf[16];
            std::snprintf(buf, sizeof buf, "\\u%04x", c);
            out_ += buf;
          } else {
            out_ += static_cast<char>(c);
          }
      }
    }
    out_ += '"';
  }

  std::string out_;
  bool first_ = true;
  bool after_key_ = false;
};

std::string hex_color(uint32_t rgb) {
  char buf[16];
  std::snprintf(buf, sizeof buf, "#%06X", static_cast<unsigned>(rgb & 0xFFFFFFu));
  return buf;
}

void write_team_pair(JsonWriter& w, const char* k, int a, int b) {
  w.key(k).begin_object().kv("A", a).kv("B", b).end_object();
}

void write_team_list(JsonWriter& w, const char* k, const std::array<bool, 2>& flags) {
  w.key(k).begin_array();
  if (flags[0]) w.value("A");
  if (flags[1]) w.value("B");
  w.end_array();
}

void write_milestones(JsonWriter& w, const Milestones& m) {
  w.key("milestones").begin_object();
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

void write_teams(JsonWriter& w, const MatchConfig& c) {
  w.key("teams").begin_object();
  for (Team t : {Team::A, Team::B}) {
    const TeamConfig& tc = c.team(t);
    w.key(to_string(t)).begin_object();
    w.kv("name", tc.name);
    w.kv("color", hex_color(tc.color_rgb));
    w.key("players").begin_array();
    for (const auto& p : tc.players) w.value(p);
    w.end_array();
    w.end_object();
  }
  w.end_object();
}

std::string player_name(const MatchConfig& c, Team t, int i) {
  const auto& players = c.team(t).players;
  if (i < 0 || static_cast<size_t>(i) >= players.size()) return {};
  return players[static_cast<size_t>(i)];
}

void write_serving(JsonWriter& w, const MatchEngine& e) {
  w.key("serving").begin_object();
  w.kv("team", to_string(e.serving_team()));
  w.kv("player_index", e.current_server_index());
  w.kv("player", e.current_server_name());
  w.kv("serve_run", static_cast<int>(e.state().serve_run));
  w.end_object();
}

}  // namespace

std::string MatchEngine::to_json() const {
  JsonWriter w;
  w.begin_object();
  w.kv("phase", to_string(state_.phase));

  w.key("config").begin_object();
  w.kv("win_points", config_.win_points);
  w.kv("win_by_two", config_.win_by_two);
  w.kv("best_of_sets", config_.best_of_sets);
  w.kv("deciding_set_points", config_.deciding_set_points);
  w.kv("side_switch_interval", config_.side_switch_interval);
  w.kv("technical_timeout_enabled", config_.technical_timeout_enabled);
  w.kv("technical_timeout_at", config_.technical_timeout_at);
  w.kv("first_server", to_string(config_.first_server));
  w.end_object();

  write_teams(w, config_);

  w.kv("set_number", state_.current_set + 1);
  w.kv("set_target", set_target(state_.current_set));
  write_team_pair(w, "score", score(Team::A), score(Team::B));
  write_team_pair(w, "sets_won", sets_won(Team::A), sets_won(Team::B));

  w.key("sets").begin_array();
  for (int i = 0; i <= state_.current_set; ++i) {
    const SetRecord& s = state_.sets[static_cast<size_t>(i)];
    w.begin_object();
    w.kv("A", static_cast<int>(s.score[0]));
    w.kv("B", static_cast<int>(s.score[1]));
    w.kv("first_server", to_string(s.first_server));
    w.kv("finished", s.finished);
    w.key("winner");
    if (s.finished) w.value(to_string(s.winner)); else w.null();
    w.end_object();
  }
  w.end_array();

  write_serving(w, *this);
  write_team_pair(w, "server_index", state_.server_index[0], state_.server_index[1]);
  w.kv("left_team", to_string(left_team_));
  w.kv("side_switch_interval", side_switch_interval(state_.current_set));
  w.kv("points_until_side_switch", points_until_side_switch());
  write_milestones(w, state_.milestones);
  w.kv("total_points", static_cast<unsigned>(state_.total_points));
  w.kv("can_undo", can_undo());
  w.end_object();
  return std::move(w).str();
}

std::string MatchEngine::status_json() const {
  JsonWriter w;
  w.begin_object();
  w.kv("phase", to_string(state_.phase));
  w.key("teams").begin_object();
  w.kv("A", config_.team_a.name).kv("B", config_.team_b.name);
  w.end_object();
  w.kv("set_number", state_.current_set + 1);
  write_team_pair(w, "score", score(Team::A), score(Team::B));
  write_team_pair(w, "sets_won", sets_won(Team::A), sets_won(Team::B));
  write_serving(w, *this);
  w.kv("points_until_side_switch", points_until_side_switch());
  w.kv("left_team", to_string(left_team_));
  write_team_list(w, "set_point", state_.milestones.set_point);
  write_team_list(w, "match_point", state_.milestones.match_point);
  w.key("winner");
  if (is_match_over()) w.value(to_string(match_winner())); else w.null();
  w.end_object();
  return std::move(w).str();
}

std::string MatchEngine::summary_json() const {
  // Longest serve run per (team, roster index), derived from the event log.
  std::map<std::pair<int, int>, int> best;  // (team, player) -> longest run
  for (Team t : {Team::A, Team::B}) {
    const int n = static_cast<int>(config_.team(t).players.size());
    if (n == 0) best[{idx(t), -1}] = 0;
    for (int i = 0; i < n; ++i) best[{idx(t), i}] = 0;
  }
  {
    int run = 0;
    int run_set = -1, run_team = -1, run_server = -2;
    for (const PointEvent& e : events_) {
      if (e.set_index != run_set || idx(e.serving_team) != run_team || e.server != run_server) {
        run = 0;
        run_set = e.set_index;
        run_team = idx(e.serving_team);
        run_server = e.server;
      }
      if (e.team == e.serving_team) {
        ++run;
        int& b = best[{run_team, run_server}];
        if (run > b) b = run;
      }
    }
  }

  JsonWriter w;
  w.begin_object();
  w.kv("phase", to_string(state_.phase));
  w.key("winner");
  if (is_match_over()) w.value(to_string(match_winner())); else w.null();
  write_teams(w, config_);
  write_team_pair(w, "sets_won", sets_won(Team::A), sets_won(Team::B));
  w.kv("total_points", static_cast<unsigned>(state_.total_points));
  w.kv("start_ms", start_ms_);
  w.kv("duration_ms", duration_ms());

  w.key("sets").begin_array();
  for (int i = 0; i <= state_.current_set; ++i) {
    const SetRecord& s = state_.sets[static_cast<size_t>(i)];
    std::string progression;
    for (const PointEvent& e : events_)
      if (e.set_index == i) progression += to_string(e.team);
    w.begin_object();
    w.kv("set_number", i + 1);
    w.kv("target", set_target(i));
    write_team_pair(w, "score", s.score[0], s.score[1]);
    w.kv("first_server", to_string(s.first_server));
    w.key("winner");
    if (s.finished) w.value(to_string(s.winner)); else w.null();
    const uint64_t end = s.finished ? s.end_ms : state_.last_event_ms;
    w.kv("duration_ms", end > s.start_ms ? end - s.start_ms : uint64_t{0});
    w.kv("progression", progression);
    w.end_object();
  }
  w.end_array();

  w.key("longest_serve_run");
  const ServeRun& lr = state_.longest_run;
  if (lr.length == 0) {
    w.null();
  } else {
    w.begin_object();
    w.kv("team", to_string(lr.team));
    w.kv("player_index", static_cast<int>(lr.player));
    w.kv("player", player_name(config_, lr.team, lr.player));
    w.kv("set_number", lr.set_index + 1);
    w.kv("length", static_cast<int>(lr.length));
    w.end_object();
  }

  w.key("serve_runs").begin_array();
  for (const auto& kvp : best) {
    const Team t = kvp.first.first == 0 ? Team::A : Team::B;
    w.begin_object();
    w.kv("team", to_string(t));
    w.kv("player_index", kvp.first.second);
    w.kv("player", player_name(config_, t, kvp.first.second));
    w.kv("longest", kvp.second);
    w.end_object();
  }
  w.end_array();

  w.key("points_by_reason").begin_object();
  for (Team t : {Team::A, Team::B}) {
    w.key(to_string(t)).begin_object();
    for (int r = 0; r < static_cast<int>(PointReason::kCount); ++r)
      w.kv(to_string(static_cast<PointReason>(r)),
           static_cast<int>(state_.reason_counts[slot(t)][static_cast<size_t>(r)]));
    w.end_object();
  }
  w.end_object();

  w.end_object();
  return std::move(w).str();
}

}  // namespace beachref
