// SPDX-License-Identifier: MIT
#include "match_engine/player_registry.hpp"

#include <algorithm>
#include <initializer_list>
#include <limits>

#include "match_engine/json_reader.hpp"
#include "match_engine/json_writer.hpp"
#include "match_engine/match_engine.hpp"

namespace beachref {
namespace {

constexpr uint64_t kU32Max = std::numeric_limits<uint32_t>::max();

char ascii_lower(char c) { return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c; }

bool same_name(const std::string& x, const std::string& y) {
  if (x.size() != y.size()) return false;
  for (std::size_t i = 0; i < x.size(); ++i)
    if (ascii_lower(x[i]) != ascii_lower(y[i])) return false;
  return true;
}

bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

}  // namespace

std::string PlayerRegistry::normalize_name(const std::string& name) {
  std::size_t b = 0, e = name.size();
  while (b < e && is_space(name[b])) ++b;
  while (e > b && is_space(name[e - 1])) --e;
  return name.substr(b, e - b);
}

bool PlayerRegistry::is_valid_name(const std::string& n) {
  if (n.empty() || n.size() > kMaxNameLength) return false;
  return std::none_of(n.begin(), n.end(),
                      [](char c) { return static_cast<unsigned char>(c) < 0x20; });
}

Player* PlayerRegistry::find_mutable(const std::string& normalized) {
  for (Player& p : players_)
    if (same_name(p.name, normalized)) return &p;
  return nullptr;
}

const Player* PlayerRegistry::find(const std::string& name) const {
  return const_cast<PlayerRegistry*>(this)->find_mutable(normalize_name(name));
}

const Player* PlayerRegistry::get(uint32_t id) const {
  for (const Player& p : players_)
    if (p.id == id) return &p;
  return nullptr;
}

Status PlayerRegistry::add(const std::string& name, uint32_t* id) {
  const std::string n = normalize_name(name);
  if (!is_valid_name(n)) return Status::InvalidArgument;
  if (const Player* existing = find_mutable(n)) {
    if (id) *id = existing->id;
    return Status::Ok;
  }
  if (players_.size() >= kMaxPlayers) return Status::CapacityExceeded;
  Player p;
  p.id = next_id_++;
  p.name = n;
  players_.push_back(p);
  if (id) *id = p.id;
  return Status::Ok;
}

Status PlayerRegistry::rename(uint32_t id, const std::string& new_name) {
  const std::string n = normalize_name(new_name);
  if (!is_valid_name(n)) return Status::InvalidArgument;
  Player* target = nullptr;
  for (Player& p : players_)
    if (p.id == id) target = &p;
  if (!target) return Status::NotFound;
  const Player* clash = find_mutable(n);
  if (clash && clash != target) return Status::InvalidArgument;
  target->name = n;  // also allows a pure case change ("kirill" -> "Kirill")
  return Status::Ok;
}

Status PlayerRegistry::remove(uint32_t id) {
  const auto it = std::find_if(players_.begin(), players_.end(),
                               [id](const Player& p) { return p.id == id; });
  if (it == players_.end()) return Status::NotFound;
  players_.erase(it);
  return Status::Ok;
}

void PlayerRegistry::clear() {
  players_.clear();
  // next_id_ keeps counting so ids are never reused.
}

Status PlayerRegistry::record_match(const MatchEngine& match, uint64_t now_ms) {
  Status result = Status::Ok;
  std::vector<uint32_t> counted;  // a name listed twice counts once
  for (Team t : {Team::A, Team::B}) {
    const bool won = match.is_match_over() && match.match_winner() == t;
    for (const std::string& raw : match.config().team(t).players) {
      uint32_t id = 0;
      const Status s = add(raw, &id);
      if (s != Status::Ok) {
        result = s;
        continue;
      }
      if (std::find(counted.begin(), counted.end(), id) != counted.end()) continue;
      counted.push_back(id);
      Player* p = find_mutable(normalize_name(raw));
      ++p->matches_played;
      if (won) ++p->matches_won;
      p->last_played_ms = now_ms;
    }
  }
  return result;
}

void PlayerRegistry::unrecord_match(const MatchEngine& match, Team winner) {
  std::vector<uint32_t> counted;  // as in record_match: a name listed twice counts once
  for (Team t : {Team::A, Team::B}) {
    for (const std::string& raw : match.config().team(t).players) {
      Player* p = find_mutable(normalize_name(raw));
      if (!p || std::find(counted.begin(), counted.end(), p->id) != counted.end()) continue;
      counted.push_back(p->id);
      if (p->matches_played > 0) --p->matches_played;
      if (t == winner && p->matches_won > 0) --p->matches_won;
    }
  }
}

std::string PlayerRegistry::to_json() const {
  json::JsonWriter w;
  w.begin_object();
  w.kv("version", kFormatVersion);
  w.kv("next_id", static_cast<uint64_t>(next_id_));
  w.key("players").begin_array();
  for (const Player& p : players_) {
    w.begin_object();
    w.kv("id", static_cast<uint64_t>(p.id));
    w.kv("name", p.name);
    w.kv("matches_played", static_cast<uint64_t>(p.matches_played));
    w.kv("matches_won", static_cast<uint64_t>(p.matches_won));
    w.kv("last_played_ms", p.last_played_ms);
    w.end_object();
  }
  w.end_array();
  w.end_object();
  return std::move(w).str();
}

Status PlayerRegistry::from_json(const std::string& text, std::string* error) {
  auto fail = [error](const std::string& msg) {
    if (error) *error = msg;
    return Status::InvalidArgument;
  };
  using json::JsonValue;

  JsonValue root;
  std::string perr;
  if (!json::parse_json(text, &root, &perr)) return fail("malformed JSON: " + perr);
  if (!root.is(JsonValue::Type::Object)) return fail("root must be an object");

  uint64_t version = 0;
  const JsonValue* v = root.get("version");
  if (!v || !v->as_u64(&version) || version != static_cast<uint64_t>(kFormatVersion))
    return fail("unsupported or missing version");

  const JsonValue* list = root.get("players");
  if (!list || !list->is(JsonValue::Type::Array)) return fail("'players' must be an array");
  if (list->items.size() > kMaxPlayers) return fail("too many players");

  PlayerRegistry loaded;
  uint64_t max_id = 0;
  for (const JsonValue& item : list->items) {
    if (!item.is(JsonValue::Type::Object)) return fail("player entry must be an object");
    Player p;

    uint64_t id = 0;
    const JsonValue* jid = item.get("id");
    if (!jid || !jid->as_u64(&id) || id == 0 || id > kU32Max) return fail("bad player id");
    if (loaded.get(static_cast<uint32_t>(id))) return fail("duplicate player id");
    p.id = static_cast<uint32_t>(id);

    const JsonValue* jname = item.get("name");
    if (!jname || !jname->is(JsonValue::Type::String)) return fail("player name missing");
    p.name = normalize_name(jname->text);
    if (!is_valid_name(p.name)) return fail("invalid player name");
    if (loaded.find_mutable(p.name)) return fail("duplicate player name");

    // Optional counters: absent means 0 (forward/backward compatible).
    auto opt_u32 = [&item](const char* key, uint32_t* out) {
      const JsonValue* x = item.get(key);
      if (!x) return true;
      uint64_t n = 0;
      if (!x->as_u64(&n) || n > kU32Max) return false;
      *out = static_cast<uint32_t>(n);
      return true;
    };
    if (!opt_u32("matches_played", &p.matches_played) ||
        !opt_u32("matches_won", &p.matches_won))
      return fail("bad player counter");
    if (const JsonValue* x = item.get("last_played_ms")) {
      if (!x->as_u64(&p.last_played_ms)) return fail("bad last_played_ms");
    }

    max_id = std::max(max_id, id);
    loaded.players_.push_back(std::move(p));
  }

  uint64_t next_id = max_id + 1;
  if (const JsonValue* n = root.get("next_id")) {
    uint64_t stored = 0;
    if (!n->as_u64(&stored) || stored > kU32Max) return fail("bad next_id");
    next_id = std::max(next_id, stored);
  }
  if (next_id > kU32Max) return fail("id space exhausted");
  loaded.next_id_ = static_cast<uint32_t>(next_id);

  *this = std::move(loaded);
  return Status::Ok;
}

}  // namespace beachref
