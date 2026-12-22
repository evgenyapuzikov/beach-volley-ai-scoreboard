// SPDX-License-Identifier: MIT
#include "voice_core/referee.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>

#include "match_engine/json_writer.hpp"
#include "voice_core/pcm.hpp"

namespace beachref::voice {

using json::JsonValue;
using json::JsonWriter;

// ---- Helpers ------------------------------------------------------------------------------

namespace {

constexpr char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

void append_escaped(std::string* out, const std::string& s) {
  out->push_back('"');
  for (char ch : s) {
    const auto c = static_cast<unsigned char>(ch);
    switch (c) {
      case '"': *out += "\\\""; break;
      case '\\': *out += "\\\\"; break;
      case '\n': *out += "\\n"; break;
      case '\r': *out += "\\r"; break;
      case '\t': *out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(c));
          *out += buf;
        } else {
          out->push_back(ch);
        }
    }
  }
  out->push_back('"');
}

void write_value(std::string* out, const JsonValue& v) {
  switch (v.type) {
    case JsonValue::Type::Null: *out += "null"; break;
    case JsonValue::Type::Bool: *out += v.boolean ? "true" : "false"; break;
    case JsonValue::Type::Number: *out += v.text; break;
    case JsonValue::Type::String: append_escaped(out, v.text); break;
    case JsonValue::Type::Array:
      out->push_back('[');
      for (std::size_t i = 0; i < v.items.size(); ++i) {
        if (i) out->push_back(',');
        write_value(out, v.items[i]);
      }
      out->push_back(']');
      break;
    case JsonValue::Type::Object:
      out->push_back('{');
      for (std::size_t i = 0; i < v.items.size(); ++i) {
        if (i) out->push_back(',');
        append_escaped(out, v.keys[i]);
        out->push_back(':');
        write_value(out, v.items[i]);
      }
      out->push_back('}');
      break;
  }
}

std::vector<std::string> split_list(const std::string& s) {
  std::vector<std::string> out;
  std::string cur;
  for (char c : s + ",") {
    if (c == ',') {
      while (!cur.empty() && cur.back() == ' ') cur.pop_back();
      if (!cur.empty()) out.push_back(cur);
      cur.clear();
    } else if (!(c == ' ' && cur.empty())) {
      cur.push_back(c);
    }
  }
  return out;
}

void replace_all(std::string* s, const std::string& from, const std::string& to) {
  for (std::size_t at = s->find(from); at != std::string::npos; at = s->find(from, at + to.size()))
    s->replace(at, from.size(), to);
}

std::string trim(const std::string& s) {
  std::size_t b = 0, e = s.size();
  while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
  while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
  return s.substr(b, e - b);
}

const JsonValue* path(const JsonValue& root, std::initializer_list<const char*> keys) {
  const JsonValue* v = &root;
  for (const char* k : keys) {
    if (!v->is(JsonValue::Type::Object)) return nullptr;
    v = v->get(k);
    if (!v) return nullptr;
  }
  return v;
}

std::string announcement_of(const std::string& tool_json) {
  JsonValue v;
  std::string err;
  if (!json::parse_json(tool_json, &v, &err)) return "";
  const JsonValue* a = path(v, {"announcement"});
  return a && a->is(JsonValue::Type::String) ? a->text : "";
}

/// The text of an API error answer (never contains the key: it goes in a header).
std::string api_error(const HttpReply& r) {
  JsonValue v;
  std::string err;
  std::string msg;
  if (json::parse_json(r.body, &v, &err)) {
    const JsonValue* m = path(v, {"error", "message"});
    if (m && m->is(JsonValue::Type::String)) msg = m->text;
  }
  if (msg.size() > 120) msg = msg.substr(0, 120) + "...";
  return "HTTP " + std::to_string(r.status) + (msg.empty() ? "" : ": " + msg);
}

void move_to_front(std::vector<std::string>* list, const std::string& item) {
  auto it = std::find(list->begin(), list->end(), item);
  if (it != list->end() && it != list->begin()) {
    list->erase(it);
    list->insert(list->begin(), item);
  }
}

// ---- Score guard scanning -----------------------------------------------------------

bool word_char(char c) { return std::isalnum(static_cast<unsigned char>(c)) || c == '_'; }
bool space(char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; }

