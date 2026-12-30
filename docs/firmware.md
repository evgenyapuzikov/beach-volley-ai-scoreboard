# Firmware (ESP-IDF, ESP32-S3)

`firmware/` is the ESP-IDF project for the Waveshare ESP32-S3-RGB-Matrix.
It builds in CI and drives the scoreboard, the admin page and Wi-Fi end to
end in code. **First boot on the real board: 2026-12-12** (board alone, no
panel yet): octal flash and PSRAM, LittleFS, the setup hotspot, the HTTP
server and the HUB75 driver all start (see the bring-up checklist).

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
idf.py -p /dev/ttyACM0 flash monitor   # with the board: see "Flash and debug" below
```

Managed components (esp-hub75) are downloaded on the first build and pinned in
`firmware/dependencies.lock`. `sdkconfig`, `build/` and `managed_components/`
are git-ignored; defaults live in `sdkconfig.defaults`. CI builds the same way
in `espressif/idf:v6.1.1` and uploads the `.bin` files as an artifact.
An existing `sdkconfig` wins over the defaults: after `sdkconfig.defaults` or
`sdkconfig.qemu` changes, delete `sdkconfig` in the build folder (for example
`build-qemu/sdkconfig`) so it is generated again.

## Run in QEMU (no hardware needed)

The same firmware runs in Espressif's QEMU with a build overlay,
`firmware/sdkconfig.qemu`. QEMU emulates neither HUB75 nor Wi-Fi, so that
build swaps exactly two pieces:

| Board | QEMU build (`CONFIG_BEACHREF_TARGET_QEMU`) |
|---|---|
| HUB75 panel (`hub75_panel.cpp`, esp-hub75) | QEMU's virtual screen (`qemu_panel.cpp`, `espressif/esp_lcd_qemu_rgb`): 640×320, each LED a round dot, brightness applied |
| Wi-Fi + setup hotspot + captive DNS (`wifi_manager.cpp`) | emulated OpenCores Ethernet with DHCP (`qemu_ethernet.cpp`), port 80 forwarded to `localhost:8080` |

Everything else is the board's own code: EngineHost, display task, admin core,
HTTP server, admin page, REST API, NVS, LittleFS, SNTP.

```sh
# once (WSL / Linux): QEMU for Xtensa and its network library
python3 $IDF_PATH/tools/idf_tools.py install qemu-xtensa
sudo apt install -y libslirp0

