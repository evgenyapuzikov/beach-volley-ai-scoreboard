# Garmin Watch App Code Review (`v1.10.3` → `v1.10.4`)

Code review of `watch/garmin/` at `v1.10.3` (`391dd2a` / `ed05808`). All its
bugs are resolved in **1.10.4** (PR #94, merged at `4a88213`) except #6 (not
changed, reason below); the resolved `v1.10.1` → `v1.10.2` review is archived
at the end.

## Current state (`4a88213`, 2026-12-14)

* **Open bugs:** none.
* **Open enhancements:** sea ring buffer (not done, code size).
* **Release:** 1.10.4 store build (78 models) is ready; store upload and
  on-watch tests are done by the owner.
* **Not yet verified on hardware:** the Bluetooth changes (#1, #2, #3, #8,
  no 20 s sync over Bluetooth) need a test with a watch and the board. The
  board runs firmware `4a88213` (advertising `BR-1050`).
* **Code size:** the Instinct 2 release build has 49 B left of the 63,000 B
  budget; the next feature for that model needs a trim first.

---

## Resolution (1.10.4)

Every item was checked against the code (and, for #2, the board firmware:
`AdminCore` bumps the change counter whenever the compact state changes,
which includes the match clock `el`, so a State frame arrives every second).

| # | Item | Status | What was done, or why not |
|---|---|---|---|
| 1 | SETUP has no timeout | **Fixed** | `:setup` timer from entering SETUP; HELLO's `:reply` timer replaces it; on expiry `retryLater()`. 1.10.4 used 10 s, which broke connecting on an Instinct 2: the watch reports the link before its 7+ s service discovery, so setup took longer (board log: given up 10.0 s after link up). **1.10.5: 30 s**, like the connect timeout. |
| 2 | Info read every second | **Fixed** | Read only when score, sets or winner changed (a numeric key of `a`, `b`, `sa + sb`, `win`), or 15 s after the last read while the condition holds (catches Info-only changes such as names or `tq`). The key is set at READY, since setup just read Info. |
| 3 | Queued write / `sync` ack race | **Fixed** | A State frame counts as the ack only when no write is queued; `:reply` restarts when the queued write actually goes out in `next()`. |
| 4 | Sea misses a game that started while under water | **Fixed** | GAME ON / YOUR GAME also when the board is not waiting and `tg` differs from the previous state's. |
| 5 | Deciding set 3 stretched by a points change | **Fixed** | In set 3 of best of 3 only `L_POINTS` changes; `L_TO` stays 15. Unit test (case 4 of `localChangeWinningPointsMidMatch`). |
| 6 | `watchId()` substring bounds | **Not changed** | `uniqueIdentifier` is a fixed-length hex id (40 characters), and the Instinct 2 build has 49 B left of its budget. |
| 7 | Hold timer wrap | **Fixed** | A negative press length counts as a hold (touch models only, not in the Instinct build). |
| 8 | OS reconnect to another board | **Fixed** | During SETUP the Info frame's board code must be the chosen one, otherwise `retryLater()` (it happens when the board was changed after a lost link, whose pairing the OS keeps). |

| Enhancement | Status | What was done, or why not |
|---|---|---|
| 1. No 20 s `sync` over Bluetooth | **Done** | The periodic sync runs only over the web; offline retries are unchanged. README updated. |
| 2. Sea ring buffer | **Not done** | One 90-element copy every 20 s only on the sea screen; a ring buffer adds code the Instinct 2 budget has no room for. |
| 3. `LocalSwitch` mid-match | **Done** | Applied at once and folded into the undo base, like points. Unit test `localChangeSideSwitchesMidMatch`; README updated. |

Result: Instinct 2 release build 62,951 B static (49 B under the 63,000 B
budget); 20/20 unit tests; store build 78/78 models, 0 warnings.

---

## Original Findings (`v1.10.3`, all resolved above)

### High Severity

