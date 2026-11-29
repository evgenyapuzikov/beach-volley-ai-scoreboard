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
| `new match` / `start a new match` | Start again with the same teams and settings. Asks for CONFIRM first. | Say confirm to start a new match. |
| `confirm` | Confirm the command that asked for it (within 8 s). | New match. zero all |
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

- 11 commands, 19 phrases (MultiNet on the ESP32-S3 allows 200).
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
