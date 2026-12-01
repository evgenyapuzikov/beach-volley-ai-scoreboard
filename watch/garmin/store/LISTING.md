# Connect IQ Store listing (copy into the developer dashboard)

Files next to this one: `icon_512.png`, `screenshot_main.png`,
`screenshot_matchpoint.png`, `screenshot_timeout.png`,
`screenshot_newmatch.png`. Package: `../bin/beachref.iq` (built with
`monkeyc -e`, see `../README.md`; not in git).

**App name:** BeachRef

**App type:** Watch App · **Category:** Sports (or the closest category the form offers)

**Supported devices:** Instinct 2 / Solar / Dual Power / dēzl Edition

**Short description:**
Score a BeachRef beach volleyball scoreboard from your wrist.

**Description:**
BeachRef turns your watch into the remote control for a BeachRef beach
volleyball scoreboard: score points without touching the board, see who
serves, and keep playing.

- One button per team: DOWN for your team, UP for the other team.
- The score, sets, serving team and the serving player's number, straight
  from the scoreboard, so the watch never disagrees with the board.
- Set point, match point, side switches and the timeout countdown.
- Undo (BACK), team timeouts and a new match from the menu (hold UP).
- Works with points scored by voice or on the board: the watch syncs every
  few seconds.
- Optional vibration on each confirmed point (off by default, saves battery)
  and an error tone when something goes wrong.

Requires a BeachRef scoreboard reachable over HTTPS and the Garmin Connect
app on your phone. Set the scoreboard address, its token and your team in the
app settings (Connect IQ app → BeachRef → Settings).

**What's new (first version):** first release for Instinct 2.

**Privacy policy URL:**
https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard/blob/main/watch/garmin/store/PRIVACY.md

**Permissions:** Communications (sends scores to the scoreboard you configure).
