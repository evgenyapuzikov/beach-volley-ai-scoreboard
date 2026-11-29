// SPDX-License-Identifier: MIT
#include "display_ui/banner_director.hpp"

namespace beachref::display {

const char* banner_text(BannerKind kind) {
  switch (kind) {
    case BannerKind::SetWon: return "SET WON";
    case BannerKind::Switch: return "SWITCH";
    case BannerKind::Timeout: return "TIMEOUT";
    case BannerKind::MatchPoint: return "MATCH PT";
    case BannerKind::SetPoint: return "SET PT";
    case BannerKind::Ace: return "ACE!";
  }
  return "";
}

uint32_t banner_duration_ms(BannerKind kind) {
  return kind == BannerKind::Switch ? 4000u : 3000u;
}

void BannerDirector::push(BannerKind kind, Team team, bool both, uint64_t* t) {
  Banner b;
  b.kind = kind;
  b.team = team;
  b.both_teams = both;
  b.start_ms = *t;
  b.duration_ms = banner_duration_ms(kind);
  *t += b.duration_ms;
  queue_.push_back(b);
}

void BannerDirector::update(const DisplayModel& model, uint64_t now_ms) {
  if (model.point_seq == last_seq_) return;
  const bool new_point = model.point_seq > last_seq_;
  last_seq_ = model.point_seq;
  queue_.clear();  // a newer point, an undo or a reset makes old banners stale
  if (!new_point) return;

  const Milestones& m = model.milestones;
  if (m.match_won) return;  // the match-over screen takes over

  uint64_t t = now_ms;
  if (m.set_won) push(BannerKind::SetWon, model.last_point_team, false, &t);
  if (m.side_switch_due) push(BannerKind::Switch, model.last_point_team, false, &t);
  if (m.technical_timeout_due) push(BannerKind::Timeout, model.last_point_team, false, &t);

  const bool mp_a = m.match_point[0], mp_b = m.match_point[1];
  const bool sp_a = m.set_point[0], sp_b = m.set_point[1];
  if (mp_a || mp_b)
    push(BannerKind::MatchPoint, mp_a ? Team::A : Team::B, mp_a && mp_b, &t);
  else if (sp_a || sp_b)
    push(BannerKind::SetPoint, sp_a ? Team::A : Team::B, sp_a && sp_b, &t);

  if (m.ace) push(BannerKind::Ace, model.last_point_team, false, &t);
}

const Banner* BannerDirector::current(uint64_t now_ms) const {
  for (const Banner& b : queue_)
    if (now_ms >= b.start_ms && now_ms < b.start_ms + b.duration_ms) return &b;
  return nullptr;
}

}  // namespace beachref::display