# each time, in firmware/ with ESP-IDF exported
python3 tools/qemu.py           # LED window + serial log, admin page at http://localhost:8080/
python3 tools/qemu.py --fresh   # same, with empty settings and history
python3 tools/qemu.py smoke     # the CI checks, headless
```

- **LED window:** on Windows 11 the window opens through WSLg. Quit with
  `Ctrl+]` in the monitor.
- **What's kept between runs:** settings, the PIN and history survive
  restarts. `tools/qemu.py` keeps its own flash image
  (`build-qemu/beachref_flash.bin`): it refreshes the app and carries the NVS
  and LittleFS partitions over, because `idf.py qemu` alone rebuilds the image
  and wipes them.
- **Smoke test (CI job `firmware-qemu`):**
  1. boot, then serve the gzipped admin page and the status API;
  2. start a match with no side switches and score a point;
  3. the board view returns the panel picture (`GET /api/v1/frame`);
  4. set a PIN and add a player;
  5. restart on the same flash and confirm the PIN and the player persisted,
     and that the Debug section shows the version, restart reason and boot log;
  6. update over the admin page: a file that is not an app is refused, so is
     an upload without the PIN; then the build's own `beachref.bin` goes into
     `ota_1`, the board restarts into it, the player list survives, and *go
     back* restarts into `ota_0`.
- **QEMU limits we work around:**
  - flash at most 16 MB: the QEMU build uses its own partition table,
    `partitions_qemu.csv`, with 3 MB app slots instead of the board's 8 MB
    (the same partitions otherwise);
  - QEMU's octal PSRAM model crashes QEMU (segfault in `psram_transfer`) when
    the second-stage bootloader writes to flash. So `tools/qemu.py` writes
    the otadata entry that selects `ota_0` itself (the bootloader would
    write it on the first boot), and the QEMU build has **no rollback**
    (with rollback the bootloader writes the trial state after every
    update). Updates and *go back* are tested in QEMU; the trial minute and
    the automatic rollback only on the board (bring-up step 11);
  - PSRAM set to 16 MB like the board, because with QEMU's default 32 MB there
    is no address space left to map the flash partitions;
  - no secondary USB console, because its startup waits for a clock
    calibration QEMU doesn't emulate;
  - the emulated network card can't filter multicast, so the log shows
    harmless `mac filter` errors.
- **Not covered:** HUB75 timing, 1/8-scan wiring, colour order on the real
  panel, the Wi-Fi radio and setup hotspot, I2C and audio, real timing and
  power. These are all on the bring-up checklist.

## Flash and debug (USB and Wi-Fi)

What to use when, from the first flash to a closed box on the beach:

| Need | Tool |
|---|---|
| Flash, live log, crash backtraces with file:line | USB cable: `idf.py flash monitor` |
| Why did it crash or restart, after the fact | crash dump in flash: admin page **Settings → Debug**, or `idf.py coredump-info` |
| Breakpoints, step through code, inspect variables | USB cable: built-in USB-JTAG with `idf.py openocd` + `idf.py gdb` |
| Log and health with the box closed | admin page **Settings → Debug** (over Wi-Fi) |
| See the board without a panel (or from afar) | admin page **Score → Board view (live)** |
| Install a new build without the USB cable | admin page **Settings → Firmware update** (see "Update over Wi-Fi") |

### Connect the board (Windows + WSL)

The board has two USB-C ports: **USB** and **Power**. Use **USB**: it is
wired to the ESP32-S3's built-in USB, which is a serial port and a JTAG
debugger at the same time (Windows: `USB JTAG/serial debug unit`, USB ID
`303a:1001`, plus a `USB Serial Device (COMn)`; confirmed). It also powers the
board alone from a laptop. **Power** is for the powerbank once the panel is
connected. Nothing else is needed: no USB-UART adapter, no JTAG probe.

We build in WSL, which does not see USB devices by itself. Pass the port in
with [usbipd-win](https://github.com/dorssel/usbipd-win):

```powershell
# once, Windows (PowerShell): install, then share the port (admin PowerShell)
winget install --exact dorssel.usbipd-win
usbipd list                      # find "USB JTAG/serial debug unit", e.g. BUSID 2-3
usbipd bind --busid 2-3

# every session (normal PowerShell; leave it running)
usbipd attach --wsl --busid 2-3 --auto-attach
```

```sh
# once, WSL: permission for the serial port (log out of WSL and back in)
sudo usermod -aG dialout $USER
ls /dev/ttyACM*                  # the board: /dev/ttyACM0
```

`--auto-attach` matters: the S3's USB port drops off the bus at every reset
and flash, and without it the port would vanish from WSL after the first
flash.

**Without usbipd** (how the first flash was done): build in WSL, flash from
Windows with esptool (`py -m pip install --user esptool`), in the build folder
(`\\wsl$\Ubuntu\home\<you>\...\firmware\build`, or a copy of `flash_args`,
`bootloader/`, `partition_table/`, `ota_data_initial.bin` and `beachref.bin`):
`py -m esptool --chip esp32s3 -p COM3 -b 921600 write-flash "@flash_args"`.
Any serial terminal (PuTTY, 115200 baud) then shows the log, but without the
backtrace decoding of `idf.py monitor`. To reset the board from a script with
pyserial on Windows, write DTR after every RTS change (`s.rts = True; s.dtr =
s.dtr`): Windows applies an RTS change only together with DTR (esptool does
the same); without it the reset never happens and the port stays silent.

**Before the first flash, keep the factory image:** `py -m esptool -p COM3 -b
921600 read-flash 0 0x2000000 factory.bin` (32 MB, about 3 minutes); then
`erase-flash` once, so the demo's leftovers in NVS and the file-system area
do not meet our firmware. `write-flash 0 factory.bin` restores it.

### Flash and watch the log

```sh
. ~/esp/esp-idf/export.sh && cd firmware
idf.py -p /dev/ttyACM0 flash monitor     # build if needed, flash, then the live log
```

- **Quit** the monitor with `Ctrl+]`; `Ctrl+T` then `Ctrl+R` resets the board.
- **Crash backtraces:** on a crash the board prints a `Backtrace: 0x4200....`
  line and restarts; the monitor turns each address into function, file and
  line right below it. Use the same build's ELF (`build/beachref.elf`).
- **Board won't take a flash** (USB hogged by a bad build, or "No serial data
  received"): hold **BOOT**, press and release **RST**, release **BOOT**: the
  ROM download mode always answers. Flash, then press **RST**.
- **What the log tells at boot** (main.cpp): the last restart reason
  (`power_on`, `crash`, `brownout`, `task_watchdog`...), whether a crash dump
  is saved, free internal SRAM and PSRAM at boot / after the network / after
  the panel, the panel driver, Wi-Fi and the IP address.
- **More detail for one part:** `idf.py menuconfig` → *Component config* →
  *Log* sets the default level; in code `esp_log_level_set("web_admin",
  ESP_LOG_DEBUG)` raises one tag only. Never log per frame in the display
  task (30 fps).

### Crash dumps

A crash (`panic`) saves a core dump (ELF) to the `coredump` partition
(64 KB, `CONFIG_ESP_COREDUMP_ENABLE_TO_FLASH`) before the restart. It stays
until it is cleared or overwritten by the next crash, so the box doesn't need
to be open when it happens:

- admin page **Settings → Debug** shows the crashed task, the reason and the
  backtrace addresses, and can clear the report;
- `idf.py -p /dev/ttyACM0 coredump-info` (USB, same build's ELF) prints every
  task's call stack with file:line; `coredump-debug` opens it in GDB;
- addresses from the admin page decode offline:
  `xtensa-esp32s3-elf-addr2line -pfiaC -e build/beachref.elf 0x42001234 0x42005678`.

### Step debugging (JTAG over the same cable)

```sh
# once, WSL: let OpenOCD use the USB device
sudo cp $(find ~/.espressif/tools/openocd-esp32 -name 60-openocd.rules | head -1) /etc/udev/rules.d/
sudo udevadm control --reload-rules && sudo udevadm trigger

