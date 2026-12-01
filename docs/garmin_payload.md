# Garmin watch webhook (`/garmin-score`)

**Status: provisional.** The exact payload of the Garmin Connect IQ
Volleyball app (`fb464049-f2f0-49d6-a451-48139e0ae2d7`) has not been captured
yet. Until it is, the webhook accepts the shapes below, with field names
configurable via `PUT /api/v1/garmin` (or the admin UI). When the real
payload is captured, record it here and adjust the adapter (CLAUDE.md §5.D).

The webhook is open (no PIN), because the watch can't log in, and goes
through the same `MatchEngine` / tool dispatcher as voice and buttons, so
banners, side switches and commentary behave identically.

## Accepted requests

`GET /garmin-score?…` (query string) or `POST /garmin-score` with a JSON or
form-encoded body.

| Shape | Example | Effect |
|---|---|---|
| Team | `{"team": "home"}` · `?team=A` | point to that team. Values: `A`/`B`, `home`/`away`, `1`/`2` (home = configured `home_team`) |
| Totals | `{"home": 12, "away": 10}` | compared with the board: one team +1 → point; equal → no change; one team −1 → undo; anything else → **409** with both scores |
| Undo | `{"undo": true}` · `?undo=1` | undo the last point |

Responses are the tool result (`status`, `announcement`, …), or
`{"ok": true, "changed": false}` for a repeated totals update, or an error
(400 unrecognized payload / unknown team, 409 mismatch or engine state).

## Capturing the real payload

The simulator server (and the cloud demo, `docs/deploy.md`) logs every
`/garmin-score` request on one line: time, client address, User-Agent,
method, path with query, content type, body (first 1000 characters) and the
response status. On the demo VM:

```sh
docker compose logs -f app | grep garmin:
```

The Volleyball app's setting is **"URL for score display"**; set it to
`https://<host>:8080/garmin-score`. In the first test (30 Nov 2026) the app
sent nothing at all (no connection reached the VM); the developer was asked
when and how it sends.

With a webhook token set (`PUT /api/v1/watch`, see
[watch_protocol.md](watch_protocol.md)) the webhook needs it too: put
`?token=<token>` into the app's URL.

## Mapping (`GET/PUT /api/v1/garmin`, PIN)

| Field | Default | Meaning |
|---|---|---|
| `team_field` | `team` | key carrying the scoring team |
| `home_field` / `away_field` | `home` / `away` | keys carrying running totals |
| `home_team` | `A` | which board team the watch calls "home" |
