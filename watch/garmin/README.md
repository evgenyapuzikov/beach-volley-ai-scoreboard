# BeachRef for Garmin watches

Score the BeachRef board from the wrist, and record the match as a Garmin
activity. A Connect IQ **watch app** for button watches:

- **Instinct 2, Instinct 2X, Instinct 3 Solar** (176×176 black/white, round
  subscreen top right): the original layout, designed on 176×176.
- **Instinct 3 AMOLED, fēnix 6 / 7 / 8** (all sizes, Pro, no-Wi-Fi, Solar),
  **fēnix E, epix (Gen 2) / epix Pro, Enduro 3, Forerunner 165 / 255 / 265 /
  745 / 945 / 955 / 965** (with the S, Music and LTE versions): round colour
  screens without a subscreen. Same information, centred; the scores in the
  board's team colours (team A blue, team B red), "SERVE #2" in green under
  the serving team's score, alerts in yellow, errors in red.
- **Venu 3 / 3S, Venu 4 (41 / 45 mm), vívoactive 5 / 6** (round) and **Venu
  X1** (448×486 rectangle): the same colour layout without a subscreen; touch watches with two buttons, so
  points are **taps**, or the two buttons in Buttons mode (see Buttons).

`ScoreView` picks the layout by `WatchUi.getSubscreen()` and computes every
position from the screen size. The colour launcher icons for these models
(40 / 60 px, from `store/icon_512.png`) are mapped in `monkey.jungle`. A new
model: add it to `manifest.xml` (and its icon size to `monkey.jungle`), then
check it in the simulator (layout, two-digit scores, memory).

- **With a board** (URL set): a thin client of the
  [watch protocol](../../docs/watch_protocol.md). It sends intents and shows
  the board's state from every reply; it never runs the scoring rules itself.
- **Without a board** (no URL, or **Mode: Watch only**): standalone scoring on the watch
  (`source/LocalBoard.mc`): points to win and win by two, best of 1 or 3
  (third set to 15), side switches every 7 (5 in a set to 15), side-outs and
  the serving order, one timeout per team and set, undo. It produces the same
  state as the board, so the screen is the same. A board, when set, is always
  the authority.

## Screen

```
 SET 1  0-0      ( SERVE )   circle: who serves next (US / THEM, player #)
 14:05           (  US   )   WON / LOST at the end
                 (  #2   )
    3   :   1                big scores: the wearer's team on the left
 --------------------
  HR 128  25:13              error > timeout > match pt > set pt > switch >
                             heart rate (recording) and match time
```

Top left: set number and sets won (us first), then the time of day (12 or 24
hours, as the watch is set) while all is well, or the problem: `SENDING n`,
`OFFLINE +n` (n actions queued, retried every 3 s), `BAD TOKEN`. When nothing
more important is there (a timeout `TIMEOUT 25`, a break `BREAK 2:59`, match
or set point, a side switch), the bottom line shows the heart rate while recording
(`HR 128`, or `PAUSED`) and the match time: the board's clock with a board (it
stops at the match end), the watch's own in standalone mode.

**Change of serve:** for 4 seconds after a point that passes the serve to
the other team (a side-out), the serve indicator is inverted: black on a
green box on colour screens, a white round window with black text on the
Instinct. Same team keeps serving: the normal look. Optional vibration:
phone setting "Vibrate when the serve changes teams" (off by default).

## Buttons

| Button | Action |
|---|---|
| UP | +1 them |
| DOWN | +1 us |
| START | sync now; after the match (status `START: NEW`): **new match** ("We serve / They serve"; BACK keeps the finished match); in a tournament between games (`START: G2`): next game |
| BACK | undo: asks "UNDO?", **START = yes** (BACK then START undoes), BACK = no |
| hold UP (MENU) | the menu below: only what applies now |

## Menu

Hold UP (touch watches: long-press the screen; in Buttons mode also a long
BACK). In Buttons mode the menu starts with **Undo**. Items that do not apply now
are left out. BACK goes up one level (from a submenu to the menu, from the
menu to the score); a choice that starts something (a new match, a break)
goes straight back to the score.

