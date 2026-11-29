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
      if (!control->is(JsonValue::Type::String) || (control->text != "confirm" && control->text != "cancel"))
        return fail(error, c.id + ": \"control\" must be \"confirm\" or \"cancel\"");
      if (tool) return fail(error, c.id + ": a control command has no tool");
      c.control = control->text;
      (c.control == "confirm" ? has_confirm : has_cancel) = true;
    } else {
      if (!tool || !tool->is(JsonValue::Type::String)) return fail(error, c.id + ": \"tool\" missing");
      const auto& names = ToolDispatcher::tool_names();
      if (std::find(names.begin(), names.end(), tool->text) == names.end())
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

std::vector<std::string> SpokenReply::vocabulary(long max_number) {
  std::set<std::string> ids{"all",       "ace",        "set_point",  "match_point", "switch_sides",
                            "timeout",   "set_over",   "match_over", "undo",        "sides_switched",
                            "new_match", "say_confirm", "cancelled", "say_again",   "not_possible",
                            "inside_box", "degrees",   "percent",    "no_sensor"};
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
    return target ? run(*target, exec) : r;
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
  return run(*c, exec);
}

CommandRouter::Result CommandRouter::run(const LocalCommand& c, const Exec& exec) {
  Result r;
  r.command = c.id;
  r.tool = c.tool;

  // Sides are where the teams are on the board now (after any swap).
  r.args_json = c.args_json;
  const std::string left = std::string("\"team\":\"") + beachref::to_string(engine_.left_team()) + "\"";
  const std::string right = std::string("\"team\":\"") + beachref::to_string(other(engine_.left_team())) + "\"";
  for (const auto& [from, to] : {std::pair<std::string, std::string>{"\"team\":\"left\"", left},
                                 std::pair<std::string, std::string>{"\"team\":\"right\"", right}}) {
    const std::size_t at = r.args_json.find(from);
    if (at != std::string::npos) r.args_json.replace(at, from.size(), to);
  }

  const ToolResult t = exec(c.tool, r.args_json);
  r.tool_json = t.json;
  if (!t.ok) {
    r.kind = Result::Kind::Failed;
    r.clips = {"not_possible"};
    return r;
  }
  r.kind = Result::Kind::Executed;
  if (c.tool == "add_point") {
    if (engine_.milestones().ace) r.clips.push_back("ace");
    const auto s = SpokenReply::score(engine_);
    r.clips.insert(r.clips.end(), s.begin(), s.end());
  } else if (c.tool == "undo_last_point") {
    r.clips.push_back("undo");
    const auto s = SpokenReply::score(engine_);
    r.clips.insert(r.clips.end(), s.begin(), s.end());
  } else if (c.tool == "reset_match" || c.tool == "start_match") {
    r.clips.push_back("new_match");
    const auto s = SpokenReply::score(engine_);
    r.clips.insert(r.clips.end(), s.begin(), s.end());
  } else if (c.tool == "swap_sides" || c.tool == "set_sides") {
    r.clips = {"sides_switched"};
  } else if (c.tool == "show_climate") {
    r.clips = SpokenReply::climate(dispatcher_.climate());
  } else {
    r.clips = SpokenReply::score(engine_);  // query_status and anything else
  }
  return r;
}

}  // namespace beachref::voice