/// A run of 1..3 digits at `at` that ends at a word boundary: its value and
/// end, or false.
bool number_at(const std::string& s, std::size_t at, int* value, std::size_t* end) {
  std::size_t e = at;
  while (e < s.size() && std::isdigit(static_cast<unsigned char>(s[e]))) ++e;
  if (e == at || e - at > 3) return false;
  if (e < s.size() && word_char(s[e])) return false;
  *value = std::atoi(s.substr(at, e - at).c_str());
  *end = e;
  return true;
}

bool starts_with_ci(const std::string& s, std::size_t at, const std::string& word) {
  if (at + word.size() > s.size()) return false;
  for (std::size_t i = 0; i < word.size(); ++i)
    if (std::tolower(static_cast<unsigned char>(s[at + i])) != std::tolower(static_cast<unsigned char>(word[i])))
      return false;
  return true;
}

/// `s` from `at` is optional spaces then one of `words` as a whole word.
bool word_follows(const std::string& s, std::size_t at, bool need_space, std::initializer_list<const char*> words) {
  std::size_t p = at;
  while (p < s.size() && space(s[p])) ++p;
  if (need_space && p == at) return false;
  for (const char* w : words) {
    const std::string word(w);
    if (starts_with_ci(s, p, word) && (p + word.size() == s.size() || !word_char(s[p + word.size()]))) return true;
  }
  return false;
}

struct Span {
  std::size_t begin, end;  // the whole match
  std::size_t num_begin;   // team matches: where the number starts
  int x, y;                // pair: both numbers; team: x = the number
  int team;                // -1 pair, 0 team A, 1 team B
};

/// A score separator at `at`: "-", ":", the dashes and minus sign LLMs write,
/// or "to". Its length, 0 = none.
std::size_t separator_at(const std::string& s, std::size_t at) {
  if (at >= s.size()) return 0;
  if (s[at] == '-' || s[at] == ':') return 1;
  for (const char* dash : {"\xE2\x80\x93", "\xE2\x80\x94", "\xE2\x88\x92"})  // en, em, minus
    if (s.compare(at, 3, dash) == 0) return 3;
  return starts_with_ci(s, at, "to") ? 2 : 0;
}

/// After a number that ends at `at`: a separator and another number (its
/// value and position; `*sep` = the separator's position).
bool second_number(const std::string& s, std::size_t at, std::size_t* sep, std::size_t* begin, std::size_t* end,
                   int* value) {
  while (at < s.size() && space(s[at])) ++at;
  const std::size_t len = separator_at(s, at);
  if (len == 0) return false;
  *sep = at;
  at += len;
  while (at < s.size() && space(s[at])) ++at;
  *begin = at;
  return at < s.size() && number_at(s, at, value, end);
}

/// The word that ends just before `at` (spaces skipped) is `word`.
bool word_before(const std::string& s, std::size_t at, const std::string& word) {
  std::size_t p = at;
  while (p > 0 && space(s[p - 1])) --p;
  if (p == at || p < word.size()) return false;
  const std::size_t from = p - word.size();
  return starts_with_ci(s, from, word) && (from == 0 || !word_char(s[from - 1]));
}

/// "12 all", "12-all" (a tie), not "all the time".
bool tie_follows(const std::string& s, std::size_t at, std::size_t* end) {
  std::size_t p = at;
  while (p < s.size() && space(s[p])) ++p;
  if (p < s.size() && s[p] == '-') ++p;
  if (p == at || !starts_with_ci(s, p, "all")) return false;
  p += 3;
  *end = p;
  if (p < s.size() && word_char(s[p])) return false;
  std::size_t next = p;
  while (next < s.size() && space(s[next])) ++next;
  return next == s.size() || !word_char(s[next]) || word_follows(s, p, true, {"and", "now", "in", "at", "with", "so"});
}

