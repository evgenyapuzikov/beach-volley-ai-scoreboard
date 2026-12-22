// SPDX-License-Identifier: MIT
//
// Tournament screens on the 64x32 panel (docs/tournament.md, section 8):
//   Pairing  before a game: four 5x7 lines,
//              y 0   left pair (serving pair, server first), team A colour
//              y 8   right pair, team B colour
//              y 16  "SITS ZHENYA" (Tunis) or "GAME 2/9" (4 players), grey
//              y 24  "SERVE IRIK", alternating every 3 s with "GAME 2/15"
//                    (Tunis); a line too long for the panel starts at the
//                    left edge and slides to its end
//   Result   right after a game: the final score in the 12x24 digits for
//            5 s (game number "2/15" small below), then the top three of the
//            standings scroll past once, then the next pairing
//   Final    after the last game: "FINAL" (yellow) over the standings,
//            scrolling (5x14)
// During a game the normal scoreboard runs (DisplayModel::game_label).
#pragma once

#include <array>
#include <cstdint>
#include <string>

#include "display_ui/canvas.hpp"
#include "display_ui/display_model.hpp"

namespace beachref::tournament {
class Tournament;
}

namespace beachref::display {

struct TournamentView {
  enum class Screen : uint8_t { None, Pairing, Result, Final };
  Screen screen = Screen::None;
  int game = 0;   // next game's schedule number (Pairing / Result), 0 = none
  int total = 0;  // games in the tournament
  std::array<std::string, 2> left{};   // upper case; left[0] serves
  std::array<std::string, 2> right{};
  std::string sits;        // sitting out (Tunis), "" = nobody
  std::string result_label;  // finished game "1/15" (Result)
  std::string leaders;     // top three: "1 KIRILL 1W +8   2 VOLODYA ..."
  std::string standings;   // everybody, same form (Final)

  bool operator==(const TournamentView& o) const {
    return screen == o.screen && game == o.game && total == o.total && left == o.left && right == o.right &&
           sits == o.sits && result_label == o.result_label && leaders == o.leaders && standings == o.standings;
  }
  bool operator!=(const TournamentView& o) const { return !(*this == o); }
};

namespace tlayout {
inline constexpr uint64_t kResultScoreMs = 5000;  // the final score before the standings
inline constexpr uint64_t kServeAlternateMs = 3000;
}  // namespace tlayout

/// The screen for the tournament's phase: Final when finished, Result while
/// the game just won is still on the board (`match_over`), Pairing while
/// waiting for "next game", None during a game (and without a tournament).
TournamentView make_tournament_view(const tournament::Tournament& t, bool match_over);
/// "7/15" while a game is on (the scoreboard alternates it with the clock),
/// otherwise "".
std::string tournament_game_label(const tournament::Tournament& t);

/// When the Result screen hands over to the pairing (ms after it appeared):
/// the score for 5 s, then the leaders scroll past once.
uint64_t tournament_result_ms(const TournamentView& view);

/// Draws the screen `elapsed_ms` after it appeared, plus the status pixel
/// (model.device). Clears the canvas; no present().
void render_tournament(ICanvas& canvas, const DisplayModel& model, const TournamentView& view,
                       uint64_t elapsed_ms, uint64_t now_ms);

/// Owner state: remembers when the current screen appeared (the result
/// sequence and the marquees run from there).
class TournamentScreen {
 public:
  /// Latest view (every frame or after every change). A different screen,
  /// result or (while pairing) next game restarts the clock; changed text or
  /// a reorder during the result does not.
  void set(const TournamentView& view, uint64_t now_ms);
  bool active() const { return view_.screen != TournamentView::Screen::None; }
  const TournamentView& view() const { return view_; }
  void render(ICanvas& canvas, const DisplayModel& model, uint64_t now_ms) const;
  /// "tournament_pairing", "tournament_result", "tournament_standings"
  /// (result sequence, scrolling part), "tournament_final"; "" when inactive.
  const char* name(uint64_t now_ms) const;

 private:
  TournamentView view_;
  uint64_t since_ms_ = 0;
};

}  // namespace beachref::display
