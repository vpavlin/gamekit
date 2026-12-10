# Stackfall

A game on gamekit, the Logos game SDK. Clear lines, prove every chunk of work, claim an RLN membership
for a win; every score on the leaderboard is replayed and checked.

**The result is provable, not trusted.** The core records every input and the seed; the rules are
deterministic over integers, so the same record replays to the same state everywhere — including in a
WASM verifier the gifter runs, which needs none of our binaries. A win needs `goal` (30) lines with
`goal/chunk` (6) chunks digested, each bound to the tick and the state it was earned at.

## Two ways to play

* **A claim game** — 30 lines, 5 lines to a chunk, every chunk proven; a win can claim an RLN membership.
* **Endless** — `newGame({"scored": true})`: no goal, no chunks, no claim. You play until the well fills or
  you give up, and the score is the lines you cleared. A membership is for claiming, not for playing.

Both modes are recorded, replayed and checked, so an endless score is as provable as a claimed win.
The board ranks **lines**, and `gk::Board::better` breaks a tie by **ticks**, so a claim game — which ends
at 30 — ranks by how fast it got there.

## Rules

* Well 10 x 20, seven pieces, a 7-bag shuffled from the game seed.
* One input per 30 Hz tick: none, left, right, rotate cw/ccw, soft drop, hard drop, hold, give up.
  A held key repeats every 4 ticks — the tick is the only clock the rules have.
* Gravity is `max(3, 18 - 2*(level-1))` ticks per cell; level is `1 + lines/10`.
* Every 5 lines is a chunk of work; a chunk counts when its proof of work arrives.
* **The leaderboard is a time**: a won game is ranked by how many ticks it took, fastest first. The record
  carries the ticks, so a posted score's time is proved by the same replay that proves the win.
* Topping out or giving up ends the game; a win needs the lines **and** all the chunks digested
  (the last chunk is earned on the winning step, so the win can only be declared once its proof is in).

## Build and test

```
sdk/check-game.sh games/stackfall        # tests, SDK copies, wasm verifier, native == wasm
games/stackfall/core/test/run.sh 8 --show # just the rules' tests, a line per game
```

The tests need `nlohmann_json`, `libsodium` and `curl`; `sdk/test/deps.sh` takes them from Nix, and
`JSON_INCLUDE`, `SODIUM_INCLUDE`, `SODIUM_LIB`, `CURL_INCLUDE`, `CURL_LIB` override that with system ones.

## View

`ui/qml/Main.qml` — a thin view: it asks the core for a frame ~40 times a second, sends one action per
frame, and draws the well the core sends. ←/→ move, **Space or ↑ rotate**, Z rotates back, X hard drops,
↓ soft drops, C holds, P pauses, Esc stops; Pause and Stop are buttons too, and the leaderboard and its
Submit button are always on screen.