/// "12-10", "12 – 10", "12:10", "12 to 10", "12 all" (not clock times, not
/// "3-0 run", not the number of a team or a set: "Team 1: 12", "Set 2: 12-10").
std::vector<Span> score_pairs(const std::string& s, const BoardSnapshot& b) {
  std::vector<Span> out;
  std::size_t i = 0;
  while (i < s.size()) {
    if (!std::isdigit(static_cast<unsigned char>(s[i])) || (i > 0 && word_char(s[i - 1]))) {
      ++i;
      continue;
    }
    int x = 0, y = 0;
    std::size_t e = 0;
    if (!number_at(s, i, &x, &e)) {
      while (i < s.size() && word_char(s[i])) ++i;  // skip the rest of this word
      continue;
    }
    bool of_team = false;  // the number is the end of a team name
    for (const std::string* name : {&b.team_a, &b.team_b})
      of_team = of_team || (name->size() > e - i && name->size() <= e && starts_with_ci(s, e - name->size(), *name));
    const bool of_set = word_before(s, i, "set");
    std::size_t e2 = 0, sep = 0, right = 0;
    if (tie_follows(s, e, &e2)) {
      if (!of_team && !of_set) out.push_back(Span{i, e2, 0, x, x, -1});
      i = e2;
      continue;
    }
    std::size_t sep3 = 0, right3 = 0, e3 = 0;
    int z = 0;
    if (!second_number(s, e, &sep, &right, &e2, &y) || of_team ||
        (of_set && second_number(s, e2, &sep3, &right3, &e3, &z))) {
      i = e;
      continue;
    }
    bool ignore = false;
    if (s[sep] == ':' && ((e2 - right == 2 && s[right] == '0') || word_follows(s, e2, false, {"am", "pm"}) ||
                          (e2 - right == 2 &&
                           word_follows(s, e2, true, {"left", "remaining", "minutes", "played", "break"}))))
      ignore = true;
    if (y == 0 && word_follows(s, e2, true, {"run", "streak"})) ignore = true;
    if (!ignore) out.push_back(Span{i, e2, 0, x, y, -1});
    i = e2;
  }
  return out;
}

/// The sentence around `at` talks about sets.
bool about_sets(const std::string& s, std::size_t at) {
  const std::size_t dot = at == 0 ? std::string::npos : s.find_last_of(".!?", at - 1);
  const std::size_t from = dot == std::string::npos ? 0 : dot + 1;
  const std::size_t to = std::min(s.find_first_of(".!?", at), s.size());
  for (std::size_t p = from; p < to; ++p)
    if ((p == 0 || !word_char(s[p - 1])) && word_follows(s, p, false, {"set", "sets"})) return true;
  return false;
}

/// "<team> 12", "<team>, 12", "<team> have 12" (case-insensitive name). Not
/// the first number of a pair ("Sharks, 21-18": score_pairs) and not a count
/// of something else ("Sharks have 1 timeout", "Sharks 3 in a row").
std::vector<Span> team_numbers(const std::string& s, const std::string& name, int team) {
  std::vector<Span> out;
  if (name.empty()) return out;
  auto word = [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; };
  for (std::size_t at = 0; at + name.size() <= s.size(); ++at) {
    if (!starts_with_ci(s, at, name)) continue;
    const std::size_t after = at + name.size();
    // The whole name, not part of a word: "Red" is not in "scored 3".
    if ((at > 0 && word(s[at - 1])) || (after < s.size() && word(s[after]))) continue;
    std::size_t p = after;
    while (p < s.size() && space(s[p])) ++p;
    // With a joining word or mark: "Sharks, 12", "Sharks have 12".
    std::size_t q = std::string::npos;
    for (const char* tok : {",", ":", "on", "have", "has"}) {
      const std::string t(tok);
      if (starts_with_ci(s, p, t)) {
        std::size_t r = p + t.size();
        const std::size_t r0 = r;
        while (r < s.size() && space(s[r])) ++r;
        if (r > r0 && r < s.size() && std::isdigit(static_cast<unsigned char>(s[r]))) {
          q = r;
          break;
        }
      }
    }
    // Or just spaces: "Sharks 12".
    if (q == std::string::npos && p > after && p < s.size() && std::isdigit(static_cast<unsigned char>(s[p]))) q = p;
    int n = 0;
    std::size_t e = 0;
    if (q == std::string::npos || !number_at(s, q, &n, &e)) continue;
    std::size_t sep = 0, right = 0, e2 = 0;
    int y = 0;
    if (second_number(s, e, &sep, &right, &e2, &y)) continue;
    std::size_t after_points = e;  // "3 points in a row"
    while (after_points < s.size() && space(s[after_points])) ++after_points;
    if (word_follows(s, e, true, {"points"})) after_points += 6;
    else after_points = e;
    if (word_follows(s, e, true, {"timeout", "timeouts", "second", "seconds", "minute", "minutes", "ace", "aces",
                                  "block", "blocks", "players"}) ||
        word_follows(s, after_points, true, {"in a row", "straight"}))
      continue;
    out.push_back(Span{at, e, q, n, 0, team});
  }
  return out;
}

}  // namespace

