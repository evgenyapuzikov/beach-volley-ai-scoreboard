// SPDX-License-Identifier: MIT
// Tournament core (docs/tournament.md).
#include <gtest/gtest.h>

#include <map>
#include <set>
#include <string>

#include "tournament/tournament.hpp"

using namespace beachref::tournament;

namespace {

Settings tunis() {
  Settings s;
  s.names = {"Irik", "Misha", "Kirill", "Zhenya", "Volodya"};
  return s;
}

Tournament started(const Settings& s = tunis()) {
  Tournament t;
  std::string why;
  EXPECT_TRUE(t.start(s, &why)) << why;
  return t;
}

bool has(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

/// Plays the current game: "next game", then the engine reports the end.
void play(Tournament& t, int left_score, int right_score) {
  ASSERT_TRUE(t.begin_game());
  ASSERT_TRUE(t.update(true, left_score, right_score));
}

}  // namespace

TEST(Tournament, TunisScheduleIsComplete) {
  Tournament t = started();
  ASSERT_EQ(t.games().size(), 15u);
  std::map<int, int> sits;
  std::set<std::string> matchups;
  for (const Game& g : t.games()) {
    ++sits[g.sits];
    std::set<int> players{g.pairs[0][0], g.pairs[0][1], g.pairs[1][0], g.pairs[1][1], g.sits};
    EXPECT_EQ(players.size(), 5u) << g.number;  // everyone once
    std::string p0 = std::to_string(std::min(g.pairs[0][0], g.pairs[0][1])) +
                     std::to_string(std::max(g.pairs[0][0], g.pairs[0][1]));
    std::string p1 = std::to_string(std::min(g.pairs[1][0], g.pairs[1][1])) +
                     std::to_string(std::max(g.pairs[1][0], g.pairs[1][1]));
    matchups.insert(std::min(p0, p1) + "v" + std::max(p0, p1));
  }
  for (int p = 1; p <= 5; ++p) EXPECT_EQ(sits[p], 3) << p;
  EXPECT_EQ(matchups.size(), 15u);  // every pair against every other pair once
  const Game& g2 = t.games()[1];   // the sheet's game 2: 1+3 v 2+5, 4 sits
  EXPECT_EQ(g2.pairs[0], (std::array<int, 2>{1, 3}));
  EXPECT_EQ(g2.pairs[1], (std::array<int, 2>{2, 5}));
  EXPECT_EQ(g2.sits, 4);
}

TEST(Tournament, GameFlowServerSidesAndUndo) {
  Tournament t = started();
  EXPECT_EQ(t.phase(), Phase::Waiting);
  Pairing p = t.pairing();  // game 1: player 1 serves from the left
  EXPECT_EQ(p.game, 1);
  EXPECT_EQ(p.server, 1);
  EXPECT_EQ(p.left, (std::array<int, 2>{1, 2}));
  EXPECT_EQ(p.right, (std::array<int, 2>{3, 4}));
  EXPECT_EQ(p.sits, 5);
  const std::string args = t.start_match_args();
  EXPECT_TRUE(has(args, R"("win_points":11)"));
  EXPECT_TRUE(has(args, R"("win_by_two":false)"));
  EXPECT_TRUE(has(args, R"("side_switch_at":6)"));
  EXPECT_TRUE(has(args, R"("team_a_name":"Irik+Misha")"));
  EXPECT_TRUE(has(args, R"("team_a_players":["Irik","Misha"])"));
  EXPECT_TRUE(has(args, R"("first_server_team":"A")"));

  EXPECT_FALSE(t.update(true, 11, 4));  // not playing yet: ignored
  ASSERT_TRUE(t.begin_game());
  EXPECT_EQ(t.phase(), Phase::Playing);
  EXPECT_FALSE(t.update(false, 3, 2));  // mid-game: nothing to record
  ASSERT_TRUE(t.update(true, 4, 11));   // left pair (1+2) lost 4:11
  EXPECT_EQ(t.games()[0].score, (std::array<int, 2>{4, 11}));
  EXPECT_EQ(t.phase(), Phase::Waiting);
  EXPECT_EQ(t.current_game(), 2);

  // Undo of the winning point before "next game": the game goes on.
  EXPECT_FALSE(t.update(false, 0, 0));         // a reset elsewhere does not reopen it
  EXPECT_FALSE(t.update(false, 0, 0, true));   // nor an undo in another match
  EXPECT_FALSE(t.update(false, 4, 10));        // nor the late result of the point before
  ASSERT_TRUE(t.update(false, 4, 10, true));
  EXPECT_EQ(t.phase(), Phase::Playing);
  EXPECT_EQ(t.current_game(), 1);
  EXPECT_FALSE(t.games()[0].played);
  ASSERT_TRUE(t.update(true, 4, 11));

  // Game 2 (1+3 v 2+5): player 5 sat out game 1, so he serves; his pair left.
  p = t.pairing();
  EXPECT_EQ(p.server, 5);
  EXPECT_EQ(p.left, (std::array<int, 2>{5, 2}));
  EXPECT_EQ(p.right, (std::array<int, 2>{1, 3}));
  play(t, 3, 11);  // the left pair 5+2 lost: pairs[0] is 1+3 -> 11:3
  EXPECT_EQ(t.games()[1].score, (std::array<int, 2>{11, 3}));
}

TEST(Tournament, PlayersSheetGivesTheSameStandings) {
  // The players' spreadsheet after 10 games (differences from pairs[0]'s side).
  Tournament t = started();
  const int scores[10][2] = {{4, 11}, {11, 3}, {11, 10}, {4, 11}, {5, 11},
                             {11, 10}, {6, 11}, {8, 11}, {11, 10}, {11, 10}};
  std::string why;
  for (int g = 0; g < 10; ++g) ASSERT_TRUE(t.correct(g + 1, scores[g][0], scores[g][1], false, &why)) << why;
  const auto st = t.standings();
  std::map<int, Standing> by;
  for (const Standing& s : st) by[s.player] = s;
  EXPECT_EQ(by[1].wins, 4);   // Irik
  EXPECT_EQ(by[1].diff, -11);
  EXPECT_EQ(by[2].wins, 2);   // Misha
  EXPECT_EQ(by[2].diff, -24);
  EXPECT_EQ(by[3].wins, 5);   // Kirill
  EXPECT_EQ(by[3].diff, 20);
  EXPECT_EQ(by[4].wins, 3);   // Zhenya
  EXPECT_EQ(by[4].diff, 1);
  EXPECT_EQ(by[5].wins, 6);   // Volodya
  EXPECT_EQ(by[5].diff, 14);
  EXPECT_EQ(st[0].player, 5);
  EXPECT_EQ(by[5].place, 1);
  EXPECT_EQ(by[3].place, 2);
  EXPECT_EQ(by[1].place, 3);
  EXPECT_EQ(by[4].place, 4);
  EXPECT_EQ(by[2].place, 5);
  EXPECT_EQ(t.diff(t.games()[0], 1), -7);
  EXPECT_EQ(t.diff(t.games()[0], 5), 0);  // sat out
  EXPECT_EQ(t.current_game(), 11);       // the next unplayed game
}

TEST(Tournament, SharedPlaces) {
  Tournament t = started();
  std::string why;
  ASSERT_TRUE(t.correct(1, 11, 5, false, &why));  // 1+2 beat 3+4 by 6
  const auto st = t.standings();
  std::map<int, int> place;
  for (const Standing& s : st) place[s.player] = s.place;
  EXPECT_EQ(place[1], 1);
  EXPECT_EQ(place[2], 1);  // equal wins and difference: shared
  EXPECT_EQ(place[5], 3);  // 0 wins, 0 difference
  EXPECT_EQ(place[3], 4);
  EXPECT_EQ(place[4], 4);
}

TEST(Tournament, ReorderForALatePlayer) {
  Tournament t = started();
  play(t, 11, 5);  // game 1 (5 sits), player 1 served
  std::string why;
  EXPECT_FALSE(t.play_next(1, &why));  // played already
  EXPECT_FALSE(t.play_next(99, &why));
  ASSERT_TRUE(t.play_next(6, &why));   // 1+3 v 2+4: 5 sits out again
  const Pairing p = t.pairing();
  EXPECT_EQ(p.game, 6);
  // The previous sitter (5) does not play: the least first-servers, lowest number.
  EXPECT_EQ(p.server, 2);
  EXPECT_EQ(p.left, (std::array<int, 2>{2, 4}));
  play(t, 11, 9);
  EXPECT_EQ(t.current_game(), 2);  // back to the schedule order
  ASSERT_TRUE(t.begin_game());
  EXPECT_FALSE(t.play_next(3, &why));  // only between games
}

TEST(Tournament, DetachedByAnotherMatch) {
  Tournament t = started();
  ASSERT_TRUE(t.begin_game());
  ASSERT_TRUE(t.detach());  // someone started an ordinary match mid-game
  EXPECT_EQ(t.phase(), Phase::Waiting);
  EXPECT_EQ(t.current_game(), 1);
  EXPECT_FALSE(t.games()[0].played);
  EXPECT_FALSE(t.update(true, 11, 3));  // that match's result is not recorded
  play(t, 11, 3);
  ASSERT_TRUE(t.detach());
  EXPECT_FALSE(t.update(false, 11, 2, true));  // no reopening by the other match's score
  EXPECT_EQ(t.phase(), Phase::Waiting);
  EXPECT_FALSE(t.detach());
}

TEST(Tournament, FourPlayerRoundsRotateTheServer) {
  Settings s;
  s.format = Format::Rounds4;
  s.names = {"A1", "B2", "C3", "D4"};
  s.rounds = 2;
  Tournament t = started(s);
  ASSERT_EQ(t.games().size(), 6u);
  int expected = 1;
  while (t.phase() == Phase::Waiting) {
    EXPECT_EQ(t.pairing().server, expected) << "game " << t.current_game();
    EXPECT_EQ(t.pairing().sits, 0);
    play(t, 11, 7);
    expected = expected % 4 + 1;
  }
  EXPECT_EQ(t.phase(), Phase::Finished);
  EXPECT_EQ(t.pairing().game, 0);
}

TEST(Tournament, CorrectionsAndEnd) {
  Tournament t = started();
  play(t, 11, 4);
  std::string why;
  ASSERT_TRUE(t.begin_game());
  EXPECT_FALSE(t.correct(2, 11, 3, false, &why));  // in progress: on the scoreboard
  ASSERT_TRUE(t.correct(1, 9, 11, false, &why));   // the other pair won after all
  EXPECT_EQ(t.games()[0].score, (std::array<int, 2>{9, 11}));
  EXPECT_FALSE(t.correct(1, 5, 5, false, &why));
  ASSERT_TRUE(t.correct(1, 0, 0, true, &why));     // back to not played
  EXPECT_FALSE(t.games()[0].played);
  t.end();
  EXPECT_EQ(t.phase(), Phase::Finished);
  EXPECT_EQ(t.current_game(), 0);
}

TEST(Tournament, FinishedTournamentReopensWhenAResultIsCleared) {
  Settings s;
  s.format = Format::Rounds4;
  s.names = {"A1", "B2", "C3", "D4"};
  s.rounds = 1;
  Tournament t = started(s);
  for (int i = 0; i < 3; ++i) play(t, 11, 2);
  ASSERT_EQ(t.phase(), Phase::Finished);
  std::string why;
  ASSERT_TRUE(t.correct(2, 0, 0, true, &why));
  EXPECT_EQ(t.phase(), Phase::Waiting);
  EXPECT_EQ(t.current_game(), 2);
}

TEST(Tournament, JsonRoundTrip) {
  Settings s = tunis();
  s.started_at = 1700000123;  // names the tournament's history entry
  Tournament t = started(s);
  play(t, 11, 6);
  ASSERT_TRUE(t.begin_game());
  const std::string text = t.to_json();
  Tournament back;
  std::string why;
  ASSERT_TRUE(back.from_json(text, &why)) << why;
  EXPECT_EQ(back.to_json(), text);
  EXPECT_EQ(back.phase(), Phase::Playing);
  EXPECT_TRUE(has(text, R"("standings":[)"));
  EXPECT_TRUE(has(text, R"("started_at":1700000123,)"));
  EXPECT_EQ(back.settings().started_at, 1700000123u);
  EXPECT_TRUE(has(text, R"("pairing":{"game":2)"));
  EXPECT_TRUE(has(text, R"("score":[11,6],"order":1,"first_server":1,"left_pair":0,"diffs":[5,5,-5,-5,0])"));
  Tournament none;
  ASSERT_TRUE(none.from_json(R"({"phase":"none"})", &why));
  EXPECT_EQ(none.phase(), Phase::None);
  EXPECT_FALSE(none.from_json("nonsense", &why));
}

TEST(Tournament, RejectsBadSettings) {
  std::string why;
  Tournament t;
  Settings s = tunis();
  s.names.pop_back();
  EXPECT_FALSE(t.start(s, &why));
  EXPECT_TRUE(has(why, "5 players"));
  s = tunis();
  s.names[0] = "Ирик";  // Latin only (the panel's font)
  EXPECT_FALSE(t.start(s, &why));
  s = tunis();
  s.names[0] = "Abcdefghijk";  // 11 characters
  EXPECT_FALSE(t.start(s, &why));
  s = tunis();
  s.names[4] = "irik";  // the same player twice
  EXPECT_FALSE(t.start(s, &why));
  EXPECT_TRUE(has(why, "two players"));
  s = tunis();
  s.switch_at = 11;
  EXPECT_FALSE(t.start(s, &why));
  s = tunis();
  s.win_points = 15;
  s.switch_at = 8;
  EXPECT_TRUE(t.start(s, &why)) << why;
  EXPECT_EQ(t.phase(), Phase::Waiting);
}

TEST(Tournament, StartMatchArgsWithoutAGameIsEmpty) {
  Tournament t;  // nothing started: no game, no players
  EXPECT_EQ(t.start_match_args(), "{}");
}
