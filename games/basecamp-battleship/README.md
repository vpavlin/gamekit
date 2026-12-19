# Basecamp Battleship

A turn-based two-player battleship for the Logos Arcade, over **Logos Delivery**: five ships of
different shapes hide on a 10×10 grid.

| ship | cells | shape |
|------|-------|-------|
| Carrier | 5 | an L (4 long + a foot) |
| Battleship | 4 | a T |
| Cruiser | 3 | a straight line |
| Submarine | 3 | a corner |
| Destroyer | 2 | a domino |

Every ship can be rotated in four quarter-turns. One player creates a room (a 64-hex id, the hash
of the signed `open`) and shares it; the other joins — the joiner signs a `gk::mp` `join` ask
(`requestSeat`), the creator seats the oldest join from `room.joins()` and the match starts by
itself. Fleet placement has a 10-minute deadline; each shot/answer turn has a two-minute timer: a
valid skip claimed by the opponent ends the game and the claimant wins. `leave` = resign.

The game runs on **`gk::mp`**, the gamekit multiplayer layer (`docs/multiplayer.md`, PR #12): signed,
chained envelopes on 4-part Delivery content topics, one message per (round, slot, seat), and
equivocation proven by two different signed messages for the same slot loses the seat.

## Rules on the layer

* **Round 0 — `fleet` (both seats):** the 100 cell commitments are a Merkle tree of 128 leaves
  (`salt_i = H("gk-bb/salt\n" + masterSalt + "\n" + i)`,
  `leaf_i = gk::mp::commit("cell:<i>:<bit>", salt_i, room, 0, seat)`). A message holds at most 4 KiB,
  so the `fleet` body is just `{"root": <64 hex>}`.
* **Then `shot` → `answer`, alternating:** the shooter posts `{"cell": 0..99}`; the defender opens
  that leaf with `{"bit", "salt", "proof": [7 x 64 hex]}`. The root proves hit or miss without
  revealing the rest of the fleet.
* **At 17 proven hits — `reveal` (both seats):** `{"ships": [5], "salt": masterSalt}`. The root is
  recomputed from the claimed fleet, the fleet rules are checked, and the destroyed seat's ship
  cells must be exactly the proven hits. A missing or invalid reveal loses — the winner's included.
* **Timeout / resign:** the opponent claims the skip after the deadline; a skip ends the two-player
  game and the claimant wins. `leave` during play is a resign.
* **Joining:** the layer's `join` message on the room topic (one ask per key; re-sent at most once
  a minute; with no roster yet both sides ask the Store every 20 s at no message cost). No
  game-specific join ads.
* **Open tables (minimal, until the SDK step-4 lobby):** the creator's signed ad on the 4-part
  topic `/gk-mp-battleship/1/tables/json` carries the signed `open` and a status (`open`,
  `playing`, `over`). It is refreshed every 60 s while waiting, at most for 10 minutes, and
  marked `playing` / `over` when the room changes phase. A host-side lobby in the SDK is not
  built yet; when it lands this minimal board can move onto it.

## Layout

* `core/src/bb.{h,cpp}` — fleet rules (ships, cells, validity, bits).
* `core/src/bb_game.{h,cpp}` — the `gk::mp::TurnGame`: slots, Merkle fleet root, proofs, reveal rules, view.
* `core/src/bb_host.{h,cpp}` — identity + persisted room/fleet (`bb.json`, 0600, atomic write
  with fsync; fleet saved before its root is sent), `LivePlayer`, auto-roster from `joins()`,
  auto-answer/reveal, timeout skip, resign, the minimal open-tables board, state JSON.
* `core/src/basecamp_battleship_core_impl.{h,cpp}` — Basecamp module
  (`snapshot/state/setName/create/join/start/place/shoot/leave/deliveryReconnect`).
* `core/mp/` — vendored `gk::mp` (the layer); `core/gk/` — vendored SDK (Delivery node).
* `ui/qml/Main.qml` — lobby, waiting room, placement screen (five apps, rotate, randomise, clear),
  two grids (your fleet, enemy waters with hits/misses), win/loss.
* `harness/` — offscreen view renderer over real hosts on `gk::loopback`.

## Test and build

```
core/test/run.sh                     # rules + protocol + room tests (no network, no Qt)
nix build .#lgx-portable             # in core/ and ui/
```