std::string base64_encode(const uint8_t* data, std::size_t size) {
  std::string out;
  out.reserve((size + 2) / 3 * 4);
  for (std::size_t i = 0; i < size; i += 3) {
    const uint32_t b0 = data[i];
    const uint32_t b1 = i + 1 < size ? data[i + 1] : 0u;
    const uint32_t b2 = i + 2 < size ? data[i + 2] : 0u;
    const uint32_t n = (b0 << 16) | (b1 << 8) | b2;
    out.push_back(kB64[(n >> 18) & 63]);
    out.push_back(kB64[(n >> 12) & 63]);
    out.push_back(i + 1 < size ? kB64[(n >> 6) & 63] : '=');
    out.push_back(i + 2 < size ? kB64[n & 63] : '=');
  }
  return out;
}

bool base64_decode(const std::string& in, std::string* out) {
  out->clear();
  out->reserve(in.size() / 4 * 3);
  uint32_t acc = 0;
  int bits = 0;
  for (char c : in) {
    int v;
    if (c >= 'A' && c <= 'Z') v = c - 'A';
    else if (c >= 'a' && c <= 'z') v = c - 'a' + 26;
    else if (c >= '0' && c <= '9') v = c - '0' + 52;
    else if (c == '+' || c == '-') v = 62;
    else if (c == '/' || c == '_') v = 63;
    else if (c == '=' || space(c)) continue;
    else return false;
    acc = (acc << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out->push_back(static_cast<char>((acc >> bits) & 0xFF));
    }
  }
  return true;
}

std::string to_json_text(const JsonValue& v) {
  std::string out;
  write_value(&out, v);
  return out;
}

// ---- Board snapshot --------------------------------------------------------------------

BoardSnapshot BoardSnapshot::of(const MatchEngine& engine) {
  BoardSnapshot b;
  b.status_json = engine.status_json();
  b.team_a = engine.config().team_a.name;
  b.team_b = engine.config().team_b.name;
  b.score_a = engine.score(Team::A);
  b.score_b = engine.score(Team::B);
  b.sets_a = engine.sets_won(Team::A);
  b.sets_b = engine.sets_won(Team::B);
  for (const SetRecord& s : engine.state().sets)
    if (s.finished) b.finished_sets.emplace_back(s.score[0], s.score[1]);
  return b;
}

// ---- Score guard ----------------------------------------------------------------------

std::vector<std::string> Referee::score_violations(const std::string& text, const BoardSnapshot& b) {
  std::vector<std::pair<int, int>> allowed{{b.score_a, b.score_b}, {b.sets_a, b.sets_b}};
  for (const auto& s : b.finished_sets) allowed.push_back(s);
  auto ok_pair = [&](int x, int y) {
    for (const auto& p : allowed)
      if ((p.first == x && p.second == y) || (p.first == y && p.second == x)) return true;
    return false;
  };
  std::vector<std::string> bad;
  for (const Span& m : score_pairs(text, b))
    if (!ok_pair(m.x, m.y)) bad.push_back(text.substr(m.begin, m.end - m.begin));
  for (const Span& m : team_numbers(text, b.team_a, 0))
    if (m.x != b.score_a && !(m.x == b.sets_a && about_sets(text, m.num_begin))) bad.push_back(text.substr(m.begin, m.end - m.begin));
  for (const Span& m : team_numbers(text, b.team_b, 1))
    if (m.x != b.score_b && !(m.x == b.sets_b && about_sets(text, m.num_begin))) bad.push_back(text.substr(m.begin, m.end - m.begin));
  return bad;
}

