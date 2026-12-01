# BeachRef watch app: privacy

BeachRef scores a BeachRef scoreboard from your Garmin watch.

**What the app sends.** When you score a point, undo, call a timeout or start
a new match, and every few seconds to stay in sync, the app sends a small
message to the **scoreboard address you enter in the app's settings**: the
action (for example "point for team A"), a sequence number, a random watch
identifier created by the app, and the token you entered. The scoreboard
replies with the current score.

**Where it goes.** Only to that scoreboard address, which belongs to you or to
whoever runs that scoreboard. The app's developer does not receive, collect or
store any of this data, and the app sends nothing to Garmin or anyone else.
Data you submit through the app is submitted to the scoreboard you configured,
not to Garmin.

**On the watch.** The app stores its settings, the last score it received and
its sequence number on the watch, to show the score and avoid counting a
point twice. Uninstalling the app removes them.

**No location, no health data, no advertising.** The app does not use GPS,
heart rate or other sensor data, and contains no ads or tracking.

Questions: open an issue at
https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard/issues
