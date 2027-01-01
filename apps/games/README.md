# Games (Mos ABI 2, v0.5.4) — Solitaire, Minesweeper, Chess puzzles, Sudoku + Classic Arcade

Calm, finite, offline games. One package with a small menu rather than separate
manifests: every game draws itself on a single 1-bit canvas and shares the
touch router, storage helpers and refresh policy, so Games appears once in the
home grid.

- **Solitaire (Klondike)** — deterministic shuffled 52-card deal, 7 tableau
  piles (1..7), stock/waste draw one, four suit foundations, red/black
  alternating descending runs. Tap stock to draw; when the stock is empty it
  recycles the waste and repeats the same order. Tap a face-up card/run, then a
  destination tableau column or its foundation (Ace to King, one card at a
  time). Foundation cards can move back to the tableau. Exposed face-down
  cards flip automatically; empty tableau columns accept kings only. Unlimited
  recycles, no hint/undo/auto-finish; winning when all four foundations reach
  King increments a persisted win count.
- **Minesweeper** — 9×9 grid, 10 mines. The field is placed on the first reveal
  and never on that cell or any of its eight neighbours, so the first tap is
  safe and opens a zero area. `Flag: on/off` toggles flag mode (up to 10 flags,
  counter shows mines minus flags); in open mode tapping a mine loses and
  tapping the last safe cell wins. Win/loss totals persist.
- **Chess puzzles** — 200 bundled mate-in-1/2 positions from the Lichess open
  puzzle database (CC0). Tap a piece, tap a square. The app validates the move
  with full legal move generation for the side to move, compares it with the
  one scripted solution move, and plays the opponent's scripted reply. Hint,
  Retry, Reveal, Flip, Next; progress (index, solved bitmap, best rating) is
  saved.
- **Sudoku** — generated on the device, unique solution guaranteed. Easy ~38,
  Medium ~30, Hard ~26 clues. Tap cell, tap digit; row/column/box highlight,
  conflict marking, explicit Check, confirmed Solve, Undo, save/resume.
- **Snake** — clean-room 20×20 game; walls/self collisions, food growth
  and score, persisted best score. The snake moves by itself once started;
  D-pad, swipe or arrow keys turn it; a board tap pauses.
- **Classic Arcade section** — the three clean-room arcade titles
  live behind the `Classic Arcade` menu row, with their Menu buttons returning
  to that section and `Back` returning to the Games menu:
  - **Pong** — 16×10 court, first to 5; the ball moves by itself;
    `Up`/`Down`/swipe move the paddle; `Start`/`Pause`/`Resume` (or a board
    tap) control the clock.
  - **Dot Chase** — 15×17 maze; 132 dots, 4 power pellets, 4 ghosts, 3 lives,
    levels; best score persists. A swipe sets the direction and the player
    keeps running, turning at the next opening; ghosts keep moving.
  - **Star Swarm** — 15×17 fixed shooter; formation sway/dive, waves, 3 lives;
    the swarm moves by itself, `Left`/`Right`/`Fire` act at once, a board tap
    pauses; best score persists.

