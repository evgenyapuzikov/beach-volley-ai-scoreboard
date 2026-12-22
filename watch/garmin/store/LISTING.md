# Connect IQ Store listing (copy into the developer dashboard)

Files next to this one: `icon_512.png`, screenshots (454×454, one per
model, from the simulator) `screenshot_instinct3_amoled.png` (match point),
`screenshot_enduro3.png` (second set), `screenshot_venu4.png` (timeout), hero image `hero_1440x720.png` (1440×720, made
by a Pillow script from the icon and a screenshot). Package: `../bin/beachref.iq` (built with
`monkeyc -e`, see `../README.md`; not in git).

**App name:** BeachRef

**App type:** Watch App · **Category:** Sports (or the closest category the form offers)

**Supported devices:** Instinct 2 / Solar / Dual Power / dēzl Edition; Instinct 2X; Instinct 3 (Solar 45 mm, AMOLED 45 / 50 mm); fēnix 6 / 6S / 6 Pro / 6S Pro / 6X Pro; fēnix 7 / 7S / 7X / Pro; fēnix 8 (43 / 47 mm AMOLED, Solar 47 / 51 mm); fēnix E; epix (Gen 2), epix Pro (42 / 47 / 51 mm); Enduro 3; Forerunner 165 / 165 Music, 255 / 255 Music / 255S / 255S Music, 265 / 265S, 745, 945 / 945 LTE, 955, 965; Venu 3 / 3S, Venu 4 (41 / 45 mm), Venu X1, vívoactive 5 / 6: tap or buttons to score (the store reads the list from the .iq)

**Short description:**
Beach volleyball scoring from your wrist: with a BeachRef scoreboard or on its own, recorded with heart rate.

**Description:**
Track beach volleyball scores, sets, serving team and server, side switches and timeouts on your Garmin watch: on its own on any court, or connected live over Bluetooth to an open-source BeachRef LED scoreboard.

