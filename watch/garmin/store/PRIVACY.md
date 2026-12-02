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

**Activity recording.** If "Record activity" is on, the match is saved as an
activity on your watch (heart rate, calories, time and the score), like any
Garmin workout, and syncs to your own Garmin Connect account. The app's
developer does not receive it. The app sends no heart-rate or other sensor
data to the scoreboard.

**Location only in your activity, no advertising.** GPS is off by default. If
you turn on the "GPS" setting, the recorded activity also gets a GPS track,
saved on your watch and synced only to your own Garmin Connect account like
any workout; the location is never sent to the scoreboard or the developer.
The app contains no ads or tracking.

Questions: open an issue at
https://github.com/evgenyapuzikov/beach-volley-ai-scoreboard/issues