```text
BeachRef
├── New match            ┐ after the match these two come first
├── Save & exit | Exit   ┘ (and there are no timeouts)
├── Timeout us           ┐ during a match, no timeout running
├── Timeout them         ┘
├── End timeout            while a timeout runs (instead of the two above)
├── Break timer            1-10 min  ("Stop break" while one runs)
├── New match              during a match → We serve / They serve
├── Into the sea           water temperature, heart rate (see Into the sea)
├── Match settings         sublabel: "board" or "watch only"
│   ├── Points to win      21 / 15 / 11 / 25
│   ├── Sets               one / best of 3
│   ├── Switch sides       Standard 7 / 5, Every 5, Every 7, At 6, At 8, At 11, Never
│   └── Players per team   1-4
├── Setup
│   ├── Mode               Bluetooth / Web (phone) / Watch only (each press moves on)
│   ├── Find board         Bluetooth mode only: scan 8 s, pick the board
│   ├── My team            Team A / Team B (toggles)
│   ├── Tournament player #  None / #1-#5
│   ├── Controls           Venu 4 / X1 only: Tap / Buttons (toggles)
│   ├── GPS                On / Off
│   ├── Debug log          On / Off
│   └── Diagnostics        version, memory, last error
├── Pause | Resume recording   while recording
├── Save & exit | Exit     during a match (last)
└── Discard & exit         while recording (asks first)
```

Who serves first is not a match setting: "New match" (menu, or START after the
match) asks "We serve / They serve", and a match of several sets asks again
after each set ("Next set: serve").

**Touch watches with two buttons** (Venu 3 / 4 / X1, vívoactive 5 / 6): **tap the left half**
of the screen for us, **the right half** for them (where the two scores are);
a second tap within half a second is ignored. **Long-press** the screen for the
menu. START syncs (after the match: new match), BACK undoes (asks first). Swipes up / down do nothing, so a
brushed screen does not score (a swipe right from the edge is BACK: it asks
"Undo?"). Wet or sandy fingers make any touchscreen less reliable: try it in
real play first. On the fēnix 7 / Instinct 3 AMOLED (touch, but with UP / DOWN)
the buttons score as above.

**Buttons mode** (Venu 4 / X1: Setup → Controls → Buttons, or the phone
setting): the two buttons score and the touchscreen is only for menus, which
works with wet or sandy fingers and without looking.

| Button | Action |
|---|---|
| START (short) | +1 us |
| BACK (short) | +1 them |
| START (hold 0.6 s) | undo: asks "UNDO?", START = yes |
| BACK (hold 0.6 s), or long-press the screen | menu (Undo first) |
| taps on the score | nothing |

The app times each press itself and acts on release, so a hold never scores.
After the match (or between tournament games) START starts the next one and
BACK undoes, as in Tap mode. Holding START may open the watch's own controls
menu on some models; undo is in the menu as well.

**Mode** (Setup; each press moves on): *Bluetooth* talks straight to the board
(no phone needed, [docs/watch_ble.md](../../docs/watch_ble.md)); *Web (phone)*
uses the board URL through Garmin Connect on the phone (the cloud demo);
*Watch only* scores on the watch and never contacts a board, while the URL,
token and board code stay saved. Switching back syncs with the board at once;
the watch-only match is kept for next time.

**Find board** (Setup, in Bluetooth mode): first open pairing on the board (say
"pair watch", or Settings → Bluetooth watches → Pair a watch on the admin
page; the panel shows `PAIR BR-4821`). The watch scans for 8 s and lists the
boards in range ("pairing open" on the one waiting); pick yours and the watch
pairs and connects. From then on it reconnects by itself whenever it is in
range. Status line: `SEARCHING` (looking for the board), `BT LOST +n` (n
actions waiting, sent after reconnecting with the same seq), `NOT PAIRED`
(the board forgot this watch: Find board again), `FIND BOARD` (Bluetooth chosen
but no board yet; the watch scores on its own meanwhile). The board code can
also be typed in the phone app's settings. Not yet tried with a real board
(phase 4C); the frames are unit-tested against the board's
(`source/BleFramesTest.mc`).