std::string Referee::scrub_scores(const std::string& text, const BoardSnapshot& b) {
  // Replace from the back so earlier offsets stay valid; team numbers first
  // (only the number goes), pairs whole.
  std::vector<std::pair<std::size_t, std::size_t>> cuts;  // [begin, end) -> "<score>"
  for (const Span& m : score_pairs(text, b)) cuts.emplace_back(m.begin, m.end);
  for (int t = 0; t < 2; ++t)
    for (const Span& m : team_numbers(text, t == 0 ? b.team_a : b.team_b, t)) {
      bool inside = false;
      for (const auto& c : cuts) inside = inside || (m.num_begin >= c.first && m.num_begin < c.second);
      if (!inside) cuts.emplace_back(m.num_begin, m.end);
    }
  std::sort(cuts.begin(), cuts.end());
  std::string out = text;
  std::size_t last_begin = std::string::npos;
  for (auto it = cuts.rbegin(); it != cuts.rend(); ++it) {
    if (last_begin != std::string::npos && it->second > last_begin) continue;  // overlapping
    out.replace(it->first, it->second - it->first, "<score>");
    last_begin = it->first;
  }
  return out;
}

// ---- Configuration ---------------------------------------------------------------------

bool Referee::configure(const RefereeConfig& config, std::string* error) {
  std::string ignored;
  if (!error) error = &ignored;
  cfg_ = config;
  models_ = split_list(config.models.empty() ? kDefaultModels : config.models);
  tts_models_ = split_list(config.tts_models.empty() ? kDefaultTtsModels : config.tts_models);
  tools_decl_.clear();
  JsonValue root;
  if (!json::parse_json(config.tools_json, &root, error)) return false;
  const JsonValue* tools = path(root, {"tools"});
  if (!tools || !tools->is(JsonValue::Type::Array) || tools->items.empty()) {
    *error = "tools.json: no tools";
    return false;
  }
  std::string decl = "[{\"functionDeclarations\":[";
  for (std::size_t i = 0; i < tools->items.size(); ++i) {
    const JsonValue& t = tools->items[i];
    const JsonValue* name = path(t, {"name"});
    const JsonValue* desc = path(t, {"description"});
    const JsonValue* params = path(t, {"parameters"});
    if (!name || !desc || !params) {
      *error = "tools.json: tool " + std::to_string(i) + " needs name, description, parameters";
      return false;
    }
    if (i) decl += ',';
    decl += "{\"name\":";
    append_escaped(&decl, name->text);
    decl += ",\"description\":";
    append_escaped(&decl, desc->text);
    decl += ",\"parametersJsonSchema\":" + to_json_text(*params) + "}";
  }
  tools_decl_ = decl + "]}]";
  std::string().swap(cfg_.tools_json);  // ~12 KB, not needed once tools_decl_ is built
  return true;
}

// ---- One turn -------------------------------------------------------------------------

bool Referee::generate(std::vector<std::string>* models, const std::string& body, const HttpPost& http,
                       JsonValue* resp, std::string* model, std::string* error) const {
  const std::vector<std::pair<std::string, std::string>> headers{{"Content-Type", "application/json"},
                                                                  {"x-goog-api-key", cfg_.api_key}};
  std::string problems;
  for (const std::string& m : *models) {
    for (int attempt = 1; attempt <= 2; ++attempt) {
      HttpReply r;
      const bool answered = http(kApiBase + m + ":generateContent", headers, body, &r);
      if (answered && r.status == 200) {
        std::string err;
        if (!json::parse_json(r.body, resp, &err)) {
          problems += m + ": bad JSON; ";
          break;
        }
        *model = m;
        return true;
      }
      const bool busy = !answered || r.status >= 500;
      if (busy && attempt == 1) continue;  // overloaded or timed out: once more
      problems += m + ": " + (answered ? api_error(r) : std::string("no answer")) + "; ";
      break;
    }
  }
  *error = problems.empty() ? "no model" : problems.substr(0, problems.size() - 2);
  return false;
}

