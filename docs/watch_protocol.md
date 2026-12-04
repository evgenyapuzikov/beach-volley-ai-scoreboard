# Watch protocol (v1)

How a watch app (first: our own Garmin Connect IQ app, `watch/garmin/`)
scores on the board. The board is the **single source of truth**
(CLAUDE.md invariant #1): the watch sends *intents* ("point for team A",
"undo"), the board applies them through the same tool contract as voice and
buttons (banners, side switches, commentary all fire), and every reply carries
the board's compact state for the watch to show. The watch never computes the
score from rules.

The Garmin app lives in [`watch/garmin/`](../watch/garmin/README.md).

Transports:

- **HTTPS** (`POST /watch`, this document): through Garmin Connect on the
  phone. Used by the cloud demo; needs a publicly trusted certificate, so it
  cannot reach a board on a phone hotspot directly.
- **Bluetooth LE** ([watch_ble.md](watch_ble.md), planned for phase 4C): the
  product's link, watch straight to the board, no phone or server; the same
  intents and state in 20-byte binary frames, plus pairing.

Implemented once in `firmware/components/admin_core` (`AdminCore::watch`),
so the board, the simulator and the cloud demo all speak it.

## Request

`POST /watch`, `Content-Type: application/json`:

```json
{"v": 1, "id": "inst2-7f3a", "seq": 17, "do": "point", "team": "A"}
```

| Field | | |
|---|---|---|
| `v` | required | protocol version, `1` |
| `id` | optional | the watch, 1–32 characters (default `"watch"`); each watch has its own `seq` counter |
| `seq` | required except `sync` | positive integer, +1 per new action. A request whose `seq` is not higher than the last one the board applied for this `id` is **not applied again** (`"dup": true`): retries after a lost reply are safe |
| `do` | required | `point` (needs `team`), `undo`, `timeout` (optional `team`: counted, 1 per team per set), `end_timeout`, `timer` (break timer, needs `seconds` 10..600), `stop_timer`, `new_match` (0-0 with the same teams and settings; the watch asks first), `settings` (see below), `next_game` (tournament: starts the game waiting on the board, [tournament.md](tournament.md)), `sync` (state only) |
| `team` | | `"A"` or `"B"`: the board's team ids. The watch maps "us / them" to these itself (setting "my team") |

The board remembers the last `seq` of up to 8 watches, in memory (a board
restart forgets them: keep `seq` increasing across app restarts by storing it
on the watch).

## Reply

Always `200` once the request is understood, even if the action failed, so
the watch can resync from `s`:

```json
{"ok": true, "v": 1, "seq": 17, "dup": false,
 "s": {"a": 12, "b": 10, "sa": 1, "sb": 0, "set": 2, "to": 21,
       "srv": "A", "p": 2, "left": "B", "na": "Sharks", "nb": "Gulls",
       "sp": "A", "mp": null, "sw": false, "ta": 0, "tb": 1, "tl": 25, "bt": null, "el": 1312, "win": null}}
```

Failed action: `"ok": false, "error": "no timeouts left for Sharks in this set"`
(or `match_over`, `nothing_to_undo`, ...), plus `s`. `sync` replies have no
`seq` / `dup`.

| `s` field | Meaning |
|---|---|
| `a`, `b` | points of team A / B in the current set |
| `sa`, `sb` | sets won |
| `set`, `to` | set number (1-based), points to win this set |
| `srv`, `p` | serving team; serving player's number in that team's order (`0` = no player numbers) |
| `left` | team on the left of the board (after side switches) |
| `na`, `nb` | team names |
| `sp`, `mp` | team on set point / match point: `"A"`, `"B"`, `"AB"` (both) or `null` |
| `sw` | the last point made a side switch due |
| `ta`, `tb` | team timeouts taken in this set |
| `tl` | seconds left of the team timeout countdown on the board, or `null` |
| `bt` | seconds left of the break timer on the board (e.g. between sets), or `null` |
| `el` | match time in seconds, as the board's clock shows it (stops at the match end), or `null` |
| `win` | match winner `"A"` / `"B"`, or `null` |
| `bo`, `si`, `sat`, `pp` | match settings: best of (1/3/5), side switch interval (`-1` standard 7/5, `0` never, `N`), once-per-set switch at this team score (`0` = none; when set it replaces `si`), players per team (`0` = no numbers) |
| `tg`, `tq`, `tp` | tournament ([tournament.md](tournament.md)), all `null` outside one: game number / total (`"7/15"`; while waiting, the next game); `true` while the board waits for `next_game`; player numbers of team A and team B in the game on the board (`"13\|25"`, server's pair first; while a result is shown, that game's players) |

Short keys keep replies small for watch memory (an Instinct 2 watch app has
96 KB).

Errors that mean "fix the request" are `4xx` with `{"ok": false, "error"}`:
`400` (bad JSON, version, `seq`, `do`, `team`), `401` (token), `405` (not POST).

## Match settings

`{"v": 1, "seq": 9, "do": "settings", "win_points": 15, "side_switch_interval": 5}`
changes the board's match like the voice "play to fifteen" (the
`change_settings` tool and its rules): any of `win_points`, `best_of_sets`,
`side_switch_interval` (`-1` = standard 7/5, `0` = never, `N` = every N), `side_switch_at` (`N`: one switch per
set, when a team first reaches N; `0` = off; an interval alone turns it off),
`players_per_team`, and `team` for the
first serving team. Points and side switches apply mid-match; players only
before the first point; `team` (first server) at 0-0 of a set or between sets,
where it starts the next set (else `"ok": false` with the reason). The watch
sends `new_match` then `{"do": "settings", "team": ...}` when "New match" is
chosen ("We serve / They serve", also START after the match), and the
`settings` intent after each set ("Next set: serve").

## Token

The endpoint is open because a watch cannot log in.
On a public URL (cloud demo) set a **token** on the admin page
(`PUT /api/v1/watch {"token": "..."}`, PIN; write-only, kept as a secret).
Then `/watch` needs it, as header
`X-BeachRef-Token: <token>` or query `?token=<token>` (for apps that can only
set a URL). `"token": ""` removes it. On the board the token is kept in its
secret storage; the simulator / cloud demo keeps secrets in memory only, so
there set it with `--watch-token` / `BEACHREF_WATCH_TOKEN` (applied at every
start, [deploy.md](deploy.md)).

## Watch behaviour (guidance for the app)

- Store the next `seq` on the watch (`Application.Storage`).
- One request in flight at a time; queue presses while waiting. On no reply,
  retry the same `seq`; the board will not apply it twice.
- Show `s` as received; after a failed action show `error` briefly.
- Tournament: START sends `next_game` while `tq` is true. With the setting
  "Tournament player #", "us" is the team holding that number in `tp`.
- With no board URL set, the Garmin app scores standalone (same state
  format, `watch/garmin/source/LocalBoard.mc`); it does not mix the two: with a
  URL, only the board's state counts.
