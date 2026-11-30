# simulator — 64×32 LED panel in the browser

Runs the **real** `MatchEngine` and `display_ui` renderer (no copies of the
rules or the drawing code) and shows the frames as LEDs in a browser, with
controls for points, undo, side swap, match setup and device status.

```
browser (web/)  <── HTTP + Server-Sent Events ──>  server.py  <── JSON lines ──>  beachref_sim
                                                    (Python stdlib)               (C++: engine + renderer)
```

## Run

```sh
cmake -S . -B build && cmake --build build          # builds build/simulator/beachref_sim
python3 simulator/server.py                          # finds the binary under build/
# or: python3 simulator/server.py --sim path/to/beachref_sim --port 8064
```

Open <http://localhost:8064>. The server binds to `127.0.0.1` only. On Windows
with WSL, run both commands in WSL and open the URL in the Windows browser
(WSL forwards localhost).

## Voice

**On the page:** `python3 simulator/server.py --voice` adds a *Hold to talk*
button (or hold the space bar). The browser records the clip and sends it to
`/api/voice` ([`voice/web_voice.py`](voice/web_voice.py)): local commands
([docs/local_commands.md](../docs/local_commands.md)) are recognised by Vosk
and answered with clips; anything else goes to the Gemini referee (key in
`voice/.env`), whose reply the browser speaks. `--llm none` = local commands
only. Needs `pip install -r simulator/voice/requirements-server.txt`. The
microphone works on `localhost` or over HTTPS. This is what the cloud demo
runs: [docs/deploy.md](../docs/deploy.md).

**Desktop harness:** talk to the referee with your laptop's mic and speaker:
[`voice/`](voice/README.md) (Gemini, push-to-talk). It drives this same
server, so the LED page shows every point.

## Admin page and REST API

The same server also answers the admin REST API (contract in
[docs/rest_api.md](../docs/rest_api.md)) and serves the phone admin page from
[`web_ui/`](../web_ui) at <http://localhost:8064/admin/>. The API is not a
mock: `server.py` forwards each request to `beachref_sim`, which runs the
board's own C++ implementation
([`firmware/components/admin_core`](../firmware/components/admin_core)). Points scored
there, on this LED page, by voice or by the Garmin webhook (`/garmin-score`)
all go through the same engine.

- Settings, history, the player list and the match in progress (score,
  rotation, sides, undo history, clock) persist in `simulator/.sim_state.json`
  (git-ignored; `--state PATH` to change; `beachref_sim --state FILE` when
  running the binary directly). It never contains secrets: the
  admin PIN is stored as a salted hash, and the LLM key and Wi-Fi passwords
  stay in memory only.
- There is no default PIN. Set one in the admin page (Settings → Security),
  or pass `--pin 1234` at startup for local testing.

## View modes

| Mode | What you see |
|---|---|
| **Fit** | The panel scaled to the window. |
| **1:1 size** | The real 320 × 160 mm. Calibrate once: hold a bank card (85.6 × 54 mm) to the screen and drag the slider until the outline matches. Browsers can't know a screen's physical size. |
| **Seen from 8 m** | The panel as large as it looks from 8 m, given your distance from the screen (default 60 cm → 24 mm wide). Use it to judge legibility at the design distance. |

Calibration, distance, brightness and mode are remembered per browser.

## Controls

Buttons, plus keys: <kbd>1</kbd>/<kbd>2</kbd> point for team A/B
(<kbd>Shift</kbd> = ace), <kbd>Z</kbd> undo, <kbd>S</kbd> swap sides,
<kbd>R</kbd> reset, <kbd>B</kbd> boot screen, <kbd>M</kbd> cycle view mode.
"New match" takes names, players, colours, points, best-of, caps and first
server; "Device" toggles Wi-Fi state, listening and error for the status
pixel; "JSON" shows the engine's `status`, `state` and `summary` output.

## Protocol

`beachref_sim` reads one JSON request per line on stdin and writes one JSON
response per line. Commands match the LLM tool contract where they overlap
(`start_match`, `add_point`, `undo_last_point`, `swap_sides`, `set_sides`,
`reset_match`, `show_climate`); the rest are `set_device`, `set_climate`
(fake box sensor), `boot`, `status`, `state`, `summary`, `frame`, `http`,
`admin_config` and `quit`. The LED page has a box-temperature slider: above
55 °C the simulated panel dims like the real one. Full list in [`sim/session.hpp`](sim/session.hpp).

```sh
printf '%s\n' '{"cmd":"add_point","team":"A"}' '{"cmd":"frame"}' | build/simulator/beachref_sim
```

`frame` returns `{width, height, screen, banner, rgb, status}` with `rgb` as
base64 RGB bytes, row-major.

## Tests

- `tests/simulator/test_session.cpp` (GoogleTest): the protocol, errors,
  banners over time, and that frames match a direct render.
- `simulator/tests/test_simulator.py` (unittest, run by ctest as
  `simulator_python` when Python 3 is found): the real binary plus the HTTP
  server, static files, rejected requests and the event stream.
