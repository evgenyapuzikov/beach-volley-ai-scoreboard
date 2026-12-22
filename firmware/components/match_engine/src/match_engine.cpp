// SPDX-License-Identifier: MIT
#include "match_engine/match_engine.hpp"

#include <algorithm>

namespace beachref {

// ---------------------------------------------------------------------------
// Enum <-> string helpers
// ---------------------------------------------------------------------------

const char* to_string(Team t) { return t == Team::A ? "A" : "B"; }

const char* to_string(PointReason r) {
  switch (r) {
    case PointReason::Normal: return "normal";
    case PointReason::Ace: return "ace";
    case PointReason::Block: return "block";
    case PointReason::Out: return "out";
    case PointReason::Net: return "net";
    case PointReason::kCount: break;
  }
  return "normal";
}

PointReason point_reason_from_string(const std::string& s) {
  for (int i = 0; i < static_cast<int>(PointReason::kCount); ++i) {
    const auto r = static_cast<PointReason>(i);
    if (s == to_string(r)) return r;
  }
  return PointReason::Normal;
}

const char* to_string(Status s) {
  switch (s) {
    case Status::Ok: return "ok";
    case Status::InvalidConfig: return "invalid_config";
    case Status::InvalidArgument: return "invalid_argument";
    case Status::InvalidState: return "invalid_state";
    case Status::MatchOver: return "match_over";
    case Status::NothingToUndo: return "nothing_to_undo";
    case Status::NotFound: return "not_found";
    case Status::CapacityExceeded: return "capacity_exceeded";
  }
  return "unknown";
}

const char* to_string(Phase p) {
  switch (p) {
    case Phase::InProgress: return "in_progress";
    case Phase::SetOver: return "set_over";
    case Phase::MatchOver: return "match_over";
  }
  return "unknown";
}

// ---------------------------------------------------------------------------
// Construction / lifecycle
// ---------------------------------------------------------------------------

MatchEngine::MatchEngine() { reset_match(0); }

bool MatchEngine::validate_config(const MatchConfig& c, std::string* error) {
  auto fail = [error](const std::string& msg) {
    if (error) *error = msg;
    return false;
  };
  if (c.win_points < 1 || c.win_points > 255) return fail("win_points must be 1..255");
  if (c.best_of_sets < 1 || c.best_of_sets > kMaxSets || c.best_of_sets % 2 == 0)
    return fail("best_of_sets must be an odd number between 1 and 5");
  if (c.best_of_sets > 1 && (c.deciding_set_points < 1 || c.deciding_set_points > 255))
    return fail("deciding_set_points must be 1..255");
  if (c.point_cap != 0 && (c.point_cap <= c.win_points || c.point_cap > 255))
    return fail("point_cap must be 0 (none) or greater than win_points (max 255)");
  if (c.best_of_sets > 1 && c.deciding_set_point_cap != 0 &&
      (c.deciding_set_point_cap <= c.deciding_set_points || c.deciding_set_point_cap > 255))
    return fail("deciding_set_point_cap must be 0 (none) or greater than deciding_set_points (max 255)");
  if (c.side_switch_interval < MatchConfig::kSideSwitchAuto || c.side_switch_interval > 255)
    return fail("side_switch_interval must be 0 (no switches) or 1..255 (omit for auto)");
  if (c.side_switch_at < 0 || c.side_switch_at > 255)
    return fail("side_switch_at must be 0 (off) or 1..255");
  if (c.technical_timeout_at < 1) return fail("technical_timeout_at must be >= 1");
  if (c.team_a.name.empty() || c.team_b.name.empty()) return fail("team names must not be empty");
  if (c.team_a.players.size() > static_cast<size_t>(kMaxPlayersPerTeam) ||
      c.team_b.players.size() > static_cast<size_t>(kMaxPlayersPerTeam))
    return fail("too many players in a team (max 8)");
  if (c.timeouts_per_set < 0 || c.timeouts_per_set > 9)
    return fail("timeouts_per_set must be 0 (no limit) or 1..9");
  if (c.players_per_team < 0 || c.players_per_team > kMaxPlayersPerTeam)
    return fail("players_per_team must be 0..8");
  if (c.players_per_team > 0)
    for (const TeamConfig* tc : {&c.team_a, &c.team_b})
      if (!tc->players.empty() && tc->players.size() != static_cast<size_t>(c.players_per_team))
        return fail(tc->name + " has " + std::to_string(tc->players.size()) + " player names but players_per_team is " +
                    std::to_string(c.players_per_team));
  return true;
}

Status MatchEngine::start_match(const MatchConfig& config, uint64_t now_ms, std::string* error) {
  if (!validate_config(config, error)) return Status::InvalidConfig;
  config_ = config;
  left_team_ = Team::A;
  reset_match(now_ms);
  return Status::Ok;
}

namespace {
// True if a set at a-b is already won under these rules.
bool set_decided(int a, int b, int target, int cap, bool win_by_two) {
  const int hi = std::max(a, b), lo = std::min(a, b);
  return hi >= target && (hi - lo >= (win_by_two ? 2 : 1) || (cap > 0 && hi >= cap));
}

// Settings that only change before the first point.
bool same_fixed_settings(const MatchConfig& x, const MatchConfig& y) {
  auto same_team = [](const TeamConfig& p, const TeamConfig& q) {
    return p.name == q.name && p.players == q.players && p.color_rgb == q.color_rgb;
  };
  return x.win_by_two == y.win_by_two && x.players_per_team == y.players_per_team &&
         x.first_server == y.first_server && same_team(x.team_a, y.team_a) &&
         same_team(x.team_b, y.team_b);
}

// Settings that may change during a match.
bool same_rules(const MatchConfig& x, const MatchConfig& y) {
  return x.win_points == y.win_points && x.deciding_set_points == y.deciding_set_points &&
         x.point_cap == y.point_cap && x.deciding_set_point_cap == y.deciding_set_point_cap &&
         x.best_of_sets == y.best_of_sets && x.side_switch_interval == y.side_switch_interval &&
         x.side_switch_at == y.side_switch_at && x.auto_swap_sides == y.auto_swap_sides &&
         x.technical_timeout_enabled == y.technical_timeout_enabled &&
         x.technical_timeout_at == y.technical_timeout_at && x.timeouts_per_set == y.timeouts_per_set;
}
}  // namespace

Status MatchEngine::update_config(const MatchConfig& config, std::string* error) {
  auto fail = [error](Status s, const char* msg) {
    if (error) *error = msg;
    return s;
  };
  if (!validate_config(config, error)) return Status::InvalidConfig;
  if (state_.phase == Phase::MatchOver) return fail(Status::InvalidState, "the match is over");

  if (state_.total_points == 0) {  // nothing played yet: restart with the new settings
    const Team first = state_.sets[0].first_server;
    const auto starting = state_.starting_server;
    const auto timeouts0 = state_.sets[0].timeouts;
    const bool first_changed = config.first_server != config_.first_server;
    config_ = config;
    if (!first_changed) config_.first_server = first;  // keep a "left serves" choice
    reset_match(start_ms_);
    for (Team t : {Team::A, Team::B}) {
      const auto s = slot(t);
      if (starting[s] < static_cast<uint8_t>(std::max(team_size(t), 1))) state_.starting_server[s] = starting[s];
    }
    if (team_size(state_.serving_team) > 0)
      state_.server_index[slot(state_.serving_team)] =
          static_cast<int8_t>(state_.starting_server[slot(state_.serving_team)]);
    state_.sets[0].timeouts = timeouts0;
    return Status::Ok;
  }

  if (!same_fixed_settings(config, config_))
    return fail(Status::InvalidState,
                "teams, players, first server and win-by-two change only before the first point");
  if (same_rules(config, config_)) return Status::Ok;  // nothing changes: undo stays possible
  bool set_finished = false;
  for (int i = 0; i <= state_.current_set; ++i)
    set_finished = set_finished || state_.sets[static_cast<size_t>(i)].finished;
  if (config.best_of_sets != config_.best_of_sets && set_finished)
    return fail(Status::InvalidState, "best_of_sets changes only before the first set is finished");

  const MatchConfig old = config_;
  config_ = config;
  if (state_.phase == Phase::InProgress) {
    const SetRecord& set = state_.sets[state_.current_set];
    if (set_decided(set.score[0], set.score[1], set_target(state_.current_set),
                    set_cap(state_.current_set), config_.win_by_two)) {
      config_ = old;
      return fail(Status::InvalidState, "the current set would already be over with these settings");
    }
    // Same point, new rules: set/match point and deuce follow the new target.
    const Milestones now = compute_milestones(
        state_.milestones.side_out, state_.milestones.ace ? PointReason::Ace : PointReason::Normal);
    state_.milestones.deuce = now.deuce;
    state_.milestones.set_point = now.set_point;
    state_.milestones.match_point = now.match_point;
  }
  history_.clear();  // settings changes are not undoable; don't restore snapshots from old rules
  return Status::Ok;
}

Status MatchEngine::take_timeout(Team team) {
  if (state_.phase != Phase::InProgress) return Status::InvalidState;
  if (timeouts_left(team) == 0) return Status::CapacityExceeded;
  ++state_.sets[state_.current_set].timeouts[slot(team)];
  return Status::Ok;
}

int MatchEngine::timeouts_taken(Team t) const {
  return state_.sets[state_.current_set].timeouts[slot(t)];
}

int MatchEngine::timeouts_left(Team t) const {
  if (config_.timeouts_per_set == 0) return -1;
  return std::max(0, config_.timeouts_per_set - timeouts_taken(t));
}

void MatchEngine::reset_match(uint64_t now_ms) {
  state_ = MatchState{};
  history_.clear();
  events_.clear();
  start_ms_ = now_ms;
  state_.last_event_ms = now_ms;
  begin_set(0, config_.first_server, now_ms);
}

Status MatchEngine::start_next_set(uint64_t now_ms) {
  if (state_.phase != Phase::SetOver) return Status::InvalidState;
  begin_set(state_.current_set + 1, next_set_first_server(), now_ms);
  return Status::Ok;
}

Team MatchEngine::next_set_first_server() const {
  return other(state_.sets[state_.current_set].first_server);
}

void MatchEngine::begin_set(int set_index, Team first_server, uint64_t now_ms) {
  state_.phase = Phase::InProgress;
  state_.current_set = static_cast<uint8_t>(set_index);
  SetRecord& set = state_.sets[static_cast<size_t>(set_index)];
  set = SetRecord{};
  set.first_server = first_server;
  set.start_ms = now_ms;

  state_.serving_team = first_server;
  state_.starting_server = {0, 0};
  state_.server_index = {-1, -1};
  state_.server_index[slot(first_server)] = 0;
  state_.serve_run = 0;
  state_.milestones = Milestones{};
}

// ---------------------------------------------------------------------------
// Serve configuration
// ---------------------------------------------------------------------------

namespace {
bool at_set_start(const MatchState& s) {
  const auto& sc = s.sets[s.current_set].score;
  return s.phase == Phase::InProgress && sc[0] == 0 && sc[1] == 0;
}
}  // namespace

Status MatchEngine::set_first_server(Team team, int player_index) {
  const int n = team_size(team);
  if (player_index < 0 || player_index >= std::max(n, 1)) return Status::InvalidArgument;
  // Between sets: choosing the server starts the next set (0-0) right away,
  // instead of the default (the team that received first in the last set).
  if (state_.phase == Phase::SetOver) begin_set(state_.current_set + 1, team, state_.last_event_ms);
  if (!at_set_start(state_)) return Status::InvalidState;

  state_.sets[state_.current_set].first_server = team;
  if (state_.total_points == 0) config_.first_server = team;  // kept by update_config()
  state_.serving_team = team;
  state_.server_index = {-1, -1};
  state_.starting_server[slot(team)] = static_cast<uint8_t>(player_index);
  state_.server_index[slot(team)] = static_cast<int8_t>(player_index);
  return Status::Ok;
}

Status MatchEngine::set_starting_server(Team team, int player_index) {
  if (!at_set_start(state_)) return Status::InvalidState;
  const int n = team_size(team);
  if (player_index < 0 || player_index >= std::max(n, 1)) return Status::InvalidArgument;

  const auto t = slot(team);
  state_.starting_server[t] = static_cast<uint8_t>(player_index);
  if (state_.serving_team == team) state_.server_index[t] = static_cast<int8_t>(player_index);
  return Status::Ok;
}

int MatchEngine::team_size(Team t) const {
  const auto& names = config_.team(t).players;
  return names.empty() ? config_.players_per_team : static_cast<int>(names.size());
}

void MatchEngine::advance_rotation(Team t) {
  const auto i = slot(t);
  const int n = std::max(team_size(t), 1);
  if (state_.server_index[i] < 0) {
    state_.server_index[i] = static_cast<int8_t>(state_.starting_server[i]);
  } else {
    state_.server_index[i] = static_cast<int8_t>((state_.server_index[i] + 1) % n);
  }
}

// ---------------------------------------------------------------------------
// Rallies
// ---------------------------------------------------------------------------

PointResult MatchEngine::add_point(Team team, PointReason reason, uint64_t now_ms) {
  if (state_.phase == Phase::MatchOver) return PointResult{Status::MatchOver, {}};
  if (reason == PointReason::kCount) reason = PointReason::Normal;

  // Snapshot BEFORE anything changes (including an implicit next-set start),
  // so a single undo returns exactly to what the user last saw.
  history_.push_back(HistoryEntry{state_});

  if (state_.phase == Phase::SetOver) start_next_set(now_ms);

  PointEvent ev;
  ev.seq = state_.total_points + 1;
  ev.set_index = state_.current_set;
  ev.team = team;
  ev.reason = reason;
  ev.serving_team = state_.serving_team;
  ev.server = static_cast<int8_t>(current_server_index());
  ev.timestamp_ms = now_ms;

  const bool side_out = team != state_.serving_team;
  if (side_out) {
    // Rotation advances ONLY when the serve passes to a team.
    state_.serving_team = team;
    advance_rotation(team);
    state_.serve_run = 0;
  } else {
    ++state_.serve_run;
    if (state_.serve_run > state_.longest_run.length) {
      state_.longest_run = ServeRun{team, static_cast<int8_t>(current_server_index()),
                                    state_.current_set, state_.serve_run};
    }
  }

  SetRecord& set = state_.sets[state_.current_set];
  const auto w = slot(team);
  const auto l = slot(other(team));
  ++set.score[w];
  ++state_.total_points;
  ++state_.reason_counts[w][static_cast<size_t>(reason)];
  state_.last_event_ms = now_ms;

  const int target = set_target(state_.current_set);
  const int cap = set_cap(state_.current_set);
  const int lead = static_cast<int>(set.score[w]) - static_cast<int>(set.score[l]);
  const bool reached_cap = cap > 0 && set.score[w] >= cap;
  if (set.score[w] >= target && (lead >= (config_.win_by_two ? 2 : 1) || reached_cap)) {
    set.finished = true;
    set.winner = team;
    set.end_ms = now_ms;
    set.target = static_cast<uint8_t>(target);
    set.cap = static_cast<uint8_t>(cap);
    ++state_.sets_won[w];
    state_.phase = state_.sets_won[w] >= sets_to_win() ? Phase::MatchOver : Phase::SetOver;
  }

  state_.milestones = compute_milestones(side_out, reason);
  if (config_.auto_swap_sides && state_.milestones.side_switch_due) {
    left_team_ = other(left_team_);
    ev.auto_swapped = true;
  }

  ev.side_out = side_out;
  ev.score_after = set.score;
  events_.push_back(ev);
  return PointResult{Status::Ok, state_.milestones};
}

Status MatchEngine::undo_last_point() {
  if (history_.empty()) return Status::NothingToUndo;
  if (events_.back().auto_swapped) left_team_ = other(left_team_);  // switch didn't happen
  // Timeouts taken after the undone point stay taken (same set).
  const int set_now = state_.current_set;
  const auto timeouts_now = state_.sets[state_.current_set].timeouts;
  state_ = history_.back().before;
  if (state_.current_set == set_now) state_.sets[state_.current_set].timeouts = timeouts_now;
  history_.pop_back();
  events_.pop_back();
  return Status::Ok;
}

Milestones MatchEngine::compute_milestones(bool side_out, PointReason reason) const {
  Milestones m;
  m.side_out = side_out;
  m.ace = reason == PointReason::Ace;
  if (state_.serve_run >= kServeStreakThreshold) m.serve_streak = state_.serve_run;

  const SetRecord& set = state_.sets[state_.current_set];
  if (set.finished) {
    m.set_won = true;
    m.match_won = state_.phase == Phase::MatchOver;
    return m;
  }

  const int a = set.score[0];
  const int b = set.score[1];
  const int total = a + b;
  const int target = set_target(state_.current_set);

  if (config_.side_switch_at > 0) {
    // Once: the point that first brings a team to N. The rally winner serves
    // next, so that team has N now and the other team still less.
    const int at = config_.side_switch_at;
    const std::size_t s = slot(state_.serving_team);
    m.side_switch_due = set.score[s] == at && set.score[1 - s] < at;
  } else {
    const int interval = side_switch_interval(state_.current_set);
    m.side_switch_due = interval > 0 && total > 0 && total % interval == 0;
  }
  m.technical_timeout_due = config_.technical_timeout_enabled &&
                            target >= config_.technical_timeout_at &&
                            total == config_.technical_timeout_at;
  const int cap = set_cap(state_.current_set);
  // At cap-1 all, the next point decides the set: that's not deuce.
  m.deuce = config_.win_by_two && a == b && a >= target - 1 && !(cap > 0 && a + 1 >= cap);

  const int need_lead = config_.win_by_two ? 2 : 1;
  for (int t = 0; t < 2; ++t) {
    const int mine = set.score[static_cast<size_t>(t)] + 1;
    const int theirs = set.score[static_cast<size_t>(1 - t)];
    const bool sp = mine >= target && (mine - theirs >= need_lead || (cap > 0 && mine >= cap));
    m.set_point[static_cast<size_t>(t)] = sp;
    m.match_point[static_cast<size_t>(t)] =
        sp && state_.sets_won[static_cast<size_t>(t)] + 1 >= sets_to_win();
  }
  return m;
}

// ---------------------------------------------------------------------------
// Queries
// ---------------------------------------------------------------------------

int MatchEngine::score(Team t) const {
  return state_.sets[state_.current_set].score[slot(t)];
}

Team MatchEngine::serving_team() const {
  return state_.phase == Phase::SetOver ? next_set_first_server() : state_.serving_team;
}

int MatchEngine::current_server_index() const {
  const Team t = serving_team();
  if (team_size(t) == 0) return -1;
  // A new set starts each team's order at player 0 (begin_set()).
  if (state_.phase == Phase::SetOver) return 0;
  return state_.server_index[slot(t)];
}

std::string MatchEngine::current_server_name() const {
  const int i = current_server_index();
  const auto& names = config_.team(serving_team()).players;
  if (i < 0 || static_cast<size_t>(i) >= names.size()) return {};
  return names[static_cast<size_t>(i)];
}

bool MatchEngine::is_deciding_set(int set_index) const {
  return config_.best_of_sets > 1 && set_index == config_.best_of_sets - 1;
}

int MatchEngine::set_target(int set_index) const {
  return is_deciding_set(set_index) ? config_.deciding_set_points : config_.win_points;
}

int MatchEngine::set_cap(int set_index) const {
  return is_deciding_set(set_index) ? config_.deciding_set_point_cap : config_.point_cap;
}

int MatchEngine::side_switch_interval(int set_index) const {
  if (config_.side_switch_at > 0) return 0;  // one switch at a team score instead
  if (config_.side_switch_interval != MatchConfig::kSideSwitchAuto) return config_.side_switch_interval;
  return set_target(set_index) >= 21 ? 7 : 5;
}

int MatchEngine::points_until_side_switch() const {
  if (state_.phase == Phase::MatchOver) return -1;
  const bool between = state_.phase == Phase::SetOver && state_.current_set + 1 < config_.best_of_sets;
  const int set_idx = between ? state_.current_set + 1 : state_.current_set;
  const int a = between ? 0 : state_.sets[state_.current_set].score[0];
  const int b = between ? 0 : state_.sets[state_.current_set].score[1];
  if (config_.side_switch_at > 0) {  // points the leading team still needs; -1 once it happened
    const int lead = std::max(a, b);
    return lead < config_.side_switch_at ? config_.side_switch_at - lead : -1;
  }
  const int interval = side_switch_interval(set_idx);
  if (interval <= 0) return -1;  // no side switches in this match
  return interval - (a + b) % interval;
}

Team MatchEngine::match_winner() const {
  return state_.sets_won[0] > state_.sets_won[1] ? Team::A : Team::B;
}

uint64_t MatchEngine::duration_ms() const {
  return state_.last_event_ms > start_ms_ ? state_.last_event_ms - start_ms_ : 0;
}

}  // namespace beachref
