// SPDX-License-Identifier: MIT
//
// Tournament core (docs/tournament.md): "Tunis" for 5 players (15 games,
// every pair against every pair once, one player sitting out) and rounds for
// 4 players (3 games per round). Pure C++17, no platform headers.
//
// The tournament plans and records; each game is an ordinary match in the
// MatchEngine, started by the owner with start_match_args() (the tool
// contract) and reported back with update() after every tool result. The
// owner (AdminCore) persists to_json() and serves the REST API.
//
// Players are numbered 1..N in the order entered.
#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace beachref::tournament {

enum class Format { Tunis5, Rounds4 };

struct Settings {
  Format format = Format::Tunis5;
  std::vector<std::string> names;  // Latin letters, 5 (Tunis) or 4 (rounds)
  int win_points = 11;             // first to this wins (no two-point lead)
  int switch_at = 6;               // one side switch at this team score; 0 = none
  int rounds = 3;                  // 4-player format only
  uint64_t started_at = 0;         // Unix seconds, set by the owner (0 = unknown); names its history entry
};

/// One scheduled game: two pairs of player numbers.
struct Game {
  int number = 0;                   // 1-based, schedule order
  std::array<std::array<int, 2>, 2> pairs{};
  int sits = 0;                     // player sitting out (Tunis), 0 = none
  bool played = false;
  std::array<int, 2> score{};       // points of pairs[0], pairs[1]
  int order = 0;                    // 1.. = when it was played; 0 = not played
  int first_server = 0;             // player who served first (once begun)
  int left_pair = 0;                // pairs index that started on the left (served first)
};

enum class Phase {
  None,      // no tournament
  Waiting,   // the next pairing is shown; "next game" starts it
  Playing,   // the game is on in the engine
  Finished,  // all games played (or ended early)
};

/// The next (or current) game as the players see it: the serving pair on the
/// left, the server first in it; the receiving pair lower number first.
struct Pairing {
  int game = 0;                  // schedule number
  std::array<int, 2> left{};     // [0] serves first
  std::array<int, 2> right{};
  int server = 0;
  int sits = 0;
};

struct Standing {
  int player = 0;
  int wins = 0;
  int diff = 0;  // sum of point differences
  int played = 0;
  int place = 0; // shared on equal wins and difference
};

class Tournament {
 public:
  static constexpr int kMaxNameLength = 8;

  /// Starts a new tournament (replaces any). False with a reason on bad
  /// settings. Phase becomes Waiting with the first game.
  bool start(const Settings& settings, std::string* error);
  /// Ends early: standings over the games played; phase Finished.
  void end();
  /// Forgets the tournament (phase None).
  void clear();

  Phase phase() const { return phase_; }
  const Settings& settings() const { return settings_; }
  const std::vector<Game>& games() const { return games_; }
  int current_game() const { return current_; }  // schedule number, 0 = none
  /// The game just finished, while an undo can still reopen it (until the
  /// next game starts); 0 = none.
  int last_finished() const { return last_finished_; }
  Pairing pairing() const;                       // of current_game()

  /// start_match tool arguments (JSON object) for the current game.
  std::string start_match_args() const;
  /// "Next game": Waiting -> Playing. False if not waiting. The owner then
  /// runs start_match with start_match_args().
  bool begin_game();

  /// After every engine change: the engine's phase and score (team A = the
  /// left pair at the start of the game, B = the right pair). Records the
  /// result when the game is won; `undo` (the change was an undo) of the
  /// winning point before "next game" reopens it. True if the tournament
  /// changed.
  bool update(bool match_over, int score_a, int score_b, bool undo = false);

  /// A match the tournament did not start took over the scoreboard: a game
  /// in progress goes back to waiting (not played), and the game just
  /// finished can no longer be reopened by an undo. True if anything changed.
  bool detach();

  /// Plays game `number` next (only while waiting, only an unplayed game).
  bool play_next(int number, std::string* error);
  /// Corrects a played game's score (pairs[0], pairs[1]) or, with
  /// `unplayed`, makes it unplayed again. Not the game in progress.
  bool correct(int number, int score0, int score1, bool unplayed, std::string* error);

  std::vector<Standing> standings() const;  // place order
  /// Difference of `player` in `game` (0 if he sat out or it is unplayed).
  int diff(const Game& game, int player) const;

  std::string to_json() const;  // the whole tournament (persistence and the API)
  bool from_json(const std::string& json, std::string* error);

  static const char* to_string(Phase p);
  static const char* to_string(Format f);

 private:
  Game* find(int number);
  const Game* find(int number) const;
  int next_unplayed() const;
  int played_count() const;
  const Game* last_played() const;
  int choose_server(const Game& g) const;
  void advance();  // after a result: the next game, or Finished

  Phase phase_ = Phase::None;
  Settings settings_;
  std::vector<Game> games_;
  int current_ = 0;
  int last_finished_ = 0;  // game just finished, reopenable until "next game"
};

}  // namespace beachref::tournament