TurnResult Referee::turn(const std::vector<int16_t>& pcm16k, const std::string& text, const Snapshot& snapshot,
                         const Exec& exec, const HttpPost& http) {
  TurnResult result;
  if (!configured()) {
    result.error = "not configured";
    return result;
  }
  const BoardSnapshot board = snapshot();
  std::string sp = cfg_.system_prompt;
  replace_all(&sp, "{team_a}", board.team_a);
  replace_all(&sp, "{team_b}", board.team_b);
  replace_all(&sp, "{language}", cfg_.language);
  replace_all(&sp, "{persona_style}", cfg_.persona_style);

  std::string context = "Board status (authoritative, from the scoreboard engine):\n" + board.status_json;
  if (!memory_.empty()) {
    context += "\nYour previous replies (for context only, scores in them may be outdated): ";
    for (std::size_t i = 0; i < memory_.size(); ++i) context += (i ? " | " : "") + memory_[i];
  }
  context += text.empty() ? "\nThe player's spoken request is attached as audio." : "\nPlayer said: \"" + text + "\"";

  std::string user = "{\"role\":\"user\",\"parts\":[{\"text\":";
  append_escaped(&user, context);
  user += '}';
  if (!pcm16k.empty()) {
    const std::string wav = wav_file(pcm16k.data(), pcm16k.size(), 16000, 1);
    user += ",{\"inlineData\":{\"mimeType\":\"audio/wav\",\"data\":\"" +
            base64_encode(reinterpret_cast<const uint8_t*>(wav.data()), wav.size()) + "\"}}";
  }
  user += "]}";

  std::string head = "{\"systemInstruction\":{\"parts\":[{\"text\":";
  append_escaped(&head, sp);
  head += "}]},\"tools\":" + tools_decl_ + ",\"generationConfig\":{\"temperature\":0.4},\"contents\":[";
  std::vector<std::string> contents{user};

  // The conversation sticks to the model that answered first (tool-call
  // state does not carry across models).
  std::vector<std::string> models = models_;
  std::string reply_text;
  std::vector<std::pair<std::string, std::string>> calls;  // name, args JSON
  std::vector<std::string> call_ids;
  for (;;) {
    std::string body = head;
    for (std::size_t i = 0; i < contents.size(); ++i) body += (i ? "," : "") + contents[i];
    body += "]}";
    JsonValue resp;
    std::string model;
    if (!generate(&models, body, http, &resp, &model, &result.error)) {
      if (result.rounds == 0) return result;  // nothing happened: ok stays false
      // The tools ran but the follow-up failed: say what they did.
      reply_text = result.announcement;
      calls.clear();
      break;
    }
    if (result.model.empty()) {
      result.model = model;
      models = {model};
      move_to_front(&models_, model);
    }
    result.ok = true;
    reply_text.clear();
    calls.clear();
    call_ids.clear();
    const JsonValue* cands = path(resp, {"candidates"});
    const JsonValue* content =
        cands && cands->is(JsonValue::Type::Array) && !cands->items.empty() ? path(cands->items[0], {"content"}) : nullptr;
    if (!content || !content->is(JsonValue::Type::Object)) break;  // blocked or empty: no reply
    contents.push_back(to_json_text(*content));  // unchanged: keeps thought signatures
    const JsonValue* parts = path(*content, {"parts"});
    if (parts && parts->is(JsonValue::Type::Array)) {
      for (const JsonValue& p : parts->items) {
        if (const JsonValue* fc = path(p, {"functionCall"})) {
          const JsonValue* name = path(*fc, {"name"});
          const JsonValue* args = path(*fc, {"args"});
          const JsonValue* id = path(*fc, {"id"});
          if (!name) continue;
          calls.emplace_back(name->text, args ? to_json_text(*args) : "{}");
          call_ids.push_back(id && id->is(JsonValue::Type::String) ? id->text : "");
        } else if (const JsonValue* t = path(p, {"text"})) {
          const JsonValue* thought = path(p, {"thought"});
          if (!(thought && thought->boolean)) reply_text += t->text;
        }
      }
    }
    if (calls.empty() || result.rounds >= kMaxToolRounds) break;
    std::string answers = "{\"role\":\"user\",\"parts\":[";
    for (std::size_t i = 0; i < calls.size(); ++i) {
      const std::string out = exec(calls[i].first, calls[i].second);
      result.tools.push_back(calls[i].first);
      const std::string a = announcement_of(out);
      if (!a.empty()) result.announcement = a;
      if (i) answers += ',';
      answers += "{\"functionResponse\":{\"name\":";
      append_escaped(&answers, calls[i].first);
      if (!call_ids[i].empty()) {
        answers += ",\"id\":";
        append_escaped(&answers, call_ids[i]);
      }
      answers += ",\"response\":" + (out.empty() ? std::string("{}") : out) + "}}";
    }
    contents.push_back(answers + "]}");
    ++result.rounds;
  }
  if (!calls.empty()) reply_text = result.announcement;  // still asking for tools after the limit

  std::string final_text = trim(reply_text);
  const BoardSnapshot fresh = snapshot();
  if (!final_text.empty() && !score_violations(final_text, fresh).empty()) {
    final_text = !result.announcement.empty() ? result.announcement : announcement_of(exec("query_status", "{}"));
    result.guarded = true;
  }
  result.text = final_text;
  if (!final_text.empty()) {
    memory_.push_back(scrub_scores(final_text, fresh));
    if (memory_.size() > kMemoryTurns) memory_.erase(memory_.begin());
  }
  return result;
}

