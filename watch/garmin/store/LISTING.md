# Connect IQ Store listing (copy into the developer dashboard)

Files next to this one: `icon_512.png`, `screenshot_main.png`,
`screenshot_matchpoint.png`, `screenshot_timeout.png`,
`screenshot_newmatch.png`, hero image `hero_1440x720.png` (1440×720, made
by a Pillow script from the icon and a screenshot). Package: `../bin/beachref.iq` (built with
`monkeyc -e`, see `../README.md`; not in git).

**App name:** BeachRef

**App type:** Watch App · **Category:** Sports (or the closest category the form offers)

**Supported devices:** Instinct 2 / Solar / Dual Power / dēzl Edition; Instinct 3 (Solar 45 mm, AMOLED 45 / 50 mm); fēnix 6 / 6S / 6 Pro / 6S Pro / 6X Pro; fēnix 7 / 7S / 7X / Pro; Enduro 3; Venu 4 (41 / 45 mm), Venu X1: tap to score (the store reads the list from the .iq)

**Short description:**
Beach volleyball scoring from your wrist: with a BeachRef scoreboard or on its own, recorded with heart rate.

**Description:**
BeachRef turns your watch into the remote control for a BeachRef beach
volleyball scoreboard: score points without touching the board, see who
serves, and keep playing.

- One button per team: DOWN for your team, UP for the other team (Venu:
  tap your team's half of the screen).
- Talks to the scoreboard over Bluetooth, no phone needed: pair once with
  "Find board", then the watch reconnects by itself.
- The score, sets, serving team and the serving player's number, straight
  from the scoreboard, so the watch never disagrees with the board.
- Set point, match point, side switches and the timeout countdown.
- Undo (BACK), team timeouts and a new match from the menu (hold UP).
- Works with points scored by voice or on the board: over Bluetooth they
  appear at once; through the phone the watch syncs every 20 seconds
  (configurable, or only on demand to save battery).
- Alerts for side switches, sets won and the match end (vibration and tone).
- Records the match as a volleyball activity: heart rate and calories, plus
  the score of every set and the sets won, synced to Garmin Connect.
- No scoreboard? Leave the address empty, or switch to "Watch only", and the
  watch keeps the score by itself (points to win, best of 1 or 3, side
  switches, first serve, serving order, undo).

With a BeachRef scoreboard over Bluetooth: say "pair watch" to the board (or
use its admin page), then on the watch choose Mode: Bluetooth and Find board.
Through the phone instead ("Web"): the scoreboard must be reachable over HTTPS
and the Garmin Connect app runs on your phone; set its address, token and your
team in the app settings (Connect IQ app → BeachRef → Settings).

**What's new (1.6.2):** safer "Discard & exit" (if the watch refuses the discard, the activity is saved instead of being left recording in the background) and a clean app exit. **1.6.1:** BACK in a submenu goes back to the menu, not to the score. **1.6.0:** START starts a new match after the match ends; BACK then START undoes; a shorter menu that shows only what applies now, with a Setup submenu (mode, board, my team, tournament player #, GPS, log); switch sides once when a team reaches 6, 8 or 11.

**What's new (1.4.0):** Enduro 3 support.

**What's new (1.3.0):** Bluetooth straight to the scoreboard, no phone needed: menu Mode → Bluetooth, Find board lists the boards nearby, pair once and the watch reconnects by itself; points scored by voice or on the board show at once. Status line shows SEARCHING / BT LOST while out of range; actions are sent when it is back.

**What's new (1.2.0):** fixes a crash in watch only mode after about 25 points (out of memory); asks who serves first after "New match" and before each set; Diagnostics screen (memory, last error) and an optional debug log; Venu 4 / X1 support (tap left / right to score); Instinct 3 and fēnix 6 / 7 support; break timer (menu, BREAK m:ss, buzz at the end).

**Privacy policy URL:**
https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard/blob/main/watch/garmin/store/PRIVACY.md

**Permissions:** Communications (sends scores to the scoreboard you configure); BluetoothLowEnergy (talks straight to a BeachRef board nearby);
Fit and FitContributor (records the activity with the score); Positioning (GPS track in the activity, only when the GPS setting is on).
