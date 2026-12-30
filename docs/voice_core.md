# voice_core — LLM tools and commentary policy

`firmware/components/voice_core/` is the pure C++17 part of the voice referee.
The LLM only *requests* actions through tool calls; this component executes
them on the `MatchEngine` and tells the LLM what to say. Audio, wake word and
the LLM transport live elsewhere (`voice_agent/` on the device,
`simulator/voice/` on the desktop).

## Tool contract

[`prompts/tools.json`](../prompts/tools.json) is the single source of truth
(JSON Schema parameters). `tests/voice_core` checks that `ToolDispatcher`
implements exactly those tools and accepts every declared parameter.

| Tool | Effect |
|---|---|
| `start_match` | new match from the given settings (defaults otherwise) |
| `add_point {team, reason?}` | award a rally |
| `undo_last_point` | exact undo |
| `query_status` | read-only |
| `swap_sides` / `set_sides {left_team}` | board orientation |
| `reset_match` | back to 0-0 |
| `show_text {text, seconds?}` | running line on the board (≤ 50 ASCII chars) |
| `show_climate` | box temperature / humidity on the board for 8 s, plus a fixed sentence that says the box reads hotter than the air |
| `change_settings {win_points?, side_switch_interval?, best_of_sets?, players_per_team?, first_server_team?}` | settings of the running match (`MatchEngine::update_config`): anything before the first point, later only target, side switches and (until a set is finished) best of. A point cap below a new target is dropped. Result: `settings` + announcement ("Sets to 15 points, one set. Sides switch every 5 points. ...") |
| `start_timeout {team?, seconds?}` | team timeout: the engine counts it (1 per team per set, `timeouts_per_set`; "no timeouts left for ..." otherwise), the owner shows the countdown (`ToolResult::timeout`, 30 s, 10..120). Without a team: countdown only |
| `end_timeout` | ends the countdown early (the timeout still counts); a new point ends it too |
| `start_timer {seconds}` | break timer (between sets): 10..600 s, `ToolResult::timeout` with `is_break`; the owner shows `m:ss` (`BannerDirector::start_break`). Announcement "Break, 3 minutes." A point, `stop_timer` / `end_timeout` or a team timeout ends it; `break_seconds_left(now)` mirrors it and `query_status` adds `timer_seconds_left` and "Break: 1 minute 30 seconds left." |
| `stop_timer` | ends the break timer (or a timeout countdown) early, no whistle |
| `pair_watch {seconds?}` | Bluetooth watch pairing window (default 120 s, 10..600): result `pairing.seconds`; `AdminCore::on_tool_result` opens it, a point closes it ([watch_ble.md](watch_ble.md)) |
| `show_address` | the owner shows its address screen (IP, `beachref.local`) for 15 s |
| `set_commentary {level}` | `CommentaryPolicy` level: `silent` / `helpful` / `trash_talk`; stored as the admin `commentary` setting (`AdminCore::on_tool_result`) |
| `change_brightness {step? \| percent?}` | panel brightness setting: `step` (e.g. ±15 points, voice "brighter" / "dimmer") from the value in use, or an absolute `percent`; clamped to 5..100. The owner keeps `set_brightness_percent()` current; `AdminCore::on_tool_result` stores the result as `brightness_day` or `brightness_sunset` (whichever mode is active) and sends it to the panel. Overheat dimming still applies on top |

## Tool results

`ToolDispatcher::call(name, args_json, now_ms)` returns a `ToolResult` whose
`json` is handed back to the LLM as the function response:

```json
{"ok":true,"tool":"add_point",
 "status":{...query_status...},
 "announcement":"Sharks 12, Gulls 10. Kirill (Sharks) to serve. Switch sides.",
 "events":{"side_out":true,"side_switch_due":true,"set_point":[],"match_point":[],
           "deuce":false,"set_won":false,"match_won":false,"ace":false,"serve_streak":0,...},
 "commentary":{"level":"helpful","speak":true,"banter":true,"reason":"side switch",
               "instruction":"Announce the score and the server, then add one short line of banter (side switch)."}}
```

- `announcement` is computed by the engine: scores, deuce, set/match point,
  server, serve streaks, side switch, technical timeout, set and match
  results. The LLM must take scores from it (CLAUDE.md invariant #1).
- Errors: `{"ok":false,"tool":"...","error":"..."}`, e.g. `match_over`,
  `nothing_to_undo`, `"team" must be "A" or "B"`.
- `show_climate` returns `{"climate":{"temperature_c","humidity_pct","where"} | null,
  "announcement"}` from the reading the owner passed with
  `set_climate()`, and sets `ToolResult::show_climate` so the caller shows its
  reading via `BannerDirector::show_climate()`.
- `show_text` returns the sanitized text; the caller shows it via
  `display::BannerDirector::show_message()`. Non-ASCII becomes `?`; text is
  trimmed and capped at 50 characters.

## Local commands (no LLM)

[`local_commands.hpp`](../firmware/components/voice_core/include/voice_core/local_commands.hpp):
the phrases the board recognizes on its own (ESP-SR MultiNet; Vosk in the
desktop harness), listed for people in [local_commands.md](local_commands.md).

- `CommandSet::parse()` loads and validates `prompts/commands.json`: phrase
  alphabet (upper-case letters, single spaces), unique ids and phrases, at
  most 200 phrases (MultiNet), known tools, sides `left` / `right` / `A` / `B`,
  confirm + cancel present when any command needs confirmation.
- `CommandRouter::handle(id, confidence, now, exec)`: below `min_confidence`
  or unknown → `rejected` ("say again", or the LLM in hybrid mode); commands
  with `confirm` wait for CONFIRM (8 s, dropped by CANCEL or any other
  command); `left` / `right` resolve to the team on that side now. The tool
  runs through the owner's `exec` callback, i.e. the same path as an LLM tool
  call (banners, history).
- `SpokenReply`: clip ids from `prompts/clips.json` for offline speech. Score
  serving team first ("twelve ten", "eleven all"), then set / match point,
  switch sides, technical timeout; "set over" / "match over" with the
  winner's score first; the box climate. Numbers are composed (`n20` + `n1`).
  A test checks every id it can produce exists in clips.json.
- `make_loud` (`loudness.hpp`): bass cut, presence and a look-ahead limiter for
  the AI replies; the same as `pack_clips.py` does to the clips at build time
  (a test compares the two).

## Commentary policy

`CommentaryPolicy::on_point(milestones, point_seq)` decides per point:

| Level | Speaks | Banter |
|---|---|---|
| `silent` | only side switch, technical timeout, set/match won | never |
| `helpful` | score + server every point | key moments (match/set won, match/set point, side switch, timeout, 3+ serve streak, ace), at least 2 points apart; match won always |
| `trash_talk` | score + server every point | key moments (2+ points apart) and every 3 points otherwise |

Undo/reset rewinds the cooldown. Explicit player requests ("roast Kirill")
are up to the LLM; the policy only governs unprompted commentary. The
decision's `instruction()` is the sentence passed to the LLM.
