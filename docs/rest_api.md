# BeachRef admin REST API (v1)

Contract between the `web_ui/` SPA and the board. Implemented once, in pure
C++17, by [`firmware/components/admin_core`](../firmware/components/admin_core)
(unit tests in `tests/admin_core`). The simulator runs that code inside
`beachref_sim` (tested end-to-end by `simulator/tests/test_admin_api.py`), and
the firmware serves it through `esp_http_server` (`firmware/components/web_admin`).
The SPA files and the `/events` stream are served by the adapters. Any change here
must be reflected in `admin_core` and its tests (CLAUDE.md §8).

- Base path `/api/v1`. JSON in and out (`Content-Type: application/json` is
  required on all `POST`, `PUT` and `DELETE` requests, with or without a body;
  other types get **415**). One exception: `POST /firmware` takes the image as
  `application/octet-stream`.
- Success: `{"ok": true, ...}`. Errors: `{"ok": false, "error": "..."}` with
  **400** bad input, **401** PIN session required, **403** wrong current PIN,
  **404** unknown, **409** conflicts with the match state, **429** login
  locked out. With 16 addresses locked out at once, new ones wait (**429**)
  until the first lock ends.
- The device serves the SPA at `/`; the simulator at `/admin/`.

## Access control

| Open to anyone on the board's network | Needs a PIN session (once a PIN is set) |
|---|---|
| `GET /status`, `GET /options`, `GET /auth`, `/auth/login`, `/auth/logout` | `GET/PUT /settings` |
| `GET /frame` | `GET /debug`, `DELETE /debug/crash`, `POST /debug/sound`, `GET /debug/mic`, `GET /firmware` |
| | `POST /firmware`, `POST /firmware/go-back` (**a PIN must be set**) |
| everything under `/match` | `GET/PUT /llm` |
| `GET /history`, `GET /players`, `POST /players` | `/wifi…` |
| `POST /watch` (token if set) | `GET/PUT /watch`, `/watches…` |
| `GET /tournament`, `POST /tournament/next` | the rest of `/tournament…` |
| `GET /events` | `DELETE /history`, `PUT/DELETE /players/{id}` |