# terminal 1                        # terminal 2
idf.py openocd                      idf.py gdb     # then: break app_main, continue, bt, info locals
```

The [ESP-IDF VS Code extension](https://github.com/espressif/vscode-esp-idf-extension)
does the same with breakpoints in the editor. Rarely needed: the log, the
monitor's backtrace decoding and the crash dump answer most questions. While
the debugger halts the CPU, the panel freezes and Wi-Fi drops; that is normal.

### Over Wi-Fi: Debug section and board view

- **Settings → Debug** (PIN; `GET /api/v1/debug`, docs/rest_api.md): app
  version and build time, uptime, the last restart reason, free / lowest /
  largest internal SRAM and free PSRAM, the crash summary, and the **last
  16 KB of the log** (`start_log_capture()` copies every log line into a
  PSRAM buffer, admin_core `LogRing`; the serial output is unchanged). *Copy
  log* puts it on the clipboard to paste into an issue.
- **Score → Board view (live)** (`GET /api/v1/frame`): the panel's picture,
  polled 4 times a second while open. The display task draws through a
  `TeeCanvas` (display_ui `frame_tap.hpp`) that copies each frame only while
  the view was read in the last 10 s, so it costs nothing when closed. It
  works without a panel: if the HUB75 driver fails to start, the display task
  still draws for the board view. Brightness is shown as a number; the dots
  are drawn at full brightness.

### Update over Wi-Fi

Once the board has been flashed over USB, new builds can go on over Wi-Fi:
admin page **Settings → Firmware update** (PIN; `POST /api/v1/firmware`,
docs/rest_api.md), choose `build/beachref.bin` (the app image: not the
bootloader, not the merged flash image, not the ELF) and press *Install*.

- **Two app slots** (`partitions.csv`): `ota_0` and `ota_1`, 8 MB each. USB
  flashing writes `ota_0`; an update goes into whichever slot is not running,
  so the previous firmware stays on the board.
- **Checked before it is written:** the first 288 bytes must be an ESP32-S3
  app image of the project `beachref` (admin_core `FirmwareUpload`); anything
  else is refused before the spare slot is touched. At the end ESP-IDF checks
  the image's checksum and SHA-256 (`esp_ota_end`). The upload streams to
  flash in 4 KB pieces (`web_admin/src/ota.cpp`); the panel shows `UPDATE`,
  then `RESTART`.
- **On trial, then confirmed** (`CONFIG_BOOTLOADER_APP_ROLLBACK_ENABLE`):
  the new firmware boots as *pending verify*. Once it has run for 60 s with
  the network and the HTTP server up, it confirms itself (log: `new firmware
  confirmed`). If it crashes, hits a watchdog or loses power before that, the
  bootloader starts the previous firmware at the next boot; if it cannot start
  the network at all, it rolls back at once. The log of the old firmware then
  says `an update (...) failed its check`.
- **Go back** (button in the same section, `POST /api/v1/firmware/go-back`):
  boots the other slot's firmware, for a build that works but behaves worse.
- **What survives:** settings, PIN, Wi-Fi list, history, players and paired
  watches (NVS and LittleFS are not touched). A match in progress is lost
  with the restart.
- **Needs a PIN:** firmware updates are refused until an admin PIN is set
  (the setup hotspot is open). The images are **not signed** yet; secure boot
  with signed images is a production decision together with flash
  encryption (bring-up step 10).
- **From a laptop:** log in, then
  `curl -b "beachref_session=<token>" -H "Content-Type: application/octet-stream" --data-binary @build/beachref.bin http://beachref.local/api/v1/firmware`
  (the token is the `beachref_session` cookie from `POST /api/v1/auth/login`).