#### 1. BLE `SETUP` steps 1 & 2 have no timeout and can wedge permanently
* **Where:** [`source/BleLink.mc`](source/BleLink.mc#L208-L235), [`L245-L311`](source/BleLink.mc#L245-L311)
* **Issue:** When `onConnectedStateChanged()` connects, it calls `stopTimer()` (cancelling `:connect`), transitions to `linkState = SETUP`, and starts step 1 (`cccd.requestWrite`) or step 2 (`readInfo()`). No timer is started until step 3 (`encodeHello` → `startTimer(:reply, REPLY_MS)` at line 310). If Connect IQ drops a GATT callback or stalls during CCCD subscribe / `Info` read without firing a disconnect event, `linkState` stays stuck in `SETUP` with `_busy = true` forever.
* **Fix:** Start a timeout timer (e.g. `startTimer(:setup, 8000)`) upon entering `SETUP` and call `retryLater()` if `:setup` expires before `READY`.

#### 2. Watch triggers a GATT `Info` read every 1 second during tournaments, at 0-0, and after match over
* **Where:** [`source/BleLink.mc`](source/BleLink.mc#L354-L359), [`L281-L302`](source/BleLink.mc#L281-L302)
* **Issue:** Because the scoreboard firmware pushes a `State` notification every second as the elapsed match clock (`el`) ticks, `var fresh = (s["a"] == 0 && s["b"] == 0) || s["win"] != null || _tour != null;` sets `_needInfo = true` on **every 1-second notification** whenever a tournament is active, the score is `0-0`, or the match is finished. Each `Info` read holds `_busy = true` (forcing user button taps into `_queued`), clones `_lastS` into a new `Dictionary` every second (lines 288–299), drains watch battery, and triggers redundant JSON builds/parses on the ESP32.
* **Fix:** Only set `_needInfo = true` on actual state transitions (entering `0-0`, `win` appearing/clearing, or `counter` advancing during a tournament / match-over) rather than on every 1 s clock tick, or throttle periodic `Info` refreshes (e.g., max once per 10–15 s).

#### 3. Queued BLE write race when `_busy == true`
* **Where:** [`source/BleLink.mc`](source/BleLink.mc#L143-L152), [`L394-L413`](source/BleLink.mc#L394-L413), [`L510-L525`](source/BleLink.mc#L510-L525)
* **Issue:**
  * Because `Info` reads keep `_busy = true` frequently (Bug #2), `BleLink.send()` hits `if (_busy) { _queued = bytes; }` and starts the 3 s `:reply` timer **before** the write is even sent to the GATT stack.
  * Worse, if `_pending` is a `sync` message (`seq` is `null`), `isAck` at line 397 evaluates to `true` on any incoming 1 s `State` notification *before* `next()` has transmitted `_queued`, clearing `_pending = null` while leaving the stale `sync` bytes inside `_queued` to be written later with no pending owner.
* **Fix:** Only treat a `State` notification as an ack for `_pending` when `_queued == null` (and match `sync` with `ack == 0` or after its write completes), and start/reset `:reply` when `write()` actually executes in `next()`.

---

### Medium Severity

#### 4. "Into the sea" misses `YOUR GAME` / `GAME ON` if a tournament game advances while watch BLE was underwater
* **Where:** [`source/BoardClient.mc`](source/BoardClient.mc#L785-L809)
* **Issue:** BLE disconnects under water. If the board was waiting (`tq: true`, `tg: "3/15"`) when the swimmer entered the sea and the next game has already started (`tq: false`, `tg: "4/15"`) — or one game finished and the next started — by the time the watch reconnects, `prev["tq"] == false` and `next["tq"] == false`. Both `waits && !was` and `was && !waits` evaluate to `false`, and the `else if` at line 801 compares score totals across two different games (`a + b` may be smaller than the previous game's final score), so the watch never alerts the swimmer.
* **Fix:** Inside `if (next["tg"] instanceof String)`, also trigger `YOUR GAME` / `GAME ON` when `!waits` and `next["tg"]` differs from `prev["tg"]` (checking `TourPlayer` in `next["tp"]`).

#### 5. Changing `LocalPoints` mid-match in deciding Set 3 overrides the 15-point deciding set target
* **Where:** [`source/LocalBoard.mc`](source/LocalBoard.mc#L107-L116)
* **Issue:** In `LocalBoard.configure()`, setting `s[L_TO] = _points;` when `s[L_OVER] == 0` does not check for a Best-of-3 deciding Set 3 (`s[L_BESTOF] == 3 && s[L_SET] == 3`), which plays to `15` points (see line 359). Editing points from `15` to `21` during Set 3 stretches the deciding set to 21 instead of only storing `L_POINTS`.
* **Fix:** Update `s[L_TO]` only when `!(s[L_BESTOF] == 3 && s[L_SET] == 3)` (matching `MatchEngine::update_config()`).

---

### Low / Defensive Issues

6. **`BoardClient.watchId()` `substring` bounds assumption:** [`source/BoardClient.mc`](source/BoardClient.mc#L941-L942) calls `uid.substring(0, 16)` without verifying `uid.length() > 0` / clamping to `uid.length()`.
7. **`ScoreDelegate.onKeyReleased()` missing timer wrap-around guard:** [`source/ScoreDelegate.mc`](source/ScoreDelegate.mc#L88) computes `System.getTimer() - _pressMs >= HOLD_MS` without checking `>= 0` across the 32-bit `getTimer()` wrap (~24.8 days), unlike `onTap()` at line 120.
8. **`BleLink.onCharacteristicRead()` doesn't verify `info["code"]` on OS auto-reconnect:** [`source/BleLink.mc`](source/BleLink.mc#L192-L199), [`L275-L280`](source/BleLink.mc#L275-L280) accepts an OS-reconnected paired device while `SCANNING` without checking `info["code"] == _code`.

---

## Original Enhancements (`v1.10.3`)

1. **Disable periodic 20 s `sync()` polling in BLE mode:** [`source/BoardClient.mc`](source/BoardClient.mc#L699-L701) still sends `OP_SYNC` every 20 s (`SYNC_DEFAULT_S`) over BLE even though the board pushes `State` notifications on every change and clock tick (and the 4 s supervision timeout catches drops). Gating the periodic poll with `_ble == null` saves GATT traffic and watch battery.
2. **Replace 90-element `_samples.slice(1, null)` copy in `SeaView` with a ring buffer:** [`source/Sea.mc`](source/Sea.mc#L64-L67) allocates and copies a new 90-element `Array<Number>` every 20 seconds once the 30-minute window fills, creating avoidable GC/heap churn on memory-tight watches like Instinct 2.
3. **Allow mid-match `LocalSwitch` changes in `LocalBoard.configure()`:** [`source/LocalBoard.mc`](source/LocalBoard.mc#L107-L123) only applies `LocalPoints` mid-match; supporting `LocalSwitch` mid-match (as `MatchEngine::update_config()` does) keeps Watch-only mode consistent with the board.

---

## Previous Review Archive (`v1.10.1` → `v1.10.2`)

### Resolution (1.10.2)

Every item was checked against the code; all the reported behaviour is real.
What 1.10.2 does about each one (details under each item below are the
original review):

#### Bugs

| # | Item | Status | What was done, or why not |
|---|---|---|---|
| 1 | Sea crash on vívoactive 5 / 6, null iterator | **Fixed** | Confirmed in the SDK device files: no `getTemperatureHistory` on vívoactive 5 / 6. `Sea.mc` checks `SensorHistory has :getTemperatureHistory` and a null iterator; those watches show `--.-` and no STABLE / SETTLING line (HR and the call back work). Checked in the vívoactive 5 simulator. `Sensor.getInfo()` is not nullable in the API, so it is not guarded. |
| 2 | BLE call backs never fire (in-place dict) | **Fixed** | `BleLink` copies `_lastS` into a new dictionary before adding the Info fields, so `publish()` sees the change in `tq`. |
| 3 | False STABLE from stale history samples | **Fixed** | STABLE / the arrow now compare over **3 minutes** (10 samples) instead of 1: the history updates every minute or two, so the span always contains a new reading. Simpler than tracking `SensorSample.when`, and settling takes 5–15 min anyway. README and the header comment updated. |
| 4 | Swim lap: set score, empty trailing lap, auto pause during the swim | **Fixed** | `Recorder`: the swim lap has no set score (lap fields 0); after a finished match the swim lap ends at save or when recording resumes (`_lapOnResume`), so no empty lap; while swimming `update()` leaves laps and pausing alone, but a match that ends meanwhile pauses after the swim and one that starts does not. |
| 5 | Match alerts / `askServe` while swimming; missed GAME ON | **Fixed** | `publish()` skips `alertFor()` while in the sea (only the call back); GAME ON also fires when the previous state was a finished match and the new one already has points. |
| 6a | Rejected points change shows the new value in Match settings | **Not changed** | By design: points to win applies at once if the current set is not decided, otherwise later (now: with the next settings change that can, or the next match). The menu shows the setting, not the current set's target. |
| 6b | Re-choosing the current points wipes the undo list | **Fixed** | `configure()` compares with the match's own points (`L_POINTS`), not the previous setting. Unit test `localSameSettingsChangeNothing`. |
| 6c | `base.size()` not checked on load | **Fixed** | Checked like the state. |
| 6d | Any setting change at 0-0 resets the match (clock, break timer) | **Fixed** | `configure()` returns early when the match settings and first server are unchanged (My team with "We serve" still changes the first server, as before). Same unit test. |
| 7a | "Team A" / "Team B" untranslated in watch only | **Fixed** | `LocalBoard.snapshot()` no longer sends `na` / `nb`, so `teamName()` uses the translated fallback; smaller snapshot too. |
| 7b | "this watch" sublabel stale after Find board | **Not changed** | Cosmetic and corrects itself when the menu is reopened; fixing it needs the main menu's item passed down into Setup's board list. |
| 8a | Negative durations after a clock step | **Fixed** | `duration()` clamps at 0; the sea screen also resamples if the clock steps back. |
| 8b | °F truncation | **Fixed** | `t * 0.18 + 32`, rounded by `format`. |
| 8c | Fixed 10 px trend arrow | **Fixed** | Scaled with `sx()`. |
| 8d | `initialize()` clears the watch-only snapshot | **Fixed** | The saved-for-another-board check only applies with a board. |

#### Enhancements

| Item | Status | What was done, or why not |
|---|---|---|
| 1. Compact `tr.xml`, drop `Tr.trimEnd()` | **Not done** | Texts are loaded a quarter at a time and cached; the saving is a few hundred bytes of short-lived memory per lookup, against much harder editing of the translations. |
| 1. Remove unreachable `NO_URL` | **Done** | Status, screen text and the three texts (`SET URL`, `in Connect IQ app`, `NO URL`) in all 8 languages removed. |
| 1. `setColor()` by annotation | **Done** | `(:round)` / `(:subscreen)` versions; the Instinct build has no colour logic. Note: Monkey C evaluates `teamColor(us)` / `teamColor(them)` before calling `setColor()`, so `teamColor()` still executes and remains in the Instinct 2 binary (~80 B). |
| 1. Stale `Language` comment | **Done** | Removed from `properties.xml`. |
| 2. Cache `Application.Properties` | **Not done** | GC churn only; every change path (Setup, phone settings, tournament player) would have to refresh the cache, an easy place for a stale setting. |
| 3. Guard `Diag.log()` in Recorder / BleLink | **Not done** | Those calls are rare (recording close, Bluetooth events); a guard on each adds code to save almost nothing. |
| 4. BACK cancels Find board; reconnect before the pick | **Not done** | Bluetooth code that cannot be tested without the board (phase 4C); the wait is 8 s at most, and the early reconnect is replaced as soon as a board is picked. |
| 4. Tap after the match end beeps | **Not changed** | The "MATCH IS OVER" message tells what to do next (START: new match); the buttons behave the same. |
| 4. 3 s polling on HTTP 4xx | **Done** | A 4xx on a sync retries every 30 s; network errors and 5xx still every 3 s. |
| 4. `seq` written on watch-only exit | **Not done** | One small write at exit; not worth the code. |

Result (with the follow-up fixes below): Instinct 2 release build 61,763 B
static (+342 B, 1,237 B under the 63,000 B budget); 19/19 unit tests; store
build 78/78 models, 0 warnings.

#### Follow-up check on 1.10.2 (Fixed)

* **`Recorder.update()` swim-lap overwrite while `_lapOnResume == true`** and **dead `_points` assignment in `LocalBoard.initialize()`**: both **fixed** in 1.10.2.

#### Review of 2026-12-22 (Fixed in 1.10.6)

Unit tests pass; the Bluetooth changes are not yet tested with a watch and the board.

| Bug | Fix |
|---|---|
| START could never pair again after the board forgot the watch | The watch always sends PAIR (a paired watch: same as HELLO); "say: pair watch" when pairing is closed |
| Queued points could go to another board; a late web reply was taken after a mode change | `dropBoard()` clears state and queue; replies are matched to their request |
| End-of-break buzz missed over Bluetooth; false one from a saved state at start | Checked before each new state; countdowns are not restored |
| No lap between two matches | A new match after an automatic pause starts a lap; an undone final point does not |
| SEARCHING stuck when a setting changed during Find board | Settings are loaded when the search ends |
| `seq` restarted at 0 after an app data reset | Starts from the clock |

Instinct 2 release build: 61,658 B static (1,342 B under the budget).