- **No default PIN** (CLAUDE.md invariant #3). Until one is set, protected
  endpoints are open and the SPA prompts to set one.
- PIN: 4–8 digits, stored only as a salted PBKDF2-SHA256 hash
  (`{salt, hash, iter}`, 10,000 iterations, so the count can be raised later).
- Login sets cookie `beachref_session` (`HttpOnly; SameSite=Strict; Path=/`,
  12 h). 5 wrong PINs lock logins for 60 s.
- Secrets are **write-only**: the LLM API key and Wi-Fi passwords are never
  returned and never written to the settings store. The simulator keeps them
  in memory only. On the device they go to NVS, **unencrypted until hardware
  bring-up** (temporary exception to CLAUDE.md invariant #3, see
  [firmware.md](firmware.md)); NVS encryption with the `nvs_keys` partition
  is enabled at bring-up.

## Auth

| Request | Body | Response |
|---|---|---|
| `GET /auth` | | `{pin_set, authenticated, locked_seconds}` |
| `POST /auth/login` | `{pin}` | sets the cookie |
| `POST /auth/logout` | | clears it |
| `PUT /auth/pin` | `{pin, current_pin}` (`current_pin` only when a PIN exists; needs a session) | sets the PIN and logs this client in; other sessions end |

## Status & live updates

- `GET /status` → `{status, screen, banner, climate}`. `status` is the engine's
  `query_status` JSON (teams, score, sets, serving player, points until
  switch (`null` when the match has no side switches), `left_team`, set/match
  point, winner); `screen` / `banner` say what the LED panel shows.
  `climate` is `null` without a sensor reading, else
  `{temperature_c, humidity_pct, brightness_scale, overheated}` (box
  temperature: inside the enclosure, hotter than the air).
- `PUT /settings` brightness (`brightness_day`, `brightness_sunset`,
  `brightness_mode`) goes to the panel at once; overheat dimming applies on top.
  So do the score digits (`digit_font`, `digit_style`).
  Voice changes the same settings: "brighter" / "dimmer" (tool
  `change_brightness`) set the value of the active mode, "quiet" / "talk more"
  (tool `set_commentary`) set `commentary`.
- `GET /events` → Server-Sent Events, `data: {"status": {...}}` whenever the
  status changes (on the board: within 250 ms of a match change, the clock
  once a second).
- `GET /options` → `{personas, languages, commentary, providers, brightness_modes, digit_fonts, digit_styles}`.

## Board view and diagnostics

- `GET /frame` (open) → `{seq, width, height, brightness, rgb}`: the picture on
  the LED panel (admin page: Score → *Board view*). `rgb` is base64 of
  `width × height × 3` bytes, row-major, as drawn (before brightness);
  `brightness` is the panel level 0..1 (setting × overheat dimming) or `null`.
  `seq` grows whenever the picture changes; `GET /frame?since=<seq>` answers
  only `{seq, unchanged: true}` while it is the same, so the page can poll
  (4 per second while the view is open). **404** on a board without a frame.
  The board copies frames only while this is read (10 s idle timeout).
- `GET /debug` (PIN) → `{info, log}` (admin page: Settings → *Debug*). `info`
  on the board: `{version, idf, built, uptime_s, reset_reason, heap:
  {internal_free, internal_min_free, internal_largest, psram_free}, crash,
  hardware}`; `hardware` is `null` or `{i2c: ["0x18", ...], audio,
  climate_sensor, clock_chip}` (the addresses that answered the boot-time I2C
  scan; whether the speaker and mics started; whether the SHTC3 gives
  readings; the PCF85063 clock: `kept` (it set the time at boot), `lost` (no
  time: no coin cell), `set from the internet` or `missing`);
  `reset_reason` is `power_on`, `software`, `crash`, `brownout`,
  `task_watchdog`, `interrupt_watchdog`, `watchdog`, `power_glitch`,
  `cpu_lockup`, ... ; `crash` is `null` or `{task, pc, backtrace: [hex...],
  backtrace_corrupted, reason}` from the saved crash dump. `log` is the last
  ~16 KB of the board's log, oldest line first. The simulator answers with
  `version: "simulator"` and points to its terminal for the log. **404** on a
  board without diagnostics.
- `DELETE /debug/crash` (PIN) erases the saved crash dump; **404** if there
  is none.
- Audio check (PIN; admin page: Debug → *Audio check*). **404** on a board
  without audio (simulator, QEMU). Both block the API while they run.
  - `POST /debug/sound` `{sound}` (`whistle` default, or `tone`): plays it to
    the end → `{ok}`; **400** for another name.
  - `GET /debug/mic?seconds=3&sound=whistle` → a WAV file (`audio/wav`, 16 kHz,
    16 bit, 4 channels: the ES7210's TDM slots, 0 = mic 1, 1 = the speaker
    reference (what the speaker is playing, for echo cancellation), 2 = mic 2,
    3 = unused). `seconds` 1..5 (default 3); optional
    `sound` plays meanwhile, starting 0.5 s in (the speaker's echo, for the
    echo canceller). The board logs the peak / RMS level per channel.

## Firmware update (PIN)

Updates over Wi-Fi from the admin page (Settings → *Firmware update*); how it
works on the board: [firmware.md](firmware.md), "Update over Wi-Fi". The
simulator has no firmware: every `/firmware` request answers **404** there,
and the page hides the section.

- `GET /firmware` → `{pin_set, firmware: {running, other, can_go_back,
  max_size}}`. `running` and `other` are `{slot, version, built, state}`
  (`other`: `null` if the other slot holds no firmware); `slot` is `ota_0` /
  `ota_1`; `state` is `valid`, `pending_verify` (new firmware on trial, see
  below), `new`, `invalid`, `aborted` or `usb` (flashed over USB, no update
  record). `max_size`: the largest image in bytes.
- `POST /firmware` with `Content-Type: application/octet-stream` and the app
  image as the body (`beachref.bin` from the build, not the merged flash image
  or the ELF): written to the slot that is not running, checked, and selected
  to boot; then `{version, built, idf, restarting: true}` and the board
  restarts about 1.5 s later. Example:
  `curl -b "beachref_session=<token>" -H "Content-Type: application/octet-stream" --data-binary @build/beachref.bin http://beachref.local/api/v1/firmware`.
  - Needs an admin PIN to be set (**403** otherwise: without a PIN anyone on
    the open setup hotspot could install their own code) and a session
    (**401**).
  - **400**: not a BeachRef ESP32-S3 app image (checked on the first 288
    bytes, before anything is written), an incomplete upload, or an image
    that fails its checksum / SHA-256 at the end. **413**: larger than the
    slot. **500**: flash error. The running firmware stays in every case.
  - Refused before any of the body is read (401, 403, 413, an update
    still on trial): the answer has `Connection: close` and the board drops
    the connection instead of reading megabytes it would throw away, so a
    client still sending may see the connection reset instead of the answer.
    Log in first (the admin page checks `GET /firmware`). Refused while the
    image streams in (400): answered normally once the rest is read.
  - Any other request with a body over 16 KB: **413** and the connection is
    closed the same way.
  - The new firmware boots **on trial**: it is kept once it has run for 60 s
    with the network up; if it crashes, hangs or cannot start the network,
    the panel or Bluetooth before that, the board goes back to the previous firmware by itself.
    Another upload during that minute is refused (**400**, "still checking
    itself").
- `POST /firmware/go-back` (JSON body `{}`) → `{restarting: true}`: boots the
  firmware in the other slot (the one before the last update). **409** if
  there is none or it failed its check.
- The images are not signed yet: anyone with the PIN can install code. Secure
  boot / signed images are a production step (firmware.md).

## Match (open)

Every action runs the matching LLM tool (`prompts/tools.json`) through
`voice::ToolDispatcher`, so the response is the tool result: `status`,
`announcement`, and for points `events` + `commentary`.

| Request | Tool | Body |
|---|---|---|
| `POST /match/start` | `start_match` | tool parameters (+ `team_a_color`/`team_b_color` `#RRGGBB`); `side_switch_interval`: omit = standard (7 / 5), `0` = no side switches (`points_until_side_switch` is then `null`), `N` = every N points; `side_switch_at` `N` = instead one switch per set, when a team first reaches N (the admin page's "once at 6 / 8 / 11"); `players_per_team` (2 = 2v2) numbers unnamed players |
| `POST /match/point` | `add_point` | `{team, reason?}` |
| `POST /match/undo` | `undo_last_point` | — (409 if nothing to undo) |
| `POST /match/swap` | `swap_sides` | — |
| `POST /match/sides` | `set_sides` | `{left_team}` |
| `POST /match/reset` | `reset_match` | — |
| `POST /match/text` | `show_text` | `{text, seconds?}` |
| `POST /match/timer` | `start_timer` | `{seconds}` (10..600): break timer, m:ss on the board |
| `POST /match/stop_timer` | `stop_timer` | — |
| `GET /match` | — | `{match}`: full engine state incl. config and team colours |
| `GET /match/summary` | — | `{summary}` |

## History & players

- `GET /history` → `{history: [summary…]}`, newest first, at most 50.
  Each entry is the engine's post-match summary plus `finished_at` (Unix
  seconds), added automatically when a match is won, whatever scored the
  last point. An undo of the winning point takes the match out of history
  and the player stats again until it is won again, so it counts once.
  `DELETE /history` (PIN).
- A tournament is **one** entry, not one per game: `{"type": "tournament",
  …the tournament JSON (`GET /tournament`: format, names, `started_at`,
  `played`, `total`, games with scores and `diffs`, standings)…,
  "finished_at"}`. It is added when the tournament finishes, or is ended or
  replaced by a new one with games played, updated in place by a correction, and removed again when an
  undo or a correction reopens it. Match entries have no `type`.
- `GET /players` → the `PlayerRegistry` JSON (`players: [{id, name,
  matches_played, matches_won, last_played_ms}]`). `POST /players {name}` →
  `{id}` (idempotent, case-insensitive). `PUT /players/{id} {name}` and
  `DELETE /players/{id}` need the PIN. Finished matches update the stats;
  each tournament game counts as a match for its four players.

## Tournament

Tunis for 5 players and 4-player rounds ([`tournament.md`](tournament.md)).
Each game is an ordinary match started through `start_match` (to 11, no
two-point lead, `side_switch_at` 6, team A = the serving pair on the left,
team names `Name1+Name2`); the board records the result itself when the
match is won, whatever scored the last point. An undo of the winning point
before the next game reopens it.

| Request | Body | |
|---|---|---|
| `GET /tournament` | | `{tournament}` (below); `{"phase":"none"}` without one |
| `POST /tournament` (PIN) | `{format?, names, win_points?, switch_at?, rounds?}` | starts one (replaces any). `format`: `tunis` (5 names, default) or `rounds` (4 names; `rounds` default 3). Names: Latin letters, digits, space, `-`, `.`; 1..8 characters, unique. `win_points` 5..25 (default 11), `switch_at` 0 (none) or below `win_points` (default 6), `rounds` 1..10 |
| `POST /tournament/next` | | starts the waiting game on the board (409 if none is waiting or a game is on) |
| `POST /tournament/order` (PIN) | `{game}` | plays that unplayed game next (409 during a game) |
| `PUT /tournament/games/{n}` (PIN) | `{score: [p0, p1]}` or `{unplayed: true}` | corrects a result (points of `pairs[0]`, `pairs[1]`; unequal, 0..99) or clears it; not the game being played (409) |
| `DELETE /tournament` (PIN) | | ends it early: phase `finished`, standings over the games played |

Every reply is `{ok, tournament}`:

```json
{"phase": "waiting", "format": "tunis", "names": ["Irik", "Misha", "Kirill", "Zhenya", "Volodya"],
 "win_points": 11, "switch_at": 6, "rounds": 3, "started_at": 1764691200, "current": 2, "last_finished": 1, "played": 1, "total": 15,
 "games": [{"number": 1, "pairs": [[1, 2], [3, 4]], "sits": 5, "played": true, "score": [3, 11],
            "order": 1, "first_server": 1, "left_pair": 0}, "…"],
 "pairing": {"game": 2, "left": [5, 2], "right": [1, 3], "server": 5, "sits": 4},
 "standings": [{"player": 3, "name": "Kirill", "wins": 1, "diff": 8, "played": 1, "place": 1}, "…"]}
```

- `phase`: `waiting` (the pairing is shown; next game starts it), `playing`, `finished`.
- Players are numbers 1..N in the order entered. `pairing.left` is the
  serving pair, server first; `pairing` is `null` when finished.
- Standings: wins, then point difference; equal both = shared place.

## Settings (PIN)

`GET /settings` → `{settings}`; `PUT /settings` with any subset (unknown keys
→ 400):

| Key | Values |
|---|---|
| `persona` | a name from `/options` (`prompts/personas/*.json`) |
| `language` | `en` |
| `commentary` | `silent` / `helpful` / `trash_talk` (applied to the voice core immediately) |
| `speech_rate` | 0.5 – 2.0 |
| `volume` | 0 – 100: speaker volume, applied at once (0 = mute) |
| `brightness_day`, `brightness_sunset` | 5 – 100 |
| `brightness_mode` | `day` / `sunset` |
| `digit_font` | score digits: `varsity` (default: athletic block) / `classic` |
| `digit_style` | `bevel_3d` (default: light/dark edges + 1 px 3D shadow) / `bevel` / `gradient` (top 100 % to bottom 50 %) / `shadow` (1 px) / `flat` |

## LLM (PIN)

`GET /llm` → `{provider, model, api_key_set}`.
`PUT /llm {provider?, model?, api_key?}`: `provider` is `gemini` / `openrouter` / `openrouter_audio`
/ `openai` / `anthropic` / `groq`; `model` is 0–64 chars, `""` = the
provider's default (a new provider without a model resets it to `""`);
`api_key` is write-only, and `""` removes it. The simulator's voice service
uses these (provider, model, key) when a key is set
([simulator/voice/README.md](../simulator/voice/README.md), "AI providers").

## Wi-Fi (PIN)

- `GET /wifi` → `{status: {mode, connected_ssid, ip, hostname}, networks:
  [{ssid, priority, has_password}]}` (highest priority first, max 5).
- `GET /wifi/scan` → `{networks: [{ssid, rssi, secure}], scanning}`. The board
  scans in the background (~2-3 s) and answers at once: `networks` are the
  last finished scan's (empty before the first), `scanning: true` means a
  scan is running, so ask again (about every second) until it is `false`.
  Results younger than 5 s are returned without a new scan. The simulator
  answers at once with `scanning: false`.
- `POST /wifi/networks {ssid, password, priority?}`: password empty (open) or
  8–63 chars; priority 0–9; replaces a network with the same SSID.
- `DELETE /wifi/networks/{ssid}`.

## Watch

`POST /watch` (top level, outside `/api/v1`) is the watch protocol: intents
in (`point`, `undo`, `timeout`, `end_timeout`, `timer`, `stop_timer`, `new_match`, `settings`, `next_game`, `sync`, with a per-watch
`seq` so retries are not applied twice), compact board state out. See
[watch_protocol.md](watch_protocol.md).

`GET /api/v1/watch` (PIN) → `{token_set, protocol}`. `PUT /api/v1/watch
{"token": "..."}` (PIN) sets the watch token (≤ 64 printable ASCII
characters, no spaces; `""` removes it; write-only, kept as a secret). With a
token, `/watch` needs it as header `X-BeachRef-Token` or
query `?token=`.

## Bluetooth watches

Paired watches of the Bluetooth link ([watch_ble.md](watch_ble.md)), all PIN:

| Request | |
|---|---|
| `GET /watches` | `{board, board_code, pairing: {open, seconds_left}, watches: [{id, last_seen, connected}]}` (`board`: `"BR-4821"`; `id`: `"ble-"` + 16 hex digits; `last_seen`: Unix seconds, `0` unknown) |
| `POST /watches/pair` `{seconds?}` | opens pairing (10..600 s, default 120); same reply |
| `DELETE /watches/pair` | closes pairing |
| `DELETE /watches/{id}` | forgets a watch (404 if unknown); its open connection can no longer score |

Up to 8 paired watches; a PAIR beyond that fails with `too many watches`.
