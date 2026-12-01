# BeachRef for Garmin watches

Score the BeachRef board from the wrist. A Connect IQ **watch app**, first for
the **Instinct 2** (176×176 black/white, no touch, round subscreen top right).
It is a thin client of the [watch protocol](../../docs/watch_protocol.md): it
sends intents and shows the board's state from every reply; it never runs the
scoring rules itself.

## Screen

```
 SET 1  0-0      ( SERVE )   circle: who serves next (US / THEM, player #)
 ONLINE          (  US   )   WON / LOST at the end
                 (  #2   )
    3   :   1                big scores: the wearer's team on the left
 --------------------
    TIMEOUT 27               status: error > timeout > match pt > set pt > switch
```

Top left: set number and sets won (us first), then the connection state:
`ONLINE`, `SYNC` / `SENDING n`, `OFFLINE +n` (n actions queued, retried every
3 s), `BAD TOKEN`, `NO URL`.

## Buttons

| Button | Action |
|---|---|
| UP | +1 them |
| DOWN | +1 us |
| START | sync now |
| BACK | undo (asks "Undo?") |
| hold UP (MENU) | timeout us / them, end timeout, new match (asks first; same teams and settings, 0-0), my team, exit |

A short vibration confirms each point if "Vibrate on point" is on (off by
default: it costs battery). An error tone sounds when an action fails, when the
board stops answering (once, not on every retry) and on a wrong token ("Sound
on errors", on by default). The app syncs every
5 s, so points scored by voice or on the board show up too, and counts a
running timeout down between syncs.

## Settings (Connect IQ phone app → BeachRef → Settings)

| Setting | Example |
|---|---|
| Scoreboard URL | `https://<host>:8080/watch` (cloud demo) or the board's address |
| Watch token | the token set on the board's admin page (Garmin watch card); empty if none |
| My team | Team A (first team) / Team B |
| Vibrate on point | off (default) / on |
| Sound on errors | on (default) / off |

The watch reaches the board through Garmin Connect on the phone, which
requires **HTTPS with a publicly trusted certificate** (plain `http://` is
refused with error -1001). The cloud demo has that; a board on a phone hotspot
does not yet (BLE comes in phase 4C).

## Build and run

Needs the Connect IQ SDK (SDK Manager: SDK + Instinct 2 device files), Java,
and a developer key (VS Code: "Monkey C: Generate a Developer Key"; keep it
out of git and backed up: store updates are signed with it).

```sh
SDK=%APPDATA%/Garmin/ConnectIQ/Sdks/<sdk>/bin
monkeyc -d instinct2 -f monkey.jungle -o bin/beachref.prg -y <developer_key> -l 2   # simulator / sideload
monkeyc -e           -f monkey.jungle -o bin/beachref.iq  -y <developer_key> -l 2   # store upload
simulator & monkeydo bin/beachref.prg instinct2                                     # run in the simulator
```

Or in VS Code with the Monkey C extension: "Monkey C: Build for Device" /
"Run" / "Export Project".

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
