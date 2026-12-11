# Garmin Watch App Code Review (`v1.10.1`)

Code review of `watch/garmin/` at `v1.10.1` (`3333863`), covering bugs and enhancement opportunities.

## Resolution (1.10.2)

Every item was checked against the code; all the reported behaviour is real.
What 1.10.2 does about each one (details under each item below are the
original review):

### Bugs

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

### Enhancements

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

### Follow-up check on 1.10.2

- **Remaining bug — `Recorder.update()` overwrites the pending swim lap's `0-0` score while `_lapOnResume` is `true`** ([`source/Recorder.mc`](source/Recorder.mc#L174-L298)):
  - After a finished match (`21-18`, paused), `seaStart()` closes the set lap and zeros `_setUs`/`_setThem`, and `seaEnd()` pauses with `_lapOnResume = true` so the swim lap stays open until Save or resume.
  - While `_lapOnResume` is `true`, two paths overwrite that swim lap before it closes:
    1. **Scoreboard polls while paused on the finished match (before Save & exit):** `update()` enters the `else` branch ([`L281-L287`](source/Recorder.mc#L281-L287)) and sets `_setUs = 21`, `_setThem = 18` back onto the open swim lap.
    2. **Undoing the final point after returning from the sea (`21-18` → `20-18`):** `update()` writes `_setUs = 20`, `_setThem = 18` at [`L282-L283`](source/Recorder.mc#L282-L283) *before* calling `resume()` (`addLap()`) at [`L294-L297`](source/Recorder.mc#L294-L297), closing the swim lap with `20-18`.
  - **Fix:** In `Recorder.update()`, when `!over && _over` with `_lapOnResume == true`, call `resume()` (closing the swim lap at `0-0` and clearing `_lapOnResume`) before writing `_setUs`/`_setThem`, and guard `set(_setUs, ...)` / `set(_setThem, ...)` with `if (!_lapOnResume)` while paused after a swim.
- **Minor nit — dead assignment in `LocalBoard.initialize()`** ([`source/LocalBoard.mc`](source/LocalBoard.mc#L74)): `_points = state[L_POINTS];` is no longer read now that `prevPoints` was removed and `configure()` overwrites `_points` at line 91.
- **Resolution:** both **fixed** in 1.10.2.
  - `Recorder.update()`: while the swim's lap is still open after the swim
    (`_lapOnResume`), it writes no set score (same early return as during
    the swim, keeping the baseline current). When a new match starts or the
    final point is undone (`!over && _over` with `_autoPaused`), it calls
    `resume()` first, which closes the swim's lap at `0-0`, then fills the
    set score as usual. A manual "Resume recording" also ends the lap
    through `resume()`.
  - `LocalBoard.initialize()`: the dead `_points` assignment is removed.
- **Everything else in `1.10.2` verified clean:** `Sea.mc`, `BleLink.mc`, `BoardClient.mc`, `LocalBoard.mc` (`configure`/`snapshot`) + `LocalBoardTest.mc`, `ScoreView.mc`, and all 8 `tr.xml` files.

---

## High-Priority Bugs

### 1. Crash (`Symbol Not Found Error`) in "Into the sea" on vívoactive 5 / 6 and null-iterator risk
- **Where:** [`source/Sea.mc`](source/Sea.mc#L50-L55), [`manifest.xml`](manifest.xml#L30-L31)
- **Issue:** `SeaView.onUpdate()` checks `(Toybox has :SensorHistory)` and immediately calls `SensorHistory.getTemperatureHistory({:period => 1}).next()`. Checking all 48 devices in `manifest.xml` against the Connect IQ device specifications confirms that **`vivoactive5` and `vivoactive6` have no temperature sensor / `getTemperatureHistory`**. Opening **Into the sea** on those models throws `Symbol Not Found Error` (IQ! crash). Additionally, `Sensor.getInfo()` and `SensorHistory.getTemperatureHistory(...)` can return `null`, so calling `.temperature` / `.next()` directly risks a `Null Reference Error`.
- **Fix:** Guard with `var si = Sensor.getInfo(); var c = si != null ? si.temperature : null;` and `(Toybox has :SensorHistory) && (SensorHistory has :getTemperatureHistory)`, and null-check the returned iterator before calling `.next()`.

### 2. BLE tournament call-backs (`NEXT GAME` / `YOUR GAME` / `GAME ON`) never trigger due to in-place dict mutation
- **Where:** [`source/BleLink.mc`](source/BleLink.mc#L270-L277), [`source/BoardClient.mc`](source/BoardClient.mc#L715-L724), [`L788-L804`](source/BoardClient.mc#L788-L804)
- **Issue:** `BleLink._lastS` holds the **exact same `Dictionary` reference** as `BoardClient.state`. When the Info characteristic is re-read, `BleLink.onCharacteristicRead()` mutates `s["tq"]`, `s["tg"]`, and `s["tp"]` **in place** on `_lastS` and passes it to `_client.onBlePush(s)` → `publish(s)`. Inside `publish(next)`, `var prev = state;` references the same object as `next`, so `prev["tq"] == next["tq"]` is always `true`. Neither `waits && !was` (`NEXT GAME`) nor `was && !waits` (`YOUR GAME` / `GAME ON`) can fire over Bluetooth.
- **Fix:** Copy `_lastS` into a new `Dictionary` before overwriting `"na"`, `"nb"`, `"tg"`, `"tq"`, and `"tp"` in `BleLink.onCharacteristicRead()`.

### 3. False `STABLE` temperature reading on watches using `SensorHistory`
- **Where:** [`source/Sea.mc`](source/Sea.mc#L51-L68)
- **Issue:** On watches where `Sensor.getInfo().temperature` is `null` and temperature comes from `SensorHistory`, history updates roughly once every 1–2 minutes. Because `SeaView` appends whatever `.next()` returns every 20 s without checking `s.when` (the sample timestamp), it appends the same stale value 3–4 times in a row. After 60 s (`n == 4`), `d = _samples[n - 1] - _samples[n - 4] == 0`, so the screen turns green and displays **`STABLE`** even while watch temperature is still dropping.
- **Fix:** Track the last `SensorSample.when` timestamp and only append when a newer reading arrives (or track sample freshness instead of treating repeated cached values as `STABLE`).

---

## Medium Bugs & Edge Cases

### 4. `Recorder.seaStart()` / `seaEnd()` lap corruption and clash with `Recorder.update()`
- **Where:** [`source/Recorder.mc`](source/Recorder.mc#L181-L199), [`L264-L275`](source/Recorder.mc#L264-L275)
- **Issues:**
  - **Duplicate set score & empty trailing lap:** After a match finishes (`over == true`, auto-paused), entering **Into the sea** resumes recording and calls `addLap()`, then `seaEnd()` calls `addLap()` and pauses again. Because `_setUs`/`_setThem` still hold the final set score (e.g. `21-18`), the swim lap is tagged with that volleyball score, and `seaEnd()`'s `addLap()` opens an empty 0-second lap that is saved with `21-18` on exit.
  - **Auto-pause/resume conflict while swimming:** In scoreboard mode while `SeaView` is open, `Recorder.update()` still runs auto-pause/auto-resume: if an ongoing game on the board finishes during the swim, `update()` pauses mid-swim; conversely, if a new match starts on the board while swimming after a finished match, `seaEnd()` sees `_seaPaused == true` and pauses the recording right after the new match started.
- **Fix:** Track `_inSea` in `Recorder` so `update()` defers auto-pause/resume while swimming (updating `_seaPaused = false` if a new match begins), clear/zero lap score fields for the swim lap, and avoid creating a trailing empty lap when re-pausing in `seaEnd()`.

### 5. Regular match alerts & `askServe` fire while in `Sea` mode; missed `GAME ON` after finished match
- **Where:** [`source/BoardClient.mc`](source/BoardClient.mc#L719-L724), [`L804-L807`](source/BoardClient.mc#L804-L807)
- **Issues:**
  - While `_sea` is `true` in scoreboard mode, `publish()` still calls `alertFor(prev, next)`. When others play on the board during a swim, the watch buzzes for their side switches / set wins / match ends and sets `askServe = true` (popping `"Next set: serve"` immediately on exit from `SeaView`).
  - In `seaCallFor()` for non-tournament games, if a finished match (`21-15`, sum 36) resets and advances to `0-0` or `5-3` between 20 s Web polls or BLE reconnects, `num(next, "a") + num(next, "b") > num(prev, "a") + num(prev, "b")` evaluates to `false`, missing or delaying `GAME ON`.
- **Fix:** Skip `alertFor()` (or at least sound/vibration/`askServe`) while `_sea` is `true`, and check `prev["win"] != null && next["win"] == null` in `seaCallFor()`.

### 6. `LocalBoard.configure()` rejected points change desyncs UI & wipes undo history on revert
- **Where:** [`source/LocalBoard.mc`](source/LocalBoard.mc#L68), [`L88-L117`](source/LocalBoard.mc#L88-L117), [`source/ScoreDelegate.mc`](source/ScoreDelegate.mc#L648-L652)
- **Issues:**
  - When playing to 21 at score `16-12`, selecting **Points to win** → `15` causes `LocalBoard.configure()` to keep the active set at `21`, **but** `Application.Properties` and `_points` are already overwritten to `15`. `Match settings` displays `15 points` with no error while the set still plays to 21.
  - If the user then selects `21` again, `_points != prevPoints` (`21 != 15`) is `true`, so `configure()` **clears `_events = []b`** (wiping all undo history) even though `s[L_TO]` was already `21`.
  - [Line 68](source/LocalBoard.mc#L68) checks `saved.size() == L_FIELDS` but not `base.size() == L_FIELDS`.
  - [Lines 94-96](source/LocalBoard.mc#L94-L96) call `reset()` whenever `configure()` runs at `0-0` (e.g. toggling `My team` or changing any phone setting like `Vibrate`/`Gps`), restarting `L_T0` and cancelling a running break timer or uncounted timeout at `0-0`.

### 7. Untranslated `"Team A"` / `"Team B"` in Watch-only Setup & stale `"this watch"` sublabel after `Find board`
- **Where:** [`source/LocalBoard.mc`](source/LocalBoard.mc#L204), [`source/ScoreDelegate.mc`](source/ScoreDelegate.mc#L394-L398), [`L631-L638`](source/ScoreDelegate.mc#L631-L638)
- **Issues:**
  - `LocalBoard.snapshot()` sets `"na" => "Team A", "nb" => "Team B"`, overriding the localized fallback `Tr.t("Team") + " " + team` in `ScoreDelegate.teamName()` across all 8 non-English languages. Omitting `"na"`/`"nb"` from `LocalBoard.snapshot()` fixes localization and reduces snapshot dictionary size.
  - When entering Bluetooth mode with no board selected (`needBoard == true`), `client.isLocal()` is `true`, so MainMenu's **Match settings** sublabel shows `"this watch"`. After picking a board via **Find board**, `chooseBoard()` leaves `_local`, but MainMenu's **Match settings** sublabel remains `"this watch"` until the menu is reopened.

### 8. Negative clock formatting on GPS/NTP time step & `SeaView` rendering details
- **Where:** [`source/ScoreView.mc`](source/ScoreView.mc#L387-L392), [`source/Sea.mc`](source/Sea.mc#L58-L59), [`L81`](source/Sea.mc#L81), [`L93-L94`](source/Sea.mc#L93-L94), [`source/BoardClient.mc`](source/BoardClient.mc#L97-L101)
- **Issues:**
  - `duration(seconds)` does not clamp `< 0`. If acquiring a GPS fix steps `Time.now()` backward, match elapsed or swim duration displays as `0:-05` (and `SeaView` stalls temperature sampling until `Time.now()` reaches `_nextS`).
  - `Sea.mc` line 81 converts Fahrenheit with integer truncation (`t * 9 / 5 + 320`, off by 0.1 °F for some values; `t * 0.18 + 32.0` avoids truncation error).
  - `Sea.mc` lines 93–94 draw a fixed `10×10 px` trend triangle regardless of screen resolution (tiny on 454×454 AMOLED watches).
  - `BoardClient.initialize()` runs the `stateUrl` check *after* `loadSettings()`, immediately nullifying `LocalBoard`'s freshly populated `snapshot()` until `start()` calls `sync()`.

---

## Enhancements

### 1. Further memory headroom on Instinct 2 (`61,421 / 63,000 B` static budget in [`tools/memsize.py`](tools/memsize.py))
- **Compact `tr.xml` and simplify `Tr.mc`:** Strip indentation/newlines (~660 B/language) from all `resources-*/strings/tr.xml` files and remove `Tr.trimEnd()` + `toCharArray()` ([`source/Tr.mc`](source/Tr.mc#L70-L77)) to eliminate per-lookup `Array<Char>` allocations and shrink bytecode. Clearing `Tr._cache = {}` in `ScoreView.onShow()` also frees menu strings when returning to the court.
- **Remove unreachable `NO_URL` state:** `BoardClient.loadSettings()` always activates `LOCAL` when `_url` is empty, making `BoardClient.NO_URL` ([`source/BoardClient.mc`](source/BoardClient.mc#L30), [`source/ScoreView.mc`](source/ScoreView.mc#L73-L74), [`L313`](source/ScoreView.mc#L313)) and the 3 unused keys (`SET URL`, `in Connect IQ app`, `NO URL`) across all 8 `tr.xml` files dead code.
- **Split `setColor()` / `teamColor()` with `(:subscreen)` / `(:round)`:** Replace runtime `dc.getWidth() > 176` checks ([`source/ScoreView.mc`](source/ScoreView.mc#L217-L239), [`L372-L374`](source/ScoreView.mc#L372-L374)) with compile-time annotations so Instinct builds strip colour logic cleanly and wider future B&W screens wouldn't break.
- **Clean up stale comment:** [`resources/settings/properties.xml`](resources/settings/properties.xml#L13) still mentions the removed `Language` property.

### 2. Cache `Application.Properties` values in `BoardClient`
- **Where:** [`source/BoardClient.mc`](source/BoardClient.mc#L328-L340), [`L891-L894`](source/BoardClient.mc#L891-L894)
- **Improvement:** `myTeam()` reads `"TourPlayer"` and `"MyTeam"` from `Application.Properties` on **every 1-second redraw** (and multiple times per point). Caching `MyTeam`, `TourPlayer`, `Alerts`, `SideOutBuzz`, `Vibrate`, `ErrorSound`, and `ButtonScoring` in `loadSettings()` / setters reduces per-tick work.

### 3. Guard remaining `Diag.log()` string formatting
- **Where:** [`source/Recorder.mc`](source/Recorder.mc#L301), [`L322`](source/Recorder.mc#L322), [`L332`](source/Recorder.mc#L332), [`L434`](source/Recorder.mc#L434), [`source/BleLink.mc`](source/BleLink.mc#L92), [`L356`](source/BleLink.mc#L356)
- **Improvement:** `BoardClient.mc` already wraps `Diag.log(...)` in `if (Diag.enabled)`, whereas `Recorder.mc` and `BleLink.mc` still build interpolated strings (and call `timerStateText()`) unconditionally when `DebugLog` is off.

### 4. UX & Networking polish
- **Cancel `Find board` with BACK:** [`source/ScoreDelegate.mc`](source/ScoreDelegate.mc#L459-L464) locks the user on `SEARCHING` for all 8 s; letting BACK cancel the scan and pop avoids getting trapped if tapped accidentally. Also, [`BoardClient.onFindDone()`](source/BoardClient.mc#L178-L186) calls `loadSettings()` *before* the user picks from the `Boards` list, immediately reconnecting to the previously configured board while the picker is still open.
- **Touch watch tap after match end:** [`source/ScoreDelegate.mc`](source/ScoreDelegate.mc#L110-L128) calls `_client.point(...)` when tapping the score after `matchOver()`, triggering an error beep (`MATCH IS OVER`) on Venu / vívoactive in Tap mode; ignoring taps or opening `newMatchMenu()` would be cleaner.
- **Stop tight 3 s polling on HTTP `4xx` during `sync`:** [`source/BoardClient.mc`](source/BoardClient.mc#L651-L663) treats HTTP `4xx` on a `sync` (e.g. mistyped `ServerUrl`) as `OFFLINE`, retrying every 3 s indefinitely and draining battery.
- **Avoid unnecessary Storage write on Watch-only exit:** [`source/BoardClient.mc`](source/BoardClient.mc#L120) writes `"seq"` to `Application.Storage` in `stop()` even when `_local != null` and `_seq` never changed.
