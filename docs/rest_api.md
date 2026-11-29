# BeachRef admin REST API (v1)

Contract between the `web_ui/` SPA and the board. Implemented today by the
simulator mock ([`simulator/admin_api.py`](../simulator/admin_api.py), tested
end-to-end by `simulator/tests/test_admin_api.py`); the ESP32 firmware
implements the same contract in Phase 4. Any change here must be reflected in
both (CLAUDE.md §8).

- Base path `/api/v1`. JSON in and out (`Content-Type: application/json` is
  required on requests with a body; other types get **415**).
- Success: `{"ok": true, ...}`. Errors: `{"ok": false, "error": "..."}` with
  **400** bad input, **401** PIN session required, **403** wrong current PIN,
  **404** unknown, **409** conflicts with the match state, **429** login
  locked out.
- The device serves the SPA at `/`; the simulator at `/admin/`.

## Access control

| Open to anyone on the board's network | Needs a PIN session (once a PIN is set) |
|---|---|
| `GET /status`, `GET /options`, `GET /auth`, `/auth/login`, `/auth/logout` | `GET/PUT /settings` |
| everything under `/match` | `GET/PUT /llm` |
| `GET /history`, `GET /players`, `POST /players` | `/wifi…` |
| `GET/POST /garmin-score` | `GET/PUT /garmin` |
| `GET /events` | `DELETE /history`, `PUT/DELETE /players/{id}` |

- **No default PIN** (CLAUDE.md invariant #3). Until one is set, protected
  endpoints are open and the SPA prompts to set one.
- PIN: 4–8 digits, stored only as a salted PBKDF2-SHA256 hash.
- Login sets cookie `beachref_session` (`HttpOnly; SameSite=Strict; Path=/`,
  12 h). 5 wrong PINs lock logins for 60 s.
- Secrets are **write-only**: the LLM API key and Wi-Fi passwords are never
  returned. The device stores them encrypted in NVS; the mock keeps them in
  memory only.

## Auth

| Request | Body | Response |
|---|---|---|
| `GET /auth` | | `{pin_set, authenticated, locked_seconds}` |
| `POST /auth/login` | `{pin}` | sets the cookie |
| `POST /auth/logout` | | clears it |
| `PUT /auth/pin` | `{pin, current_pin}` (`current_pin` only when a PIN exists; needs a session) | sets the PIN and logs this client in; other sessions end |

## Status & live updates

- `GET /status` → `{status, screen, banner}`. `status` is the engine's
  `query_status` JSON (teams, score, sets, serving player, points until
  switch, `left_team`, set/match point, winner); `screen` / `banner` say what
  the LED panel shows.
- `GET /events` → Server-Sent Events, `data: {"status": {...}}` whenever the
  status changes.
- `GET /options` → `{personas, languages, commentary, providers, brightness_modes}`.

## Match (open)

Every action runs the matching LLM tool (`prompts/tools.json`) through
`voice::ToolDispatcher`, so the response is the tool result: `status`,
`announcement`, and for points `events` + `commentary`.

| Request | Tool | Body |
|---|---|---|
| `POST /match/start` | `start_match` | tool parameters (+ `team_a_color`/`team_b_color` `#RRGGBB`) |
| `POST /match/point` | `add_point` | `{team, reason?}` |
| `POST /match/undo` | `undo_last_point` | — (409 if nothing to undo) |
| `POST /match/swap` | `swap_sides` | — |
| `POST /match/sides` | `set_sides` | `{left_team}` |
| `POST /match/reset` | `reset_match` | — |
| `POST /match/text` | `show_text` | `{text, seconds?}` |
| `GET /match` | — | `{match}`: full engine state incl. config and team colours |
| `GET /match/summary` | — | `{summary}` |

## History & players

- `GET /history` → `{history: [summary…]}`, newest first, at most 50.
  Each entry is the engine's post-match summary plus `finished_at` (Unix
  seconds), added automatically when a match is won, whatever scored the
  last point. `DELETE /history` (PIN).
- `GET /players` → the `PlayerRegistry` JSON (`players: [{id, name,
  matches_played, matches_won, last_played_ms}]`). `POST /players {name}` →
  `{id}` (idempotent, case-insensitive). `PUT /players/{id} {name}` and
  `DELETE /players/{id}` need the PIN. Finished matches update the stats.

## Settings (PIN)

`GET /settings` → `{settings}`; `PUT /settings` with any subset (unknown keys
→ 400):

| Key | Values |
|---|---|
| `persona` | a name from `/options` (`prompts/personas/*.json`) |
| `language` | `en` |
| `commentary` | `silent` / `helpful` / `trash_talk` (applied to the voice core immediately) |
| `speech_rate` | 0.5 – 2.0 |
| `volume` | 0 – 100 |
| `brightness_day`, `brightness_sunset` | 5 – 100 |
| `brightness_mode` | `day` / `sunset` |

## LLM (PIN)

`GET /llm` → `{provider, model, api_key_set}`.
`PUT /llm {provider?, model?, api_key?}`: `provider` is `gemini` / `openai` /
`groq`; `model` is 1–64 chars; `api_key` is write-only, and `""` removes it.

## Wi-Fi (PIN)

- `GET /wifi` → `{status: {mode, connected_ssid, ip, hostname}, networks:
  [{ssid, priority, has_password}]}` (highest priority first, max 5).
- `GET /wifi/scan` → `{networks: [{ssid, rssi, secure}]}`.
- `POST /wifi/networks {ssid, password, priority?}`: password empty (open) or
  8–63 chars; priority 0–9; replaces a network with the same SSID.
- `DELETE /wifi/networks/{ssid}`.

## Garmin

`GET/PUT /garmin` (PIN) is the field mapping
`{team_field, home_field, away_field, home_team}`. The webhook itself is
`/garmin-score` (open): see [garmin_payload.md](garmin_payload.md).
