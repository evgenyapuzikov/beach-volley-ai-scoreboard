# Local voice commands

<!-- Generated from prompts/commands.json by simulator/voice/commands_doc.py.
     Do not edit by hand: change commands.json and run the script (ctest checks it). -->

Short phrases the board understands **on its own**, without the LLM and without
internet: fast (well under a second), free, and working when the phone signal drops.
Say the wake word, then the phrase. Anything else (starting a match with names,
questions, banter) goes to the LLM when online.

| Say | What it does | The board replies (example) |
|---|---|---|
| `point left` / `left point` | Point for the team on the left side of the board. | twelve ten |
| `point right` / `right point` | Point for the team on the right side of the board. | eleven all |
| `ace left` | Point for the left team, recorded as an ace. | Ace! thirteen ten |
| `ace right` | Point for the right team, recorded as an ace. | Ace! twelve eleven |
| `undo` / `undo last point` / `take it back` | Take back the last point (score, server and sides restored). | Undone. twelve ten |
| `switch sides` / `swap sides` | Swap the teams' sides on the board without changing the score. | Sides switched. |
| `score` / `what is the score` | Say the score, serving team first. | twenty eighteen, Match point. |
| `temperature` / `how hot is it` | Show the box temperature and humidity on the board for 8 s and say them (inside the box: hotter than the air). | Inside the box, forty one degrees, thirty percent humidity. |
| `who serves` / `who is serving` | Say which side serves and, with 2+ players, which player. | Left serves. player two |
| `set score` / `how many sets` | Say the sets won, left side first. | Sets: left one right zero |
| `match time` / `how long` | Say how long the match has been running. | twenty four minutes. |
| `repeat` / `repeat that` | Say the last reply again (the score if there is none). | twelve ten |
| `time out left` / `left time out` | Team timeout for the left team: 30 s countdown on the board, whistle at the end. One per team per set. | Timeout left thirty seconds. |
| `time out right` / `right time out` | Team timeout for the right team (as above). | Timeout right thirty seconds. |
| `time out` | A 30 s countdown that is not counted for a team. | Timeout thirty seconds. |
| `end time out` / `time in` / `play on` | End the countdown early (the timeout still counts). A new point ends it too. | Play on. |
| `timer thirty seconds` | Break timer: the board counts down m:ss full screen and whistles at the end. A new point or STOP TIMER ends it. | Break, thirty seconds. |
| `timer ninety seconds` | Break timer, 1:30 (as above). | Break, one minute. thirty seconds. |
| `timer one minute` / `one minute break` | Break timer, 1:00 (as above). | Break, one minute. |
| `timer two minutes` / `two minutes break` | Break timer, 2:00 (as above). | Break, two minutes. |
| `timer three minutes` / `three minutes break` | Break timer, 3:00 (as above). | Break, three minutes. |
| `timer four minutes` / `four minutes break` | Break timer, 4:00 (as above). | Break, four minutes. |
| `timer five minutes` / `five minutes break` | Break timer, 5:00 (as above). | Break, five minutes. |
| `timer six minutes` / `six minutes break` | Break timer, 6:00 (as above). | Break, six minutes. |
| `timer seven minutes` / `seven minutes break` | Break timer, 7:00 (as above). | Break, seven minutes. |
| `timer eight minutes` / `eight minutes break` | Break timer, 8:00 (as above). | Break, eight minutes. |
| `timer nine minutes` / `nine minutes break` | Break timer, 9:00 (as above). | Break, nine minutes. |
| `timer ten minutes` / `ten minutes break` | Break timer, 10:00 (as above). | Break, ten minutes. |
| `stop timer` / `cancel timer` | Stop the break timer early, without the whistle. | Timer stopped. |
| `how much time` / `how much time left` | Say how much of the break is left. | Break, two minutes. thirty seconds. |
| `play to twenty one` / `game to twenty one` | Sets to 21 points. Works mid-set unless the set would already be over. | Playing to twenty one |
| `play to fifteen` / `game to fifteen` | Sets to 15 points (as above). | Playing to fifteen |
| `play to eleven` / `game to eleven` | Sets to 11 points (as above). | Playing to eleven |
| `switch every five` / `change every five` | Switch sides every 5 points of the set total (next at the next multiple of 5). | Switching sides every five points. |
| `switch every seven` / `change every seven` | Switch sides every 7 points (as above). | Switching sides every seven points. |
| `no side switches` / `no switching` | No side switches for the rest of the match. | No side switches. |
| `switch at six` / `change at six` | Switch sides once per set, on the point that first brings a team to 6 (instead of every N points). | Switching sides once, when a team reaches six |
| `switch at eight` / `change at eight` | Switch sides once per set, when a team first reaches 8 (as above). | Switching sides once, when a team reaches eight |
| `switch at eleven` / `change at eleven` | Switch sides once per set, when a team first reaches 11 (as above). | Switching sides once, when a team reaches eleven |
| `best of three` | Best of three sets (until the first set is finished). | Best of three |
| `one set` / `single set` | A single set (until the first set is finished). | One set. |
| `two on two` | Two players per team: the board numbers the servers (before the first point). | two on two |
| `three on three` | Three players per team (as above). | three on three |
| `four on four` | Four players per team (as above). | four on four |
| `left serves` / `left serves first` | The left team serves first (before the first point of a set). | Left serves. |
| `right serves` / `right serves first` | The right team serves first (as above). | right serves. |
| `next game` / `start next game` | Tournament: start the next game shown on the board and say the pairing with player numbers (docs/tournament.md). | game two, player five with player two on the left, player one with player three on the right. player five serves. player four sits out. |
| `standings` / `who is leading` | Tournament: say who leads (wins, then point difference); after the last game every place. | player three leads with four wins. |
| `who sits out` | Tournament: say who sits out the next (or current) game. | player four sits out. |
| `what game` / `which game` | Tournament: say the game number and, before it starts, the pairing. | game seven of fifteen |
| `pair watch` / `pair a watch` / `connect watch` | Open Bluetooth pairing for 2 minutes: the panel shows PAIR and the board code; on the watch choose Find board. A point closes it. | Pairing is open for two minutes. On your watch, choose Find board. |
| `show address` / `what is the address` | Show the board's IP address and beachref.local on the panel, to open the admin page. | The address is on the board. |
| `brighter` / `brightness up` / `more light` | Panel 15 points brighter (max 100 %). Changes the day or sunset brightness setting in use. | Brightness eighty five percent. |
| `dimmer` / `darker` / `brightness down` / `less light` | Panel 15 points dimmer (min 5 %), as above. | Brightness seventy percent. |
| `quiet` / `be quiet` | Commentary level Silent: the referee speaks only at key moments. | Quiet mode. |
| `talk more` | Commentary level Helpful: score after every point. | I will talk more. |
| `trash talk` | Commentary level Trash-Talk: more jokes and playful roasts. | Trash talk on. |
| `new match` / `start a new match` | Start again with the same teams and settings. Asks for CONFIRM first. | Say confirm to start a new match. |
| `confirm` | Confirm the command that asked for it (within 8 s). | New match. zero all. Who serves first? Say left serves, or right serves. |
| `cancel` | Drop a command that is waiting for CONFIRM. | Cancelled. |

