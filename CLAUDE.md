# CLAUDE.md — Beach Volley AI Scoreboard

## 1. Project Overview

**Repository:** `https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard`

We are building a portable, sunlight-readable, battery-powered, voice-controlled **AI Beach Volleyball Scoreboard ("BeachRef")** designed for outdoor courts (readable from **8 meters** in direct Mediterranean beach sunlight).

Once connected to the internet via a smartphone Wi-Fi hotspot (or regular Wi-Fi) and configured through its local web admin page, the scoreboard operates **fully hands-free via voice**:
- Players start a match by specifying target points, team sizes (2v2, 3v3, 4v4), player names, and first server.
- The scoreboard tracks points, sets, side-outs, server rotation, technical timeouts, and side switches.
- An LLM-powered voice referee announces scores, gives rotation/side-switch cues, tells jokes, and hypes or playfully roasts players.
- Our own Garmin watch app (`POST /watch`) also scores the board: a silent/windy-weather fallback.

---

## 2. Non-Negotiable Architectural Invariants

1. **Deterministic State Engine as Single Source of Truth:**
   - **NEVER** allow the LLM to track the score, sets, or server rotation in its conversation history.
   - All game rules, arithmetic, rotation logic, side-switch triggers, and undo history live in a deterministic C++17 `MatchEngine`.
   - The LLM acts strictly as a natural-language interface and commentator via **structured tool/function calls**.
2. **Strict Hardware Decoupling (Host-Testable Core):**
   - `match_engine/`, `display_ui/`, `voice_core/`, `tournament/` and `admin_core/` MUST contain **zero ESP-IDF, Arduino, or FreeRTOS headers**.
   - Both must compile and pass unit tests natively on Linux/Windows/macOS so contributors without physical hardware can develop and test via PRs and GitHub Actions CI.
   - All display rendering targets an abstract `ICanvas` interface (`setPixel`, `clear`, `present`, etc.).
3. **Zero Hardcoded Secrets:**
   - Never commit Wi-Fi credentials, LLM API keys, or admin PINs to the repository.
   - On-device secrets are configured exclusively via the web admin portal and stored in encrypted ESP32 NVS. Commit only `*.example.*` templates.
   - *Temporary exception (until hardware bring-up):* secrets are stored in plain NVS; NVS encryption is enabled at bring-up (`docs/firmware.md`, "Known temporary exception").
4. **Power & Sunlight Efficiency:**
   - Keep the 64×32 LED background **pure black (`#000000`)** and light only digits/indicators to keep powerbank draw around 1.5–2.5 A (5 V / 3 A source; avoids brown-outs, extends battery life, limits heat in the sealed enclosure) while maximizing outdoor contrast.
   - Enforced budget (`tests/display_ui/test_power_budget.cpp`): **estimated panel current** (colour-weighted from 8.2 A at full white) for scoreboard frames over all scores 0-0..30-30 must stay **≤ 1.5 A average and ≤ 2.0 A worst case** (default Varsity 3D digits ~1.23 A / ~1.57 A; every digit font and style is checked). The test switched from a lit-pixel share (≤ 25 % → 26 % / 37 %) because that measure counts dim elements such as the grey clock as fully lit; the lit share is still printed. Re-baseline against measured current once hardware arrives.
5. **ESP32-S3 Memory Discipline:**
   - Keep HUB75 DMA framebuffers in **Octal PSRAM** (`CONFIG_HUB75_EXTERNAL_FRAMEBUFFERS` with octal PSRAM at 80 MHz, see `firmware/sdkconfig.defaults`) so internal SRAM remains available for TLS/WebSockets, audio AEC, and wake-word detection.

---

## 3. Target Hardware Specifications

### Controller: Waveshare `ESP32-S3-RGB-Matrix` Driver Board
- **MCU / Memory:** ESP32-S3, **32 MB Flash**, **16 MB Octal PSRAM**.
- **Wireless:** 2.4 GHz Wi-Fi + **Bluetooth 5 LE (BLE) ONLY**.
  - *Hardware limitation:* No Classic Bluetooth (BR/EDR / A2DP) and no LE Audio. Cannot natively pair to standard Bluetooth speakers.
