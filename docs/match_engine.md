# MatchEngine — rules & API

`firmware/components/match_engine/` is the deterministic single source of truth
for score, sets, serve rotation, milestones and undo. Pure C++17: no ESP-IDF,
Arduino or FreeRTOS headers, no exceptions, no RTTI, no clock reads.

Header: [`match_engine/match_engine.hpp`](../firmware/components/match_engine/include/match_engine/match_engine.hpp)
· value types: [`match_engine/types.hpp`](../firmware/components/match_engine/include/match_engine/types.hpp)

## Configuration (`MatchConfig`)

| Field | Default | Notes |
|---|---|---|
| `win_points` | `21` | 1..255 |
| `win_by_two` | `true` | |
| `best_of_sets` | `1` | odd, 1..5 (1 or 3 in practice) |
| `deciding_set_points` | `15` | target of the last set when `best_of_sets > 1` |
| `point_cap` | `0` (none) | regular sets; must be > `win_points`, ≤ 255 |
| `deciding_set_point_cap` | `0` (none) | deciding set; must be > `deciding_set_points` |
| `side_switch_interval` | `-1` (auto) | auto = 7 when the set target ≥ 21, else 5; `0` = no side switches (no `SWITCH` banner, no `<-->` sign, no automatic swap, `points_until_side_switch` is `null`); `1..255` = every N points in every set |
| `side_switch_at` | `0` (off) | instead of the interval: switch once per set when a team first reaches this score (e.g. `6` in tournament games to `11`); `0..255` |
| `auto_swap_sides` | `true` | swap the board orientation at each side switch |
| `technical_timeout_enabled` | `true` | |
| `technical_timeout_at` | `21` | flagged at this set total, only in sets whose target ≥ it |
| `team_a` / `team_b` | `Team 1` `#00A0FF` / `Team 2` `#FF2020` | `players` = serving order, 0..8 players |
| `players_per_team` | `0` | players in a team entered without names (2 = 2v2): the server still rotates, the board shows the player number, the announcement says "player 2 (Team 1)". `0` = size from the name lists. When set, a team with names must list exactly this many. `team_size(t)` gives the result |
| `first_server` | `A` | serving team of set 1 |
| `timeouts_per_set` | `1` | team timeouts per team and set (FIVB beach); `0` = no limit, max 9 |

`start_match()` validates and returns `Status::InvalidConfig` (with a message)
without touching the running match if the config is bad.

**Changing settings mid-match** (`update_config(cfg, &error)`, the
`change_settings` tool, voice "play to fifteen"): before the first point
anything may change (the match restarts at 0-0, keeping sides, clock and a
"left serves" choice). After it only `win_points`, `deciding_set_points`, the
caps, `side_switch_interval`, `side_switch_at`, `auto_swap_sides`, the technical timeout and
`timeouts_per_set`, plus `best_of_sets` while no set is finished. The current
set must not already be won under the new rules (13-10 → "play to 11" is
refused; 16-15 → "play to 15" is fine with win-by-two). Set/match point and
deuce follow the new target at once. Side switches keep counting the set
total: 8 points played, "switch every 5" → next switch at 10. Not undoable:
undo only reverts points, and not past a change of the rules. Settings that are
already in force (or only a new first server) change nothing and keep undo.

**Team timeouts** (`take_timeout(team)`, `timeouts_taken(t)`,
`timeouts_left(t)`): counted per set in `SetRecord::timeouts`; `CapacityExceeded`
when none are left, `InvalidState` between sets and after the match. Undo keeps
timeouts taken after the undone point (same set). The 30 s countdown is the
caller's (`display::BannerDirector`), since the engine never reads a clock.
`status_json()` carries `timeouts` (this set) and `set_target`.

## Rules implemented

- **Set win:** first to the set target with a 2-point lead (or 1 if
  `win_by_two == false`). With a point cap, the first team to reach the cap
  wins even with a 1-point lead (21 capped at 23: 23-22 wins). Regular sets use
  `point_cap`, the deciding set `deciding_set_point_cap`.
- **Match win:** `best_of_sets / 2 + 1` sets.
- **Serve & rotation:** the rally winner serves next. A team's server index
  advances **only on a side-out** (serve passing to that team), cycling through
  its roster. A team that has not yet served in the set starts at its starting
  server (player 0 unless changed).
- **Who serves next:** `serving_team()`, `current_server_index()` and
  `current_server_name()` always describe the next rally. Between sets
  (`Phase::SetOver`) that is the next set's first server and its first
  player, even though the finished set's score is still shown.
- **New set:** rotation restarts; the first serving team alternates each set
  (A, B, A …) unless changed with `set_first_server()` at 0-0 or between sets:
  during `SetOver` it starts the next set right away (0-0) with that team
  serving (the voice referee and the watch ask "who serves first?" after each
  set). Otherwise the next `add_point()` starts the next set automatically.
