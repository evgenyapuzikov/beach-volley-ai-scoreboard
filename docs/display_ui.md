# display_ui — 64×32 panel rendering

`firmware/components/display_ui/` draws everything shown on the LYSONLED P5
panel (64×32 px, 5 mm pitch: 1 px = 5 mm). Pure C++17 like the match engine:
no platform headers, no exceptions/RTTI, no clock reads. It only *reads* the
`MatchEngine`.

| Header | Purpose |
|---|---|
| [`canvas.hpp`](../firmware/components/display_ui/include/display_ui/canvas.hpp) | `Rgb`, `ICanvas`, `MemoryCanvas`, `frame_stats()` (lit pixels, estimated current) |
| [`fonts.hpp`](../firmware/components/display_ui/include/display_ui/fonts.hpp) | 12×24 score digits (`varsity` / `classic`, 5 styles via `DigitLook`), 5×7 text (Banner = 5×14), 3×5 tiny digits |
| [`qr.hpp`](../firmware/components/display_ui/include/display_ui/qr.hpp) | QR code generator (versions 1–2, level L, alphanumeric) for the `HTTP://<ip>` screen |
| [`tournament_screen.hpp`](../firmware/components/display_ui/include/display_ui/tournament_screen.hpp) | Pairing, game result, and final standings screens between tournament games |
| [`display_model.hpp`](../firmware/components/display_ui/include/display_ui/display_model.hpp) | `DisplayModel` snapshot + `make_display_model(engine, device_status)` (incl. `digit_font`/`digit_style`) |
| [`banner_director.hpp`](../firmware/components/display_ui/include/display_ui/banner_director.hpp) | Which banner to show, when, for how long |
| [`thermal.hpp`](../firmware/components/display_ui/include/display_ui/thermal.hpp) | Overheat dimming from the box temperature; panel brightness from the admin setting |
| [`renderer.hpp`](../firmware/components/display_ui/include/display_ui/renderer.hpp) | Layout constants, screens, `render_frame()` |

## Frame loop

```cpp
BannerDirector banners;
MemoryCanvas canvas;               // device: HUB75 canvas (Phase 4)
// every frame (e.g. 30 fps) or after every engine change:
DisplayModel m = make_display_model(engine, device_status);
banners.update(m, now_ms);
render_frame(canvas, m, banners, now_ms);   // ends with canvas.present()
```

`render_frame` shows overlay banners (`Countdown`, `Break`, `TimeUp`,
`Message`, `Climate`) first, else `match_over` if the match is decided, else
any active game banner, else the scoreboard; the status pixel is drawn on
every screen.

## Scoreboard layout

```
x: 0          25 26     37 38         63
   ┌────────────┬─────────┬────────────┐ y=0   status pixel at (63,0)
   │  ##  ####  │         │ ####  #### │ y=2   12×24 digits, 3 px strokes,
   │   #     #  │   ##    │    #  #  # │       2 px gap, team colours,
   │   #  ####  │  #  #   │ ####  #### │       single digits centred
   │   #  #     │    #    │ #        # │       centre: server number 5×14
   │  ### ####  │  ####   │ ####  #### │ y=25
   │     1      │  12:34  │     0      │ y=27–31 sets won · clock · sets won
   └────────────┴─────────┴────────────┘
```

- 24 px digits = **12 cm** tall (CLAUDE.md: 12–14 cm / 22–26 px for 8 m).
- The left team is `engine.left_team()`, so `swap_sides` mirrors the board.
- **Switch sign:** while the score is at a side switch
  (`milestones.side_switch_due`, until the next point), a 9×5 yellow `<-->`
  arrow at x 27–35, y 1–5, above the server number. With `auto_swap_sides`
  the teams have already been swapped on the board.
