// SPDX-License-Identifier: MIT
#include "display_ui/display_model.hpp"

#include "match_engine/match_engine.hpp"

namespace beachref::display {

Rgb clamp_team_color(Rgb c) {
  if (c.is_black()) return c;
  const int sum = static_cast<int>(c.r) + c.g + c.b;
  if (sum <= kMaxTeamColorSum) return c;
  return Rgb{
      static_cast<uint8_t>(static_cast<int>(c.r) * kMaxTeamColorSum / sum),
      static_cast<uint8_t>(static_cast<int>(c.g) * kMaxTeamColorSum / sum),
      static_cast<uint8_t>(static_cast<int>(c.b) * kMaxTeamColorSum / sum),
  };
}

DisplayModel make_display_model(const MatchEngine& engine, const DeviceStatus& device) {
  DisplayModel m;
  const MatchConfig& cfg = engine.config();
  for (Team t : {Team::A, Team::B}) {
    TeamView& v = m.teams[slot(t)];
    v.name = cfg.team(t).name;
    v.color = Rgb::from_hex(cfg.team(t).color_rgb);
    if (v.color.is_black()) v.color = kDefaultTeamColor[slot(t)];
    v.color = clamp_team_color(v.color);
    v.score = engine.score(t);
    v.sets = engine.sets_won(t);
    v.players = engine.team_size(t);
  }
  m.left_team = engine.left_team();
  m.serving_team = engine.serving_team();
  m.server_number = engine.current_server_index() + 1;  // -1 (no roster) -> 0
  m.best_of_sets = cfg.best_of_sets;
  m.phase = engine.phase();
  if (engine.is_match_over()) m.winner = engine.match_winner();
  m.milestones = engine.milestones();
  m.point_seq = engine.state().total_points;
  if (!engine.events().empty()) m.last_point_team = engine.events().back().team;
  for (int i = 0; i <= engine.current_set(); ++i) {
    const SetRecord& s = engine.state().sets[static_cast<std::size_t>(i)];
    if (s.finished) m.finished_sets.push_back({s.score[0], s.score[1]});
  }
  m.clock_start_ms = engine.start_ms();
  m.clock_stopped = engine.is_match_over();
  m.clock_stop_ms = engine.state().last_event_ms;
  m.device = device;
  return m;
}

}  // namespace beachref::display