- **Audio Hardware:**
  - Input: Dual onboard MEMS microphones through the **ES7210** mic ADC; echo cancellation (AEC) is ESP-SR software fed with a copy of the speaker signal.
  - Output: **ES8311** audio codec driving an included **8Ω 5W speaker**.
  - *Phase 1:* Use the built-in 5W speaker.
  - *Future Audio Upgrade:* Add a 5V Bluetooth 5.3 A2DP transmitter dongle (or 3.5 mm AUX line-out tap) inside the rear enclosure for an external BT speaker, plus an optional BLE push-to-talk (PTT) shutter button on the net post for windy days.
- **Display & Power Interfaces:** Onboard HUB75 connector (supports up to 64×64), USB Type-C (power + programming), and onboard 5V VH4 2-pin power output rated up to 10 A.
- **Pinout Rule:** Never guess GPIO pin numbers. Always verify against the official Waveshare `ESP32-S3-RGB-Matrix` schematic / `78/xiaozhi-esp32` board definition (`ESP32-S3-RGB-Matrix` v2.4.0+).

### Display: LYSONLED Outdoor P5 Full-Color LED Module
- **Physical Size & Resolution:** `320 × 160 mm`, `64 × 32` pixels (5 mm pitch, 1R1G1B, SMD1921).
- **Outdoor Visibility:** **>4,500 nits** white balance, IP65 silicone-potted waterproof front face with raised plastic sun louvers.
- **CRITICAL — Scan Mode:** **1/8 scan constant current** (1,920 Hz refresh rate).
  - Standard indoor 1/16-scan HUB75 code will scramble rows.
  - Firmware uses the native ESP-IDF component **`esphome/esp-hub75`** with its **1/8-scan 32 px scan wiring** (`SCAN_1_8_32PX_FULL`, or `SCAN_1_8_32PX_INTERLEAVED`; selectable in menuconfig). It replaced the Arduino-style `ESP32-HUB75-MatrixPanel-DMA` in Phase 4 (see `docs/firmware.md`).
- **Power Characteristics (5V DC):**
  - Rated 300 W/m² avg / 800 W/m² max → for one `0.0512 m²` panel: **~15.4 W (3.1 A)** avg video, **~41 W (8.2 A)** full-white max, **~7.5–12.5 W (1.5–2.5 A)** typical scoreboard digits on black.
  - Operating temp: −30 °C to +65 °C.
- **Included Accessories:** 16-pin HUB75 flat ribbon cable, 5V power cable, rear silicone sealing gasket.

### Power, Protection & Mounting
- **Power Source:** Standard USB-C powerbank (5V / 3A+ output).
- **Electrical Safety:** Always verify +5V/GND polarity on the VH4 cable with a multimeter before connecting; add a **1000 µF 16V** electrolytic capacitor across 5V/GND to prevent brownout resets during brightness spikes.
- **Enclosure & Mount:** Rear IP65 ABS junction box (~115×90×55 mm or 158×90×40 mm) with acoustic foam windscreen over mic ports; aluminum floor tripod (0.5 m or 1.5 m) with a 110–180 mm spring tablet clamp gripping the 160 mm tall panel.

---

## 4. Repository Structure