## Rules

- **Left and right** are the sides of the board *now*, after any side swap
  (automatic or manual). The board shows which team is where.
- **Scores are called serving team first**, as a referee does: "twelve ten" means
  the serving team has 12; "eleven all" for a tie. Then set point / match point,
  switch sides, technical timeout when they apply.
- **Confirmation:** commands marked "Asks for CONFIRM" only run if `confirm` follows
  within 8 s. `cancel`, or any other command, drops them.
- **Unsure recognition** (confidence below 0.7) never acts:
  the board says "Say again?", or hands the request to the LLM when online.
- **Spoken replies** offline are pre-recorded clips (prompts/clips.json): ESP-SR has
  no English text-to-speech. Names are not spoken offline; the panel shows everything.

## Limits and where it runs

- 60 commands, 112 phrases (MultiNet on the ESP32-S3 allows 200).
- Phrases are upper-case letters and single spaces in `commands.json` (MultiNet accepts
  no digits or symbols); they are shown lower-case here.
- **Board (Phase 4C):** ESP-SR wake word + MultiNet. The wake word "Hey Ref" needs
  Espressif's customization service or a MultiNet-based wake phrase; built-in "Hi ESP"
  or a button work meanwhile.
- **Desktop harness:** `python simulator/voice/harness.py --local` (Vosk restricted to
  these phrases; laptop mic) or `--hybrid` (local first, Gemini for the rest).

## Changing the list

1. Edit `prompts/commands.json` (id, phrases, tool + args from `prompts/tools.json`,
   `description`, example `reply`).
2. Run `python3 simulator/voice/commands_doc.py` to regenerate this page.
3. Run the tests: `tests/voice_core` checks the phrases against MultiNet's rules and
   that every spoken clip exists.
