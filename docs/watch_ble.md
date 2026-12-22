# Watch over Bluetooth LE

Status: **works with a real watch (Instinct 2).** Done (host-tested, simulator):
the frame codec and the link logic (pairing, seq, REST) in `admin_core`; the
panel's pairing screen and address QR code; the `pair_watch` tool and "pair
watch" voice command; the admin page section; the watch side (`watch/garmin`:
`BleFrames.mc` with unit tests against the board's bytes, `BleLink.mc`, Mode /
Find board), checked in the Connect IQ simulator without a radio. On the board
(phase 4C step 5): the NimBLE peripheral (`firmware/components/ble_watch`),
checked with a laptop BLE client that plays the watch (scan, Info, PAIR,
HELLO, point, retry answered `dup`, undo; 30–60 ms per intent), then with an
Instinct 2: pairing, points and undo confirmed in under a second, intents
queued out of range and delivered after the reconnect (see "Garmin watches on
the board" below). Other watch models are not tested yet. This is the product's
watch link: the watch talks to the board directly, with no phone, no Garmin
Connect app, no internet and no server in between. HTTPS `POST /watch`
([watch_protocol.md](watch_protocol.md)) stays for the cloud demo.

## Why BLE, and not a relay or local HTTPS

A Connect IQ app has no network of its own: `makeWebRequest` goes through
Garmin Connect on the phone, which only accepts **HTTPS with a publicly
trusted certificate**. A board on a phone hotspot has a private address
(`192.168.x.x`), for which no such certificate exists. The options were:

| | |
|---|---|
| **BLE watch → board** (chosen) | works anywhere, offline, phone in the bag; fast (well under a second); same intents as `/watch` |
| Relay through a server | needs mobile data, adds 0.3–1 s, and a server we run for every customer. **Rejected**: the board is meant to be sold and must work without servers of ours |
| Local HTTPS with a real certificate | private IP changes per phone, DNS rebinding protection, 90-day renewal, one private key in every board. Rejected |
| Plain `http://` through Garmin Connect | may work on some Android versions, never on iPhone, can stop with any app update. Not relied on |

The rest of the product needs no server either: voice on the board, the admin
page over local Wi-Fi (`http://`, PIN), the AI referee with the customer's own
API key, firmware updates downloaded from published releases.

## Roles

- **Board:** BLE peripheral (ESP32-S3, NimBLE), up to **3 connections** at a
  time (both teams' watches plus one spare). Wi-Fi keeps running (one radio,
  time-shared; fine for a few small messages per rally).
- **Watch:** BLE central (Connect IQ `Toybox.BluetoothLowEnergy`, API 3.1+,
  permission `BluetoothLowEnergy`). A test build with the profile below
  compiles for Instinct 2, Instinct 3, fēnix 6, fēnix 7 and Venu 4; whether
  each model's firmware runs it is checked on hardware.

The board stays the single source of truth (CLAUDE.md invariant #1): BLE
carries the same intents and the same compact state as `/watch`, decoded and
encoded by `admin_core` and applied by `AdminCore::watch`'s rules.

## Board name and advertising

Each board has a **board code** of four digits, from its Bluetooth address
(low 16 bits, modulo 10000), shown as `BR-4821`: on the panel at start, with
"show address", in pairing mode, and on the admin page. Advertising packet
(31 bytes): flags, the 128-bit service UUID, the short name `BR-4821`. Scan
response: manufacturer data (company id `0xFFFF` until we have our own) with
one flag byte: bit 0 = pairing open.

## GATT service

Service `c4365b71-24b5-488d-a8cb-335703b9f34a`, three characteristics
(Connect IQ limits a profile's size; three is safe):

| Characteristic | UUID | Properties | Content |
|---|---|---|---|
| Intent | `c4365b72-24b5-488d-a8cb-335703b9f34a` | write (with response) | one intent frame, ≤ 20 bytes |
| State | `c4365b73-24b5-488d-a8cb-335703b9f34a` | read, notify | the state frame, 20 bytes |
| Info | `c4365b74-24b5-488d-a8cb-335703b9f34a` | read | board code, version, flags, team names, 20 bytes |

All frames fit **20 bytes** (default ATT MTU 23; Connect IQ does not let the
app negotiate more). Multi-byte numbers are little-endian. Reading State or
Info is open to anyone in range (the score is on the panel anyway); writing
intents needs a paired watch.

### Intent frame (watch → board)

| Byte | |
|---|---|
| 0 | op |
| 1–2 | `seq` (uint16, 1..65535, then wraps to 1). Newer means `(seq - last) mod 65536` in 1..32767; else it is a retry: not applied again, answered as `dup` |
| 3 | team: `0` none, `1` A, `2` B |
| 4… | arguments of the op |

| Op | Name | Arguments | Same as `/watch` |
|---|---|---|---|
| `0x01` | HELLO | byte 3 = protocol version (`1`); 4–11 watch id (8 bytes) | (identifies the connection) |
| `0x02` | PAIR | 4–11 watch id; a new id only while pairing is open, a paired one always (same as HELLO) | — |
| `0x10` | sync | — | `sync` |
| `0x11` | point | team | `point` |
| `0x12` | undo | — | `undo` |
| `0x13` | timeout | team (optional) | `timeout` |
| `0x14` | end timeout | — | `end_timeout` |
| `0x15` | timer | 4–5 seconds (10..600) | `timer` |
| `0x16` | stop timer | — | `stop_timer` |
| `0x17` | new match | — | `new_match` |
| `0x18` | settings | 4 win points (`0` keep), 5 best of (`0` keep), 6 side switch (`0xFE` keep, `0xFF` standard, `0` never, `1`..`127` every N, `0x80` + N once at team score N), 7 players (`0xFF` keep, `0` no numbers, N); team = first server (`0` keep) | `settings` |
| `0x19` | next game | — (tournament) | `next_game` |

HELLO and PAIR carry `seq` `0` or a handshake tag (e.g. `0xFFFF`), which the board
echoes once in the reply's `ack` so broadcast State frames cannot be mistaken
for a handshake reply. Every connection starts with HELLO (or PAIR); `HELLO`
rejects unsupported protocol versions (`byte 3 != 1`), and until a valid
handshake completes—or for an unknown watch id—other ops get `not_paired`.

### State frame (board → watch: notification, and read)

Sent to every subscribed connection whenever the state changes, and after
each intent (with that watch's ack).

| Byte | Bits | |
|---|---|---|
| 0 | | frame type / version: `0x01` |
| 1 | | `a`: points of team A in the current set |
| 2 | | `b` |
| 3 | 7–4, 3–0 | `sa`, `sb`: sets won |
| 4 | 2–0 | `set` (1..5) |
| | 4–3 | `bo`: `0` one set, `1` best of 3, `2` best of 5 |
| | 5 | `srv`: `0` A, `1` B |
| | 6 | `left`: `0` A, `1` B |
| | 7 | `sw`: side switch due |
| 5 | | `to`: points to win this set |
| 6 | 2–0 | `p`: serving player's number (`0` none) |
| | 5–3 | `pp`: players per team (`0` no numbers) |
| | 7–6 | `win`: `0` none, `1` A, `2` B |
| 7 | 0, 1 | set point A, B |
| | 2, 3 | match point A, B |
| | 5–4, 7–6 | `ta`, `tb`: timeouts taken (capped at 3) |
| 8 | | `si`: `0` never, `1`..`127` every N, `255` standard (7 / 5); `0x80` + N: `sat` = N (once per set, at team score N; `si` reads `0`) |
| 9 | | `tl`: timeout seconds left (`0` none) |
| 10–11 | | `bt`: break timer seconds left (`0` none) |
| 12–13 | | `el`: match time in seconds (`0xFFFF` unknown) |
| 14–15 | | ack: the last `seq` from **this** watch (`0` none) |
| 16 | | result of that intent: `0` ok, `1` dup, `2` error |
| 17 | | error: `1` match over, `2` nothing to undo, `3` no timeouts left, `4` not possible now (settings, first server), `5` not paired, `6` bad frame, `7` pairing closed, `8` too many watches |
| 18–19 | | change counter (+1 per state change): a gap tells the watch it missed a notification, so it reads State |

The same fields as `s` in [watch_protocol.md](watch_protocol.md), except the
team names, which rarely change and are in Info.

### Info (read)

| Byte | |
|---|---|
| 0 | protocol version (`1`) |
| 1–2 | board code (0..9999) |
| 3 | flags: bit 0 pairing open, bit 1 this connection's watch is paired, bit 2 tournament on the board, bit 3 tournament game waiting for `next game` (`tq`) |
| 4–19 | team names, ASCII: `na`, a zero byte, `nb` (each cut to 7 characters) |

During a tournament (flag bit 2, [tournament.md](tournament.md)) bytes 4–7
hold its fields and the names move to 8–19, cut to 5 characters each:

| Byte | |
|---|---|
| 4, 5 | game number and total (`tg` `"7/15"`) |
| 6, 7 | `tp`: team A's two player numbers (high, low nibble), then team B's |
| 8–19 | `na`, a zero byte, `nb` |

The watch reads Info again after a State notification at 0-0, at the match
end and during a tournament, so names and tournament fields stay current.

## Pairing

So that a watch scores only on its own board (two BeachRef boards on
neighbouring courts) and a stranger's watch cannot:

1. **Board:** open pairing for 2 minutes: voice "pair watch" or a button on
   the admin page (a long press of the board's button is planned). The panel shows
   `PAIR BR-4821` with a countdown.
2. **Watch:** menu → Mode → **Scoreboard (Bluetooth)** → **Find board**: an
   8 s scan lists the boards found (`BR-4821`; "pairing open" on
   the one that is open). Pick it: the watch connects and sends PAIR with its
   **watch id** (8 random bytes made once and kept on the watch).
3. **Board:** remembers the id (up to **8 watches**, kept in NVS), shows
   `WATCH PAIRED`, answers ok. When full: error `too many watches` (forget
   one on the admin page).
4. From then on the watch finds the board by its code, connects, sends PAIR
   again (from a paired watch the board takes it as HELLO, also with pairing
   closed) and subscribes to State; no pairing again. A watch the board does
   not know gets `pairing closed` and shows "say: pair watch"; START tries
   again once pairing is open.

Admin page: the board code, "Pair a watch", the list of paired watches
(id, last seen) with **Forget**.

**Security.** Connect IQ apps cannot bond or encrypt the link, so a watch id
travels in the clear and someone recording the radio near the court could
replay it. That is acceptable for a scoreboard (at worst the score is
tampered with, and the board shows every change) and matches the open
`/watch` endpoint. A stronger option later: a key the board sends once in
the PAIR reply and an HMAC on every intent.

## Watch behaviour

- Same queue and `seq` handling as over HTTPS: one intent in flight, retry the
  same `seq` until the ack arrives (the board never applies it twice), a
  queue while disconnected.
- Status line: `SEARCHING`, `BT LOST +n` (n intents waiting), as `OFFLINE +n`
  today.
- Reconnect by itself; after reconnecting, read State and compare the change
  counter.
- The search starts on the app's first 1 s tick, not during its launch (as
  the activity and GPS: no native stack starts while the watch shows its
  launch screen). A change in the phone settings restarts it at once.
- Mode menu: **Scoreboard (Bluetooth)**, **Scoreboard (web)** (the current
  HTTPS mode, for the demo), **Watch only**.

## Garmin watches on the board

Found with an Instinct 2; the board handles all three:

- **Connect status 0x1A.** As a peripheral NimBLE reports CONNECT only after
  reading the central's LE features; the watch answers that with
  "unsupported remote feature" (0x1A), which NimBLE passes on as the status
  of CONNECT although the link is up. `ble_watch` takes the link from
  `ble_gap_conn_find`, not from the status.
- **Deferred ATT requests.** With `CONFIG_BT_NIMBLE_DEFER_CONN_EVENTS_UNTIL_CONNECT`
  (on by default) NimBLE holds the watch's first ATT requests until CONNECT
  and drops them when its status is non-zero: the watch's service discovery
  then never finishes (ATT timeout after 30 s, disconnect 0x213). The board
  turns it off (`sdkconfig.defaults`).
- **1 s connection interval.** The watch starts at 7.5 ms and moves to
  1000 ms after about a second, so every GATT step waited up to a second
  (~17 s to connect, 2–4 s per tap). The board asks once per connection for
  100–200 ms; the Instinct 2 accepts 200 ms (taps confirmed in under a second,
  ~13 s from found to ready, most of it before the change applies).

On the watch side: the watch OS reconnects a paired board by itself when it
comes back in range; `BleLink` takes that link instead of dropping it and
pairing again. Service discovery on an Instinct 2 takes about 7 s, so the
connect timeout is 30 s.

## Implementation plan

| Part | Where | Testable without the board |
|---|---|---|
| Frame codec: intent → the `/watch` request, `s` → state frame, Info | **done**: `admin_core` `watch_ble.hpp` (`tests/admin_core/test_watch_ble.cpp`) | yes: unit tests |
| Pairing list, connection → watch id, pairing window, seq widening | **done**: `AdminCore::ble_*`, store keys `watches`, `board_code` | yes |
| REST `/api/v1/watches` | **done** ([rest_api.md](rest_api.md)) | yes |
| NimBLE peripheral, advertising, notifications | **done**: ESP-IDF component `ble_watch` (not in the QEMU build), wired to `AdminCore::ble_*` by `web_admin`; tested on the board with a laptop BLE client | compile only (CI) |
| `PAIR BR-4821` screen, `WATCH PAIRED` message, address QR code | **done**: `display_ui` (`render_pairing`, `qr.hpp`), owners (simulator, `EngineHost`) | yes: simulator |
| Voice "pair watch" / tool `pair_watch` | **done** | yes |
| Admin page: board code, pair, paired watches, forget | **done**: `web_ui` (Settings → Bluetooth watches) | yes: simulator |
| Simulator `ble` command (frames without a radio) | **done** | yes |
| Watch: BLE transport, Find board, pairing, reconnect | **done**: `watch/garmin` (`BleFrames.mc`, `BleLink.mc`); tested with an Instinct 2 and the board | partly: frames unit-tested; the Connect IQ simulator talks BLE only through a Nordic nRF52 USB dongle |

Open points to check on hardware: Connect IQ BLE on other watch models;
whether a profile with three characteristics registers everywhere. Checked:
reconnect after the Instinct 2 leaves range (on its own, about 7 s after it
is back, queued intents delivered). Checked on the board: Wi-Fi, BLE,
the panel and voice (wake word, an AI referee turn) run together; internal
RAM is tight (about 25 KB free idle, 14 KB at the lowest during a cloud
turn), see [firmware.md](firmware.md), "Memory".