```text
beach-volley-ai-scoreboard/
├── CLAUDE.md
├── README.md
├── firmware/
│   ├── components/
│   │   ├── match_engine/     # Pure C++17 (NO ESP32 headers) — rules, rotations, side-switch, undo
│   │   ├── display_ui/       # Pure C++17 — 64x32 layout, bitmap fonts, banners via ICanvas
│   │   ├── voice_core/       # Pure C++17 — LLM tool dispatch onto MatchEngine, commentary/banter policy
│   │   ├── tournament/       # Pure C++17 — Tunis (5 players) / 4-player rounds: schedule, results, standings
│   │   ├── voice_agent/      # Wake-word (ESP-SR), audio pipeline, LLM transport (uses voice_core)
│   │   ├── ble_watch/        # ESP-IDF only: NimBLE peripheral of the watch link (protocol in admin_core)
│   │   ├── admin_core/       # Pure C++17 — admin REST API logic (PIN, settings, Wi-Fi list, players, history, Garmin), sensor chip byte formats
│   │   └── web_admin/        # ESP-IDF only: Wi-Fi manager + setup hotspot, captive DNS, mDNS, HTTP server for admin_core, NVS/LittleFS stores
│   └── main/                 # Waveshare ESP32-S3-RGB-Matrix hardware glue & HUB75 1/8-scan setup
├── web_ui/                   # Lightweight (<50KB gzipped) mobile SPA Admin UI, embedded gzipped in the firmware
├── simulator/                # Browser 64x32 LED simulator, admin API mock, voice/ desktop harness (Gemini), page voice (--voice)
├── deploy/                   # Cloud demo: Dockerfile (built by CI, sim-image.yml), Compose + Caddy (docs/deploy.md)
├── watch/garmin/             # Connect IQ watch app (Monkey C: Instinct 2/2X/3, fēnix 6/7/8/E, epix, Enduro 3, Forerunner, Venu 3/4/X1, vívoactive 5/6): thin client of docs/watch_protocol.md
├── prompts/                  # tools.json (LLM tool contract), system_prompt.md, personas/*.json
├── tests/                    # Native C++ unit tests (GoogleTest/Catch2) run in GitHub Actions
├── docs/                     # Pinouts, wiring diagram, 1/8-scan notes, API & tool JSON schemas
└── .github/workflows/        # CI: native unit tests + ESP-IDF compile check
```

---

## 5. Module Specifications