KEY FEATURES
- One button per team: DOWN for your team, UP for the opponent (Venu, vívoactive: tap your team's half of the screen, or score with the two buttons)
- Big scores in the team colours (blue / red, as on the BeachRef scoreboard) on colour screens
- Tracks points, sets, the serving team and the serving player
- Alerts (vibration and tone) for set point, match point, side switches, sets won and the match end
- A change of serve (side-out) is highlighted on the screen for a few seconds; optional vibration
- Side switches every 7 / 5 points, every 5 or 7, once at 6, 8 or 11, or never
- Team timeouts with a countdown, and a break timer
- Into the sea: a screen for a swim between games: watch temperature to 0.1 with a 30-minute curve and a settled sign, heart rate, time in the water; the activity records the swim as a lap, and the watch buzzes you back when your game is next
- Records the match as a volleyball activity: heart rate, calories, duration and the score of every set, synced to Garmin Connect
- English, German, French, Spanish, Italian, Portuguese, Greek, Russian or Ukrainian (follows the watch's language)
- Optional BeachRef scoreboard: connects over Bluetooth with no phone needed; points scored by voice or on the board appear on the watch at once

CONTROLS
- DOWN: +1 point for your team
- UP: +1 point for the opponent
- BACK: undo the last point (asks first; START confirms)
- START: new match once the match is over
- Hold UP: menu (timeouts, break timer, new match, into the sea, match settings, setup, save or discard and exit)
- Venu, vívoactive: tap your team's half of the screen (long-press it for the menu), or switch to Buttons (menu: Setup, then Controls): START +1 your team, BACK +1 opponent, hold BACK for the menu, hold START to undo

PERMISSIONS
- Fit / FitContributor: records the match as an activity with the score
- Bluetooth Low Energy: connects straight to a BeachRef scoreboard nearby
- Communications: optional connection to a scoreboard through the phone (HTTPS)
- Positioning: GPS track in the activity, only when the GPS setting is on
- Sensor / SensorHistory: the watch temperature on the Into the sea screen

**What's new (1.10.6):** Bluetooth scoreboard: START pairs again after the board forgot the watch (say "pair watch", then START), and points waiting for one board are never sent to another; the end-of-break buzz no longer goes missing; a new match after a finished one gets its own lap; changing a phone setting while searching for boards no longer leaves SEARCHING on the screen. **1.10.5:** fixes Bluetooth connecting to the board on watches that take longer to set up the link (Instinct 2), broken in 1.10.4. **1.10.4:** Bluetooth scoreboard: a connection that stalls while setting up tries again by itself, fewer Bluetooth reads (saves battery), taps during a read are no longer counted as answered too early, and the watch connects only to your board; Into the sea also calls you back when your game already started while you swam; Watch only mode: changing points to win no longer stretches a deciding third set (stays at 15), and side switches can be changed mid-match. **1.10.3:** Bluetooth scoreboard: connects reliably to the board (Instinct 2 and similar watches no longer time out while the board's services are discovered) and reconnects by itself, without a second attempt, when you come back in range; points tapped meanwhile are sent then. With board firmware from December 2026 a tap reaches the board in under a second. **1.10.2:** fixes: Into the sea no longer closes the app on vívoactive 5 / 6 (no temperature sensor: shows --.-), the call back now works over Bluetooth, STABLE waits for 3 minutes without change, the swim's lap has no set score and no empty lap follows it, no match alerts while swimming; a settings change at 0-0 no longer restarts the match or a break timer; team names in the watch's language in watch only mode. **1.10.1:** uses less memory when scoring on the watch alone (more room for long matches); no visible changes. A watch-only match left unfinished before the update starts again at 0-0. **1.10.0:** Into the sea (menu): watch temperature to 0.1 with a 30-minute curve and STABLE / SETTLING, heart rate and time in the water; the swim is a lap of its own in the activity; the watch buzzes 3 times when your game is next, starts, or the break is over. BACK returns to the score, every other button and the screen do nothing. **1.9.1:** Italian, Portuguese (Brazil terms) and Ukrainian. **1.9.0:** German, French, Spanish and Greek: the watch, its phone settings and the activity's data labels follow the watch's language (English, German, French, Spanish, Greek or Russian); the Language item in Setup and the "Watch language" phone setting are gone. **1.8.1:** uses less memory (more room on the Instinct 2 for long matches and menus); no visible changes. **1.8.0:** Russian: the watch shows its texts in Russian when the watch is set to Russian, or by choice (Setup, then Language: Auto / English / Русский; also in the phone settings); the phone settings and the activity's data labels are in Russian too on a Russian phone or watch. Menu titles on the Instinct models no longer break inside a word. **1.7.6:** in Bluetooth scoreboard mode the watch starts searching for the board about a second after the app opens instead of during launch, like the activity and GPS since 1.7.5. **1.7.5:** changing Points to win in Watch only mode now applies mid-match when the current set is not already decided; the activity recording and GPS start about a second after the app opens instead of during launch (avoids a watch restart seen on an Instinct 2). **1.7.4:** staged async activity save/discard teardown (shows SAVING.../DISCARDING... and waits for the watch timer state to turn OFF before exiting, preventing orphaned background recordings on Enduro 3 / fēnix 8) plus timer-state debug logging. **1.7.3:** stops rapid retry loops on a wrong token or offline board; keeps queued points if the board forgets the watch over Bluetooth; steadier Bluetooth handshake and reconnect handling (no stuck queue or SEARCHING state); standard 7 / 5 side-switch setting stays standard in deciding sets; activity set laps keep the finished set's score even when polling skips past the set end. **1.7.2:** a change of serve (side-out) is highlighted for 4 seconds (inverted serve indicator), with an optional vibration (phone setting, off by default); fixes: no false alerts or stale score when switching from watch only to a scoreboard, no late "Next set: serve" after an undo, a watch the board refuses frees its Bluetooth slot (START retries). **1.7.1:** Venu 3 / 3S and vívoactive 5 / 6 support; Bluetooth mode keeps the score when a phone setting changes and recovers by itself from a failed connection; "Next set: serve" no longer opens on top of a menu; Setup shows "Find board" as soon as Bluetooth is chosen; holding BACK always opens the menu in Buttons mode; 25 points in the phone settings. **1.7.0:** more watches (Forerunner 165 / 255 / 265 / 745 / 945 / 955 / 965, fēnix 8, fēnix E, epix Gen 2 / Pro, Instinct 2X); scores in the scoreboard's team colours on colour screens; a fresh install starts in watch only mode (a scoreboard is optional: Setup, then Mode); Venu 4 / X1 can score with the buttons instead of taps (Setup, then Controls: Buttons): START for your team, BACK for the opponent, hold BACK for the menu, hold START to undo; the touchscreen is then only for menus. Also: a steadier Bluetooth link (no lost connection when points come fast in a tournament), Bluetooth searches in bursts to save battery, the serve chosen for a new match no longer delays match settings changed at 0-0, the phone's GPS setting applies at once, question screens centred on round watches. **1.6.2:** safer "Discard & exit" (if the watch refuses the discard, the activity is saved instead of being left recording in the background) and a clean app exit. **1.6.1:** BACK in a submenu goes back to the menu, not to the score. **1.6.0:** START starts a new match after the match ends; BACK then START undoes; a shorter menu that shows only what applies now, with a Setup submenu (mode, board, my team, tournament player #, GPS, log); switch sides once when a team reaches 6, 8 or 11.

**What's new (1.4.0):** Enduro 3 support.

**What's new (1.3.0):** Bluetooth straight to the scoreboard, no phone needed: menu Mode → Bluetooth, Find board lists the boards nearby, pair once and the watch reconnects by itself; points scored by voice or on the board show at once. Status line shows SEARCHING / BT LOST while out of range; actions are sent when it is back.

**What's new (1.2.0):** fixes a crash in watch only mode after about 25 points (out of memory); asks who serves first after "New match" and before each set; Diagnostics screen (memory, last error) and an optional debug log; Venu 4 / X1 support (tap left / right to score); Instinct 3 and fēnix 6 / 7 support; break timer (menu, BREAK m:ss, buzz at the end).

**Privacy policy URL:**
https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard/blob/main/watch/garmin/store/PRIVACY.md

**Permissions:** Communications (sends scores to the scoreboard you configure); BluetoothLowEnergy (talks straight to a BeachRef board nearby);
Fit and FitContributor (records the activity with the score); Positioning (GPS track in the activity, only when the GPS setting is on); Sensor and SensorHistory (the watch temperature on the Into the sea screen).