- **When it does not come back:** USB still works as always
  (`idf.py flash`, or BOOT + RST for download mode); a USB flash writes
  `ota_0` and resets the slot choice.

### Good habits on this board

- **First flash with the board alone** on the laptop's USB, then add the panel
  (docs/assembly.md), at low `BEACHREF_BRIGHTNESS`.
- **One change at a time** at bring-up, and keep the last good `.bin` (CI
  uploads every build as an artifact); flashing it back is 30 seconds, and
  after an update over Wi-Fi the previous build is one *Go back* away.
- **`brownout` as the restart reason means power,** not code: weak powerbank,
  thin cable, or the missing 1000 µF capacitor (docs/assembly.md).
- **`task_watchdog`** means a task blocked the CPU for 5 s; the log names it.
- **Watch the lowest internal SRAM** (Debug section, `internal_min_free`): TLS
  and ESP-SR need it; anything big goes to PSRAM. The listener logs a
  heartbeat every 10 minutes (chunks fed / fetched / with speech).
- **Stack overflows** show as `***ERROR*** A stack overflow in task X`; raise
  that task's stack in `xTaskCreate`.

## Layout

| Path | Role |
|---|---|
| `firmware/components/{match_engine,display_ui,voice_core}` | the same pure C++17 code as the host tests and simulator (dual-mode CMake: IDF component on device) |
| `firmware/components/admin_core` | the admin REST API (docs/rest_api.md) as pure C++17: PIN/sessions, settings, Wi-Fi list, players, history, watch protocol; platform access through ports (store, secrets, network, clock, random). Also the Wi-Fi decisions (`WifiPolicy`) and captive DNS replies. Same code in the simulator and on the board |
| `firmware/components/web_admin` | ESP-IDF only: Wi-Fi manager + setup hotspot, captive DNS, mDNS, SNTP, HTTP server with the embedded admin page, NVS/LittleFS stores (see Network below), diagnostics, firmware updates (`ota.cpp`) |
| `firmware/components/ble_watch` | ESP-IDF only, board build only: the NimBLE peripheral of the watch link (docs/watch_ble.md); the protocol itself is `admin_core`'s |
| `firmware/components/psram_alloc` | ESP-IDF only: global `operator new` that sends a flagged task's C++ allocations to PSRAM (`mem::prefer_psram_for_this_task()`) |
| `firmware/main/board_pins.hpp` | pin map, every pin with its source (docs/pinout.md) |
| `firmware/main/panel.hpp` | the panel the display task draws on: `hub75_panel.cpp` on the board, `qemu_panel.cpp` in the QEMU build |
| `firmware/main/hub75_canvas.hpp` | `ICanvas` on the esp-hub75 DMA driver, double-buffered: the only hardware drawing code |
| `firmware/main/engine_host.*` | the one owner of the match: `MatchEngine` + `ToolDispatcher` + `BannerDirector` + `PlayerRegistry` behind a mutex; every way of scoring calls `call_tool()` with the LLM tool contract; also admin_core's `MatchBackend` |
| `firmware/main/main.cpp` | log capture, NVS init, network start, panel start (no panel: draws for the board view only), display task (core 1, 30 fps, through a `TeeCanvas` for the admin page's board view), demo match (stops once the admin page, a watch or voice scores; that point starts a real match at 0-0) |
| `firmware/main/Kconfig.projbuild` | `idf.py menuconfig` → *BeachRef*: scan wiring, shift driver, brightness, frame rate, demo match |
| `firmware/partitions.csv` | nvs (24 KB), nvs_keys (for encrypted NVS at bring-up), otadata, two 8 MB app slots `ota_0` / `ota_1` (updates over Wi-Fi; 6 MB until Phase 4C step 5, the change needs one full USB flash and empties LittleFS), 4 MB ESP-SR models at 0x1020000 (4C), 4 MB LittleFS (history, players), 64 KB crash dump; ends at 24.2 MB of the 32 MB. `partitions_qemu.csv`: the same with 3 MB app slots for QEMU's 16 MB flash |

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
   the settings). The panel scrolls the hotspot name and `4.3.2.1`. A
   phone joining it gets the admin page as its "sign in to network" page
   (catch-all DNS + redirects; no DHCP option 114, which names an HTTPS
   portal API and kept phones from probing). The hotspot is `4.3.2.1/24`, not
   the esp_netif default `192.168.4.1`: Android takes a connectivity check
   that resolves to a private address as "no internet" and shows no sign-in
   page. Each probe host is logged once
   (`captive probe: ...`).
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
| `/api/v1/...`, `/watch` | `AdminCore::handle` (one lock; the HTTP task) |
| anything else (`GET`) | redirect to the page (captive-portal probes) |

