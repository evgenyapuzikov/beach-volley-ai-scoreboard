# Watch app memory

The tightest model is the **Instinct 2: about 91 KB** for the app's code, data
and heap together. This file records what was measured, what 1.8.1 changed,
and what is left if a future feature needs more room.

## How to measure

- **Static memory** (code + data + class table + exceptions, held for as long
  as the app runs): `tools/memsize.py` on a **release** build (`-r`), no
  simulator needed. See README, "Build and run".
- **Runtime** (heap included): the simulator's status bar, or the watch's
  Setup → Diagnostics (`MEM used/total peak`).
- **Debug builds are bigger.** Simulator and sideload builds without `-r`
  carry about 5.6 KB of debug data and 1.1 KB of extra code. The store
  package (`-e`) strips the data, and `-r` also strips the code. Numbers read
  in the simulator are therefore about 6–7 KB above what a watch runs.
- `-O 3z` / `-O 2z` / `-O 3p` give the same size as the default (measured):
  the compiler already optimizes. Only `-O 0` is bigger.

## Measurements (Instinct 2)

| Build | Code | Data | Static total |
|---|---|---|---|
| 1.8.0 store package (`-e`, no `-r`) | 50,582 B | 9,894 B | 63,154 B |
| 1.8.0 release (`-r`) | 49,483 B | 9,894 B | 62,055 B |
| 1.8.1 release (`-r`) | 47,046 B | 8,931 B | 58,655 B |
| 1.9.0 release (`-r`): no Language setting, German / French / Spanish / Greek | 46,639 B | 8,818 B | 58,135 B |
| **1.10.0 release (`-r`)**: Into the sea screen (Sea.mc, call back, sea lap) | **50,512 B** | **9,256 B** | **62,446 B** |

Static totals include the class table (2,442 B, unchanged by merging
classes) and exceptions (236 B). Other models, release builds: fēnix 6
62,055 → 59,770 B, Venu 4 52,368 → 50,487 B.

Runtime, same simulator harness (debug build, Russian, every screen and
menu): Instinct 2 peak **88 KB (1.8.0) → 85 KB (1.8.1)**, so roughly 79 KB on a
watch running the store package.

**1.10.0** adds about 4.3 KB of static memory for Into the sea (the screen
about 3 KB, the call back, lap and shared drawing helpers the rest), back to
the size of 1.8.0's store package, which ran without problems. Release-build
harness (every screen, the sea screen with a full 30-minute curve): Instinct 2
peak **81 KB of 91 KB**. `tools/memsize.py`'s budget went from 60,000 to
63,000 B with it. Other models, release builds: fēnix 6 63,401 B, Venu 4
53,321 B. The first item under "More, if needed" (compact LocalBoard) wins
back the most if a later feature needs room.

### Match data (watch-only scoring)

The watch keeps **one match**: a new match replaces it, and a finished match
goes to Garmin Connect as an activity, so memory does not grow from match to
match. Within a match only the undo list grows, and `LocalBoard.MAX_EVENTS`
caps it at 400 steps (older steps are folded into the base). With a board the
watch keeps no history, only the ~0.9 KB screen snapshot.

Measured in 1.8.1 with a scratch unit test on the Instinct 2 simulator
(`System.getSystemStats().usedMemory` around `new LocalBoard` and 0..800
alternating points; test mode gives the app 8 MB, so only the per-object
costs are used here):

| Item | 1.8.1 | Compact LocalBoard (below) |
|---|---|---|
| State dictionary (29 keys); three copies held: `state`, `_base`, screen snapshot | ~870 B each, ~2.6 KB | 29-slot array 168 B, ~0.5 KB |
| One undo step (point or timeout) | ~5 B (Number in an Array) | ~1 B (400-slot ByteArray: 424 B vs 2,024 B) |
| Undo list at the 400-step cap | ~2.4 KB | ~0.4 KB |
| Extra while undoing (copy of base + list, replay) | ~4.5 KB | ~1 KB |
| **Worst case** | **~10 KB** | **~2 KB** |

- Memory stays flat after 400 steps (measured up to 800), so an endless
  deuce cannot run the watch out of memory.