**Match settings** (menu): points to win (21 / 15 / 11 / 25), sets (one / best
of 3), switch sides (standard 7 / 5, every 5, every 7, **at 6 / 8 / 11**:
once per set, on the point that first brings a team to that score, never),
players per team (1 to 4), each showing its current value. With a board
they change the **board's** match, like the voice "play to fifteen": points and
side switches apply mid-match, players only before the first
point (otherwise the watch shows the board's reason). Without a board they set
the watch's own "Without board" settings, as in the phone app, and apply the
same way: points and side switches mid-match (a deciding third set stays at
15), the rest with the next match.

**Alerts** (on by default): a distinct vibration and tone when a point makes a
side switch due (three short buzzes), wins a set (one long) or ends the match
(three long), whoever scored it, and when a break timer runs out (two long). A short vibration also confirms each own point
if "Vibrate on point" is on (off by default: it costs battery). An error tone sounds when an action fails, when the
board stops answering (once, not on every retry) and on a wrong token ("Sound
on errors", on by default). Over the web the app syncs every 20 s
by default ("Sync interval", 5 to 600 s, or 0 = only with START), so points
scored by voice or on the board show up too (over Bluetooth the board sends
every change itself); every own action returns the
board's state at once. A running timeout is counted down between syncs.

**First serve:** "New match" (menu, or START after the match) asks "We serve /
They serve"; the choice starts the new match, BACK keeps the old one. In a match of more than one set it asks again as soon as a
set ends ("Next set: serve"); the choice starts the next set at 0-0. BACK keeps
the default (the team that received first in the last set). With a board this
is the `settings` intent with `team`; in watch only mode an undoable step.

## Into the sea

Menu → **Into the sea**, for a swim between or after games. BACK returns to
the score; every other button and the touchscreen do nothing, so a wave scores
no point.

```
 SEA            (  HR  )     window: heart rate ("--" without a reading:
 IN 6:32        ( 112  )     the wrist sensor often drops out in water)
      23.4 °C  v             watch temperature to 0.1, arrow: falling / rising
       SETTLING              STABLE once it changes by 0.1 ° or less in 3 minutes
  ‾‾‾\_______                the last 30 minutes, a sample every 20 s
 ---------------------
       14:05                 time of day, or the call back (below)
```

Colour screens show the same: SEA and the time of day on top, the
temperature, state and curve (blue), then `IN 6:32  HR 112` at the bottom.
°F when the watch is set to statute units.

- **The temperature is the watch's own**, not the water's: it needs about
  5-15 minutes in the sea to settle and stays a little warmer (the wrist).
  Hence the arrow and SETTLING / STABLE: read it once it says STABLE. The
  vívoactive 5 / 6 have no temperature sensor: `--.-`, the rest works.
- **The activity keeps recording** and the swim is a lap of its own, without
  a set score (one lap ends when the screen opens, the next when it closes).
  A paused recording resumes for the swim and pauses again after it; the
  swim's lap then ends at save, or when recording resumes. No match alerts
  while swimming (only the call back).
- **Call back** (3 buzzes, 45 s apart, and a yellow line at the bottom):
  `NEXT GAME` when a tournament game ends (the board waits for the next one),
  `YOUR GAME` when a game starts with your tournament player number in it
  (Setup → Tournament player #; without a number: `GAME ON`), outside a
  tournament `GAME ON` at the first point of play, and `BREAK OVER` when the
  break timer ends (also in watch-only mode).

## Diagnostics and logs

Menu → Setup → **Diagnostics**: app version, mode, memory in use / available and the
peak, undo steps kept, the last error (works with Debug log off).

To send a log after a problem, connect the watch to a computer by USB:

1. **Crash report** (the "IQ!" screen): `GARMIN/APPS/LOGS/CIQ_LOG.YML` (some
   models: `CIQ_LOG.TXT`). The watch writes it by itself; it names the error
   and the line in the app.
2. **App log** (one line per action, with memory), **off by default**: turn
   on **Debug log** (watch menu → Setup, or the phone app's settings). Find the app's
   file in `GARMIN/APPS` (`<NAME>.PRG`, e.g. `A1B2C3D4.PRG`; the newest one if
   there are several), create an **empty** text file
   `GARMIN/APPS/LOGS/<NAME>.TXT`, unplug, play, and copy that file back. The
   watch only writes to it when it exists, and never rotates or trims it
   (about 45 bytes per action, ~7 KB per long match): delete it afterwards and
   turn Debug log off again. Lines look like `14:05:09 44/91K point A ok, steps 21`.

Watch only mode keeps undo as a list of small steps replayed from the match
start (version 1.2.0). The first version kept a full copy of the match per
point and ran out of the Instinct 2's 96 KB at about 25 points ("Out Of
Memory" in `LocalBoard.save`); 1.2.0 deletes that old history on start.

## Languages

The watch texts follow the watch's own language: English, German, French,
Spanish, Italian, Portuguese, Greek, Russian or Ukrainian (English for any other language). There is no language
setting: Connect IQ picks the resource folder by the watch's system language
(`resources-deu`, `-fre`, `-spa`, `-ita`, `-por`, `-gre`, `-rus`, `-ukr`). The English text is in the code,
`Tr.t("SET")`; each language's translations are `|SET=...` lines in four
string resources Tr1..Tr4 of its `strings/tr.xml` (empty in
[resources/strings/tr.xml](resources/strings/tr.xml) for English), looked up
when first shown and cached. A table of all of them, or a resource id per
text, does not fit the Instinct 2's memory; another language costs no memory,
only a few KB of the download.

- **A new text:** wrap it in `Tr.t(...)` (`Tr.f("{} min", n)` with a number)
  and add its line to every `resources-*/strings/tr.xml`; without one the
  English text shows.
- **A new language:** copy `resources-fre/strings/` to `resources-<lang>/strings/`
  (Connect IQ's three-letter code), translate both files, and add the
  language to `manifest.xml`.
- **Check it on the Instinct 2** in the simulator: it has the narrowest places
  (the status line takes about 13 capitals, the line left of the round window
  about 9). To see a language without changing the simulator's, copy its
  `tr.xml` over `resources/strings/tr.xml` in a scratch copy.
- Button names (START, BACK) stay English, as printed on the watch.

The phone app's setting titles and the activity's data labels in Garmin Connect
come from the same folders (`strings/strings.xml`) and follow the phone / watch
language.

## Settings (Connect IQ phone app → BeachRef → Settings)

In the order the phone app lists them: the match rules first, the scoreboard
settings last (a fresh install scores on the watch, without a board).

| Setting | Example |
|---|---|
| Without board: points to win / sets / switch sides / players per team | 21 / one set / standard (every 7, or 5 in a set to 15), every 5, every 7, once when a team reaches 6, 8 or 11, never / 2 |
| Without board: first serve | my team / the other team |
| My team | Team A (first team) / Team B; also in the watch menu (Setup) |
| Record activity | on (default) / off |
| GPS track in the activity | off (default) / on; also **GPS** in the watch menu → Setup (applies at once, kept between starts) |
| Alerts: switch, set, match end | on (default) / off |
| Vibrate when the serve changes teams (side-out) | off (default) / on: three quick ticks, no tone (a side switch, set or match alert on the same point wins) |
| Venu: score with buttons | off (default: tap the screen) / on: START +1 us, BACK +1 them (Buttons mode); also **Controls** in the watch menu → Setup |
| Vibrate on point | off (default) / on |
| Sound on errors | on (default) / off |
| Scoreboard: use one | **off (default) = watch only**: no board is contacted, even with a URL or board code saved; on = a board. The watch menu's Setup → Mode (Bluetooth / Web) and Find board turn it on |
| Scoreboard: Bluetooth | off (default) / on: straight to the board, no phone needed |
| Scoreboard: board code | `4821` for BR-4821 (set by Find board) |
| Scoreboard: URL | `https://<host>:8080/watch` (cloud demo) or the board's address, through the phone |
| Scoreboard: watch token | the token set on the board's admin page (Garmin watch card); empty if none |
| Tournament player # | none (default) / 1-5: your number in a tournament ([docs/tournament.md](../../docs/tournament.md)); also in the watch menu (Setup) |
| Scoreboard: sync interval (seconds) | 20 (default); 5 to 600, 0 = only with START |
| Debug log | off (default) / on |

The "Without board" settings take effect at once if no point has been played
yet; during a match, changing **Points to win** also applies at once (as long
as the current set is not already decided), while all other settings apply
with the next new match. With a board, its own settings apply (e.g. voice
"switch every five", "left serves").

## Activity recording

With "Record activity" on, the app records a Garmin activity from the start
(the recording and GPS begin about a second after launch, once the score shows,
as does the Bluetooth search in scoreboard mode: an Instinct 2 rebooted once
while the app was starting them during its launch):
the watch records heart rate, calories and time, and the app adds the score as
custom data (`source/Recorder.mc`, labels in `resources/fitcontributions/`):

| In Garmin Connect | |
|---|---|
| Chart "Us" / "Them" | the current set score over time |
| Laps | one per set, with "Set: us" / "Set: them" (the set's score), and one per swim (Into the sea) |
| Summary | "Sets won: us" / "Sets won: them" |

The activity type is volleyball (FIT sport 75; the Instinct 2's Connect IQ
3.4 has no named constant for it, so the number is used). Save it with
**Save & exit** in the menu: it syncs to Garmin Connect through the phone like
any workout. With **GPS** on (off by default: it costs battery), the activity
also gets a GPS track and the court's location; the app asks for the
Positioning permission. Closing the app another way also saves it; **Discard & exit**
throws it away. A set won before the app started is not written as a lap.

The recording **pauses by itself on the point that ends the match**, so the
time until you save is not counted, and the last set is the lap closed at
save (no extra lap after the match). A new match, or undoing the final point,
resumes it; "Resume recording" in the menu does too.

The watch reaches the board through Garmin Connect on the phone, which
requires **HTTPS with a publicly trusted certificate** (plain `http://` is
refused with error -1001). The cloud demo has that; a board on a phone hotspot
does not yet (BLE comes in phase 4C).

## Build and run

Needs the Connect IQ SDK (SDK Manager: SDK + the device files of the models in `manifest.xml`), Java,
and a developer key (VS Code: "Monkey C: Generate a Developer Key"; keep it
out of git and backed up: store updates are signed with it).

```sh
SDK=%APPDATA%/Garmin/ConnectIQ/Sdks/<sdk>/bin
monkeyc -d instinct2 -f monkey.jungle -o bin/beachref.prg -y <developer_key> -l 2   # simulator / sideload
monkeyc -e -r        -f monkey.jungle -o bin/beachref.iq  -y <developer_key> -l 2   # store upload (-r: 1 KB less code)
simulator & monkeydo bin/beachref.prg instinct2                                     # run in the simulator
```

**Memory.** The Instinct 2 is the tightest model (about 91 KB for code, data and
the heap together). Check a release build against the budget before a release
(no simulator needed; the simulator shows a debug build, about 6 KB bigger):

```sh
monkeyc -d instinct2 -r -f monkey.jungle -o bin/size.prg -y <developer_key> -l 2
python3 tools/memsize.py bin/size.prg      # fails over the budget (tools/memsize.py, BUDGET)
```

Code for one kind of watch only is annotated and left out of the others
([monkey.jungle](monkey.jungle), `excludeAnnotations`): `(:subscreen)` for the
Instinct 2 / 2X / 3 Solar, `(:round)` and `(:touch)` for every other model.
A function in both variants has the same name and signature.

Or in VS Code with the Monkey C extension: "Monkey C: Build for Device" /
"Run" / "Export Project".

Unit tests (the standalone rules, `source/LocalBoardTest.mc`; `(:test)` code is
left out of normal builds):

```sh
monkeyc -d instinct2 -f monkey.jungle -o bin/beachref-test.prg -y <developer_key> -l 2 --unit-test
monkeydo bin/beachref-test.prg instinct2 /t        # Windows; -t on Linux / macOS
```

Simulator tips:

- Keyboard: Up (them) / Down (us) arrows, Enter = START, Esc = BACK. Hold UP (menu):
  press and hold the UP button with the mouse.
- Settings → "Use Device HTTPS Requirements" (on by default) makes the
  simulator refuse `http://` like the watch. Turn it off to test against a local
  `python simulator/server.py` (`http://127.0.0.1:8064/watch`).
- The simulator keeps app settings and storage between runs
  (`%TEMP%/com.garmin.connectiq/GARMIN/APPS/SETTINGS/BEACHREF.SET`, `DATA/`):
  a new default in `properties.xml` does not replace a stored value. Edit it in
  the simulator (File → Edit Application Settings) or delete those files.

Store listing text, privacy statement, icon and screenshots:
[`store/`](store/LISTING.md).

Install on the watch: copy `bin/beachref.prg` to `GARMIN/APPS/` over USB
(no phone settings for sideloaded apps), or upload the `.iq` to the Connect IQ
Store (a private beta first) to get the phone settings.