mDNS advertises `beachref.local` (`_http._tcp`) on both interfaces.

**Storage**

| Data | Where |
|---|---|
| settings, PIN hash, Wi-Fi list | NVS namespace `admin` |
| LLM key, Wi-Fi passwords | NVS namespace `secrets`, **plain until bring-up** (see the known exception below) |
| match history, player list, tournament | LittleFS `storage` partition: `/storage/history.json`, `/storage/players.json`, `/storage/tournament.json` (written to a temp file, checked, then renamed; the tournament was in NVS before and is read from there once) |

The Wi-Fi driver keeps no copy of its own (`WIFI_STORAGE_RAM`).

**Memory:** Wi-Fi and lwIP buffers go to PSRAM where possible
(`CONFIG_SPIRAM_TRY_ALLOCATE_WIFI_LWIP`), leaving internal SRAM for TLS,
audio AEC and wake word. The log prints free memory after the network start.
With voice and Bluetooth running, internal RAM is the board's tightest
resource; see the step 5 notes in the bring-up checklist. The store
(`device_store.cpp`) runs flash access from a task whose stack is in PSRAM
(the voice listener: "brighter", a point that wins a match) on one worker
task with an internal stack (`flash_io`, 4 KB, made at mount and kept),
because ESP-IDF asserts on flash access from a PSRAM stack. A task per call
failed when internal RAM ran low during a cloud turn, which dropped the
write. A Wi-Fi scan or a microphone recording from the admin
page runs with the admin lock released, so watches and voice commands are not
held up for those seconds.

## Bring-up checklist (when the hardware arrives)

1. **Power:** follow docs/assembly.md (multimeter polarity check, 1000 µF
   capacitor). First flash with `BEACHREF_BRIGHTNESS` low (≈40) when powered
   from a laptop port. Before the panel arrives: flash the board alone (see
   "Flash and debug"); the admin page's **Board view** shows the scoreboard
   the panel would show.
2. **Flash / PSRAM:** done 2026-12-12. esptool `flash-id`: ESP32-S3 (QFN56)
   rev v0.2, 32 MB **octal** flash (Macronix `c2`/`8039`, 1.8 V, set in
   eFuse), embedded 16 MB PSRAM (AP, 1.8 V). `sdkconfig.defaults` now sets
   `CONFIG_ESPTOOLPY_OCT_FLASH` (off again in `sdkconfig.qemu`). Boot log:
   `spi_flash: detected chip: mxic (opi)`, `flash io: opi_dtr`, `Found 16MB
   PSRAM device`, `Speed: 80MHz`, memory test OK. (The bootloader's
   `SPI Mode : SLOW READ` is normal for octal flash; the app switches to
   OPI DTR.) The PSRAM memory test costs ~0.8 s of boot time
   (`CONFIG_SPIRAM_MEMTEST`); keep it until the board has proven itself.
   First boot, board alone: internal SRAM free 308 KB at boot, 194 KB after
   the network, 169 KB after the panel driver (largest block 98 KB); PSRAM
   16.3 MB free. Restart reason after a USB reset: `usb`.