- A best-of-3 match to 21/21/15 has about 90–110 rallies, a long one with
  deuces 130–150: any real match is undoable back to 0-0.
- With ~12 KB free above the store build's ~79 KB peak, the heap alone would
  allow roughly 1,000 undo steps now, or 5,000+ after the compaction; the
  400 cap, not memory, is the limit.
- The saved copy (`local`, `localBase`, `localEv` in Storage, ≤ ~2 KB) does
  not count against the app's memory.

## Done in 1.8.1 (no visible changes)

1. **Store package built with `-r`** (README): 1.1 KB less code on every model.
2. **Dead code removed:** `BoardClient.watchOnly()` / `setUseBoard()`,
   `Recorder.discard()` (replaced by `closeAsync`), `BleLink.isReady()`.
3. **Debug-log text built only when the log is on**, on the two calls that
   run on every action (`BoardClient`). The other `Diag.log` calls are rare;
   `Diag.error` always runs (it feeds Diagnostics).
4. **No temporary tables per call:** `BleFrames.opFor` (every Bluetooth
   action) uses a constant list; `BoardClient.currentSetting` uses `switch`.
   The score screen's status line no longer builds an array every second.
5. **13 classes merged into 2:** `QuestionView` / `QuestionDelegate` (undo,
   discard, closing, search) and `ChoiceDelegate` (new match, break timer,
   first serve, tournament player, boards found, match settings, one setting).
6. **Setup is updated in place** (`fillSetup`): a Mode or Language change
   rewrites the open menu instead of building a second Setup menu beside it.
7. **Code for one kind of watch only** (`monkey.jungle`, `excludeAnnotations`):
   the Instinct 2 / 2X / 3 Solar leave out touch input and the round layout
   (`(:round)`, `(:touch)`); other models leave out the drawn menu titles
   (`(:subscreen)`).
8. **Budget check:** `tools/memsize.py` fails above 60,000 B (63,000 B since 1.10.0; Instinct 2
   release build).

## More, if needed

Roughly in order of value for the risk. Sizes are estimates until measured.

| Option | Saves (est.) | Risk / cost |
|---|---|---|
| **Compact LocalBoard state** (watch-only mode): numeric fields instead of a ~29-key dictionary, `_base` as a short array, `snapshot()` with only the displayed keys, undo events in a ByteArray (or packed 4 per Number) instead of one Number per array slot | ~8 KB at the worst moment (undo late in a long match: ~10 → ~2 KB, measured costs above); ~1.5 KB static | Rules code; saved matches (`localBase`, `localEv` in Storage) need a migration; covered by the 16 unit tests, add more for the migration |
| **Undo without a full replay copy:** `undo()` copies `_base` and slices `_events`; pop in place and rebuild from a reused buffer | ~1–2 KB peak on undo in a long match | Same code as above, do together |
| **Drop unused keys from the BLE state** (`left`, `ta`, `tb` in `BleFrames.decodeState`) and the duplicate `BleLink._lastS` | ~0.3 KB per state update, transient | `BleFramesTest` checks those keys; adjust the test |
| **Cache settings read every second** (`myTeam()` reads two properties per redraw) | GC churn only | Must refresh on every change path (Setup, phone settings, tournament player) |
| **More Instinct-only exclusions:** `drawCircle` / `drawHeader` / `MenuTitle` are Instinct-only, the colour helpers never colour there | ~0.5–1 KB on the other models | Low; same pattern as 1.8.1 |
| **Shorter or fewer log messages** (`Recorder` close sequence, `timerStateText`) | ~0.5–1 KB static | Less detail in field reports; the close logs found the Enduro 3 bug |
| **Smaller translation cache** (`Tr.CACHE_MAX` 24 → 12) | ~0.5–1 KB heap in a translated language | More lookups when browsing menus |

Done in 1.9.0: the watch follows only its own language (no Language
setting: 520 B static on the Instinct 2, after the new fallback that drops the team from a set or match point line when it does not fit); each language is a resource folder,
so another one costs no memory, only download size.

Not recommended (they lose features): a build without Bluetooth for the
smallest watches (about 10 KB), or compacting the `tr.xml` files (their texts
are loaded one part at a time and never stay in memory whole).
