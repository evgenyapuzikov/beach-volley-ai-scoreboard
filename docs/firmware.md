# Firmware (ESP-IDF, ESP32-S3)

`firmware/` is the ESP-IDF project for the Waveshare ESP32-S3-RGB-Matrix.
It builds in CI and drives the scoreboard, the admin page and Wi-Fi end to
end in code, but has **not run on hardware yet** (Phase 4A skeleton, 4B-2
network).

## Build

```sh
# once (Linux / WSL): ESP-IDF v6.1.1 + ESP32-S3 tools
git clone --depth 1 --branch v6.1.1 --recursive --shallow-submodules \
    https://github.com/espressif/esp-idf.git ~/esp/esp-idf
~/esp/esp-idf/install.sh esp32s3

# each shell
. ~/esp/esp-idf/export.sh
cd firmware
idf.py set-target esp32s3      # first time only
idf.py build
idf.py -p /dev/ttyACM0 flash monitor   # when the board is here
```

Managed components (esp-hub75) are downloaded on the first build and pinned in
`firmware/dependencies.lock`. `sdkconfig`, `build/` and `managed_components/`
are git-ignored; defaults live in `sdkconfig.defaults`. CI builds the same way
in `espressif/idf:v6.1.1` and uploads the `.bin` files as an artifact.

## Layout

| Path | Role |
|---|---|
| `firmware/components/{match_engine,display_ui,voice_core}` | the same pure C++17 code as the host tests and simulator (dual-mode CMake: IDF component on device) |
| `firmware/components/admin_core` | the admin REST API (docs/rest_api.md) as pure C++17: PIN/sessions, settings, Wi-Fi list, players, history, Garmin webhook; platform access through ports (store, secrets, network, clock, random). Also the Wi-Fi decisions (`WifiPolicy`) and captive DNS replies. Same code in the simulator and on the board |
| `firmware/components/web_admin` | ESP-IDF only: Wi-Fi manager + setup hotspot, captive DNS, mDNS, SNTP, HTTP server with the embedded admin page, NVS/LittleFS stores (see Network below) |
| `firmware/main/board_pins.hpp` | pin map, every pin with its source (docs/pinout.md) |
| `firmware/main/hub75_canvas.hpp` | `ICanvas` on the esp-hub75 DMA driver, double-buffered: the only hardware drawing code |
| `firmware/main/engine_host.*` | the one owner of the match: `MatchEngine` + `ToolDispatcher` + `BannerDirector` + `PlayerRegistry` behind a mutex; every way of scoring calls `call_tool()` with the LLM tool contract; also admin_core's `MatchBackend` |
| `firmware/main/main.cpp` | NVS init, network start, panel start, display task (core 1, 30 fps), demo match (stops once the admin page or Garmin scores) |
| `firmware/main/Kconfig.projbuild` | `idf.py menuconfig` → *BeachRef*: scan wiring, shift driver, brightness, frame rate, demo match |
| `firmware/partitions.csv` | nvs (24 KB), nvs_keys (for encrypted NVS at bring-up), 6 MB app, 4 MB ESP-SR models (4C), 4 MB LittleFS (history, players; prompts and sounds in 4C) |

Rules from CLAUDE.md that the structure enforces: the pure components never
include ESP-IDF headers (CI check); C++ exceptions and RTTI are off; HUB75
frame buffers go to PSRAM (`CONFIG_HUB75_EXTERNAL_FRAMEBUFFERS`).

## Panel driver

