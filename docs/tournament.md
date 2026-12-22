# Tournaments: "Tunis" for 5 players, rounds for 4

Status: **built** (all parts of section 11). The decisions on the open points are in section 12. Code:
`firmware/components/tournament/` (core), `admin_core` (REST API, owner
tools, watch fields), `display_ui/tournament_screen.hpp` (panel), the
Tourney tab of the admin page.

## 1. What it is

A small tournament run by the board itself: it knows the schedule, tells the
players who plays with whom and on which side, counts each game like a normal
match, keeps the results table and announces intermediate and final
standings. The phone's admin page starts it, shows the table, and allows
corrections. The watch scores as usual; all the tournament logic is on the
board.

Two formats:

| | Tunis (5 players) | Rounds (4 players) |
|---|---|---|
| Games | 15: every "pair vs pair" once; one player sits out each game | 3 per round (1+2 v 3+4, 1+3 v 2+4, 1+4 v 2+3), N rounds |
| Sitting out | each player 3 times (order 5, 4, 3, 2, 1, three times) | nobody |
| First server | game 1: player 1; then **the player who sat out the previous game** | **rotates through the players**: game k → player ((k − 1) mod 4) + 1 |
| Typical length | about 2 hours (≈ 8 min per game to 11) | depends on N |

## 2. Game rules (both formats)

- **Points to win:** 11 by default, or 15 (chosen at the start). **No two-point
  lead:** the first team to reach the target wins (11:10 is a win).
- **One set per game.**
- **Side switch: once**, when either team reaches 6 (default for 11; e.g. 8 for
  15; or none). Chosen at the start.
- **Sides at the start of each game: the serving team is on the left.**
- **Server order in a team:** the first server's partner is the team's second
  server, alternating on side-outs as usual. The receiving team's first server
  is the lower player number.
- **Game point:** a banner at game point (e.g. 10:7 in a game to 11), and
  **`LAST POINT`** at 10:10 (no two-point lead: the next point wins).

## 3. The Tunis schedule

Fixed order (yellow team / green team / sits out), as in the players'
spreadsheet; yellow and green only label the two teams, the sides follow the
serve (section 2).

| Game | Team | Team | Sits |
|---|---|---|---|
| 1 | 1+2 | 3+4 | 5 |
| 2 | 1+3 | 2+5 | 4 |
| 3 | 1+5 | 2+4 | 3 |
| 4 | 1+4 | 3+5 | 2 |
| 5 | 2+3 | 4+5 | 1 |
| 6 | 1+3 | 2+4 | 5 |
| 7 | 1+2 | 3+5 | 4 |
| 8 | 1+4 | 2+5 | 3 |
| 9 | 1+5 | 3+4 | 2 |
| 10 | 2+4 | 3+5 | 1 |
| 11 | 1+4 | 2+3 | 5 |
| 12 | 1+5 | 2+3 | 4 |
| 13 | 1+2 | 4+5 | 3 |
| 14 | 1+3 | 4+5 | 2 |
| 15 | 2+5 | 3+4 | 1 |

## 4. How a tournament runs

1. **Start (phone, admin page → Tournament):** format (Tunis / Rounds), player
   names (Latin letters, up to 8 characters; numbers 1–5 in the order
   entered), points to win (11 / 15), side switch (at 6 / at 8 / none), rounds
   (4-player format). **Start.**
2. **Before each game** (also right after Start): the panel shows the pairing
   with names and sides, e.g. left `IRIK KIRILL`, right `MISHA VOLODYA`,
   sitting out `ZHENYA`, and who serves. Nothing is spoken yet. A point
   scored here without "next game" belongs to an ordinary match: the
   scoreboard comes back and the tournament waits aside until "next game".
3. **"Next game"** (voice "next game", the watch's START, or the phone):
   the board speaks the pairing with player numbers: *"Game two. Player five
   with player two on the left, player one with player three on the right.
   Player five serves. Player four sits out."* The panel switches to the scoreboard at 0:0.
4. **The game:** scored like any match (voice, watch, phone). Side switch,
   set point and game point banners as usual; undo works.
5. **Game over:** the panel shows the result (`11:7`) and short standings, and
   until "next game", undoing the last point reopens the game. The board
   reports the pairing and leader when asked (*"standings"*, *"what game"*) or
   when starting the next game. Then the next pairing is shown (step 2).
6. **After the last game:** final standings are shown on the panel (names and
   places, scrolling) and in full on the phone, and spoken on request
   (*"standings"* → *"Tournament over. Place 1: player 5, 6 wins…"*).

The players can also ask at any time: "standings", "who sits out", "who
serves", "what game" (voice) or look at the phone.

## 5. Results table and standings

The phone shows a table like the players' spreadsheet:

- one row per player (number, name), one column per game;
- each cell: that player's **difference** in that game (11:5 → +6 for both
  winners, −6 for both losers), coloured by team; sitting out is marked;
  unplayed games are empty;
- **Wins**, **Points diff** (sum of the differences), **Place**;
- under each column, the game's score (e.g. `11:7`).

**Places:** by wins, then by points difference; players equal on both
**share the place** (e.g. 1, 2, 2, 4, 5).

The board computes the table; the page only displays it.

## 6. Changing the order of games

The admin page lists the games not played yet; **"Play next"** on any of them
makes it the next game (e.g. when a player is late, play the games he sits
out first). Each player sits out only **3** games in the Tunis format, so at
most 3 games can be played without one player.

