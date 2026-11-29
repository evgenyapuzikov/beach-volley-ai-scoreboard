# display_ui — 64×32 panel rendering

`firmware/components/display_ui/` draws everything shown on the LYSONLED P5
panel (64×32 px, 5 mm pitch: 1 px = 5 mm). Pure C++17 like the match engine:
no platform headers, no exceptions/RTTI, no clock reads. It only *reads* the
`MatchEngine`.

| Header | Purpose |
|---|---|
| [`canvas.hpp`](../firmware/components/display_ui/include/display_ui/canvas.hpp) | `Rgb`, `ICanvas`, `MemoryCanvas`, `frame_stats()` (lit pixels, estimated current) |
| [`fonts.hpp`](../firmware/components/display_ui/include/display_ui/fonts.hpp) | 12×24 score digits, 5×7 text (Banner style = 5×14), 3×5 tiny digits |
| [`display_model.hpp`](../firmware/components/display_ui/include/display_ui/display_model.hpp) | `DisplayModel` snapshot + `make_display_model(engine, device_status)` |
| [`banner_director.hpp`](../firmware/components/display_ui/include/display_ui/banner_director.hpp) | Which banner to show, when, for how long |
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

`render_frame` shows the match-over screen if the match is decided, else the
active banner, else the scoreboard; the status pixel is drawn on every screen.

## Scoreboard layout

```
x: 0          25 26     37 38         63
   ┌────────────┬─────────┬────────────┐ y=0   status pixel at (63,0)
   │  ##  ####  │         │ ####  #### │ y=2   12×24 digits, 3 px strokes,
   │   #     #  │         │    #  #  # │       2 px gap, team colours
   │   #  ####  │         │ ####  #### │       single digits centred
   │   #  #     │         │ #        # │
   │  ### ####  │         │ ####  #### │ y=25
   │            │   1-0   │ ▀▀▀▀▀▀▀▀▀▀ │ y=26–30 set score (3×5), centre;
   └────────────┴─────────┴────────────┘ y=31  y=28–29 serve bar (16×2) under server
```

- 24 px digits = **12 cm** tall (CLAUDE.md: 12–14 cm / 22–26 px for 8 m).
- The left team is `engine.left_team()`, so `swap_sides` mirrors the board.
- The set score is shown only for best-of-3/5, numbers in team colours, at the
  bottom centre. Level with the digits it would touch a two-digit left score
  (no room for a gap in the 12 px centre column).
- Scores ≥ 100 fall back to the 5×14 font inside the same area.
- Background is always pure black.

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
doesn't touch it. A won match shows the match-over screen instead: winner
name (flashing 700/300 ms, marquee if wider than the panel) and the final
score (best of 1) or sets won.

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
25 px/s.

## Power budget

`frame_stats()` reports the lit-pixel share and a colour-weighted current
estimate (8.2 A for full white). The test enforces, over all scores
0-0..30-30 in the busiest layout: **≤ 25 % lit on average, ≤ 37 % worst
case**. Current measurement: 24.5 % / 36.0 % (worst at 28-28), estimated
0.97 A / 1.43 A for the panel. See CLAUDE.md invariant #4.

## Tests

`tests/display_ui/`: canvas and fonts (incl. the 3 px stroke rule), layout
properties for every score 0..30, colours, side swap, serve bar, banner
timing/priority, status pixel patterns, power budget, and golden frames in
`tests/display_ui/golden/*.txt` (ASCII art, `#` = lit).

To update golden frames after an intentional visual change, rerun the tests
with `BEACHREF_UPDATE_GOLDEN=1`. Review the diff of `golden/` before committing.
