# Rockcracker

A game on gamekit, the Logos game SDK. An asteroid shooter: break rocks into shards, prove every
chunk of work, claim an RLN membership for a win; every score on the leaderboard is replayed and
checked.

**The result is provable, not trusted.** The core records every input and the seed; the rules are
deterministic over integers, so the same record replays to the same state everywhere — including in a
WASM verifier the gifter runs, which needs none of our binaries. A win needs `goal` (6) waves with
`goal/chunk` (3) chunks digested, each bound to the tick and the state it was earned at.

## Two ways to play

* **A claim game** — 6 waves, 2 waves to a chunk, every chunk proven; a win can claim an RLN membership.
* **Endless** — `newGame({"scored": true})`: no goal, no chunks, no claim. You play until the last ship
  is gone, and the score is the points you scored. A membership is for claiming, not for playing.

Both modes are recorded, replayed and checked, so an endless score is as provable as a claimed win.

## Rules

* One input per 30 Hz tick: rotate left, rotate right, thrust, fire, give up. A held key repeats —
  the tick is the only clock the rules have.
* Asteroids split: a large rock breaks into two mediums, a medium into two smalls, a small is gone.
  Points reward the small ones; shards keep the parent's drift plus a seeded kick.
* Proof of work: every `chunk` waves cleared queues one chunk; the proof has to be found and digested
  before the wave it backs counts, and a win needs all of them.
* Lives and respawning: a ship lost costs a life, not the work; the respawn waits for a clear centre,
  bounded, then arrives invulnerable rather than stalling the game.

## The claim budget, measured

The gifter's claim cap (`kMaxClaimBytes`, 3584 B) is checked at the won screen, so a game that records
more than fits cannot be claimed at all. Measured with the test kit (`core/test/run.sh --measure`,
12 games per row, claim size = record + ~160 B of envelope):

| driver | won | avg win | largest record | claim |
|---|---|---|---|---|
| bot decides every tick (the default) | 10/12 | 231 s | 1447 B | ~1607 B — fits |
| bot decides every 2 / 3 / 4 ticks | 5–10/12 | 481–830 s | 7790–12198 B | over |

The every-tick rate is about 6 bytes of record per second of play, so the cap carries roughly ten
minutes of continuous play: a win well inside that claims comfortably; a very slow win from there can
overflow. Two answers, both in the code: the view shows `claimBytes / maxClaimBytes` during play and
warns at three quarters of the cap and again once over (the session's frame carries both numbers), and
this README states the budget where the Arcade listing can. Endless games send no claim and carry no
budget.

## Files

| path | what |
|---|---|
| `core/src/rockcracker.{h,cpp}` | the rules: rocks, shards, shots, waves, proofs, lives |
| `core/src/rockcracker_host.{h,cpp}` | the module surface: newGame, frame, claim, endless |
| `core/test/game_test.cpp` | the test kit's cases, plus `--measure` (the table above) |
| `core/test/bot.{h,cpp}` | the bot (tests; `BOT=1 sdk/harness/render.sh games/rockcracker ...` screenshots) |
| `core/test/run.sh` | builds and runs the native tests |
| `verifier/` | the WASM verifier the gifter runs |
| `ui/qml/Main.qml` | the view: field, panels, claim budget, cage-safe surfaces |

## Running

* `sdk/check-game.sh games/rockcracker` — the tests, the SDK copies, the WASM build and the
  native-vs-WASM comparison, in one go.
* `core/test/run.sh [games] [--show]` — the native tests; `--measure` prints the budget table.
* `BOT=1 sdk/harness/render.sh games/rockcracker "root.start(true);;;;"` — screenshots of the view
  with the bot playing, no Basecamp needed.