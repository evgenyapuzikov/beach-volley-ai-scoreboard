// SPDX-License-Identifier: MIT
#include "tournament/tournament.hpp"

#include <algorithm>
#include <cerrno>
#include <climits>
#include <cstdlib>

#include "match_engine/json_reader.hpp"
#include "match_engine/json_writer.hpp"

namespace beachref::tournament {

using json::JsonValue;
using json::JsonWriter;

namespace {

struct Slot {
  int a1, a2, b1, b2, sits;
};

// "Tunis": the players' spreadsheet order. Each player sits out three times
// (5, 4, 3, 2, 1, three times); every pair meets every other pair once.
constexpr Slot kTunis[15] = {
    {1, 2, 3, 4, 5}, {1, 3, 2, 5, 4}, {1, 5, 2, 4, 3}, {1, 4, 3, 5, 2}, {2, 3, 4, 5, 1},
    {1, 3, 2, 4, 5}, {1, 2, 3, 5, 4}, {1, 4, 2, 5, 3}, {1, 5, 3, 4, 2}, {2, 4, 3, 5, 1},
    {1, 4, 2, 3, 5}, {1, 5, 2, 3, 4}, {1, 2, 4, 5, 3}, {1, 3, 4, 5, 2}, {2, 5, 3, 4, 1},
};
// Four players: one round = the three ways to split them into two pairs.
constexpr Slot kRound[3] = {{1, 2, 3, 4, 0}, {1, 3, 2, 4, 0}, {1, 4, 2, 3, 0}};

bool in_pair(const std::array<int, 2>& p, int player) { return p[0] == player || p[1] == player; }

bool plays(const Game& g, int player) { return in_pair(g.pairs[0], player) || in_pair(g.pairs[1], player); }

int int_of(const JsonValue* v, int fallback) {
  if (!v || !v->is(JsonValue::Type::Number) || v->text.empty()) return fallback;
  errno = 0;
  char* end = nullptr;
  const long n = std::strtol(v->text.c_str(), &end, 10);
  if (errno == ERANGE || end != v->text.c_str() + v->text.size() || n < INT_MIN || n > INT_MAX) return fallback;
  return static_cast<int>(n);
}

bool valid_name(const std::string& n) {
  if (n.empty() || n.size() > static_cast<std::size_t>(Tournament::kMaxNameLength)) return false;
  for (char c : n) {
    const bool ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == ' ' ||
                    c == '-' || c == '.';
    if (!ok) return false;
  }
  return n.find_first_not_of(' ') != std::string::npos;
}

void write_pair(JsonWriter& w, const char* key, const std::array<int, 2>& p) {
  w.key(key).begin_array().value(p[0]).value(p[1]).end_array();
}

}  // namespace

const char* Tournament::to_string(Phase p) {
  switch (p) {
    case Phase::None: return "none";
    case Phase::Waiting: return "waiting";
    case Phase::Playing: return "playing";
    case Phase::Finished: return "finished";
  }
  return "none";
}

const char* Tournament::to_string(Format f) { return f == Format::Tunis5 ? "tunis" : "rounds"; }

bool Tournament::start(const Settings& s, std::string* error) {
  auto fail = [error](const std::string& why) {
    if (error) *error = why;
    return false;
  };
  const std::size_t want = s.format == Format::Tunis5 ? 5u : 4u;
  if (s.names.size() != want)
    return fail(std::string(to_string(s.format)) + " needs " + std::to_string(want) + " players");
  for (const std::string& n : s.names)
    if (!valid_name(n)) return fail("names: 1.." + std::to_string(kMaxNameLength) + " Latin letters, digits, spaces");
  auto lower = [](std::string t) {
    for (char& c : t)
      if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return t;
  };
  for (std::size_t i = 0; i < s.names.size(); ++i)
    for (std::size_t j = i + 1; j < s.names.size(); ++j)
      if (lower(s.names[i]) == lower(s.names[j])) return fail("two players are called " + s.names[j]);
  if (s.win_points < 5 || s.win_points > 25) return fail("win_points must be 5..25");
  if (s.switch_at < 0 || s.switch_at >= s.win_points) return fail("switch_at must be 0 (none) or below win_points");
  if (s.format == Format::Rounds4 && (s.rounds < 1 || s.rounds > 10)) return fail("rounds must be 1..10");

  settings_ = s;
  games_.clear();
  auto add = [this](const Slot& sl) {
    Game g;
    g.number = static_cast<int>(games_.size()) + 1;
    g.pairs = {{{sl.a1, sl.a2}, {sl.b1, sl.b2}}};
    g.sits = sl.sits;
    games_.push_back(g);
  };
  if (s.format == Format::Tunis5) {
    for (const Slot& sl : kTunis) add(sl);
  } else {
    for (int r = 0; r < s.rounds; ++r)
      for (const Slot& sl : kRound) add(sl);
  }
  current_ = 1;
  last_finished_ = 0;
  phase_ = Phase::Waiting;
  return true;
}

void Tournament::end() {
  if (phase_ == Phase::None) return;
  phase_ = Phase::Finished;
  current_ = 0;
  last_finished_ = 0;
}

void Tournament::clear() { *this = Tournament{}; }

Game* Tournament::find(int number) {
  return number >= 1 && number <= static_cast<int>(games_.size()) ? &games_[static_cast<std::size_t>(number - 1)]
                                                                     : nullptr;
}

const Game* Tournament::find(int number) const { return const_cast<Tournament*>(this)->find(number); }

int Tournament::next_unplayed() const {
  for (const Game& g : games_)
    if (!g.played) return g.number;
  return 0;
}

int Tournament::played_count() const {
  return static_cast<int>(std::count_if(games_.begin(), games_.end(), [](const Game& g) { return g.played; }));
}

const Game* Tournament::last_played() const {
  const Game* last = nullptr;
  for (const Game& g : games_)
    if (g.played && (!last || g.order > last->order)) last = &g;
  return last;
}

int Tournament::choose_server(const Game& g) const {
  if (settings_.format == Format::Rounds4) return played_count() % 4 + 1;  // rotates through the players
  // Tunis: the player who sat out the previous game, if he plays now ...
  if (const Game* prev = last_played(); prev && prev->sits && plays(g, prev->sits)) return prev->sits;
  // ... else (the first game, or he sits out again after a reorder) the one who
  // has served first least often, lowest number first.
  int best = 0, best_count = 0;
  for (int p = 1; p <= 5; ++p) {
    if (!plays(g, p)) continue;
    const int count = static_cast<int>(
        std::count_if(games_.begin(), games_.end(), [p](const Game& x) { return x.played && x.first_server == p; }));
    if (best == 0 || count < best_count) {
      best = p;
      best_count = count;
    }
  }
  return best;
}

Pairing Tournament::pairing() const {
  Pairing p;
  const Game* g = find(current_);
  if (!g) return p;
  p.game = g->number;
  p.sits = g->sits;
  p.server = phase_ == Phase::Playing ? g->first_server : choose_server(*g);
  const int serving = in_pair(g->pairs[0], p.server) ? 0 : 1;
  const auto& sp = g->pairs[static_cast<std::size_t>(serving)];
  const auto& rp = g->pairs[static_cast<std::size_t>(1 - serving)];
  p.left = {p.server, sp[0] == p.server ? sp[1] : sp[0]};
  p.right = {std::min(rp[0], rp[1]), std::max(rp[0], rp[1])};
  return p;
}

std::string Tournament::start_match_args() const {
  const Pairing p = pairing();
  if (p.game == 0) return "{}";  // no game waiting or playing (owners check the phase first)
  auto name = [this](int player) {
    return player >= 1 && static_cast<std::size_t>(player) <= settings_.names.size()
               ? settings_.names[static_cast<std::size_t>(player - 1)]
               : std::string("Player ") + std::to_string(player);
  };
  JsonWriter w;
  w.begin_object();
  w.kv("win_points", settings_.win_points).kv("best_of_sets", 1).kv("win_by_two", false);
  if (settings_.switch_at > 0) w.kv("side_switch_at", settings_.switch_at);
  else w.kv("side_switch_interval", 0);
  w.kv("team_a_name", name(p.left[0]) + "+" + name(p.left[1]));
  w.key("team_a_players").begin_array().value(name(p.left[0])).value(name(p.left[1])).end_array();
  w.kv("team_b_name", name(p.right[0]) + "+" + name(p.right[1]));
  w.key("team_b_players").begin_array().value(name(p.right[0])).value(name(p.right[1])).end_array();
  w.kv("first_server_team", "A");
  w.end_object();
  return std::move(w).str();
}

bool Tournament::begin_game() {
  Game* g = find(current_);
  if (phase_ != Phase::Waiting || !g) return false;
  g->first_server = choose_server(*g);
  g->left_pair = in_pair(g->pairs[0], g->first_server) ? 0 : 1;
  phase_ = Phase::Playing;
  last_finished_ = 0;
  return true;
}

bool Tournament::detach() {
  bool changed = last_finished_ != 0;
  last_finished_ = 0;
  if (phase_ == Phase::Playing) {
    if (Game* g = find(current_)) {
      g->first_server = 0;
      g->left_pair = 0;
    }
    phase_ = Phase::Waiting;
    changed = true;
  }
  return changed;
}

void Tournament::advance() {
  current_ = next_unplayed();
  phase_ = current_ ? Phase::Waiting : Phase::Finished;
}

bool Tournament::update(bool match_over, int score_a, int score_b, bool undo) {
  if (phase_ == Phase::Playing && match_over) {
    Game* g = find(current_);
    if (!g) return false;
    const auto left = static_cast<std::size_t>(g->left_pair);
    g->score[left] = score_a;
    g->score[1 - left] = score_b;
    g->played = true;
    const Game* last = last_played();
    g->order = (last && last != g ? last->order : 0) + 1;
    last_finished_ = g->number;
    advance();
    return true;
  }
  if ((phase_ == Phase::Waiting || phase_ == Phase::Finished) && last_finished_ && !match_over && undo) {
    // The winning point was undone before "next game": the game goes on.
    Game* g = find(last_finished_);
    if (!g || score_a + score_b != g->score[0] + g->score[1] - 1) return false;
    g->played = false;
    g->order = 0;
    g->score = {0, 0};
    current_ = g->number;
    last_finished_ = 0;
    phase_ = Phase::Playing;
    return true;
  }
  return false;
}

bool Tournament::play_next(int number, std::string* error) {
  auto fail = [error](const char* why) {
    if (error) *error = why;
    return false;
  };
  if (phase_ != Phase::Waiting) return fail("only between games");
  const Game* g = find(number);
  if (!g) return fail("no such game");
  if (g->played) return fail("that game was played already");
  current_ = number;
  return true;
}

bool Tournament::correct(int number, int score0, int score1, bool unplayed, std::string* error) {
  auto fail = [error](const char* why) {
    if (error) *error = why;
    return false;
  };
  if (phase_ == Phase::None) return fail("no tournament");
  Game* g = find(number);
  if (!g) return fail("no such game");
  if (phase_ == Phase::Playing && number == current_) return fail("the game in progress is corrected on the scoreboard");
  if (number == last_finished_) last_finished_ = 0;
  if (unplayed) {
    if (!g->played) return true;
    g->played = false;
    g->order = 0;
    g->score = {0, 0};
    if (phase_ == Phase::Finished) advance();
    return true;
  }
  if (score0 < 0 || score1 < 0 || score0 > 99 || score1 > 99 || score0 == score1)
    return fail("scores must be 0..99 and not equal");
  if (!g->played) {  // a result entered by hand
    const Game* last = last_played();
    g->order = (last ? last->order : 0) + 1;
    g->played = true;
    if (phase_ == Phase::Waiting && number == current_) advance();
  }
  g->score = {score0, score1};
  return true;
}

int Tournament::diff(const Game& g, int player) const {
  if (!g.played) return 0;
  if (in_pair(g.pairs[0], player)) return g.score[0] - g.score[1];
  if (in_pair(g.pairs[1], player)) return g.score[1] - g.score[0];
  return 0;
}

std::vector<Standing> Tournament::standings() const {
  std::vector<Standing> out;
  const int n = static_cast<int>(settings_.names.size());
  for (int p = 1; p <= n; ++p) {
    Standing s;
    s.player = p;
    for (const Game& g : games_) {
      if (!g.played || !plays(g, p)) continue;
      const int d = diff(g, p);
      ++s.played;
      s.diff += d;
      if (d > 0) ++s.wins;
    }
    out.push_back(s);
  }
  for (Standing& s : out) {  // shared places: equal wins and difference
    s.place = 1;
    for (const Standing& o : out)
      if (o.wins > s.wins || (o.wins == s.wins && o.diff > s.diff)) ++s.place;
  }
  std::stable_sort(out.begin(), out.end(), [](const Standing& x, const Standing& y) { return x.place < y.place; });
  return out;
}

std::string Tournament::to_json() const {
  JsonWriter w;
  w.begin_object().kv("phase", to_string(phase_));
  if (phase_ == Phase::None) {
    w.end_object();
    return std::move(w).str();
  }
  w.kv("format", to_string(settings_.format));
  w.key("names").begin_array();
  for (const std::string& n : settings_.names) w.value(n);
  w.end_array();
  w.kv("win_points", settings_.win_points).kv("switch_at", settings_.switch_at).kv("rounds", settings_.rounds);
  w.kv("started_at", settings_.started_at);
  w.kv("current", current_).kv("last_finished", last_finished_);
  w.kv("played", played_count()).kv("total", static_cast<int>(games_.size()));
  w.key("games").begin_array();
  for (const Game& g : games_) {
    w.begin_object().kv("number", g.number);
    w.key("pairs").begin_array();
    w.begin_array().value(g.pairs[0][0]).value(g.pairs[0][1]).end_array();
    w.begin_array().value(g.pairs[1][0]).value(g.pairs[1][1]).end_array();
    w.end_array();
    w.kv("sits", g.sits).kv("played", g.played);
    w.key("score").begin_array().value(g.score[0]).value(g.score[1]).end_array();
    w.kv("order", g.order).kv("first_server", g.first_server).kv("left_pair", g.left_pair);
    // The results table's cells: each player's difference (0: sat out or not played).
    w.key("diffs").begin_array();
    for (std::size_t p = 1; p <= settings_.names.size(); ++p) w.value(diff(g, static_cast<int>(p)));
    w.end_array();
    w.end_object();
  }
  w.end_array();
  w.key("pairing");
  if (phase_ == Phase::Waiting || phase_ == Phase::Playing) {
    const Pairing p = pairing();
    w.begin_object().kv("game", p.game);
    write_pair(w, "left", p.left);
    write_pair(w, "right", p.right);
    w.kv("server", p.server).kv("sits", p.sits).end_object();
  } else {
    w.null();
  }
  w.key("standings").begin_array();
  for (const Standing& s : standings()) {
    w.begin_object().kv("player", s.player).kv("name", settings_.names[static_cast<std::size_t>(s.player - 1)]);
    w.kv("wins", s.wins).kv("diff", s.diff).kv("played", s.played).kv("place", s.place).end_object();
  }
  w.end_array();
  w.end_object();
  return std::move(w).str();
}

bool Tournament::from_json(const std::string& text, std::string* error) {
  JsonValue v;
  std::string why;
  if (!json::parse_json(text, &v, &why) || !v.is(JsonValue::Type::Object)) {
    if (error) *error = "bad tournament JSON: " + why;
    return false;
  }
  const JsonValue* phase = v.get("phase");
  if (!phase || phase->text == "none") {
    clear();
    return true;
  }
  Settings s;
  const JsonValue* f = v.get("format");
  s.format = f && f->text == "rounds" ? Format::Rounds4 : Format::Tunis5;
  if (const JsonValue* names = v.get("names"); names && names->is(JsonValue::Type::Array))
    for (const JsonValue& n : names->items) s.names.push_back(n.text);
  s.win_points = static_cast<int>(int_of(v.get("win_points"), 11));
  s.switch_at = static_cast<int>(int_of(v.get("switch_at"), 6));
  s.rounds = static_cast<int>(int_of(v.get("rounds"), 3));
  if (const JsonValue* at = v.get("started_at")) at->as_u64(&s.started_at);
  Tournament t;
  if (!t.start(s, error)) return false;  // rebuilds the schedule, then the stored results
  const JsonValue* games = v.get("games");
  if (!games || !games->is(JsonValue::Type::Array) || games->items.size() != t.games_.size()) {
    if (error) *error = "the stored games do not match the schedule";
    return false;
  }
  for (std::size_t i = 0; i < games->items.size(); ++i) {
    const JsonValue& gv = games->items[i];
    Game& g = t.games_[i];
    const JsonValue* played = gv.get("played");
    g.played = played && played->is(JsonValue::Type::Bool) && played->boolean;
    if (const JsonValue* sc = gv.get("score"); sc && sc->items.size() == 2)
      g.score = {static_cast<int>(int_of(&sc->items[0], 0)), static_cast<int>(int_of(&sc->items[1], 0))};
    g.order = static_cast<int>(int_of(gv.get("order"), 0));
    g.first_server = static_cast<int>(int_of(gv.get("first_server"), 0));
    g.left_pair = static_cast<int>(int_of(gv.get("left_pair"), 0)) == 1 ? 1 : 0;
  }
  t.current_ = static_cast<int>(int_of(v.get("current"), 0));
  t.last_finished_ = static_cast<int>(int_of(v.get("last_finished"), 0));
  const std::string ph = phase->text;
  t.phase_ = ph == "playing" ? Phase::Playing : ph == "finished" ? Phase::Finished : Phase::Waiting;
  if (t.phase_ != Phase::Finished && !t.find(t.current_)) t.advance();
  *this = std::move(t);
  return true;
}

}  // namespace beachref::tournament
