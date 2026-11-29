# Firmware (ESP-IDF, ESP32-S3)

`firmware/` is the ESP-IDF project for the Waveshare ESP32-S3-RGB-Matrix.
Phase 4A is a **compile-only skeleton**: it builds in CI and drives the
scoreboard end to end in code, but has not run on hardware yet.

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
| `firmware/components/admin_core` | the admin REST API (docs/rest_api.md) as pure C++17: PIN/sessions, settings, Wi-Fi list, players, history, Garmin webhook; platform access through ports (store, secrets, network, clock, random). The simulator runs it today; 4B-2 adds the `esp_http_server` adapter |
| `firmware/main/board_pins.hpp` | pin map, every pin with its source (docs/pinout.md) |
| `firmware/main/hub75_canvas.hpp` | `ICanvas` on the esp-hub75 DMA driver, double-buffered: the only hardware drawing code |
| `firmware/main/engine_host.*` | the one owner of the match: `MatchEngine` + `ToolDispatcher` + `BannerDirector` behind a mutex; every way of scoring calls `call_tool()` with the LLM tool contract |
| `firmware/main/main.cpp` | NVS init, panel start, display task (core 1, 30 fps), optional demo match |
| `firmware/main/Kconfig.projbuild` | `idf.py menuconfig` → *BeachRef*: scan wiring, shift driver, brightness, frame rate, demo match |
| `firmware/partitions.csv` | nvs, nvs_keys (encrypted secrets, 4B), 6 MB app, 4 MB ESP-SR models (4C), 4 MB LittleFS (web_ui, prompts, sounds) |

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
7. **Secrets encryption:** enable NVS encryption (`nvs_keys` partition, flash
   encryption decision) and move the LLM key and Wi-Fi passwords there; see
   below.

## Known temporary exception: secrets stored unencrypted

CLAUDE.md invariant #3 asks for secrets in **encrypted** NVS. Until the
hardware is here, Phase 4B stores the LLM API key and Wi-Fi passwords in
plain NVS (decided 2026-11-29): NVS encryption ties into flash encryption and
eFuse key burning, which cannot be tried or recovered without a board.
Secrets are still write-only through the API, never logged, never committed
and never written to the settings store. Enabling encryption is step 7 of the
bring-up checklist; `admin_core` does not change (only the `SecretStore`
adapter does).