[esphome/esp-hub75](https://components.espressif.com/components/esphome/esp-hub75)
(native ESP-IDF component, ESP32-S3 GDMA, tested upstream with IDF 6.1.1)
replaces the Arduino-style library originally named in CLAUDE.md. The
LYSONLED P5 is a 1/8-scan 64×32 panel: the default scan wiring is
`SCAN_1_8_32PX_FULL` (its example panel "P4-1921-64x32-8S" is the closest
match), with `SCAN_1_8_32PX_INTERLEAVED` selectable in menuconfig.

## Network (Phase 4B-2)

`firmware/components/web_admin` (ESP-IDF only) runs the board's network side.
The decisions in it are pure, host-tested code in `admin_core`
(`WifiPolicy`, `captive_dns_reply`, the REST API itself).

**Wi-Fi flow**

1. Boot: try the saved networks (admin page → Wi-Fi), highest priority first,
   for 15 s (`BEACHREF_WIFI_CONNECT_WINDOW_S`).
2. Connected: the panel scrolls `beachref.local  <IP>` once, the status pixel
   turns green, SNTP sets the clock (history timestamps).
3. Nothing connects, or nothing is saved: the **open** hotspot
   `BeachRef-Setup` starts (no password, by decision; the admin PIN protects
   the settings). The panel scrolls the hotspot name and `192.168.4.1`. A
   phone joining it gets the admin page as its "sign in to network" page
   (catch-all DNS + DHCP option 114 + redirects).
4. A network added from that page is tried at once. Once connected, the
   hotspot stays 10 s longer so the phone gets the answer, then closes.
5. Link lost mid-match: the score is unaffected; the board retries for 15 s,
   then opens the hotspot while it keeps retrying (every 60 s, and not while
   a phone is on the hotspot, because retries move the radio channel).

**Serving**

| Path | Served by |
|---|---|
| `/`, `/app.js`, `/style.css` | the admin page (`web_ui/`), gzipped at build time and **embedded in the app**, so the setup page can never be missing or out of step with the API |
| `/api/v1/events` | Server-Sent Events from a separate task (async requests); at most `BEACHREF_EVENT_CLIENTS` (3) open pages |
| `/api/v1/...`, `/garmin-score` | `AdminCore::handle` (one lock; the HTTP task) |
| anything else (`GET`) | redirect to the page (captive-portal probes) |

mDNS advertises `beachref.local` (`_http._tcp`) on both interfaces.

**Storage**

| Data | Where |
|---|---|
| settings, PIN hash, Wi-Fi list, Garmin mapping | NVS namespace `admin` |
| LLM key, Wi-Fi passwords | NVS namespace `secrets`, **plain until bring-up** (see the known exception below) |
| match history, player list | LittleFS `storage` partition: `/storage/history.json`, `/storage/players.json` (written to a temp file, then renamed) |

The Wi-Fi driver keeps no copy of its own (`WIFI_STORAGE_RAM`).

**Memory:** Wi-Fi and lwIP buffers go to PSRAM where possible
(`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`), leaving internal SRAM for TLS,
audio AEC and wake word. The log prints free memory after the network start.

## Bring-up checklist (when the hardware arrives)

1. **Power:** follow docs/assembly.md (multimeter polarity check, 1000 µF
   capacitor). First flash with `BEACHREF_BRIGHTNESS` low (≈40) when powered
   from a laptop port.
2. **Flash / PSRAM:** confirm the module's flash mode (quad vs octal) and that
   the boot log reports 16 MB octal PSRAM; fix `sdkconfig.defaults` if not.
3. **Panel:** the boot screen should scroll `BEACHREF.LOCAL`, then the demo
   match runs. Scrambled rows → switch scan wiring (FULL ↔ INTERLEAVED). Dark
   panel → shift driver FM6126A. Wrong colours → check the R/G/B mapping.
4. **Memory:** the log prints internal SRAM and PSRAM free after the panel
   starts; internal SRAM must stay ample for TLS, audio AEC and wake word (4C).
5. **Current:** measure at full brightness on the demo match and compare with
   the estimate in docs/display_ui.md (~1.1 A average, ~1.55 A worst for the
   panel); re-baseline the power test if needed.
6. **Pins:** re-check the audio pins against the schematic before 4C.
   Run an I2C scan on SDA 47 / SCL 48: expect SHTC3 0x70, PCF85063 0x51,
   QMI8658 0x6A/0x6B and the two audio codecs (datasheet addresses, not yet
   confirmed on this board).
7. **Climate:** add the SHTC3 task (Waveshare's example runs it at 40 kHz
   with long clock-stretch waits) feeding `EngineHost::set_climate()` every
   ~10 s; compare the box reading with a thermometer in the sun; re-tune
   `BEACHREF_THERMAL_DIM_START_C` / `_LIMIT_C` (55 / 65 °C) from what the
   panel actually reaches at full brightness. Add the PCF85063 clock (coin
   cell on the SH1.0 connector) for history timestamps without internet.
8. **Network:** first boot with nothing saved must open `BeachRef-Setup`;
   check that the sign-in page pops up on both an iPhone and an Android
   phone, that a network added there connects and the hotspot closes, that
   `http://beachref.local` opens from a phone and a laptop, that the PIN
   login takes well under a second (PBKDF2, 10,000 iterations), and the free
   internal SRAM after the network start.
9. **Secrets encryption:** enable NVS encryption (`nvs_keys` partition, flash
   encryption decision) and move the LLM key and Wi-Fi passwords there; see
   below.

## Known temporary exception: secrets stored unencrypted

CLAUDE.md invariant #3 asks for secrets in **encrypted** NVS. Until the
hardware is here, Phase 4B stores the LLM API key and Wi-Fi passwords in
plain NVS (decided 2026-11-29): NVS encryption ties into flash encryption and
eFuse key burning, which cannot be tried or recovered without a board.
Secrets are still write-only through the API, never logged, never committed
and never written to the settings store. Enabling encryption is step 9 of the
bring-up checklist; `admin_core` does not change (only the `SecretStore`
adapter, `NvsSecretStore` in web_admin, does).