3. **Panel:** the boot screen should scroll `BEACHREF.LOCAL`, then the demo
   match runs. Scrambled rows → switch scan wiring (FULL ↔ INTERLEAVED). Dark
   panel → shift driver FM6126A. Wrong colours → check the R/G/B mapping.
4. **Memory:** the log prints internal SRAM and PSRAM free after the panel
   starts; internal SRAM must stay ample for TLS, audio AEC and wake word (4C).
5. **Current:** measure at full brightness on the demo match and compare with
   the estimate in docs/display_ui.md (~1.1 A average, ~1.55 A worst for the
   panel); re-baseline the power test if needed.
6. **Pins and audio:** done 2026-12-12. The audio pins agree between
   Waveshare's own BSP and xiaozhi; the I2C scan at boot finds 0x18 ES8311,
   0x40 ES7210, 0x51 PCF85063, 0x6b QMI8658, 0x70 SHTC3. Speaker and mics
   checked from the admin page (Debug → *Audio check*): the whistle plays
   clearly with no hiss at idle; a recording made while it plays peaks at
   3.18 kHz (the whistle), and speech records clearly. At codec volume 100
   with a full-scale whistle the board stays up on a laptop USB port. Loud
   enough for a room, maybe not for a beach: compare with the powerbank and
   the speaker in the enclosure; the external speaker upgrade (CLAUDE.md) is
   the fallback.
