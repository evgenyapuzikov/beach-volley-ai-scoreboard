// SPDX-License-Identifier: MIT
#include "display_ui/banner_director.hpp"

#include <algorithm>
#include <cmath>
#include <string>

#include "display_ui/fonts.hpp"
#include "display_ui/renderer.hpp"

namespace beachref::display {

const char* banner_text(BannerKind kind) {
  switch (kind) {
    case BannerKind::SetWon: return "SET WON";
    case BannerKind::Switch: return "SWITCH";
    case BannerKind::Timeout: return "TIMEOUT";
    case BannerKind::MatchPoint: return "MATCH PT";
    case BannerKind::SetPoint: return "SET PT";
    case BannerKind::Ace: return "ACE!";
    case BannerKind::Message: return "";
    case BannerKind::Climate: return "";
    case BannerKind::Countdown: return "TIMEOUT";
    case BannerKind::Break: return "BREAK";
    case BannerKind::TimeUp: return "TIME";
    case BannerKind::LastPoint: return "LAST POINT";
  }
  return "";
}

std::string banner_label(const Banner& b) {
  if (b.kind == BannerKind::Message) return b.text;
  if (b.kind == BannerKind::Climate) return b.text + " " + b.text2;
  return banner_text(b.kind);
}

uint32_t banner_duration_ms(BannerKind kind) {
  return kind == BannerKind::Switch ? 4000u : 3000u;  // Countdown: its own length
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

void BannerDirector::expire_countdown(uint64_t now_ms) {
  if (!has_countdown_ || now_ms < countdown_.start_ms + countdown_.duration_ms) return;
  has_countdown_ = false;
  ++timeouts_over_;
  time_up_ = Banner{};
  time_up_.kind = BannerKind::TimeUp;
  time_up_.start_ms = countdown_.start_ms + countdown_.duration_ms;
  time_up_.duration_ms = kTimeUpMs;
  has_time_up_ = true;
}

void BannerDirector::update(const DisplayModel& model, uint64_t now_ms) {
  expire_countdown(now_ms);
  if (model.point_seq == last_seq_) return;
  const bool new_point = model.point_seq > last_seq_;
  last_seq_ = model.point_seq;
  queue_.clear();  // a newer point, an undo or a reset makes old banners stale
  if (!new_point) return;
  has_countdown_ = false;  // play resumed
  has_time_up_ = false;

  const Milestones& m = model.milestones;
  if (m.match_won) return;  // the match-over screen takes over

  uint64_t t = now_ms;
  if (m.set_won) push(BannerKind::SetWon, model.last_point_team, false, &t);
  if (m.side_switch_due) push(BannerKind::Switch, model.last_point_team, false, &t);
  if (m.technical_timeout_due) push(BannerKind::Timeout, model.last_point_team, false, &t);

  const bool mp_a = m.match_point[0], mp_b = m.match_point[1];
  const bool sp_a = m.set_point[0], sp_b = m.set_point[1];
  if (mp_a && mp_b)
    push(BannerKind::LastPoint, model.last_point_team, true, &t);
  else if (mp_a || mp_b)
    push(BannerKind::MatchPoint, mp_a ? Team::A : Team::B, false, &t);
  else if (sp_a || sp_b)
    push(BannerKind::SetPoint, sp_a ? Team::A : Team::B, sp_a && sp_b, &t);

  if (m.ace) push(BannerKind::Ace, model.last_point_team, false, &t);
}

void BannerDirector::show_message(const std::string& text, uint32_t min_seconds,
                                  uint64_t now_ms) {
  std::string clean;
  for (char c : text) {
    const auto u = static_cast<unsigned char>(c);
    clean += (u >= 0x20 && u < 0x7F) ? c : '?';
    if (clean.size() == kMaxMessageLength) break;
  }
  if (clean.find_first_not_of(' ') == std::string::npos) return;
  const int w = text_width(clean, TextStyle::Banner);
  const uint64_t scroll_ms =
      w > layout::kWidth ? static_cast<uint64_t>(w + layout::kWidth) * layout::kScrollMsPerPixel : 0;
  message_ = Banner{};
  message_.kind = BannerKind::Message;
  message_.text = clean;
  message_.start_ms = now_ms;
  message_.duration_ms =
      static_cast<uint32_t>(std::max<uint64_t>(static_cast<uint64_t>(min_seconds) * 1000u, scroll_ms));
  has_message_ = true;
}

void BannerDirector::show_climate(bool valid, double temperature_c, double humidity_pct,
                                  uint32_t seconds, uint64_t now_ms) {
  message_ = Banner{};
  message_.kind = BannerKind::Climate;
  if (valid) {
    const long t = std::lround(temperature_c);
    const long h = std::lround(std::clamp(humidity_pct, 0.0, 100.0));
    message_.text = "BOX " + std::to_string(t) + "C";
    message_.text2 = "RH " + std::to_string(h) + "%";
    message_.heat = temperature_c >= kHotC ? 2 : temperature_c >= kWarmC ? 1 : 0;
  } else {
    message_.text = "BOX --C";
    message_.text2 = "RH --%";
  }
  message_.start_ms = now_ms;
  message_.duration_ms = std::max<uint32_t>(seconds, 1u) * 1000u;
  has_message_ = true;
}

void BannerDirector::start_timeout(bool has_team, Team team, uint32_t seconds, uint64_t now_ms) {
  countdown_ = Banner{};
  countdown_.kind = BannerKind::Countdown;
  countdown_.team = team;
  countdown_.both_teams = !has_team;
  countdown_.start_ms = now_ms;
  countdown_.duration_ms = std::max<uint32_t>(seconds, 1u) * 1000u;
  has_countdown_ = true;
  has_time_up_ = false;
}

void BannerDirector::start_break(uint32_t seconds, uint64_t now_ms) {
  start_timeout(false, Team::A, seconds, now_ms);
  countdown_.kind = BannerKind::Break;
}

void BannerDirector::end_timeout() {
  has_countdown_ = false;
  has_time_up_ = false;
}

bool BannerDirector::timeout_running(uint64_t now_ms) const {
  return has_countdown_ && now_ms >= countdown_.start_ms &&
         now_ms < countdown_.start_ms + countdown_.duration_ms;
}

uint32_t BannerDirector::timeout_seconds_left(uint64_t now_ms) const {
  if (!timeout_running(now_ms)) return 0;
  const uint64_t left = countdown_.start_ms + countdown_.duration_ms - now_ms;
  return static_cast<uint32_t>((left + 999) / 1000);
}

const Banner* BannerDirector::current(uint64_t now_ms) const {
  if (timeout_running(now_ms)) return &countdown_;
  if (has_time_up_ && now_ms >= time_up_.start_ms && now_ms < time_up_.start_ms + time_up_.duration_ms)
    return &time_up_;
  for (const Banner& b : queue_)
    if (now_ms >= b.start_ms && now_ms < b.start_ms + b.duration_ms) return &b;
  if (has_message_ && now_ms >= message_.start_ms &&
      now_ms < message_.start_ms + message_.duration_ms)
    return &message_;
  return nullptr;
}

}  // namespace beachref::display
