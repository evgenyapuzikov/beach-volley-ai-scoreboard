// SPDX-License-Identifier: MIT
#include "display_ui/tournament_screen.hpp"

#include <string>
#include <vector>

#include "display_ui/fonts.hpp"
#include "display_ui/renderer.hpp"
#include "tournament/tournament.hpp"

namespace beachref::display {

namespace {

using Screen = TournamentView::Screen;

std::string upper(std::string s) {
  for (char& c : s)
    if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
  return s;
}

std::string standings_text(const tournament::Tournament& t, std::size_t max_entries) {
  std::string out;
  const auto st = t.standings();
  for (std::size_t i = 0; i < st.size() && i < max_entries; ++i) {
    const tournament::Standing& s = st[i];
    if (!out.empty()) out += "   ";
    out += std::to_string(s.place) + " " + upper(t.settings().names[static_cast<std::size_t>(s.player - 1)]) + " " +
           std::to_string(s.wins) + "W " + (s.diff > 0 ? "+" : "") + std::to_string(s.diff);
  }
  return out;
}

std::string game_of(int game, int total) { return std::to_string(game) + "/" + std::to_string(total); }

uint64_t scroll_ms(const std::string& text, TextStyle style) {
  const int w = text_width(text, style);
  return w <= layout::kWidth ? 4000u : static_cast<uint64_t>(w + layout::kWidth) * layout::kScrollMsPerPixel;
}

/// A 5x7 line: centred if it fits; otherwise it starts at the left edge,
/// holds 1 s, slides left until its end shows, holds 1 s, and starts over,
/// so a name is readable in every frame.
void draw_line(ICanvas& canvas, const std::string& text, int y, Rgb color, uint64_t elapsed_ms) {
  const int w = text_width(text, TextStyle::Small);
  if (w <= layout::kWidth) {
    draw_text(canvas, text, (layout::kWidth - w) / 2, y, color, TextStyle::Small);
    return;
  }
  constexpr uint64_t kHoldMs = 1000;
  const auto travel = static_cast<uint64_t>(w - layout::kWidth);
  const uint64_t period = 2 * kHoldMs + travel * layout::kScrollMsPerPixel;
  const uint64_t t = elapsed_ms % period;
  uint64_t shift = t <= kHoldMs ? 0 : (t - kHoldMs) / layout::kScrollMsPerPixel;
  if (shift > travel) shift = travel;
  draw_text(canvas, text, -static_cast<int>(shift), y, color, TextStyle::Small);
}

void render_pairing_lines(ICanvas& canvas, const TournamentView& v, uint64_t elapsed_ms) {
  draw_line(canvas, v.left[0] + " " + v.left[1], 0, kDefaultTeamColor[0], elapsed_ms);
  draw_line(canvas, v.right[0] + " " + v.right[1], 8, kDefaultTeamColor[1], elapsed_ms);
  const std::string game = "GAME " + game_of(v.game, v.total);
  const std::string serve = "SERVE " + v.left[0];
  if (!v.sits.empty()) {
    draw_line(canvas, "SITS " + v.sits, 16, colors::kNeutral, elapsed_ms);
    // The bottom line alternates; each turn starts its own marquee.
    const uint64_t slot = elapsed_ms / tlayout::kServeAlternateMs;
    const uint64_t in_slot = elapsed_ms % tlayout::kServeAlternateMs;
    if (slot % 2 == 0)
      draw_line(canvas, serve, 24, colors::kSwitch, in_slot);
    else
      draw_line(canvas, game, 24, colors::kNeutral, in_slot);
  } else {
    draw_line(canvas, game, 16, colors::kNeutral, elapsed_ms);
    draw_line(canvas, serve, 24, colors::kSwitch, elapsed_ms);
  }
}

}  // namespace

TournamentView make_tournament_view(const tournament::Tournament& t, bool match_over) {
  TournamentView v;
  const tournament::Phase phase = t.phase();
  if (phase == tournament::Phase::None || phase == tournament::Phase::Playing) return v;
  v.total = static_cast<int>(t.games().size());
  v.standings = standings_text(t, t.settings().names.size());
  v.leaders = standings_text(t, 3);
  if (phase == tournament::Phase::Finished) {
    v.screen = Screen::Final;
    return v;
  }
  const tournament::Pairing p = t.pairing();
  auto name = [&t](int player) { return upper(t.settings().names[static_cast<std::size_t>(player - 1)]); };
  v.game = p.game;
  v.left = {name(p.left[0]), name(p.left[1])};
  v.right = {name(p.right[0]), name(p.right[1])};
  v.sits = p.sits ? name(p.sits) : "";
  if (match_over && t.last_finished() != 0) {
    v.screen = Screen::Result;
    v.result_label = game_of(t.last_finished(), v.total);
  } else {
    v.screen = Screen::Pairing;
  }
  return v;
}

std::string tournament_game_label(const tournament::Tournament& t) {
  if (t.phase() != tournament::Phase::Playing) return "";
  return game_of(t.current_game(), static_cast<int>(t.games().size()));
}

uint64_t tournament_result_ms(const TournamentView& view) {
  return tlayout::kResultScoreMs + scroll_ms(view.leaders, TextStyle::Banner);
}

void render_tournament(ICanvas& canvas, const DisplayModel& model, const TournamentView& view,
                       uint64_t elapsed_ms, uint64_t now_ms) {
  canvas.clear();
  switch (view.screen) {
    case Screen::None:
      break;
    case Screen::Pairing:
      render_pairing_lines(canvas, view, elapsed_ms);
      break;
    case Screen::Result: {
      if (elapsed_ms < tlayout::kResultScoreMs) {
        const TeamView& l = model.team(model.left_team);
        const TeamView& r = model.team(model.right_team());
        draw_team_score(canvas, l.score, layout::kLeftAreaX, l.color, model.digits);
        draw_team_score(canvas, r.score, layout::kRightAreaX, r.color, model.digits);
        draw_text(canvas, view.result_label, (layout::kWidth - text_width(view.result_label, TextStyle::Tiny)) / 2,
                  layout::kBottomY, colors::kClock, TextStyle::Tiny);
      } else if (elapsed_ms < tournament_result_ms(view)) {
        draw_marquee(canvas, view.leaders, layout::kBannerY, colors::kMessage, TextStyle::Banner,
                     elapsed_ms - tlayout::kResultScoreMs);
      } else {
        render_pairing_lines(canvas, view, elapsed_ms - tournament_result_ms(view));
      }
      break;
    }
    case Screen::Final:
      draw_text(canvas, "FINAL", (layout::kWidth - text_width("FINAL", TextStyle::Banner)) / 2, 1, colors::kSwitch,
                TextStyle::Banner);
      draw_marquee(canvas, view.standings, 17, colors::kMessage, TextStyle::Banner, elapsed_ms);
      break;
  }
  draw_status_pixel(canvas, model.device, now_ms);
}

void TournamentScreen::set(const TournamentView& view, uint64_t now_ms) {
  // The result keeps running when only the next game changes (a reorder).
  if (view.screen != view_.screen || view.result_label != view_.result_label ||
      (view.screen == Screen::Pairing && view.game != view_.game))
    since_ms_ = now_ms;
  view_ = view;
}

void TournamentScreen::render(ICanvas& canvas, const DisplayModel& model, uint64_t now_ms) const {
  render_tournament(canvas, model, view_, now_ms >= since_ms_ ? now_ms - since_ms_ : 0, now_ms);
}

const char* TournamentScreen::name(uint64_t now_ms) const {
  const uint64_t e = now_ms >= since_ms_ ? now_ms - since_ms_ : 0;
  switch (view_.screen) {
    case Screen::None: return "";
    case Screen::Pairing: return "tournament_pairing";
    case Screen::Result:
      return e < tlayout::kResultScoreMs       ? "tournament_result"
             : e < tournament_result_ms(view_) ? "tournament_standings"
                                               : "tournament_pairing";
    case Screen::Final: return "tournament_final";
  }
  return "";
}

}  // namespace beachref::display