- **Side switch:** `side_switch_due` when the set total is a multiple of the
  interval (never on the set-winning point). With `auto_swap_sides` (default
  on) the engine also swaps `left_team()` on that point; the `PointEvent`
  records `auto_swapped`, and undoing the point swaps the board back.
- **Technical timeout:** `technical_timeout_due` at total 21 in 21-point sets.
- **Milestones** (recomputed after every point, see `Milestones`):
  `side_out`, `side_switch_due`, `technical_timeout_due`, `deuce`
  (tied at target-1 or more with win-by-two, but not at cap-1 all, where the
  next point decides the set and both teams are on set point), `set_point[team]`,
  `match_point[team]`, `set_won`, `match_won`, `ace`, `serve_streak`
  (current server's run when ≥ 3, the run counts only points won while serving).

## Undo

Each `add_point()` pushes a full `MatchState` snapshot (trivially copyable, no
heap) plus an immutable `PointEvent`. `undo_last_point()` restores the snapshot,
so it reverts score, sets, set boundaries (including an auto-started next set),
serving team, rotation, streaks, stats and milestones exactly.

Not undoable by design: `reset_match()` (clears history), `start_match()`, and
manual `swap_sides()` / `set_left_team()` (physical court orientation, kept
outside the point history). An *automatic* swap belongs to its point and is
undone with it.

## Manual side switch

Which team is drawn on the left of the board is display orientation only:

- `swap_sides()` toggles it (the "Switch sides" button / `swap_sides` tool).
- `set_left_team(Team)` sets it absolutely and is idempotent, so a repeated
  voice command or webhook retry cannot flip the board back by accident.
- `left_team()` / `right_team()` read it; it is reported as `left_team` in both
  `to_json()` and `status_json()`.

Neither call changes score, serve, rotation, milestones or the undo log, and
both are allowed in any phase (including after the match). The
`side_switch_due` alert is never cleared by a swap; it belongs to the point that
triggered it. `reset_match()` keeps the orientation; `start_match()` resets it to
Team A on the left.

## Time

The engine never reads a clock. Pass a monotonic `now_ms` to `start_match()`,
`reset_match()`, `start_next_set()` and `add_point()`; it is used only for
durations in the summary. Omitting it (0) is fine for tests.

## JSON

| Method | Used by | Content |
|---|---|---|
| `to_json()` | web admin / simulator / display | config (incl. caps), `set_target`, `set_cap`, teams, set scores, serving player, server indices, `left_team`, side-switch countdown, milestones, `can_undo` |
| `status_json()` | `query_status` LLM tool | team names, score, sets, server, points until switch, `left_team`, set/match point, winner |
| `summary_json()` | post-match | per-set score, target, cap, duration, `progression` (e.g. `"AABAB…"`), longest serve run overall and per player, points by reason |

Teams are always keyed `"A"` / `"B"`; strings are UTF-8 with RFC 8259 escaping.

## Player registry

[`match_engine/player_registry.hpp`](../firmware/components/match_engine/include/match_engine/player_registry.hpp)
keeps the known players across matches, so names can be reused (admin UI
pickers, matching a spoken name to its stored spelling, per-player stats).

- `add(name)` is idempotent: names are trimmed and compared ASCII
  case-insensitively, so `" kirill "` finds `Kirill` and keeps the stored
  spelling. Non-ASCII letters are compared exactly (`Оля` ≠ `оля`).
- Names are 1–32 bytes of UTF-8 with no control characters; at most 64 players.
- IDs are stable and never reused, even after `remove()`, `clear()` or a reload.
- `record_match(engine, now_ms)` adds unknown rostered names and updates
  `matches_played`, `matches_won` (if the match is over) and
  `last_played_ms`. Call it once per finished or abandoned match.
- Persistence is the caller's job: save `to_json()` and restore with
  `from_json()`. Loading is all-or-nothing: on any error the current list is
  kept and the reason is returned. Unknown fields are ignored, so newer files
  stay readable.

```json
{"version":1,"next_id":5,"players":[
  {"id":2,"name":"Kirill","matches_played":3,"matches_won":2,"last_played_ms":123456}]}
```

## Mapping to the LLM tool contract

| Tool | Engine call |
|---|---|
| `start_match` | build `MatchConfig` (incl. `point_cap`, `deciding_set_point_cap`) → `start_match(cfg, now)` |
| `add_point {team, reason}` | `add_point(team, point_reason_from_string(reason), now)` |
| `undo_last_point` | `undo_last_point()` |
| `query_status` | `status_json()` |
| `swap_sides` | `swap_sides()` |
| `set_sides {left_team}` | `set_left_team(left_team)` |
| `reset_match` | `reset_match(now)` |
| `change_settings {...}` | copy of `config()` with the changes → `update_config(cfg)`; `first_server_team` → `set_first_server(team)` |
| `start_timeout {team?}` | `take_timeout(team)` when a team is given |