English UI; no timers by default (elapsed is shown only if the menu's "Show
elapsed time" row is on, persisted as `games.show_timer`), no leaderboards, no
feed. The only periodic redraws are the arcade game clock while a game is
running; it stops when the game ends or is paused.

## Layouts

- **Portrait** targets the 684×1216 panel (684×1172 drawable below the 44 px
  shell bar). Existing portrait geometry is retained; the main menu now has six
  rows: Solitaire, Minesweeper, Chess puzzles, Sudoku, Snake, Classic Arcade.
- **Landscape** targets 800×524 (800×480 drawable). Every screen reflows:
  two-column three-row menu; board on the left and controls/status on the right
  for Chess, Sudoku, Snake, Minesweeper, Pong, Dot Chase, Star Swarm and
  Solitaire; Classic Arcade and Sudoku chooser use compact stacked rows.
  `DrawHeader` switches to a compact 64 px header below 700 px height. Layouts
  fit both 800×480 and 800×524 test heights; touch targets stay >= 40–60 px.

## The game clock (Snake, Pong, Dot Chase, Star Swarm)

The arcade games move by themselves. One background task (`ClockFn`, spawned
when `MOS_CAP_TASKS` is present) polls every 40 ms and steps the visible game
once per beat: Snake 520 ms, Pong 420 ms, Dot Chase 520 ms, Star Swarm 560 ms
(`*_BEAT_MS` in `app.c`). A 14-phase DU partial takes about 200 ms of panel
time, so each beat is one partial frame with room left for input. A Snake partial
frame redraws the whole scene (frame, food, snake, score, hint and controls) over
the previous frame without clearing the canvas, erasing only cells that became
empty last frame, so it never blanks the page. A new game
waits for its first input; a board tap (or Enter) pauses and resumes; standby
pauses. Steering only changes direction (Snake queues one turn per beat and
refuses a reverse into the neck); Pong paddle moves and Star Swarm moves/shots
land at once.

Locking: the shell takes its display lock in every canvas call, so drawing from
the task is safe, but game state must not be stepped by the clock while a touch
handler runs. Both run under one app mutex. The UI task holds the display lock
when it delivers events, so it only *tries* the app mutex; if the clock is
mid-frame the event is queued and the clock replays it within one poll. This
avoids a lock-order deadlock without a shell-owned UI timer in the ABI.

Without `MOS_CAP_TASKS` (or if the spawn fails) the games fall back to one
step per input, as in 0.4.0.

## Classic arcade games (Pong, Dot Chase, Star Swarm)

No third-party clones were imported: existing open-source Snake/Pong/Pac-Man/
Galaga clones are mostly JavaScript, Python or SDL code with varied licences
and Namco/Atari trademarks and artwork attached, none of which fits this C ABI
or 1-bit canvas. The games here are clean-room mechanics written in C against
`mos_api.h` (names/art are original; "Snake"/"Pong" are generic names, Dot
Chase and Star Swarm are original titles). Solitaire and Minesweeper are also
clean-room implementations with no bundled external code or images.

E-ink suitability, in order, and what shipped here:

1. **Turn/step games** (Solitaire, Minesweeper, Chess, Sudoku) — a
   deliberate refresh per input, the natural fit.
2. **Slow clocked arcade** (Snake, Pong, Dot Chase, Star Swarm) — the game
   clock above, about two beats a second, one partial frame per beat.
3. **Real-time arcade** (Pac-Man, Galaga at full speed) — not possible on this
   panel; the slowed Dot Chase/Star Swarm are the compromise.
4. **Large third-party games** — separate packages, not part of this one.

## Puzzle data: source and licence

The chess set is a 200-row subset of the **Lichess open puzzle database**:

- Publisher: Lichess (https://lichess.org), export page
  https://database.lichess.org/#puzzles
- Licence: **CC0 1.0 Universal** (public-domain dedication). The export page
  says: *"Database exports are released under the Creative Commons CC0 license.
  Use them for research, commercial purpose, publication, anything you like.
  You can download, modify and redistribute them, without asking for
  permission."* The full notice is in `data/LICENSE-CC0.txt`.
- Snapshot used: the file dated **2026-12-02** (`lichess_db_puzzle.csv.zst`,
  311,006,374 bytes); the 200 puzzles were selected from a 16 MiB prefix of the
  zstd stream, so this is a small sample, not the whole database.

Selection (deterministic, reproducible from `data/lichess-chess-puzzles.csv`):

| rule | value |
|---|---|
| themes | `mateIn1` or `mateIn2` only |
| rating | mate-in-1: 600–1000, mate-in-2: 800–1200 |
| popularity | ≥ 85 |
| plays | ≥ 1000 |
| solution length | exactly 1 or 3 plies (matches the theme) |
| mix | 150 mate-in-1 + 50 mate-in-2, spread across the rating range |

Lichess's own format note matters here: **the CSV `FEN` is the position before
the opponent's last move**, `Moves[0]` is that opponent move, and `Moves[1..]`
is the solution starting with the solver. The app therefore loads `fen`, plays
`setup`, and only then shows the board. `puzzles.c` stores `id`, `fen`, `setup`,
`solution`, `rating` and `mate`; `data/lichess-chess-puzzles.csv` keeps the
original rows for audit.

Regenerate the C data (requires Python 3, no packages):

```sh
python3 apps/games/tools/gen_puzzles.py          # writes apps/games/puzzles.c
python3 apps/games/tools/gen_puzzles.py --check  # validate only
```

`tools/make_icon.py` writes the 128×128 1-bit `icon.png` (an 8×8 board, no
Pillow).

## Chess scope, on purpose

The rules module implements **legal move generation for the side to move**:
piece movement, captures, castling (rights and attacked transit squares), en
passant, promotion, check/checkmate/stalemate. It uses that to answer two
questions and nothing else:

1. is the tapped `from → to` a legal move?
2. is it the next scripted solution move?

There is **no search, no evaluation, no engine, no SAN, no underpromotion
picker**. Only solution moves are accepted; promotion is automatic (the
solution's piece), and alternate checkmates are accepted for mate-in-1 puzzles
(Lichess notes several mates may exist). A legal-but-wrong move is rejected
without changing the position, then the player may retry or Reveal. Revealing
plays the rest of the line and does not count toward progress. Solving shows an
inverted banner; tapping the board (or Next) moves to the next unsolved
puzzle.

Board legibility: 8×8 with cell-sized Montserrat letters `K Q R B N P / k q r
b n p` (black pieces get a small corner dot), dark squares are a diagonal
hatch, last move is corner brackets, selection is a 4 px frame, a hint frames
two squares and names them (`Hint: e5 to h5`). The board auto-orients with the
solver's colour at the bottom; Flip toggles it.

## Solitaire and Minesweeper legibility

- Solitaire cards show rank (`A 2..10 J Q K`) top-left, suit letter (`S H C D`)
  bottom-right, and a centre suit mark: filled diamond for black suits (spades,
  clubs), hollow diamond for red suits (hearts, diamonds). Face-down cards are
  framed with a diagonal hatch; selected cards/runs get a thick frame; empty
  tableau slots are dashed; foundations show their suit letter when empty.
- Minesweeper hidden tiles carry an inner frame, flagged tiles show `F`, revealed
  counts use the digit font, mines are filled diamonds, and wrong flags are
  crossed out after a loss. The menu header counter is `Mines` remaining
  (10 minus flags), and `Flag: on` inverts the button as the primary action.

## Files

| file | purpose |
|---|---|
| `app.c` | menu/arcade navigation, all game screens, touch/swipe/key dispatch, persistence, refresh policy |
| `solitaire.c/.h` | deterministic Klondike engine (deal, draw/recycle, runs, moves, win) |
| `mines.c/.h` | 9×9/10 Minesweeper engine (first-tap-safe placement, flood reveal, flags, win/loss) |
| `chess.c/.h` | FEN, legal move generation, apply/UCI, mate/stalemate |
| `puzzles.c/.h` | generated puzzle table (200 entries) and accessors |
| `sudoku.c/.h` | generator (backtracking + uniqueness), solver, conflicts |
| `snake.c/.h` | classic 20×20 Snake engine (movement, growth, collisions, food) |
| `pong.c/.h` | turn-based Pong engine (ball, paddles, CPU, serve, win score) |
| `chase.c/.h` | Dot Chase engine (15×17 maze, dots, power, 4 ghosts, lives, levels) |
| `swarm.c/.h` | Star Swarm engine (formation, divers, bullets, waves, lives) |
| `layout.c/.h` | portrait/landscape rects, hit-testing and Solitaire card geometry shared by drawing and tests |
| `tests/test_games.c` | host checks (rules, data, generators, all engines, layouts, tap/swipe flow, landscape, relaunch) |
| `tests/run.sh` | host test runner (cc + mock host) |
| `preview/flow.script` | simulator input/screenshot flow for 684×1216 portrait |
| `preview/flow-landscape.script` | simulator input/screenshot flow for 800×524 landscape |
| `data/lichess-chess-puzzles.csv` | the 200 selected Lichess rows, provenance |
| `data/LICENSE-CC0.txt` | CC0 notice for the puzzle database |
| `tools/gen_puzzles.py` | CSV → `puzzles.c` |
| `tools/make_icon.py` | 128×128 1-bit icon generator |
| `manifest.json`, `icon.png` | package metadata and tile icon |

## Build, test, package (Linux)

```sh
cd ~/w17/mos                       # or any checkout with mos/sdk/ + apps/games
sh mos/sdk/build_app.sh -a apps/games -W
python3 mos/tools/mospkg/mospkg.py pack apps/games
python3 mos/tools/mospkg/mospkg.py install-check apps/games/games.mospkg

# host test (needs mos/sdk/host/mock_host.h, the shared W8 harness)
sh apps/games/tests/run.sh
# or manually:
cc -std=c99 -O1 -Wall -Wextra -Werror -I mos/sdk/include -I apps/games \
    apps/games/tests/test_games.c apps/games/chess.c apps/games/sudoku.c \
    apps/games/layout.c apps/games/puzzles.c apps/games/snake.c \
    apps/games/pong.c apps/games/chase.c apps/games/swarm.c \
    apps/games/solitaire.c apps/games/mines.c -o /tmp/test_games
/tmp/test_games
```

Host-test coverage includes: deterministic Solitaire deal/deck conservation,
draw/recycle order, run legality, all move types, foundation/empty-pile rules
and win; Minesweeper first-tap safety over every cell and several seeds, mine
count/adjacency, flags, loss/win and determinism; all existing rules and all
200 chess puzzles; portrait and landscape layouts at 684×1216, 684×1172,
800×480 and 800×524; mock-host UI flows for every game including new game,
win/loss, menu/exit, landscape input and a storage-restored relaunch.

Results are recorded by the maintainer after Linux checks; the author only
authored the code, tests and flows.

## Preview (simulator)

The simulator runs the app at the panel size with the 44 px status bar;
scripts use screen coordinates. Build the app `.so` with the host compiler and
run:

```sh
# portrait 684x1216
mos/sim/build/mos_sim --app /tmp/games.so --script apps/games/preview/flow.script \
    --size 684x1216 --out /tmp/games-portrait --prefix p --app-id games \
    --data /tmp/mos-data
# landscape 800x524 (800x480 drawable)
mos/sim/build/mos_sim --app /tmp/games.so \
    --script apps/games/preview/flow-landscape.script \
    --size 800x524 --out /tmp/games-landscape --prefix l --app-id games \
    --data /tmp/mos-data
```

`flow.script` names snapshots `games-00-menu` through `games-19-menu`
(Solitaire, Minesweeper, Classic Arcade with Pong/Dot Chase/Star Swarm, Chess
hint, Sudoku chooser/Easy, Snake step). `flow-landscape.script` names
`games-landscape-00-menu` through `games-landscape-19-menu` exercising the same
screens with real taps in the landscape layouts.

## Persistence

App-relative files, written atomically (`write` to `.tmp`, then rename):

| file | content |
|---|---|
| `chess.progress` | `index`, `best` rating, 64 hex chars (256-bit solved bitmap) |
| `sudoku.save` | difficulty, elapsed seconds, 81-char `givens`, 81-char `values` |
| `snake.best` | `mos-games-snake 1` header and `best <score>` |
| `chase.best` | `mos-games-chase 1` / `best <score>` |
| `swarm.best` | `mos-games-swarm 1` / `best <score>` |
| `solitaire.stats` | `mos-games-solitaire 1` / `wins <count>` (new; older versions ignore it) |
| `mines.stats` | `mos-games-mines 1` / `wins <count>` / `losses <count>` (new) |

Existing saved files and formats are unchanged, so updating from 0.3.0 keeps
chess progress, sudoku save, timer setting and best scores. Missing or corrupt
stats read as zero and never block launch. Solitaire deals a fresh game on
each entry (no in-progress save); Minesweeper likewise resets on entry.

`games.show_timer` (`"1"`/`"0"`) only controls whether the sudoku elapsed time
is drawn; toggled by the menu row through `setting_set` and computed from
`time_epoch()` on redraws, not a timer. Nothing runs per second.

Sudoku generation runs synchronously on the UI thread when a difficulty is
picked: a bounded 9×9 backtracker with a most-constrained-cell heuristic. It
does not wait on I/O and does not need a task.

## Refresh policy

One `display_refresh` per frame, before `canvas_commit`: `MOS_REFRESH_FULL`
(one GC16 pass) on entering a screen or starting a new game,
`MOS_REFRESH_PARTIAL` for every tap, card, step and clock beat. There is no
periodic cleanup pass: 0.4.0 sent `MOS_REFRESH_CLEAN` (white clear + GC16,
several visible flashes) every 10 moves, which on device flashed the whole
screen every few seconds in the arcade games. Naming PARTIAL explicitly also
stops the shell from inserting its own full pass every 20 partials. If
ghosting builds up, leaving and re-entering a screen or New game clears it.
The mode hint is feature-checked with `MOS_HAS_FIELD`.

## Device test plan (not yet run)

1. Flash/update with the core build, launch **Games** from home. Check the
   six-row menu (portrait) and Classic Arcade submenu; toggle Show elapsed time
   and relaunch to confirm the setting survives.
2. Solitaire: tap stock to draw, draw through to recycle, tap a card/run, move
   to tableau and foundation, move a foundation card back, win a near-complete
   setup; confirm card rank/suit/red-black marks are legible at arm's length,
   masks/hatch are not muddy, New game deals fresh and the win count survives
   leaving/relaunching. Check the portrait and landscape layouts (rotate or
   supported orientation) for touch accuracy.
3. Minesweeper: first tap anywhere opens a safe zero area and never loses;
   toggle Flag mode, flag/unflag up to 10 tiles, open around flags; trigger a
   loss (all mines shown, wrong flags crossed) and a win; check win/loss totals
   survive relaunch and New game resets the grid.
4. Chess puzzles: white/black-to-move orientation, hint, wrong legal move
   rejection, reveal not counted, solved banner, Next, save/resume after exit
   and relaunch.
5. Sudoku Easy/Medium/Hard: generation time, clue counts, selection/conflict
   marks, Check, Undo, Solve dialog, save/resume after exit and reboot.
6. Snake/Pong/Dot Chase/Star Swarm: the game waits for the first input,
   then moves by itself about twice a second; turns/paddle/fire respond; a
   board tap pauses and resumes; no full-screen flash while playing; Menu
   returns to Classic Arcade and Back to Games; best scores survive relaunch;
   check controls in both orientations. If the pace feels wrong, tune
   `*_BEAT_MS` in `app.c`.
7. Ghosting: play a long Snake game and make 30+ card/mines/sudoku moves with
   no flashes; judge whether residue builds up. Tap outer quarters of
   tiles/buttons to confirm hit boxes match art.
8. Idle: on the menu and puzzle screens the clock task only wakes every
   120 ms to check for work and never redraws; compare battery draw with the
   shell. Logs on COM5 at 115200 if a tap crashes.

## ABI notes / gaps

- Uses ABI 2.1 touch payloads (`phase`, `time_ms`): only `MOS_TOUCH_UP` acts,
  drags are ignored. No new ABI fields or shared changes are needed for this
  task.
- `display_refresh` is optional and gated; no other optional field is required.
- **No dirty-rect commit.** `canvas_commit` presents the whole canvas, so every
  tap repaints the full screen. A `canvas_commit_rect`/invalidate-area call
  would cut e-ink work for card/board games.
- **No refresh-completion signal.** `display_refresh` is a hint; an app cannot
  know when the panel is ready, so rapid taps can queue frames. This app keeps
  redraws off the drag path but cannot pace itself.
- **Dialog callback contract is thin.** `dialog_confirm` answers via
  `MOS_EVENT_SUBMIT` with `data = int*`; the host harness stubs dialogs, so the
  Solve path is tested by calling the callback directly.
- **No file-exists probe.** The app opens files to test them; a `file_exists`
  would avoid a failed-open path on every launch.
- **`file_rename` replace semantics are unspecified.** Save falls back to
  `remove` then `rename` if the first rename fails.
- No 1-bit sprite/glyph primitive; cards and pieces use text plus canvas lines.
- `setting_get` returns bool only: a missing key and an empty value look the
  same (treated as "timer off").

## Not included (deliberately)

No chess engine, no PGN import, no online play, no Solitaire undo/auto-finish
or draw-3 mode, no Minesweeper difficulty selector/chording, no daily puzzle,
no score sharing. No third-party arcade clones and no bundled game engines. The app is a deck of offline games
that ends; the arcade titles run on a slow clock, not a real-time loop.