First server when the order changes: the player who sat out the previous
game, if he plays in this game; otherwise (the same player sits out again),
the player who has served first least often so far, lowest number first.

## 7. Corrections

On the admin page, any finished game's score can be edited (e.g. 11:7 →
11:8, or the other team won); the table and standings are recomputed at
once. A game can also be reset to "not played". The game in progress is
corrected on the scoreboard itself (undo), not in the table.

## 8. Panel screens

ASCII only (the panel's font has no Cyrillic), names as entered.

| Screen | Content |
|---|---|
| Pairing (before a game) | four 5×7 lines: left pair (server first) in team A's colour, right pair in team B's colour, `SITS ZHENYA` (Tunis) or `GAME 2/9` (4 players), and `SERVE IRIK` alternating every 3 s with `GAME 2/15`; a line too long for the panel starts at the left edge and slides to its end |
| Scoreboard (during a game) | the normal scoreboard; the bottom centre alternates the match clock with the game number (`7/15`) every 3 s; `LAST POINT` banner at 10:10 |
| Result (after a game) | the final score in the big digits for 5 s (game `1/15` small below), then the top three scroll past once (`1 VOLODYA 6W +14` …), then the next pairing |
| Final | `FINAL` over all places scrolling |

An ordinary match started on the board (voice "new match", the page) takes
the board back from the tournament: a game in progress goes back to waiting
and is not recorded. "Next game", Play next or a new tournament bring the
tournament screens back.

## 9. Voice

Offline (fixed phrases, no AI), with pre-recorded clips that use **player
numbers**: "next game", "standings", "who sits out", "what game"; "who
serves" and "score" work as in any match. New clips: "game", "on the left",
"on the right", "with", "player", "leads with", "wins", "sits out",
"tournament over", "place", "first" … "fifth".

Local commands ([local_commands.md](local_commands.md)): `next game`,
`standings`, `who sits out`, `what game`.

AI referee (online): tools `tournament_status` (schedule, results,
standings, next game) and `next_game` (tools.json `"handled_by":
"tournament"`: answered by `AdminCore::tournament_tool`, not the
ToolDispatcher); starting a tournament stays on the phone.

## 10. Watch (minimal changes)

The watch keeps scoring through the watch protocol; the board does the rest.

- **Protocol:** new intent `next_game`; the compact state gains `tg` (game
  number / total, e.g. `"7/15"`, null outside a tournament), `tq`
  (waiting for "next game": true/false) and `tp` (the players of team A and
  team B, e.g. `"13|25"`).
- **Watch app:**
  - a setting "Tournament player #" (1–5, or none); when set, "us" / "them"
    follow the team that player is in, game by game (`tp`); when not set, the
    watch uses left / right;
  - START sends `next_game` while the board waits for it (`tq`);
  - the status line shows `G7/15` between the other messages.
- No tournament in watch-only mode (the logic stays on the board).
- Bluetooth: op `0x19` next game; the Info frame carries the tournament
  fields ([watch_ble.md](watch_ble.md)).

## 11. Parts to build

1. **Engine** (`match_engine`): side switch **once, at a team score**
   (`side_switch_at` per match; the current rule switches every N points of
   the combined score). Tests.
2. **Tournament core** (new, pure C++17, host-tested; e.g.
   `firmware/components/tournament/`): formats and schedules, the current
   game and its state (waiting / playing / finished), first server and
   sides, results, corrections, order changes, the table and standings with
   shared places; starts each game in `MatchEngine` (team names from the
   players, first server, rules) and records the result when the match is
   won. JSON state, saved through the store, so a board restart resumes the
   tournament. The board does not keep the match itself: a game that was
   being played is waiting again after a restart ("next game" starts it from
   0:0, or enter its result on the phone). Tests with the players' sheet as a case.
3. **REST API** (`admin_core`, documented in [rest_api.md](rest_api.md)):
   `GET /tournament` (setup, games, table, standings, state),
   `POST /tournament` (start), `POST /tournament/next`,
   `POST /tournament/order` (play a given game next),
   `PUT /tournament/games/{n}` (correct or reset a result),
   `DELETE /tournament` (end). Starting and corrections need the PIN when
   one is set; "next" is open like the score controls.
4. **Admin page:** the Tournament section (start form, live table, Play
   next, corrections, end).
5. **Panel:** the screens in section 8 (`display_ui`, golden tests).
6. **Voice:** local commands and clips (section 9), `tournament_status` /
   `next_game` tools in `prompts/tools.json` and the dispatcher; docs
   regenerated.
7. **Watch protocol and app:** section 10.
8. **Simulator:** all of it on the simulator page and the cloud demo.
9. **History:** a finished tournament is kept as one history entry (table and
   standings; also one ended with games played), and its games get no
   entries of their own; the player registry counts each game as a match
   (`GET /history`, [rest_api.md](rest_api.md)).

Order of work: 1 → 2 → 3 → 4 (usable from the phone and the simulator), then
5, 6, 7.

## 12. Decisions (2026-12-02)

1. The receiving team's first server is the lower player number.
2. After an order change, when the previous game's sitter sits out again, the
   first server is the player who has served first least often so far
   (lowest number first).
3. 4-player rounds: the number of rounds is chosen at the start, default 3
   (9 games).
4. Game point gets a banner, and 10:10 in a game to 11 (no two-point lead)
   shows `LAST POINT`.
5. Ending early gives the standings over the games played so far.