### A. `match_engine/` (Pure C++17)
Must implement complete, deterministic beach volleyball logic:
- **Match Configuration:**
  - `win_points`: configurable (default `21`; common presets `21`, `15`, `11`, or custom).
  - `win_by_two`: boolean (default `true`).
  - `best_of_sets`: `1` or `3` (deciding set defaults to `15` points when `best_of_sets == 3`).
  - `point_cap` / `deciding_set_point_cap`: optional score cap per set (default `0` = none; must be greater than the set's target). With `win_by_two`, the first team to reach the cap wins the set even with a 1-point lead (e.g. 21 capped at 23 → 23-22 wins).
  - `teams`: Team A and Team B with customizable names/colors (default `Team 1` vs `Team 2`; internal IDs stay `A`/`B`) and flexible roster sizes (`2v2`, `3v3`, `4v4`, etc.) with player names.
- **Player Registry:** `PlayerRegistry` keeps the list of known players across matches (stable IDs, ASCII case-insensitive name matching, matches played/won, last played). `record_match()` remembers every rostered name after a match. Persisted by the caller via `to_json()` / `from_json()` (NVS/LittleFS on device).
- **Game State & Rules:**
  - Tracks current set points, sets won, serving team, and **exact current server per team**.
  - **Server rotation:** Advances a team's server index **only on a side-out** (when serve switches to that team), cycling through the team's player list in order.
  - **Side switch alerts:** Automatically flags `side_switch_due = true` when `(scoreA + scoreB) % 7 == 0` in 21-point sets, or `% 5 == 0` in 15-point sets (configurable per match: any interval, or `0` = no side switches). With `auto_swap_sides` (default on) the board's left/right orientation swaps automatically on that point, and undoing the point swaps it back; the scoreboard shows a yellow `<-->` switch sign next to the score until the next point.
  - **Technical timeout:** Flags technical timeout at total `21` points in a 21-point set (optional toggle).
  - **Team timeouts:** `take_timeout(team)` counts them per set (`timeouts_per_set`, default 1, `0` = no limit); undo keeps timeouts taken after the undone point. The countdown (10–120 s, default 30 s) is the display's (`BannerDirector`), not the engine's.
  - **Settings mid-match:** `update_config()` (tool `change_settings`): anything before the first point; afterwards target, caps and side-switch interval (next switch at the next multiple), and best-of until a set is finished, if the current set is not already won under the new rules. Not undoable.
  - **Match milestones:** Detects `set_point`, `match_point`, `deuce`, `set_won`, `match_won`, and **serve streaks** (3+ consecutive points by the same server).
  - **Event Log & Undo:** Stores an ordered history of immutable state transitions so `undo_last_point()` accurately reverts score, side-outs, server rotation, and set boundaries.
  - **Serialization:** Exports complete current state and post-match summary (score progression, longest serve runs, duration) as clean JSON.

### B. `display_ui/` (Pure C++17 via `ICanvas`)
- **Canvas Dimensions:** `64 × 32` RGB pixels.
- **8-Meter Sunlight Design Rules:**
  - Main point digits: **12–14 cm physical height** (~22–26 px tall on the 32 px panel), bold stroke width (3–4 px) for clear legibility at 8 meters. Two fonts (`varsity` athletic block, default; `classic`) and five styles (`bevel_3d` default, `bevel`, `gradient`, `shadow`, `flat`): admin settings `digit_font` / `digit_style` (`display::DigitLook`).
  - High-contrast distinct team colors on `#000000` black (e.g., Bright Cyan/Blue vs. Bright Yellow or Red).
  - Compact **sets won** indicator (best of 3/5).
  - **Serving indicator** in the centre, in the serving team's colour: the **serving player's number** (position in the team's serving order, 5×14 px), or a small dot when the team has fewer than 2 players. No serve bar.
  - Small grey **match clock** (`m:ss`, 3×5 px) at the bottom centre; sets won as a small digit under each score.
  - Tiny top-corner **Status Pixel** (Wi-Fi state / Mic-Listening pulse / Error state).
  - Full-width temporary event banners (3–4 seconds): `SWITCH` (flashing yellow on side switch), `SET PT`, `MATCH PT`, `ACE!`, and boot IP/mDNS scroll (`beachref.local`).
  - **Team timeout countdown** (`start_timeout`): big seconds left in the team's colour with the score small below, then a flashing `TIME` and a whistle (`timeouts_over()` counter); a new point or `end_timeout` ends it early.
  - **Break timer** (`start_timer`, e.g. between sets, 10 s .. 10 min): same countdown slot shown as big `m:ss`, same `TIME` + whistle; a new point or `stop_timer` ends it.
  - **Climate screen on request** (`show_climate`): static `BOX 41C` / `RH 30%` for 8 s, never on the scoreboard. **Overheat dimming** (`display::ThermalGovernor`): panel dims from 55 °C box temperature to 10 % at 65 °C (red status pixel), recovering 3 °C lower; panel brightness = Kconfig level × admin day/sunset % × overheat factor.

### C. `voice_agent/` & `prompts/` (Voice AI Pipeline)
Where speech recognition and speech output run, and why the ESP32-S3 stays (cloud for free speech, on-board fixed commands): [`docs/hardware_voice.md`](docs/hardware_voice.md).
- **Preferred Architecture (Turn-Based, Low Cost & Wind-Resilient):**
  - Local `ESP-SR` wake word (e.g., *"Hey Ref"*) → play short local chime → capture 3–5 s audio clip (ES7210 mics, ESP-SR AEC) → send to Cloud AI (**Gemini Flash native audio** or **STT → LLM → TTS**) with tool calling → execute tool on `MatchEngine` → update P5 display → play spoken response.
- **Optional Realtime Mode:** Support swappable transport for **Gemini Live / OpenAI Realtime WebSocket** (auto-close after ~15 s silence to avoid burning idle audio tokens).
- **Local commands first, LLM for the rest:** a fixed phrase list recognized on the board by `ESP-SR` MultiNet, executed **without the LLM** through the same tool contract (`voice::CommandRouter`): fast, free, works offline. Side-based (`"point left"` / `"point right"` = the side the team is on now), `"undo"`, `"switch sides"`, `"score"`, `"who serves"`, `"set score"`, `"match time"`, `"repeat"`, `"time out left/right"` / `"end time out"`, break timer (`"timer three minutes"`, 30 s / 90 s / 1..10 min, `"stop timer"`, `"how much time"`), settings (`"play to fifteen"`, `"switch every five"`, `"switch at six"`, `"no side switches"`, `"best of three"`, `"two on two"`, `"left serves"`), `"show address"`, `"brighter"` / `"dimmer"` (±15 points), `"quiet"` / `"talk more"` / `"trash talk"`, `"temperature"`, `"new match"` (needs `"confirm"`), tournament `"next game"` / `"standings"` / `"who sits out"` / `"what game"`. A command maps to a tool (fixed args, `"left"`/`"right"` resolved to the team there) or a control (`confirm`, `cancel`, `repeat`); `query_status` commands pick their reply with `"say"` (score / server / sets / time). Single source: [`prompts/commands.json`](prompts/commands.json) (MultiNet rules: upper-case letters and spaces, ≤ 200 phrases; checked by `tests/voice_core`). The full list for people is [`docs/local_commands.md`](docs/local_commands.md), **generated** from commands.json by `simulator/voice/commands_doc.py` and checked by ctest: never edit it by hand. Offline replies are pre-recorded clips ([`prompts/clips.json`](prompts/clips.json), `voice::SpokenReply`; ESP-SR has no English TTS), scores called serving team first. The WAVs are committed in `prompts/clips/` (Gemini TTS voice "Puck", `simulator/voice/make_clips.py`; free tier: `--batch`), packed at build time and embedded in the app (`voice_agent::ClipPlayer`). The board also speaks by itself: the score after every point / undo from any source (`voice::announce`, by commentary level; never the demo match), the whistle when a timeout or break runs out, "Beach Ref is on" at start and Wi-Fi connecting / connected / lost / setup hotspot; the admin volume setting drives the speaker. Unrecognized or unsure requests go to the LLM when online: on the board `voice_agent::CloudVoice` sends the clip to Gemini (`voice::Referee`, the harness's turn loop in pure C++: fresh conversation per turn, ≤ 4 tool rounds, score guard; key/model/persona from the admin settings), speaks the reply with Gemini TTS (voice "Puck"), and falls back to the score clips plus the reply as running text when TTS fails, or "No internet. Try a board command." when Gemini cannot be reached. Plus local Flash sound clips (whistle, airhorn, wake chime). Wake word **"Hey Beach Ref"**: our own microWakeWord model (TensorFlow Lite Micro on the cleaned mic audio, `voice_agent::MicroWake`; decision logic `voice::WakeDetector`, host-tested; trained and tested on the laptop with `voice_agent/models/train/`, real recordings via `record.py` stay out of the repo); the BOOT button also works (ESP-SR's WakeNet "Hi ESP" was removed). Then MultiNet 7 listens up to 6 s for one phrase (`voice_agent::Listener`, ESP-SR echo cancellation with the speaker reference).
- **Banter & Commentary Cooldown** (implemented deterministically by `voice::CommentaryPolicy`, levels Silent / Helpful / Trash-Talk):
  - Always announce score + server + side switch concisely.
  - Only add jokes, encouragement, or playful roasts when `commentary_cooldown` expires (e.g., every 3–4 points), on a 3+ point streak, at side switches/set point, or when explicitly prompted (*"Hey Ref, roast Kirill"*).
- **LLM Tool-Calling Contract:** the single source of truth is [`prompts/tools.json`](prompts/tools.json) (JSON Schema parameters). It is sent to the LLM by the desktop harness, embedded in firmware, and checked against the C++ `voice::ToolDispatcher` by `tests/voice_core`. Tools:
  - `start_match` — `win_points`, `best_of_sets` (1/3/5), `point_cap`, `deciding_set_point_cap`, `side_switch_interval` (omit = standard 7/5, `0` = no side switches, `N` = every N points), `auto_swap_sides`, `players_per_team` (2/3/4: serving player numbers without names), `win_by_two`, `team_a_name` / `team_a_players`, `team_b_name` / `team_b_players` (default names `Team 1` / `Team 2`), `first_server_team` (`A`/`B`).
  - `add_point` — `team` (`A`/`B`), optional `reason` (`normal`/`ace`/`block`/`out`/`net`).
  - `undo_last_point`, `query_status`, `swap_sides`, `reset_match` — no parameters.
  - `set_sides` — `left_team` (`A`/`B`); idempotent, prefer it when the user names a side.
  - `show_text` — `text` (≤ 50 ASCII chars, running line on the board), optional `seconds`.
  - `show_climate` — no parameters; shows the SHTC3 box temperature/humidity on the board for 8 s (on request only) and returns a sentence saying the box reads hotter than the air on court.
  - `change_settings` — `win_points`, `side_switch_interval`, `side_switch_at` (one switch per set at that team score, `0` = off), `best_of_sets` (only before a set finishes), `players_per_team` (only before the first point), `first_server_team` (before the first point of a set): changes the running match (`MatchEngine::update_config` / `set_first_server`).
  - `start_timeout` — optional `team` (counted, 1 per set) and `seconds` (10–120, default 30); `end_timeout` — no parameters.
  - `start_timer` — `seconds` (10..600): break timer, `m:ss` on the board; `stop_timer` — no parameters.
  - `show_address` — no parameters; IP / `beachref.local` on the panel for 15 s (alternating with a QR code of `HTTP://<ip>`).
  - `pair_watch` — optional `seconds` (default 120): opens Bluetooth watch pairing; the panel shows `PAIR BR-xxxx`; a point closes it.
  - `set_commentary` — `level` (`silent` / `helpful` / `trash_talk`); stored as the admin setting.
  - `change_brightness` — `step` (e.g. ±15) or `percent` (5..100); changes the admin brightness of the active mode (day / sunset).
  - `next_game`, `tournament_status` — tournament ([`docs/tournament.md`](docs/tournament.md)); `"handled_by": "tournament"`: answered by `AdminCore::tournament_tool`, not the `ToolDispatcher` (owners route them). `start_match` also takes `side_switch_at` (one switch per set at that team score).
  - Every tool result carries a fresh engine status and a deterministic `announcement` sentence; `add_point` also returns `events` and a `commentary` decision (speak / banter / instruction). The LLM must state scores only from these, never from memory.

### D. `web_admin/` & `web_ui/` (Networking, Admin & Garmin Fallback)
- **Wi-Fi Provisioning:** On boot, attempt saved Wi-Fi / phone hotspot networks. If unconnected after 15 seconds, start captive portal AP `BeachRef-Setup` (open, no password) at `4.3.2.1` (not a private address: Android shows no sign-in page for those). Decisions live in the host-tested `admin::WifiPolicy`; settings in NVS, match history and players on LittleFS (`docs/firmware.md`, "Network").
- **Admin Access:** Advertise `http://beachref.local` via mDNS and briefly show the IP on the LED matrix on connect. The address screen alternates with a **QR code** of `HTTP://<ip>` (21×21 modules; `display_ui/qr.hpp`), since `.local` names do not resolve in many Android browsers. Protect configuration endpoints with a configurable PIN/password (no default PIN; score controls stay open). The REST contract is [`docs/rest_api.md`](docs/rest_api.md), implemented once in pure C++17 by `firmware/components/admin_core` (`AdminCore::handle`: request in, response out; platform access through ports). The simulator runs it inside `beachref_sim`; the firmware serves it via `esp_http_server`.
- **Admin UI Features (<50 KB gzipped mobile-first SPA, embedded gzipped in the firmware so the setup page is never missing):**
  - Wi-Fi hotspot manager.
  - LLM provider selector (`Gemini` / `OpenRouter` / `OpenRouter (hears audio)` / `OpenAI` / `Anthropic` / `Groq`) + model (empty = provider default) + API key entry (write-only masked field). Gemini and OpenRouter-audio models hear the clip itself (what the board needs: ESP-SR has no free speech-to-text); the others get a Vosk transcript, in the simulator only (`simulator/voice/providers.py`).
  - Referee persona selector, language, commentary frequency (*Silent / Helpful / Trash-Talk*), speech speed.
  - Speaker volume & LED brightness sliders (daylight vs. sunset).
  - Live manual scoreboard controls (`+A`, `+B`, `Undo`, `Swap Sides`, `New Match`) and match history viewer.
  - **Board view** (`GET /frame`): the panel's live picture, drawn as LEDs (works without a panel: `display::TeeCanvas` / `FrameTap`); **Debug** section (`GET /debug`, PIN): version, uptime, last restart reason, memory, crash-dump summary, last 16 KB of the log (`admin::LogRing`). Flashing and debugging: `docs/firmware.md`, "Flash and debug".
  - **Firmware update over Wi-Fi** (`POST /firmware`, needs a PIN set): `beachref.bin` streams into the spare app slot (`ota_0` / `ota_1`), checked first by `admin::FirmwareUpload` (ESP32-S3 app of project `beachref`); the new firmware boots on trial and confirms itself after 60 s with the network up, otherwise the bootloader rolls back; *Go back* boots the previous slot (`docs/firmware.md`, "Update over Wi-Fi").
- **Watch protocol (`POST /watch`, [`docs/watch_protocol.md`](docs/watch_protocol.md)):** our own Garmin app (Instinct 2/2X/3, fēnix 6/7/8/E, epix Gen 2/Pro, Enduro 3, Forerunner 165/255/265/745/945/955/965, Venu 3/4/X1, vívoactive 5/6 with tap/button scoring; `watch/garmin/`) is a thin client: it sends intents (`point`/`undo`/`timeout`/`end_timeout`/`timer`/`stop_timer`/`new_match`/`settings`/`next_game`/`sync`, per-watch `seq` so retries are applied once) and shows the board's compact state from every reply; it never runs the rules itself. Deliberate exception: **without a board URL** it scores standalone (`watch/garmin/source/LocalBoard.mc`, a small subset of the rules with Monkey C unit tests); a board, when set, is always the authority. It also records the match as a Garmin activity (heart rate + score as FIT custom data) and alerts on side switches, sets and the match end. An **Into the sea** screen (`watch/garmin/source/Sea.mc`) shows the watch temperature, a 30-minute curve and heart rate during a swim, records it as a lap and buzzes when the board calls the player back (next game, break over). Watch texts in English, German, French, Spanish, Italian, Portuguese, Greek, Russian or Ukrainian, following the watch's language (`watch/garmin/source/Tr.mc`, `resources-<lang>/strings/tr.xml`; the board stays ASCII). **Product link: Bluetooth LE, watch straight to the board** ([`docs/watch_ble.md`](docs/watch_ble.md), phase 4C: same intents/state as 20-byte frames, board code `BR-xxxx`, pairing; board side `firmware/components/ble_watch`, started after the panel because internal RAM is tight); HTTPS `/watch` stays for the cloud demo. **No cloud relay or server of ours** in the product: it must work for buyers with nothing to set up (voice on the board, admin page over local Wi-Fi, BLE watches). Optional watch token (`PUT /api/v1/watch`, secret) protects `/watch`. (The earlier `/garmin-score` webhook for a third-party watch app was removed: our own app covers it.)

---

## 6. Current Development Phase (No Hardware Available Yet)

**Hardware arrives in ~1 month.** Until then, focus strictly on **host-native, hardware-free deliverables** in this order:

1. **Phase 1 — Core Engine & CI:** Implement `firmware/components/match_engine/` (pure C++17), comprehensive unit tests in `tests/`, and `.github/workflows/ci.yml` running native tests on every push/PR.
2. **Phase 2 — Display UI & 64×32 Simulator:** Implement `ICanvas` and `firmware/components/display_ui/` along with a browser/desktop 64×32 LED simulator in `simulator/`. Include a **1:1 physical scale mode (`320 × 160 mm`)** so fonts and colors can be checked visually from 8 meters away.
3. **Phase 3 — Mobile Web UI & Desktop Voice Harness:** Build `web_ui/` backed by a local mock HTTP server, plus a desktop harness (using laptop mic/speakers + real LLM API) wired to `match_engine` to tune tool calling, personas, and banter cooldowns.
4. **Phase 4 — Firmware Skeleton (Compile-Only):** ESP-IDF **v6.1.1** project in `firmware/` targeting `esp32s3`, integrating `match_engine/`, `display_ui/` and `voice_core/` as components, built in GitHub Actions CI (`espressif/idf:v6.1.1`). The same firmware also runs in **Espressif QEMU** (`firmware/sdkconfig.qemu`: virtual screen instead of HUB75, emulated Ethernet instead of Wi-Fi; `python3 firmware/tools/qemu.py`, CI job `firmware-qemu`). Staged: 4A skeleton (panel, engine owner, display task), 4B Wi-Fi + REST API + web UI on device (4B-1 host-testable `admin_core`, 4B-2 device networking: Wi-Fi manager, captive portal, mDNS, HTTP adapter, LittleFS), 4C audio/voice and the BLE watch link (`docs/watch_ble.md`) after the hardware arrives. Pins: `docs/pinout.md`.

---

## 7. Key Reference Open-Source Projects

Use these repositories as architectural and driver references when building the ESP32-S3 firmware layer:
- **`78/xiaozhi-esp32`** — ESP-IDF voice AI assistant with official `ESP32-S3-RGB-Matrix` board support (ES7210/ES8311 audio, wake word, MCP tool calling, Wi-Fi provisioning).
- **`mk14ray/RIO-XIAO-ESP32-S3-Gemini-Live-Voice-Assistant`** — Reference for direct ESP32-S3 TLS WebSocket streaming to Gemini Live API without a relay server.
- **`esphome-libs/esp-hub75`** — Native ESP-IDF HUB75 DMA component used by the firmware (ESP32-S3 GDMA, PSRAM frame buffers, 1/8-scan presets). `mrcodetastic/ESP32-HUB75-MatrixPanel-DMA` remains a reference for 1/8-scan mapping details.
- **`dabalroman/squash-scoreboard-display-esp32`** — Reference for modular ESP32-S3 multi-sport scoreboard state machines and side-switch tracking.

---

## 8. Engineering & Collaboration Guidelines

- **Language Standards:** C++17 for `match_engine`, `display_ui`, and firmware components; vanilla HTML/CSS/JS (or zero-bloat lightweight build) for `web_ui/`; Python or Node.js for `simulator/` harnesses.
- **Testing Requirement:** Every PR modifying `match_engine/` or `display_ui/` MUST include unit tests and pass CI before merging to `main`.
- **Keep `docs/` Synced:** Any change to the LLM tool schema, REST admin API, or watch protocol must update `docs/`. A change to `prompts/commands.json` must regenerate `docs/local_commands.md` (`python3 simulator/voice/commands_doc.py`; ctest fails otherwise).
- **AI Collaboration Workflow:** Before implementing a new module, propose a concise plan listing files to create/modify and confirm interfaces (`MatchEngine`, `ICanvas`, JSON schemas) stay backward-compatible with both host tests and ESP-IDF builds.
---

## 9. Local Build & Test

Run the same configurations as CI before pushing. The host build needs CMake ≥ 3.16, a C++17 compiler and network access on first configure (GoogleTest v1.15.2 is fetched if not installed).

- **Linux / macOS / WSL:**
  ```sh
  # Ubuntu / WSL one-time setup
  sudo apt install -y build-essential cmake ninja-build clang git

  # Mirror CI: GCC and Clang with warnings as errors, plus Clang with ASan + UBSan
  CC=gcc   CXX=g++     cmake -S . -B build/gcc   -G Ninja -DCMAKE_BUILD_TYPE=Release -DBEACHREF_WARNINGS_AS_ERRORS=ON
  CC=clang CXX=clang++ cmake -S . -B build/clang -G Ninja -DCMAKE_BUILD_TYPE=Release -DBEACHREF_WARNINGS_AS_ERRORS=ON
  CC=clang CXX=clang++ cmake -S . -B build/asan  -G Ninja -DCMAKE_BUILD_TYPE=Debug   -DBEACHREF_WARNINGS_AS_ERRORS=ON -DBEACHREF_SANITIZERS=ON
  for b in gcc clang asan; do cmake --build build/$b && ctest --test-dir build/$b --output-on-failure; done
  ```
- **Windows:** build inside **WSL Ubuntu** using the commands above. It matches the Linux CI jobs and is the only Windows option that supports the sanitizers. Native MSVC (Visual Studio 2022 Build Tools + CMake) also works and is verified in CI: `cmake -S . -B build -DBEACHREF_WARNINGS_AS_ERRORS=ON`, `cmake --build build --config Debug`, `ctest --test-dir build -C Debug`.
- **WSL tips:**
  - Keep the build directory in the Linux filesystem (e.g. `-B ~/build/beachref-gcc`), not under `/mnt/<drive>/`. Builds there are much faster, and build output stays out of the repo.
  - When calling `wsl` from Git Bash, set `MSYS_NO_PATHCONV=1`. Otherwise Git Bash rewrites `/mnt/...` paths into Windows paths.
- **Firmware in QEMU** (WSL, ESP-IDF exported): `python3 $IDF_PATH/tools/idf_tools.py install qemu-xtensa`, `sudo apt install -y libslirp0`, then in `firmware/`: `python3 tools/qemu.py` (LED window, admin page at `http://localhost:8080/`) or `python3 tools/qemu.py smoke` (the CI checks). Details: `docs/firmware.md`, "Run in QEMU".
- **Before pushing:** all three configurations must build with **zero warnings** and pass every test. Check warnings on a clean build (delete the build directory first), because an incremental build does not recompile unchanged files and will not show their warnings again.
