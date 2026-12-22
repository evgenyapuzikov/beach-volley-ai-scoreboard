// SPDX-License-Identifier: MIT
#include "voice_core/local_commands.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <set>
#include <utility>

#include "match_engine/json_reader.hpp"
#include "match_engine/json_writer.hpp"

namespace beachref::voice {

using json::JsonValue;

namespace {

bool fail(std::string* error, const std::string& msg) {
  if (error) *error = msg;
  return false;
}

bool valid_phrase(const std::string& p) {
  if (p.empty() || p.size() > CommandSet::kMaxPhraseLength || p.front() == ' ' || p.back() == ' ') return false;
  for (std::size_t i = 0; i < p.size(); ++i) {
    const char c = p[i];
    if (c == ' ') {
      if (p[i - 1] == ' ') return false;  // single spaces only
    } else if (c < 'A' || c > 'Z') {
      return false;
    }
  }
  return true;
}

/// Re-serializes a parsed JSON object (args are small: strings and numbers).
std::string object_text(const JsonValue& v) {
  json::JsonWriter w;
  w.begin_object();
  for (std::size_t i = 0; i < v.keys.size(); ++i) {
    w.key(v.keys[i].c_str());
    const JsonValue& x = v.items[i];
    if (x.is(JsonValue::Type::String)) w.value(x.text);
    else if (x.is(JsonValue::Type::Bool)) w.value(x.boolean);
    else if (x.is(JsonValue::Type::Number)) w.raw_json(x.text);
    else w.null();
  }
  w.end_object();
  return std::move(w).str();
}

bool is_side(const std::string& s) { return s == "left" || s == "right"; }

/// Clip id of a side word in a command's args ("left" / "right"), or "".
std::string side_word(const std::string& args_json, const char* key) {
  JsonValue a;
  std::string why;
  if (!json::parse_json(args_json, &a, &why)) return {};
  const JsonValue* v = a.get(key);
  return v && v->is(JsonValue::Type::String) && is_side(v->text) ? v->text : std::string();
}

bool arg_int(const std::string& args_json, const char* key, long* out) {
  JsonValue a;
  std::string why;
  if (!json::parse_json(args_json, &a, &why)) return false;
  const JsonValue* v = a.get(key);
  if (!v || !v->is(JsonValue::Type::Number)) return false;
  *out = std::strtol(v->text.c_str(), nullptr, 10);
  return true;
}

void append(std::vector<std::string>* out, const std::vector<std::string>& v) {
  out->insert(out->end(), v.begin(), v.end());
}

}  // namespace

// ---- CommandSet ----------------------------------------------------------------------

bool CommandSet::parse(const std::string& text, CommandSet* out, std::string* error) {
  JsonValue root;
  std::string why;
  if (!json::parse_json(text, &root, &why)) return fail(error, "commands.json: " + why);
  const JsonValue* list = root.get("commands");
  if (!list || !list->is(JsonValue::Type::Array)) return fail(error, "\"commands\" must be an array");

  CommandSet set;
  if (const JsonValue* m = root.get("min_confidence")) {
    if (!m->is(JsonValue::Type::Number)) return fail(error, "\"min_confidence\" must be a number");
    set.min_confidence_ = std::strtod(m->text.c_str(), nullptr);
    if (set.min_confidence_ < 0 || set.min_confidence_ > 1) return fail(error, "\"min_confidence\" must be 0..1");
  }
  if (const JsonValue* s = root.get("confirm_seconds")) {
    uint64_t secs = 0;
    if (!s->as_u64(&secs) || secs < 1 || secs > 60) return fail(error, "\"confirm_seconds\" must be 1..60");
    set.confirm_ms_ = static_cast<uint32_t>(secs * 1000);
  }

  std::set<std::string> ids, phrases;
  bool needs_confirm = false, has_confirm = false, has_cancel = false;
  for (const JsonValue& item : list->items) {
    LocalCommand c;
    const JsonValue* id = item.get("id");
    if (!id || !id->is(JsonValue::Type::String) || id->text.empty()) return fail(error, "a command has no \"id\"");
    c.id = id->text;
    if (!ids.insert(c.id).second) return fail(error, "duplicate command id \"" + c.id + "\"");

    const JsonValue* ps = item.get("phrases");
    if (!ps || !ps->is(JsonValue::Type::Array) || ps->items.empty())
      return fail(error, c.id + ": \"phrases\" must be a non-empty array");
    for (const JsonValue& p : ps->items) {
      if (!p.is(JsonValue::Type::String) || !valid_phrase(p.text))
        return fail(error, c.id + ": phrase \"" + p.text + "\" must be upper-case letters and single spaces");
      if (!phrases.insert(p.text).second) return fail(error, "phrase \"" + p.text + "\" is used twice");
      c.phrases.push_back(p.text);
    }

    const JsonValue* tool = item.get("tool");
    const JsonValue* control = item.get("control");
    if (control) {
      if (!control->is(JsonValue::Type::String) ||
          (control->text != "confirm" && control->text != "cancel" && control->text != "repeat"))
        return fail(error, c.id + ": \"control\" must be \"confirm\", \"cancel\" or \"repeat\"");
      if (tool) return fail(error, c.id + ": a control command has no tool");
      c.control = control->text;
      if (c.control == "confirm") has_confirm = true;
      if (c.control == "cancel") has_cancel = true;
    } else {
      if (!tool || !tool->is(JsonValue::Type::String)) return fail(error, c.id + ": \"tool\" missing");
      const auto& names = ToolDispatcher::tool_names();
      const auto& owner = ToolDispatcher::owner_tool_names();
      if (std::find(names.begin(), names.end(), tool->text) == names.end() &&
          std::find(owner.begin(), owner.end(), tool->text) == owner.end())
        return fail(error, c.id + ": unknown tool \"" + tool->text + "\"");
      c.tool = tool->text;
      if (const JsonValue* args = item.get("args")) {
        if (!args->is(JsonValue::Type::Object)) return fail(error, c.id + ": \"args\" must be an object");
        if (const JsonValue* team = args->get("team")) {
          const std::string& t = team->text;
          if (!team->is(JsonValue::Type::String) || (t != "left" && t != "right" && t != "A" && t != "B"))
            return fail(error, c.id + ": \"team\" must be left, right, A or B");
        }
        c.args_json = object_text(*args);
      }
      if (c.tool == "tournament_status") c.say = "standings";
      if (const JsonValue* say = item.get("say")) {
        if (c.tool == "tournament_status") {
          if (!say->is(JsonValue::Type::String) ||
              (say->text != "standings" && say->text != "sits" && say->text != "game"))
            return fail(error, c.id + ": \"say\" must be standings, sits or game");
        } else {
          if (!say->is(JsonValue::Type::String) ||
              (say->text != "score" && say->text != "server" && say->text != "sets" && say->text != "time" &&
               say->text != "timer"))
            return fail(error, c.id + ": \"say\" must be score, server, sets, time or timer");
          if (c.tool != "query_status")
            return fail(error, c.id + ": \"say\" is only for query_status and tournament_status");
        }
        c.say = say->text;
      }
      if (const JsonValue* conf = item.get("confirm")) {
        if (!conf->is(JsonValue::Type::Bool)) return fail(error, c.id + ": \"confirm\" must be true or false");
        c.confirm = conf->boolean;
        needs_confirm = needs_confirm || c.confirm;
      }
    }
    set.commands_.push_back(std::move(c));
  }
  if (phrases.size() > kMaxPhrases) return fail(error, "more than 200 phrases (MultiNet limit)");
  if (needs_confirm && (!has_confirm || !has_cancel))
    return fail(error, "commands with \"confirm\" need a confirm and a cancel command");
  *out = std::move(set);
  return true;
}

const LocalCommand* CommandSet::find(const std::string& id) const {
  for (const LocalCommand& c : commands_)
    if (c.id == id) return &c;
  return nullptr;
}

std::size_t CommandSet::phrase_count() const {
  std::size_t n = 0;
  for (const LocalCommand& c : commands_) n += c.phrases.size();
  return n;
}

// ---- SpokenReply ----------------------------------------------------------------------

std::vector<std::string> SpokenReply::number(long n) {
  std::vector<std::string> out;
  if (n < 0) {
    out.push_back("minus");
    n = -n;
  }
  if (n >= 100) {
    const std::vector<std::string> h = number(n / 100);
    out.insert(out.end(), h.begin(), h.end());
    out.push_back("hundred");
    n %= 100;
    if (n == 0) return out;
  }
  if (n < 20) {
    out.push_back("n" + std::to_string(n));
  } else {
    out.push_back("n" + std::to_string(n / 10 * 10));
    if (n % 10) out.push_back("n" + std::to_string(n % 10));
  }
  return out;
}

std::vector<std::string> SpokenReply::score(const MatchEngine& e) {
  std::vector<std::string> out;
  auto add = [&out](const std::vector<std::string>& v) { out.insert(out.end(), v.begin(), v.end()); };
  const MatchConfig& c = e.config();

  if (e.is_match_over() || e.phase() == Phase::SetOver) {
    const SetRecord& last = e.state().sets[static_cast<std::size_t>(e.current_set())];
    const Team w = e.is_match_over() ? e.match_winner() : last.winner;
    out.push_back(e.is_match_over() ? "match_over" : "set_over");
    if (e.is_match_over() && c.best_of_sets > 1) {
      add(number(e.sets_won(w)));
      add(number(e.sets_won(other(w))));
    } else {
      add(number(last.score[slot(w)]));
      add(number(last.score[slot(other(w))]));
    }
    return out;
  }

  const Team s = e.serving_team();
  const int mine = e.score(s), theirs = e.score(other(s));
  add(number(mine));
  if (mine == theirs) out.push_back("all");
  else add(number(theirs));
  const Milestones& m = e.milestones();
  if (m.match_point[0] || m.match_point[1]) out.push_back("match_point");
  else if (m.set_point[0] || m.set_point[1]) out.push_back("set_point");
  if (m.side_switch_due) out.push_back("switch_sides");
  if (m.technical_timeout_due) out.push_back("timeout");
  return out;
}

std::vector<std::string> SpokenReply::climate(const ClimateReading& r) {
  if (!r.valid) return {"no_sensor"};
  std::vector<std::string> out{"inside_box"};
  auto add = [&out](const std::vector<std::string>& v) { out.insert(out.end(), v.begin(), v.end()); };
  add(number(std::lround(r.temperature_c)));
  out.push_back("degrees");
  add(number(std::lround(std::clamp(r.humidity_pct, 0.0, 100.0))));
  out.push_back("percent");
  return out;
}

std::vector<std::string> SpokenReply::server(const MatchEngine& e) {
  if (e.is_match_over()) return score(e);
  const Team s = e.serving_team();
  std::vector<std::string> out{s == e.left_team() ? "left" : "right", "serves"};
  if (e.team_size(s) >= 2 && e.current_server_index() >= 0) {
    out.push_back("player");
    append(&out, number(e.current_server_index() + 1));
  }
  return out;
}

std::vector<std::string> SpokenReply::sets(const MatchEngine& e) {
  std::vector<std::string> out{"sets", "left"};
  append(&out, number(e.sets_won(e.left_team())));
  out.push_back("right");
  append(&out, number(e.sets_won(e.right_team())));
  return out;
}

std::vector<std::string> SpokenReply::match_time(const MatchEngine& e, uint64_t now_ms) {
  const uint64_t elapsed = e.is_match_over() ? e.duration_ms()
                           : now_ms > e.start_ms() ? now_ms - e.start_ms() : 0;
  const long minutes = static_cast<long>(elapsed / 60000);
  std::vector<std::string> out = number(minutes);
  out.push_back(minutes == 1 ? "minute" : "minutes");
  return out;
}

std::vector<std::string> SpokenReply::duration(long seconds) {
  if (seconds < 0) seconds = 0;
  const long m = seconds / 60, s = seconds % 60;
  std::vector<std::string> out;
  if (m > 0) {
    out = number(m);
    out.push_back(m == 1 ? "minute" : "minutes");
  }
  if (s > 0 || m == 0) {
    append(&out, number(s));
    out.push_back(s == 1 ? "second" : "seconds");
  }
  return out;
}

namespace {

void add_player(std::vector<std::string>* out, long n) {
  out->push_back("player");
  for (const std::string& id : SpokenReply::number(n)) out->push_back(id);
}

long int_at(const JsonValue* v, std::size_t i) {
  if (!v || !v->is(JsonValue::Type::Array) || i >= v->items.size()) return 0;
  return std::strtol(v->items[i].text.c_str(), nullptr, 10);
}

long int_of(const JsonValue* obj, const char* key) {
  const JsonValue* v = obj ? obj->get(key) : nullptr;
  return v && v->is(JsonValue::Type::Number) ? std::strtol(v->text.c_str(), nullptr, 10) : 0;
}

}  // namespace

std::vector<std::string> SpokenReply::tournament(const std::string& tool_json, const std::string& say) {
  JsonValue root;
  std::string why;
  if (!json::parse_json(tool_json, &root, &why)) return {"not_possible"};
  const JsonValue* t = root.get("tournament");
  const JsonValue* phase = t ? t->get("phase") : nullptr;
  if (!phase) return {"not_possible"};
  std::vector<std::string> out;
  if (phase->text == "finished" && say != "standings") return {"tournament_over"};

  const JsonValue* p = t->get("pairing");
  const bool has_pairing = p && p->is(JsonValue::Type::Object);
  auto pairing = [&]() {  // "player five with player two on the left, ..."
    const JsonValue* l = p->get("left");
    const JsonValue* r = p->get("right");
    add_player(&out, int_at(l, 0));
    out.push_back("with");
    add_player(&out, int_at(l, 1));
    out.push_back("on_the_left");
    add_player(&out, int_at(r, 0));
    out.push_back("with");
    add_player(&out, int_at(r, 1));
    out.push_back("on_the_right");
    add_player(&out, int_of(p, "server"));
    out.push_back("serves");
    if (const long sits = int_of(p, "sits")) {
      add_player(&out, sits);
      out.push_back("sits_out");
    }
  };
  auto game = [&]() {
    out.push_back("game");
    for (const std::string& id : number(int_of(p, "game"))) out.push_back(id);
  };

  if (say == "pairing") {
    if (!has_pairing) return {"not_possible"};
    game();
    pairing();
    return out;
  }
  if (say == "game") {
    if (!has_pairing) return {"not_possible"};
    game();
    out.push_back("of");
    for (const std::string& id : number(int_of(t, "total"))) out.push_back(id);
    if (phase->text == "waiting") pairing();
    return out;
  }
  if (say == "sits") {
    if (!has_pairing) return {"not_possible"};
    if (const long sits = int_of(p, "sits")) {
      add_player(&out, sits);
      out.push_back("sits_out");
    } else {
      out.push_back("nobody_sits_out");
    }
    return out;
  }
  // Standings: the leaders, or every place once the tournament is over.
  const JsonValue* st = t->get("standings");
  if (!st || !st->is(JsonValue::Type::Array) || st->items.empty() || int_of(t, "played") == 0) return {"no_results"};
  auto wins = [&out](long w) {
    for (const std::string& id : number(w)) out.push_back(id);
    out.push_back(w == 1 ? "win" : "wins");
  };
  if (phase->text == "finished") {
    out.push_back("tournament_over");
    for (const JsonValue& s : st->items) {
      const long place = int_of(&s, "place");
      if (place >= 1 && place <= 5) out.push_back("place_" + std::to_string(place));
      add_player(&out, int_of(&s, "player"));
      wins(int_of(&s, "wins"));
    }
    return out;
  }
  std::size_t leaders = 0;
  for (const JsonValue& s : st->items) {
    if (int_of(&s, "place") != 1) break;
    if (leaders++) out.push_back("and");
    add_player(&out, int_of(&s, "player"));
  }
  out.push_back(leaders == 1 ? "leads_with" : "lead_with");
  wins(int_of(&st->items[0], "wins"));
  return out;
}

std::vector<std::string> SpokenReply::vocabulary(long max_number) {
  std::set<std::string> ids{"all",       "ace",        "set_point",  "match_point", "switch_sides",
                            "timeout",   "set_over",   "match_over", "undo",        "sides_switched",
                            "new_match", "say_confirm", "cancelled", "say_again",   "not_possible",
                            "inside_box", "degrees",   "percent",    "no_sensor",
                            // settings, timeouts, queries (CommandRouter::reply)
                            "playing_to", "switch_every", "points",  "no_switches", "switch_at", "best_of",
                            "one_set",   "on",         "serves",     "player",      "left",
                            "right",     "sets",       "minute",     "minutes",     "team_timeout",
                            "seconds",   "no_timeouts", "play_on",   "time_up",     "whistle",
                            "address_shown", "quiet_mode", "talk_more", "trash_talk_on",
                            "brightness", "percent_plain", "second", "break_timer", "no_timer",
                            "timer_stopped", "who_serves_first", "pairing_open",
                            // tournament (SpokenReply::tournament)
                            "game", "of", "with", "and", "on_the_left", "on_the_right", "sits_out",
                            "nobody_sits_out", "leads_with", "lead_with", "win", "wins", "no_results",
                            "tournament_over", "place_1", "place_2", "place_3", "place_4", "place_5"};
  for (long n = -max_number; n <= max_number; ++n)
    for (const std::string& id : number(n)) ids.insert(id);
  return {ids.begin(), ids.end()};
}

// ---- CommandRouter ----------------------------------------------------------------------

const char* CommandRouter::to_string(Result::Kind k) {
  switch (k) {
    case Result::Kind::Executed: return "executed";
    case Result::Kind::AskConfirm: return "ask_confirm";
    case Result::Kind::Cancelled: return "cancelled";
    case Result::Kind::Rejected: return "rejected";
    case Result::Kind::Failed: return "failed";
  }
  return "rejected";
}

CommandRouter::Result CommandRouter::handle(const std::string& id, double confidence, uint64_t now_ms,
                                            const Exec& exec) {
  Result r;
  const LocalCommand* c = set_.find(id);
  if (!c || confidence < set_.min_confidence()) {
    r.clips = {"say_again"};
    return r;  // Rejected: the caller may try the LLM instead
  }
  r.command = c->id;
  const bool pending = !pending_.empty() && now_ms < pending_until_;

  if (c->control == "confirm") {
    if (!pending) {
      pending_.clear();
      r.clips = {"say_again"};  // nothing to confirm
      return r;
    }
    const LocalCommand* target = set_.find(pending_);
    pending_.clear();
    return target ? run(*target, now_ms, exec) : r;
  }
  if (c->control == "repeat") {
    pending_.clear();
    r.kind = Result::Kind::Executed;
    // Points scored since (a watch, the page) would make the old reply wrong.
    r.clips = last_clips_.empty() || last_score_ != score_now() ? SpokenReply::score(engine_) : last_clips_;
    return r;
  }
  if (c->control == "cancel") {
    pending_.clear();
    r.kind = Result::Kind::Cancelled;
    r.clips = {"cancelled"};
    return r;
  }
  pending_.clear();  // any other command drops a pending confirmation
  if (c->confirm) {
    pending_ = c->id;
    pending_until_ = now_ms + set_.confirm_ms();
    r.kind = Result::Kind::AskConfirm;
    r.clips = {"say_confirm"};
    return r;
  }
  return run(*c, now_ms, exec);
}

std::array<int, 3> CommandRouter::score_now() const {
  return {engine_.current_set(), engine_.score(Team::A), engine_.score(Team::B)};
}

CommandRouter::Result CommandRouter::run(const LocalCommand& c, uint64_t now_ms, const Exec& exec) {
  Result r;
  r.command = c.id;
  r.tool = c.tool;

  // Sides are where the teams are on the board now (after any swap): every
  // "left" / "right" value becomes the team there.
  JsonValue args;
  std::string why;
  if (json::parse_json(c.args_json, &args, &why) && args.is(JsonValue::Type::Object)) {
    for (JsonValue& v : args.items)
      if (v.is(JsonValue::Type::String) && is_side(v.text))
        v.text = beachref::to_string(v.text == "left" ? engine_.left_team() : engine_.right_team());
    r.args_json = object_text(args);
  } else {
    r.args_json = c.args_json;
  }

  const ToolResult t = exec(c.tool, r.args_json);
  r.tool_json = t.json;
  if (!t.ok) {
    r.kind = Result::Kind::Failed;
    r.clips = {t.json.find("no timeouts left") != std::string::npos ? "no_timeouts" : "not_possible"};
    return r;
  }
  r.kind = Result::Kind::Executed;
  r.clips = reply(c, t, now_ms);
  last_clips_ = r.clips;
  last_score_ = score_now();
  return r;
}

std::vector<std::string> CommandRouter::reply(const LocalCommand& c, const ToolResult& t,
                                              uint64_t now_ms) const {
  std::vector<std::string> out;
  if (c.tool == "change_brightness") {  // "brightness eighty five percent"
    out.push_back("brightness");
    append(&out, SpokenReply::number(t.brightness_percent));
    out.push_back("percent_plain");
    return out;
  }
  if (c.tool == "change_settings") {
    long n = 0;
    if (arg_int(c.args_json, "win_points", &n)) {
      out.push_back("playing_to");
      append(&out, SpokenReply::number(n));
    }
    if (arg_int(c.args_json, "side_switch_interval", &n)) {
      if (n > 0) {
        out.push_back("switch_every");
        append(&out, SpokenReply::number(n));
        out.push_back("points");
      } else {
        out.push_back("no_switches");
      }
    }
    if (arg_int(c.args_json, "side_switch_at", &n) && n > 0) {
      out.push_back("switch_at");
      append(&out, SpokenReply::number(n));
    }
    if (arg_int(c.args_json, "best_of_sets", &n)) {
      if (n > 1) {
        out.push_back("best_of");
        append(&out, SpokenReply::number(n));
      } else {
        out.push_back("one_set");
      }
    }
    if (arg_int(c.args_json, "players_per_team", &n)) {
      append(&out, SpokenReply::number(n));
      out.push_back("on");
      append(&out, SpokenReply::number(n));
    }
    const std::string first = side_word(c.args_json, "first_server_team");
    if (!first.empty()) {
      out.push_back(first);
      out.push_back("serves");
    }
    return out;
  }
  if (c.tool == "start_timeout") {
    out.push_back("team_timeout");
    const std::string side = side_word(c.args_json, "team");
    if (!side.empty()) out.push_back(side);
    long seconds = ToolDispatcher::kTimeoutSeconds;
    arg_int(c.args_json, "seconds", &seconds);
    append(&out, SpokenReply::number(seconds));
    out.push_back("seconds");
    return out;
  }
  if (c.tool == "end_timeout") return {"play_on"};
  if (c.tool == "start_timer") {  // "break, three minutes"
    long seconds = 0;
    arg_int(c.args_json, "seconds", &seconds);
    out.push_back("break_timer");
    append(&out, SpokenReply::duration(seconds));
    return out;
  }
  if (c.tool == "stop_timer") return {"timer_stopped"};
  if (c.tool == "pair_watch") return {"pairing_open"};
  if (c.tool == "show_address") return {"address_shown"};
  if (c.tool == "set_commentary") {
    const std::string level = c.args_json.find("silent") != std::string::npos      ? "quiet_mode"
                              : c.args_json.find("trash_talk") != std::string::npos ? "trash_talk_on"
                                                                                    : "talk_more";
    return {level};
  }
  if (c.tool == "next_game") return SpokenReply::tournament(t.json, "pairing");
  if (c.tool == "tournament_status") return SpokenReply::tournament(t.json, c.say);
  if (c.tool == "query_status") {
    if (c.say == "server") return SpokenReply::server(engine_);
    if (c.say == "sets") return SpokenReply::sets(engine_);
    if (c.say == "time") return SpokenReply::match_time(engine_, now_ms);
    if (c.say == "timer") {
      const uint32_t left = dispatcher_.break_seconds_left(now_ms);
      if (left == 0) return {"no_timer"};
      out.push_back("break_timer");
      append(&out, SpokenReply::duration(static_cast<long>(left)));
      return out;
    }
    return SpokenReply::score(engine_);
  }
  if (c.tool == "add_point") {
    if (engine_.milestones().ace) out.push_back("ace");
    append(&out, SpokenReply::score(engine_));
    // Set over (match not): the players choose who serves the next set.
    if (engine_.milestones().set_won && !engine_.milestones().match_won) out.push_back("who_serves_first");
  } else if (c.tool == "undo_last_point") {
    out.push_back("undo");
    append(&out, SpokenReply::score(engine_));
  } else if (c.tool == "reset_match" || c.tool == "start_match") {
    out.push_back("new_match");
    append(&out, SpokenReply::score(engine_));
    out.push_back("who_serves_first");  // answered with "left serves" / "right serves"
  } else if (c.tool == "swap_sides" || c.tool == "set_sides") {
    out = {"sides_switched"};
  } else if (c.tool == "show_climate") {
    out = SpokenReply::climate(dispatcher_.climate());
  } else {
    out = SpokenReply::score(engine_);
  }
  return out;
}

}  // namespace beachref::voice
