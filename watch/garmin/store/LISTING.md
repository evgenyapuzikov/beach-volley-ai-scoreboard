# Connect IQ Store listing (copy into the developer dashboard)

Files next to this one: `icon_512.png`, screenshots (454×454, one per
model, from the simulator) `screenshot_instinct3_amoled.png` (set point),
`screenshot_enduro3.png` (second set), `screenshot_venu4.png` (timeout), hero image `hero_1440x720.png` (1440×720, made
by a Pillow script from the icon and a screenshot). Package: `../bin/beachref.iq` (built with
`monkeyc -e`, see `../README.md`; not in git).

**App name:** BeachRef

**App type:** Watch App · **Category:** Sports (or the closest category the form offers)

**Supported devices:** Instinct 2 / Solar / Dual Power / dēzl Edition; Instinct 3 (Solar 45 mm, AMOLED 45 / 50 mm); fēnix 6 / 6S / 6 Pro / 6S Pro / 6X Pro; fēnix 7 / 7S / 7X / Pro; Enduro 3; Venu 4 (41 / 45 mm), Venu X1: tap to score (the store reads the list from the .iq)

**Short description:**
Beach volleyball scoring from your wrist: with a BeachRef scoreboard or on its own, recorded with heart rate.

**Description:**
Track beach volleyball scores, sets, serving team and server, side switches and timeouts on your Garmin watch: on its own on any court, or connected live over Bluetooth to an open-source BeachRef LED scoreboard.

KEY FEATURES
- One button per team: DOWN for your team, UP for the opponent (Venu 4 / X1: tap your team's half of the screen)
- Tracks points, sets, the serving team and the serving player
- Alerts (vibration and tone) for set point, match point, side switches, sets won and the match end
- Side switches every 7 / 5 points, every 5 or 7, once at 6, 8 or 11, or never
- Team timeouts with a countdown, and a break timer
- Records the match as a volleyball activity: heart rate, calories, duration and the score of every set, synced to Garmin Connect
- Optional BeachRef scoreboard: connects over Bluetooth with no phone needed; points scored by voice or on the board appear on the watch at once

CONTROLS
- DOWN: +1 point for your team
- UP: +1 point for the opponent
- BACK: undo the last point (asks first; START confirms)
- START: new match once the match is over
- Hold UP: menu (timeouts, break timer, new match, match settings, setup, save or discard and exit)

PERMISSIONS
- Fit / FitContributor: records the match as an activity with the score
- Bluetooth Low Energy: connects straight to a BeachRef scoreboard nearby
- Communications: optional connection to a scoreboard through the phone (HTTPS)
- Positioning: GPS track in the activity, only when the GPS setting is on

**What's new (1.6.2):** safer "Discard & exit" (if the watch refuses the discard, the activity is saved instead of being left recording in the background) and a clean app exit. **1.6.1:** BACK in a submenu goes back to the menu, not to the score. **1.6.0:** START starts a new match after the match ends; BACK then START undoes; a shorter menu that shows only what applies now, with a Setup submenu (mode, board, my team, tournament player #, GPS, log); switch sides once when a team reaches 6, 8 or 11.

**What's new (1.4.0):** Enduro 3 support.

**What's new (1.3.0):** Bluetooth straight to the scoreboard, no phone needed: menu Mode → Bluetooth, Find board lists the boards nearby, pair once and the watch reconnects by itself; points scored by voice or on the board show at once. Status line shows SEARCHING / BT LOST while out of range; actions are sent when it is back.

**What's new (1.2.0):** fixes a crash in watch only mode after about 25 points (out of memory); asks who serves first after "New match" and before each set; Diagnostics screen (memory, last error) and an optional debug log; Venu 4 / X1 support (tap left / right to score); Instinct 3 and fēnix 6 / 7 support; break timer (menu, BREAK m:ss, buzz at the end).

**Privacy policy URL:**
https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard/blob/main/watch/garmin/store/PRIVACY.md

**Permissions:** Communications (sends scores to the scoreboard you configure); BluetoothLowEnergy (talks straight to a BeachRef board nearby);
Fit and FitContributor (records the activity with the score); Positioning (GPS track in the activity, only when the GPS setting is on).