- **Serve indicator** (centre, serving team's colour, no serve bar): the
  server's number, 5×14 px (7 cm), x 29–33, y 10–23 — the next server's
  position in that team's player list, i.e. the serving order entered at
  match start (1 = first player); teams without names count with
  `players_per_team`. With fewer than 2 players in the serving
  team, a 4×4 dot instead. Between sets it already shows the next set's first
  server. Hidden once the match is over.
- **Bottom row** (y 27–31, one dark row below the digits, 3×5 font):
  - sets won under each team's score, in team colour (best of 3/5 only);
  - **match clock** `m:ss` in grey, centred: time since `start_match` /
    `reset_match`, frozen at the last point once the match is over, capped at
    99:59.
- Scores ≥ 100 fall back to the 5×14 font inside the same area.
- Background is always pure black.
- No small element touches any other for any score (tested), after an early
  layout put "0-0" against a two-digit score ("20b-0").

## Banners

Full-screen, 5×14 text centred vertically, one queue per point, in priority order:

| Banner | Colour | Duration |
|---|---|---|
| `SET WON` | set winner | 3 s |
| `SWITCH` | yellow `#FFD000`, flashing 250 ms on/off | 4 s |
| `TIMEOUT` (technical timeout) | orange `#FF8000` | 3 s |
| `MATCH PT` / `SET PT` | team on point; grey if both teams are | 3 s |
| `ACE!` | scoring team | 3 s |

A new point replaces the queue; undo and reset clear it; swapping sides
doesn't touch it.

**Running text** (`BannerDirector::show_message(text, min_seconds, now)`,
e.g. from the LLM's `show_text` tool): light grey, 5×14 font, centred if it
fits, otherwise scrolling in from the right. It stays up for at least
`min_seconds` and long enough to scroll past once. Printable ASCII only
(other bytes become `?`), at most 50 characters. Game banners cover it while
they run; it keeps its own timer and is not cleared by new points.

**Climate screen** (`show_climate(valid, temperature, humidity, seconds, now)`,
from the `show_climate` tool, on request only, never part of the
scoreboard): static for 8 s, two centred 5×14 lines, `BOX 41C` in light grey
(yellow from 45 °C, red from 55 °C) over `RH 30%`; `BOX --C` / `RH --%` with no
sensor. It shares the running-text slot (the newer one wins).

**Team timeout countdown** (`start_timeout(has_team, team, seconds, now)`,
from the `start_timeout` tool): covers everything else while it runs. The
seconds left (rounded up) in the 12×24 score digits, centred, in the calling
team's colour (grey without a team), and the score small (3×5, grey, left team
first) on the bottom row. When it runs out, `TIME` flashes (orange, 250 ms
on/off) for 3 s and `timeouts_over()` counts up once: the owner whistles
(simulator page: `whistle.wav`; board: audio in phase 4C). A new point or
`end_timeout()` ends it early, without `TIME` or whistle.

**Break timer** (`start_break(seconds, now)`, from the `start_timer` tool, e.g.
the pause between sets, 10 s .. 10 min): the same countdown slot, so the same
`TIME` + whistle at the end and the same early end (a new point,
`end_timeout()`; a team timeout replaces it). Shown as `m:ss` in the 12×24
score digits (grey, centred, `10:00` is 58 px wide) with the score small
below. `break_running(now)` tells it from a team timeout.

A won match shows the match-over screen instead: winner
name (flashing 700/300 ms, marquee if wider than the panel) and the final
score (best of 1) or sets won.

## Brightness and overheat dimming

Panel level = Kconfig `BEACHREF_BRIGHTNESS` (level for 100 %) × the admin
setting (day or sunset, percent) × the overheat factor
(`effective_brightness()`, never 0 while the setting is above 0).

The SHTC3 sits inside the sealed box, so it reads the enclosure, not the air
(10–25 °C hotter in the sun). `ThermalGovernor`, with board temperatures to
re-tune at bring-up:

| Box temperature | Panel |
|---|---|
| ≤ 55 °C | 100 % |
| 55 → 62 °C | linear down to 25 % |
| 62 → 65 °C | linear down to 10 % |
| ≥ 65 °C | 10 %, red status pixel (LED panel and octal-PSRAM module are rated to about +65 °C) |

Hotter dims at once; brighter only after the box cooled 3 °C, so the panel
doesn't flicker at a threshold. The simulator applies the same factor to its
LEDs (`set_climate`).

## Status pixel (63, 0)

Priority: error > listening > Wi-Fi.

| State | Look |
|---|---|
| error | red, 2 Hz blink |
| listening (mic open) | cyan pulse, 1 s period, never fully dark |
| Wi-Fi connected | dim green |
| Wi-Fi connecting | green, 1 Hz blink |
| Wi-Fi disconnected | dim amber |

## Boot screen

`render_boot(canvas, "beachref.local 192.168.4.1", status, elapsed_ms)` shows
the text in the 5×14 font, centred if it fits, otherwise as a marquee at
~33 px/s.

**Address QR code.** When the text holds an IPv4 address
(`address_qr_text()`), the screen alternates every 5 s, QR first, between the
running text (from its start each time) and a QR code of `HTTP://<ip>`:
upper case, so it fits QR alphanumeric mode and the smallest symbol (21×21,
version 1, level L; up to 25 characters, else 25×25). Scanning it opens the
admin page, which matters because `.local` names do not resolve in many
Android browsers. Drawn with a 2-module quiet zone in light grey (`kQrLight`)
on the left, "SCAN" / "ADMIN" beside it. The encoder (`display_ui/qr.hpp`,
`qr_encode`) is checked against a reference encoder module by module for all
8 masks (`tests/display_ui/test_qr.cpp`), and the panel image decodes with
OpenCV.

## Pairing screen

`render_pairing(canvas, "BR-4821", seconds_left, status, now)`: "PAIR" (blue,
5×14), the board name and the time left (m:ss) while the Bluetooth pairing
window is open ([watch_ble.md](watch_ble.md)). The owner shows it between the
boot screen and the scoreboard; `WATCH PAIRED` runs as a message when a watch
pairs.

## Power budget

`frame_stats()` reports the lit-pixel share and a colour-weighted current
estimate (8.2 A for full white). The test enforces the **estimated panel
current**, over all scores 0-0..30-30 in the busiest layout (sets digits,
server number "2", clock "28:28", switch sign): **≤ 1.5 A on average, ≤ 2.0 A worst
case**. Current measurement: ~1.1 A / ~1.55 A. The lit share (~28 % / ~39 %)
is printed for reference only: it counts dim elements like the grey clock as
fully lit, which is why the budget moved to current. See CLAUDE.md
invariant #4.

## Tests

`tests/display_ui/`: canvas and fonts (incl. the 3 px stroke rule), layout
properties for every score 0..30, colours, side swap, serve bar, banner
timing/priority, status pixel patterns, power budget, and golden frames in
`tests/display_ui/golden/*.txt` (ASCII art, `#` = lit).

To update golden frames after an intentional visual change, rerun the tests
with `BEACHREF_UPDATE_GOLDEN=1`. Review the diff of `golden/` before committing.