7. **Voice (4C):** done (step 3, 2026-12-13): `voice_agent::Listener` runs
   ESP-SR 2.6.2: audio front end "MR" (mic 1 + the speaker reference from
   TDM slot 1: echo cancellation, VAD), wake word "Hey Beach Ref"
   (microWakeWord, see below) or the BOOT button
   (GPIO 0) as push-to-talk; then MultiNet 7 (English, 5 s) listens for one
   phrase of `prompts/commands.json` (embedded in the app) →
   `EngineHost::voice_command` → `voice::CommandRouter` → the same tools as
   the LLM, and the reply clips. A short chime and the cyan status pixel
   show that the board listens. MultiNet reports a phrase only above its own
   threshold, and its scores (0.15..0.96 heard) are not on the scale of
   `min_confidence` (Vosk), so a detection counts as sure. Models:
   `srmodels.bin` (mn7_en; wn9_hiesp until 2026-12-14) in the 4 MB `model` partition at
   0x1020000 (0xC20000 before step 5); `idf.py flash` writes it, or by
   hand: `esptool write-flash 0x1020000 build/srmodels/srmodels.bin`. Memory: ESP-SR adds ~43 KB static
   and ~85 KB at start in internal RAM even with
   `CONFIG_SPIRAM_MALLOC_ALWAYSINTERNAL=4096` and its task stacks in PSRAM:
   internal free after start is ~48 KB (was ~150 KB). Since 2026-12-14
   (no WakeNet, threshold 512 instead of 4096) the board idles at ~68 KB
   internal free with the panel, Wi-Fi and Bluetooth running (lowest
   39.8 KB, at boot). The app is 5.4 MB of
   the 6 MB slot. While the listener runs, `GET /debug/mic` copies its
   stream (`AudioIo::stream_read`). Tested with the Windows voices from a
   laptop speaker: "point left / right", "score", "undo" all ran.
   **Wake word "Hey Beach Ref" (2026-12-14):** our microWakeWord model
   (`voice_agent::MicroWake`) runs on the front end's cleaned audio and is
   the only wake word: ESP-SR's WakeNet ("Hi ESP") is off
   (`wakenet_init = false`, also with an older `srmodels.bin` that still
   holds wn9_hiesp: an update over Wi-Fi does not rewrite the `model`
   partition). Micro speech
   frontend (40 features per 10 ms, buffers in PSRAM via `USE_ESP32`) →
   TensorFlow Lite Micro (`espressif/esp-tflite-micro`, model
   `voice_agent/models/hey_beach_ref.tflite`, 62 KB, arena 26 KB in PSRAM)
   → `voice::WakeDetector` (average of 5 inferences ≥ 0.95, ~1 s cool-off).
   Measured: ~3.2 ms per inference every 30 ms on core 1, 1.5 KB internal
   RAM. Trained on the laptop (`models/train/README.md`); on held-out real
   recordings every wake word was caught and no look-alike or talk clip
   woke it.
   **AI referee (step 4, 2026-12-13):** speech after the wake word that is no
   board phrase (ended by ~0.8 s of quiet, judged from ~1 s after the wake
   word; at most 6 s) goes to `voice_agent::CloudVoice` →
   `voice::Referee::turn` (host-tested: Gemini REST `generateContent`, the
   clip as inline WAV, tools from `prompts/tools.json` as
   `parametersJsonSchema`, ≤ 4 tool rounds, score guard, a scrubbed memory
   of the last two replies) → `Referee::speak` (Gemini TTS, voice "Puck",
   24 → 16 kHz) → `voice::make_loud` (the clips' loudness processing, on the
   board) → ClipPlayer. Settings from the admin page (provider must be
   Gemini: it hears the clip; key, model, persona, language). Fallbacks: TTS
   fails or is out of quota → the score clips of the tools that ran and the
   reply as running text; Gemini unreachable → the `no_internet` clip; no
   key → "Say again?". Measured on home Wi-Fi: ~5-7 s for the turn (one TLS
   connection reused for every request of a turn) + ~2-4 s for the speech.
   Memory: TLS (PSA) failed with "insufficient memory" at 0.2 KB internal
   free; mbedTLS now allocates in PSRAM with dynamic buffers, and Wi-Fi gives
   up speed for RAM (dynamic TX buffers, 8 static RX buffers, no Wi-Fi IRAM
   optimisation): ~60 KB internal free while idle, ~10 KB lowest during a
   turn. App size then: 5.7 MB of the 6 MB slot, so step 5 made the slots
   8 MB.
   **Bluetooth watch link (step 5, 2026-12-13):** `firmware/components/ble_watch`
   is a NimBLE peripheral (docs/watch_ble.md): advertises `BR-xxxx` (board code
   from the Bluetooth address; this board is `BR-1050`), up to 3 connections,
   the Intent / State / Info characteristics; every frame goes to
   `AdminCore::ble_*` through `web_admin` (`web::ble_write` and friends), and
   State is notified when the board's state changes (checked every 150 ms
   against the engine's revision, rebuilt at once after a change and
   otherwise once a second for the clock: `admin::RefreshGate`) and after
   each intent. Peripheral role only, no security manager (Connect IQ
   cannot bond), host memory in PSRAM. Not in the QEMU build. Tested with a
   laptop BLE client playing the watch: pairing, HELLO, point, retry (`dup`),
   undo, 30-60 ms per intent. App: 5.9 MB of the 8 MB slot (27 % free).
   Memory: the BLE controller takes ~35 KB of internal RAM. Started before
   the panel, it left the HUB75 driver no room for its DMA descriptors, so it
   starts after the panel. To win back internal RAM: the display, demo, clip,
   BLE, cloud (AI referee), live-update (`sse`) and captive DNS task stacks
   are in PSRAM (`xTaskCreatePinnedToCoreWithCaps`; a task with a PSRAM stack
   reaches flash only through the store's `flash_io` worker, never directly:
   NVS, LittleFS, OTA and Wi-Fi config writes from such a stack assert), and
   `firmware/components/psram_alloc` lets a task send its C++ `new` to PSRAM
   (`mem::prefer_psram_for_this_task()`, used by `app_main` (the engine and
   the admin core with the match history are built there), the HTTP handler,
   the live-events, Wi-Fi, display and clip tasks, the listener's detect
   loop, the AI referee and the BLE tasks). Hardware AES needs an internal DMA
   buffer that a cloud turn could no longer get ("esp-aes: Failed to allocate
   memory"), so mbedTLS uses software AES (`CONFIG_MBEDTLS_HARDWARE_AES=n`).
   Result: ~16-20 KB internal free while idle, under 4 KB at the lowest during
   an AI referee turn (which then takes ~12 s). That margin is thin: check
   `internal_min_free` after any change. Step 2
   (2026-12-12): the reply clips
   (`prompts/clips/*.wav`, Gemini TTS voice "Puck", made by
   `simulator/voice/make_clips.py`) are packed at build time
   (`voice_agent/tools/pack_clips.py`: bass cut, consonants raised, a
   look-ahead limiter for a loud and even speech level, 5 ms fades; the WAVs
   themselves stay as recorded) and
   embedded in the app (2.7 MB; the app is 4.3 MB of the 6 MB slot; QEMU
   builds leave them out). `voice_agent::ClipPlayer` says them: the score
   after every point / undo, "new match", "sides switched" (`voice::announce`,
   by the commentary level; never for the demo match), the whistle when a
   timeout or break runs out, and at start "Beach Ref is on" plus Wi-Fi
   connecting / connected / lost / setup hotspot. The admin volume setting
   drives the speaker; "Beach Ref is on" waits until the settings are loaded,
   so it plays at that volume too. The first point, undo, new match or match
   change from a watch, the admin page or voice ends the demo match: a real
   match starts at 0-0 (default teams) and is announced and recorded.
8. **Climate and clock:** done 2026-12-13 (`firmware/main/sensors.cpp`; byte
   formats in `admin_core/board_chips.hpp`, host-tested). The SHTC3 (0x70) is
   read every 10 s at 100 kHz with the no-clock-stretch command (Waveshare's
   example needs 40 kHz and long stretch waits for the other one) into
   `EngineHost::set_climate()`: `show_climate`, "temperature", the overheat
   dimming and `/status`; three failed readings in a row clear it (no
   dimming for heat then). First reading on a desk: 29.6 °C, 39.6 % RH. The
   PCF85063 clock (0x51) sets the system time at boot when it kept the time,
   and is written after every SNTP sync, so history timestamps work offline
   after the board has been online once; it keeps time across resets, and
   across power cuts only with a coin cell on the SH1.0 connector (the
   board's first boot found it without time). The Debug section shows both.
   Still to do: compare the box reading with a thermometer in the sun and
   re-tune `BEACHREF_THERMAL_DIM_START_C` / `_LIMIT_C` (55 / 65 °C) from what
   the panel actually reaches at full brightness.
9. **Network:** first boot with nothing saved must open `BeachRef-Setup`;
   check that the sign-in page pops up on both an iPhone and an Android
   phone, that a network added there connects and the hotspot closes, that
   `http://beachref.local` opens from a phone and a laptop, that the PIN
   login takes well under a second (PBKDF2, 10,000 iterations), and the free
   internal SRAM after the network start.
   First test 2026-12-12 (Android, board alone): `BeachRef-Setup` joined,
   the admin page opened at `http://192.168.4.1`, a home network added in
   Settings connected in ~3.5 s (`sta ip ... gw ...`) and the hotspot closed
   10 s later; `http://beachref.local` then resolved from a Windows laptop on
   the same network. After 10 minutes: internal SRAM 152 KB free, lowest
   101 KB. Still to check: the sign-in page popping up by itself (iPhone
   and Android), the phone hotspot, the PIN login time.
10. **Secrets encryption:** enable NVS encryption (`nvs_keys` partition, flash
   encryption decision) and move the LLM key and Wi-Fi passwords there; see
   below. Decide on secure boot with signed images at the same time (updates
   over Wi-Fi accept any BeachRef image today).
11. **Update over Wi-Fi:** after the first USB flash, install the same build
   from the admin page: the log shows `ota_1` on trial, then `new firmware
   confirmed` a minute later; *Go back* returns to `ota_0`. Then cut the power
   during the trial minute once: the board must come back on the previous
   firmware. Note how long a 1.3 MB upload takes over the phone hotspot.

## Known temporary exception: secrets stored unencrypted

CLAUDE.md invariant #3 asks for secrets in **encrypted** NVS. Until the
hardware is here, Phase 4B stores the LLM API key and Wi-Fi passwords in
plain NVS (decided 2026-11-29): NVS encryption ties into flash encryption and
eFuse key burning, which cannot be tried or recovered without a board.
Secrets are still write-only through the API, never logged, never committed
and never written to the settings store. Enabling encryption is step 10 of the
bring-up checklist; `admin_core` does not change (only the `SecretStore`
adapter, `NvsSecretStore` in web_admin, does).