// ---- Speech -----------------------------------------------------------------------------

bool Referee::speak(const std::string& text, const HttpPost& http, std::vector<int16_t>* pcm16k, std::string* error) {
  std::string ignored;
  if (!error) error = &ignored;
  pcm16k->clear();
  std::string body = "{\"contents\":[{\"parts\":[{\"text\":";
  append_escaped(&body, text);
  body += "}]}],\"generationConfig\":{\"responseModalities\":[\"AUDIO\"],\"speechConfig\":{\"voiceConfig\":"
          "{\"prebuiltVoiceConfig\":{\"voiceName\":";
  append_escaped(&body, cfg_.voice);
  body += "}}}}}";
  const std::vector<std::pair<std::string, std::string>> headers{{"Content-Type", "application/json"},
                                                                  {"x-goog-api-key", cfg_.api_key}};
  std::string problems;
  for (const std::string& m : std::vector<std::string>(tts_models_)) {
    HttpReply r;
    if (!http(kApiBase + m + ":generateContent", headers, body, &r) || r.status != 200) {
      problems += m + ": " + (r.status ? api_error(r) : std::string("no answer")) + "; ";
      continue;
    }
    JsonValue resp;
    std::string err;
    if (!json::parse_json(r.body, &resp, &err)) {
      problems += m + ": bad JSON; ";
      continue;
    }
    const JsonValue* cands = path(resp, {"candidates"});
    const JsonValue* parts = cands && cands->is(JsonValue::Type::Array) && !cands->items.empty()
                                 ? path(cands->items[0], {"content", "parts"})
                                 : nullptr;
    std::string audio, mime;
    if (parts && parts->is(JsonValue::Type::Array)) {
      for (const JsonValue& p : parts->items) {
        const JsonValue* data = path(p, {"inlineData", "data"});
        const JsonValue* type = path(p, {"inlineData", "mimeType"});
        if (data && base64_decode(data->text, &audio) && !audio.empty()) {
          mime = type ? type->text : "";
          break;
        }
      }
    }
    if (audio.empty()) {
      problems += m + ": no audio; ";
      continue;
    }
    std::vector<int16_t> samples;
    uint32_t rate = 24000;
    if (audio.compare(0, 4, "RIFF") == 0) {
      if (!parse_wav(audio, &samples, &rate)) {
        problems += m + ": bad WAV; ";
        continue;
      }
    } else {  // raw little-endian PCM ("audio/L16;codec=pcm;rate=24000")
      const std::size_t at = mime.find("rate=");
      if (at != std::string::npos) rate = static_cast<uint32_t>(std::strtoul(mime.c_str() + at + 5, nullptr, 10));
      samples.resize(audio.size() / 2);
      for (std::size_t i = 0; i < samples.size(); ++i)
        samples[i] = static_cast<int16_t>(static_cast<uint16_t>(static_cast<uint8_t>(audio[2 * i])) |
                                          static_cast<uint16_t>(static_cast<uint8_t>(audio[2 * i + 1]) << 8));
    }
    if (rate == 0) rate = 24000;
    *pcm16k = rate == 16000 ? std::move(samples) : resample(samples.data(), samples.size(), rate, 16000);
    move_to_front(&tts_models_, m);
    return true;
  }
  *error = problems.empty() ? "no TTS model" : problems.substr(0, problems.size() - 2);
  return false;
}

}  // namespace beachref::voice
