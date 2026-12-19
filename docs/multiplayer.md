# Multiplayer (design, draft): `gk::mp`

Status: DRAFT for review, 2026-12-15. Steps 1 to 3 are built (`sdk/mp/`, tests in `sdk/test/mp_test.cpp`, a live probe in `sdk/test/live/`); see "As built" at the end for where they differ from this draft.

The starting point is Basecamp Battleship 0.2.1 by pi5/jimmy (jimmy-claw/gamekit, branch `basecamp-battleship`). Its idea is right, and this layer keeps it: every player keeps the same set of signed messages and rebuilds the game from it deterministically, with commit-and-reveal for hidden information, a tables topic, and Store catch-up. The 2026-12-15 review found five ways to cheat. All five come from one rule: when two messages compete for a place, the earliest `when` or the lowest signature wins, so a signer can always post a replacement that wins. This design closes that hole and generalises the rest.

## Scope

Turn-based games only. Logos Delivery takes seconds, sometimes tens of seconds (Core nodes with an empty gossip mesh; Store polling). That is fine for turns and useless for real time, so no real-time mode is planned.

The design must carry three kinds of game:

| | Players | Turn model | Hidden information |
|---|---|---|---|
| Battleship | 2 | sequential: shoot, then the defender answers | fleets, revealed cell by cell, in full at the end |
| Worms-like | 2–8 | sequential, round-robin; eliminated seats are skipped | none, or little |
| Undergrowth | about 12 | simultaneous: everyone seals the day's orders; once all have sealed, all reveal; the day resolves and the next begins | orders until the reveal |

## The model in one paragraph

A **room** is created by a signed `open`. Its id is the hash of that `open`, so a room can't be taken over. The creator then signs the **roster** once. After that, every message comes from a seated player and fills exactly one **slot** `(round, kind)`. Each slot holds one message from each seat. A seat that signs two different messages for the same slot has **equivocated**: anyone can show the pair, and that seat is out. The game is a deterministic function that, given the state, says which seats are **due** in which kind of slot. Once every due slot is filled (or skipped), it **resolves** the round. Every message carries the hash of the state it was made in, so a player who rebuilt differently is caught at once. A seat that doesn't act by the deadline is **skipped**, by a skip the other seats sign.

## Messages

All messages go to the room topic `/gk-mp/1/<game>/<roomId>/json`, except table ads (see Lobby). The envelope:

```json
{ "v": 1, "game": "battleship", "room": "<64 hex>", "kind": "open|roster|act|skip|leave",
  "round": 12, "slot": "shot", "seat": 1, "pub": "<ed25519 hex>",
  "prev": "<hash of this seat's previous message, or of the roster>", "state": "<stateHash at the start of this round>",
  "when": 1765800000000, "body": { ... game-specific ... }, "sig": "<ed25519 over the canonical bytes with domain gk-mp/1>" }
```

- **`open`:** signed by the creator. Body: rules version, params, seat limits (min and max), deadlines, nonce and display name. `room = sha256(canonical open)`. Changing the `open` makes a different room, so a back-dated `open` from someone else creates a new room, not a takeover (Battleship blocker 1).
- **`roster`:** signed by the creator, once. It holds the ordered list of seated public keys, chosen from the `join` ads the creator saw. A second, different roster is equivocation: the room is void and nobody wins (Battleship blocker 5). Joiners who aren't in it see that at once and get no stuck screen (Battleship bug 9).
- **`act`:** one per `(round, slot, seat)`. Body is the game's input for that slot.
- **`skip`:** see Deadlines.
- **`leave`:** a signed resignation. The game treats that seat as eliminated, and a 2-player game ends.

**What a message must pass, or it is dropped:**
- **Who and where:** a valid signature; the right room; `pub` is on the roster at `seat`.
- **Timing:** `when` no earlier than the `open`'s `when`, and no more than 60 s ahead of the local clock.
- **Size:** at most 4 KiB.
- **Due:** the slot is actually due for that seat in the state rebuilt so far. A message for a slot that isn't due yet is kept and re-checked later.

**Equivocation:** two valid messages with the same `(room, round, slot, seat)` and different bytes. The seat is eliminated from that round onward, and the pair is stored as proof. Because the state is a function of the whole message set, every player who has seen both messages reaches the same result. This closes Battleship blockers 2 and 3: re-posting a shot, or moving a fleet, takes a second message for a slot that is already filled.

`prev` makes each seat's messages a chain. A missing link is detected and fetched (Catch-up). `state` means a divergent rebuild shows on the next message instead of at the end of the game.

## The game interface

```cpp
namespace gk::mp {
struct Due { int seat; std::string slot; };            // who must act, in what slot

class TurnGame {                                        // deterministic: no clocks, files, threads or floats
public:
    virtual ~TurnGame() = default;
    virtual std::vector<Due> due() const = 0;           // empty = over
    // Check one input against the current state; "" = acceptable. Called as messages arrive.
    virtual std::string check(const Due& d, const nlohmann::json& body) const = 0;
    // All due slots filled: apply them in seat order. skipped[i] = that seat's slot was skipped.
    virtual std::string resolve(const std::vector<Due>& d, const std::vector<nlohmann::json>& bodies,
                                const std::vector<bool>& skipped) = 0;
    virtual void eliminate(int seat) = 0;               // equivocated, resigned, or out by the rules
    virtual uint32_t stateHash32() const = 0;
    virtual bool over() const = 0;
    virtual std::vector<int> winners() const = 0;
    virtual nlohmann::json view(int seat) const = 0;    // what this seat may see (its own secrets included); -1 = a spectator
};
struct Spec { std::string id; int rulesVersion; int minSeats, maxSeats;
              std::function<std::unique_ptr<TurnGame>(const nlohmann::json& params, int seats, const std::string& room,
                                                      std::string& why)> make; };   // room: for commit()
}
```

How each game fits:
- **Battleship:**
  - Round 0 has `fleet` due from both seats. The body is the 100 cell commitments.
  - Then rounds alternate: a `shot` from the shooter, then an `answer` from the defender, which reveals that cell's salt and bit.
  - At 17 proven hits, both seats are due a `reveal` of the whole fleet, and `resolve` checks it against the commitments and the fleet rules. A failed or missing reveal loses. The winner reveals too (Battleship blocker 4).
- **Worms-like:**
  - `due()` is the next live seat in round-robin order.
  - The body is the turn's input: aim, power, weapon, plus movement inputs.
  - `resolve` runs the deterministic simulation. It can be a `gk::Game` stepped tick by tick, so `stateHash32` and replay come from the existing SDK.
- **Undergrowth:**
  - Each day is two rounds. First every live seat is due a `seal`, with body = `commit(orders)`. Then every live seat is due a `reveal`, with body = orders + salt.
  - `resolve` checks each reveal against its seal and applies all orders together.
  - A missing seal or reveal means empty orders for that day. A reveal that doesn't match its seal, or a seal never revealed, is penalised: empty orders, plus whatever the rules say.

**Helpers the SDK provides:**
- `commit(bytes, salt, room, round, seat)` → sha256, domain-separated and bound to room, round and seat, so a commitment can't be replayed in another game or round.
- `openCommit(...)` checks a reveal against its commitment.
- `Board`-style per-cell commitments, for Battleship-like grids.

## Deadlines and skips

Local timers can't end a turn by themselves: clocks differ, a restart resets them, and in Battleship only the idle player's own client could forfeit (bug 6). A skip is therefore a message:

- **The deadline:** each round has one, set in the `open`; it may differ per slot, e.g. 2 min for a Battleship shot and 24 h for an Undergrowth day.
- **When it starts:** `dueSince` = the largest `when` among the messages that made the slot due, i.e. the last message that completed the previous round.
- **Skip messages:** a `skip` names `(round, slot, seat)` and is valid only if its `when ≥ dueSince + deadline`.
- **Clocks:** receivers reject messages more than 60 s in the future, so nobody can skip early by post-dating.
- **Who must sign:** a slot is skipped once skips arrive from a **majority of the other live seats**. In a 2-player game that means the single opponent.
- **Skip versus a late move:** if a valid skip quorum exists, it wins over a late `act`. That keeps the result a pure function of the message set.

**What a skip means depends on the number of players** (decided 2026-12-15):
- **2 players: a timeout is an exit.** A valid skip against the other seat ends the game and the claimant wins, as if the absent seat had sent `leave`. There is no "pass" in a 2-player game: waiting out a turn would only stall the game, and the only useful outcome is a result.
- **3 or more players: a skip is a pass.** That seat plays empty input for that slot, and the game goes on. A seat skipped in 3 rounds in a row (or one set in the `open`) is unresponsive: from then on, the **host** (the creator) alone may sign a `remove` for it, and the game treats the seat as eliminated. So a dead seat costs a few deadlines at most, never the whole game. If the host itself is the missing one, the majority-skip path still works, and so does `remove` signed by a majority of the other live seats.

**Abuse in 2 players.** The opponent alone can time you out, so the rule must stop early claims:
- **Future dates:** a skip dated in the future is rejected by everyone online (60 s tolerance).
- **Start of the deadline:** `dueSince` is the later of the `when` of the message that made the slot due and the `when` of the skipped seat's own previous message.
- **Back-dating:** a message whose `when` is more than 60 s earlier than the previous message in the same seat's chain is rejected.
- **What's left:** a claimant can only win early by lying about its own clock by more than the deadline, and then its messages arrive "from the past" to everyone who was online.
- **Late moves:** a late move that arrives after a valid claim loses to it.

## Lobby (tables)

- **Topic:** `/gk-mp/1/<game>/tables/json`.
- **Ads:** the creator re-posts a signed `table` ad every 60 s while seats are free. The ad carries the `open` (so `room` is checkable), free seats, and status `open|full|playing|over`.
- **Joining:** joiners post a signed `join` (room, pub, name) to the room topic. The creator's client seats joiners in the order seen, up to max seats, then signs the roster. With `minSeats < maxSeats`, a start button signs it early.
- **Closing:** once the roster is signed, the ad says `full` and is no longer re-posted. Viewers drop ads not refreshed for 3 min.
- **Names:** user text, at most 32 characters, shown with `Text.PlainText` only.

## Catch-up and resume

- **Local log:** every valid message for a joined room is appended to a log on disk (`<data>/mp/<room>.log`). The game is rebuilt from it at start. This is what makes resume work, not the Store.
- **Store:** queried at join and at every start, since the newest `when` in the local log minus 10 min, paging while full pages come back. This avoids the 450-message cap that a long Undergrowth game would hit.
- **Gaps:** a missing link in a seat's `prev` chain, or a `state` that doesn't match, triggers a `need` message `{round, slot}`. Any seat holding the message re-sends it, rate-limited to once per slot per minute.
- **Re-sending:** a seat re-posts its own latest message only when another seat is due and has been silent past half the deadline (they may have missed it). Not on a fixed 20 s loop: that spends the RLN budget and floods the Store.
- **Checkpoints (later):** after each resolved round, a seat may post `checkpoint {round, stateHash}`. When all live seats have signed the same one, older rounds are final, and a late joiner or a replacement device can start from there.

## Identity

One Ed25519 key per install for now (as Battleship and the Arcade lobby already use), in `<data>/mp/key` (mode 0600). Later: a per-game key derived from the HD identity root, so a player can be recognised across devices without being linkable across games.

## RLN budget

A 12-player Undergrowth day costs each seat about 2 messages, plus rare `need`s and re-sends. A Battleship game costs each seat about 20–50. Both fit comfortably in a phone or desktop membership. No polling messages are sent; the Store queries cost nothing.

## What happens to Battleship

Pi5/jimmy ports Battleship 0.3 onto `gk::mp`. The rules, view and per-cell commitments stay; `bb_proto`/`bb_room`/`bb_tables` are replaced by the layer. It is then listed in the Arcade as a no-score 2-player game, and it is the reference game for the layer.

## Open questions

Answered 2026-12-15:
1. In 2 players a timeout is an exit (see Deadlines). No grace period.
2. Spectators: yes. A read-only view of a room's topic, in the Arcade. The view shows only what the game's public `view(-1)` returns, never a seat's secrets.
3. The host may remove a seat alone once it has been unresponsive for long enough (3 skipped rounds by default). Until then, a majority of the other seats skip it.
4. Rematches: a new room per game (simplest; it doesn't matter to the owner).

## Build order

1. `sdk/mp/` (built): envelope, room/roster, the slot store with equivocation, `TurnGame` and the rebuild loop, skips, local log. All of it testable over `LoopbackBus` with no Delivery.
2. (built) A tiny reference game (2–4-player Nim or tic-tac-toe, plus a sealed-bid "highest number" game for the simultaneous path) and adversarial tests: the five Battleship attacks rewritten against the layer, each refused.
3. (built) Delivery binding over `DeliveryNode` (topics, Store catch-up, `need`), and a two-node test on Atlas.
4. Lobby QML component in `sdk/qml` (tables list, seats, plain-text names).
5. Battleship port (pi5/jimmy), then the Undergrowth prototype.

## As built (steps 1 and 2)

The code is `sdk/mp/mp.{h,cpp}` (namespace `gk::mp`). The tests and two reference games (Nim, sequential; Highbid, sealed bids with a committed hand revealed at the end) are in `sdk/test/`; run `sdk/test/run.sh`. Where it differs from the draft above, and why:

- **Location:** `sdk/mp/`, not `sdk/gk/mp/`. `vendor.sh` copies `sdk/gk` flat and `--check` compares the whole directory, so any new file there would fail `check-game.sh` for every existing game until it re-vendored. A game opts in with `sdk/vendor.sh path/to/core --mp`, like `--wasm`; `--check` checks `mp/` whenever a game has it.
- **`Spec::make` gets the room id,** so a game can check commitments, which are bound to the room.
- **Equivocation is two different acts for one slot made in the same state.** The key is `(round, slot, seat, state)`. Rounds can be rebuilt: an equivocation seen late takes the cheat out from an earlier round, and a skip quorum seen late beats an act that was already played on. The honest seats must then act again in the new state, and that must not count as equivocation. Two acts made in different states can't both count, since only the one matching the rebuilt state is used. So re-posting a shot or moving a fleet is still caught: to count, the new act needs the slot's real state, and then it is equivocation.
- **Skips, leaves and removes don't equivocate.** They only ever take a seat out, so a second one changes nothing (an early skip followed by a valid one is harmless).
- **A fork in a seat's chain is equivocation too:** two messages from one seat with the same `prev`. Without it, a seat could dodge the back-dating rule by pointing a new message at an old link.
- **`state` is checked on acts and skips.** It is the hash at the start of the round, fixed before that round's eliminations. Leaves and removes are bound by their `round` and take effect at the start of it, after the round's state was fixed. Otherwise an elimination in round r would invalidate the acts other seats already made in round r.
- **Unresponsive = skipped in its last 3 due slots** (`unresponsive` in the open), not 3 rounds: in a sequential game a seat is due only every few rounds. A `remove` needs that streak whether the host signs it alone or a majority of the other live seats sign it, so a majority can't remove an active seat.
- **The creator is seat 0** (the host). The roster's `prev` is the room id; a seat's first message points at the roster.
- **One live seat left ends the room,** and that seat wins, unless the game's own rules ended it first. "2 players" (timeout = exit) means a roster of 2.
- **`dueSince`** = the later of the newest `when` among the acts and skips that resolved the previous round, and the seat's own last counted act.
- **A message id** is sha256 of its canonical bytes (`"gk-mp/1\n"` + the JSON without `sig`, keys sorted, no floats). The same content re-encoded is a duplicate, not a second message.
- **Seams for step 3:** `Net` (subscribe, send, history). `Room::missing()` lists `prev` ids nobody has: what a `need` asks for. `Room` and `Player` aren't thread-safe; `LivePlayer` feeds them from one thread, like `Board`.


## As built (step 3)

The Delivery binding is `sdk/mp/mp_delivery.{h,cpp}` (`deliveryNet(me)`: a `Net` over `gk::DeliveryNode`); the rest is in `sdk/mp/mp.{h,cpp}` and runs over the loopback in `sdk/test/run.sh`. A module uses it like this:

```cpp
gk::mp::LivePlayer p(spec, key, gk::mp::deliveryNet("mygame_core"), dataDir);
p.with([&](gk::mp::Player& pl) { pl.join(room); });          // every use of the player goes through with()
```

Where it differs from the draft, or fills it in:

- **Topics have four parts:** `/gk-mp-<game>/1/<roomId>/json` (and, for step 4, `/gk-mp-<game>/1/tables/json`), not `/gk-mp/1/<game>/<roomId>/json`. Delivery 0.4.2 reads a content topic with five parts as `/<generation>/<app>/<version>/<name>/<encoding>`, refuses `gk-mp` as a generation, and fails every subscribe and send ("Deducing shard failed: generation should be a numeric value"). Autosharding puts each game on one shard (from `gk-mp-<game>` + `1`).
- **Threads.** `LivePlayer` owns the `Player`. Delivery's callbacks only queue the bytes; one thread hands them to the player and calls `Player::tick()` every second; Store catch-ups run on a second thread, so a slow Store (up to ~12 s per fleet node) never holds up a move. A catch-up that got no answer (the node isn't up yet) is tried again every 10 s, up to 30 times. Sends go out in order on a third thread and never with the player locked: a Basecamp send is a blocking IPC call, and with the lock held across it a module froze for good (seen live on 2026-12-17 between two Basecamps: the main thread waited for the lock to answer the view, and the view showed "no room" until a restart). A failed send is tried again (2 s, then up to every 10 s, 30 times) before anything queued behind it.
- **Paging.** `Net::history` pages `Net::historyPage(topic, since, until)` back from now (`catchUp()`): each page ends at the previous page's oldest timestamp, that millisecond included, so nothing between pages is lost and the room drops the copies. More than one page's worth of messages in one millisecond would still lose some; with Delivery's ~450 per page that can't happen in practice. This needs an end time, which `DeliveryNode::history` didn't have, so **`DeliveryNode` gained an overload**: `history(topic, sinceMs, untilMs, on(hash, bytes, atMs), more)` (Store `timeEnd`, each message's timestamp, "the Store has more"). The old `history()` now calls it with no end and behaves as before. Because `sdk/gk` changed, the four games' vendored copies are stale for `vendor.sh --check` (and so `check-game.sh`) until they re-vendor; nothing in them changes behaviour.
- **Catch-up at join** is from the newest `when` in the local log minus 10 min (everything, if the log is empty). A Store catch-up from the `open` (minus 10 min) also goes with every `need`, at most once a minute: Store queries cost no messages.
- **The Store while waiting** (`storeLookDue()`, added 2026-12-17). While another seat is due, or the player is behind, or not seated yet, the player looks in the Store on its own: from 3 s into the wait, then every waited/8 (at least 5 s, at most 30 min). Before this, a message that missed a player live came only when a `need` went out at half the deadline: 60 s per message with the default 2 min. Václav saw it live between two Basecamps on different networks: the Battleship start (two fleet commits) took "a long long time". The Store looks cost no messages, so they don't follow the once-a-minute pace of needs and re-posts. Looks per wait: ~11 in the first minute, ~36 in 30 min, ~92 in a day. In `testStoreOnly` (no message arrives live at all), a 9-stone Nim game is over in 28 s after the join instead of 210 s, and the slowest round is 5 s instead of 60 s.
- **The Store again after a join, at 2.5 s, 8 s and 30 s** (`kSettleCatchUpsMs`, from the join minus 10 min). A subscription starts listening a while after `subscribe()` returns: Delivery in Edge mode asks its filter node for a new content topic only after a 1 s debounce (`edgeFilterSubLoop` in logos-delivery's `subscription_manager.nim`), and `subscribe()` says "success" at once. Whatever is sent meanwhile reaches the joiner only through the Store, and the join's own catch-up ran before it existed. The creator seats a joiner and plays the first act right then, so that is exactly the roster and the first move. The three extra Store queries cost no messages; a `need` and a re-post would each cost one, and the re-post only comes at half the deadline.
- **`need`** is `{"v":1, "kind":"need", "game", "room", "round", "slot", "ids":[...], "from"}`, on the room topic, **not signed**: it only asks for signed messages, and the answers are rate-limited. `ids` (at most 32) are missing chain links (`Room::missing()`, plus the open, and the `prev`s of held messages while the roster is missing); `{round, slot}` asks for a stuck slot. `from` is a per-player nonce, so a node doesn't answer its own need when Edge hands it back.
- **When a slot is "stuck":** it is due from another seat and either (a) a held act or skip is from a later round, or from this round in another state (others got past something we lack), or (b) it has been silent past half its deadline. One ask per slot per max(1 min, deadline/4); per missing link, once a minute. A 24 h Undergrowth day is quiet for its first 12 hours.
- **Answers.** Every player holding an asked-for message answers (seated or not): its author at once, others after 2 s + 0.5 s per seat, cancelled if a copy arrives first; each message at most once a minute per player.
- **Re-posts.** A live seat re-posts its own latest message (its chain head) when a seat it waits on is due and silent past half the deadline, at most once per max(1 min, deadline/2). With the default 2 min deadline: one re-post at 1 min, then the skip is due at 2 min.
- **Echoes.** A Core node doesn't hand a module its own sends; an Edge node does, and other seats' answers repeat messages too. The player keeps every message it signs before sending it, so an echo is a duplicate (`Room::add` drops it by message id) and cancels a pending answer; a need with our own nonce is ignored. The loopback can run either way (`LoopbackHub::echo`).
- **Sends that fail** stay kept (they count locally) and go out again from `tick()` every 10 s.
- **Tests** (`sdk/test/run.sh`): paging past caps of 1, 3 and 7 messages; a lost chain link (dropped live and missing from the Store) recovered by `need`; full Nim and Highbid games with 30 % (and once 60 %) of live deliveries and Store copies lost, with and without echo, ending identical everywhere with no message held twice; the rate limits with a silent seat (29 needs, 29 re-posts and 54 Store looks in 30 min, not 1800); a joiner whose subscription hears nothing for its first second (`LoopbackHub::subscribeLagMs`) while the roster and the first act go out (61 s to the first act without the settling catch-ups, 2 s with them, no message spent); a restart resuming from its log plus a capped Store; two `LivePlayer`s on threads, and a third catching up from the Store; no send made while a `LivePlayer` is locked (each send checks that another thread can still get through `with()`); a game where no message arrives live, seated and played from the Store alone (`testStoreOnly`: over within 60 s, no round slower than 10 s).
- **Live probe:** `sdk/test/live/` is a headless core module (`gk_mp_probe`: one seat, a bot for Nim and Highbid, the latency of every move) and `two-node.sh`, which runs two isolated logosctl 0.4 sessions with the official Delivery 0.4.2 on logos.test (RLN off, so Edge mode). Build it with `sdk/test/live/build.sh` (it copies `sdk/gk`, `sdk/mp` and `mp_games.h` in and runs `nix build path:…#lgx-portable`). For debugging, the probe's `trace()` lists every subscribe, send (with Delivery's outcome) and arrival under the player (live, or from a Store page) with unix ms times, plus the room's `problems()`; `ping(count, everyMs)` sends unsigned pings on the room topic. `first-move.sh` repeats the start of a game and reports how the roster and the first act reached the joiner (`EARLY=1`: the roster goes out while the joiner is still joining, as a lobby would; `MODE=ping`: when the joiner's node really starts listening).
- **Delivery 0.4.2 renamed `getNodeInfo("MyPeerId")` to `"PeerId"`** (logos-delivery master 7c44233). `DeliveryNode` took the refusal for a lost node and rebuilt every 2 s, forever: no game's leaderboard can work on 0.4.2. It now tries the other name when Delivery says "Invalid node info id". That is a fix in released SDK code; the games need it when they re-vendor.

### Live results (Atlas, 2026-12-15, two nodes on one machine, logos.test)

| | moves | latency at the receiver | notes |
|---|---|---|---|
| Nim, 21 stones, 2 seats | 10–13 | median ~190–370 ms, 90–720 ms | |
| Highbid, 4 rounds, 2 seats | 10 rounds | median 175–200 ms, 75–525 ms (A) | |
| Highbid, B restarted at round 6 | | | B away 33 s while A played on; on `join` B rebuilt round 6 from its log and was at round 8 (19 messages, from the Store) within ~3 s; the game ended 12 s after B came back; A's 2 moves made while B was down reached B 44 s after they were made |

Both nodes ended every game with the same state hash and winners.

**The first move (fixed 2026-12-15).** In the first two runs the roster and the first act never reached B live; B got the act 60.5 s later, when A re-posted it at half the 2 min deadline, and then the roster by asking. `trace()` showed why: neither reached B's `DeliveryNode` callback at all (no live arrival; A's sends were accepted and Delivery said "sent"; nothing in B's `problems()`), and both had gone out 0–1 s after B's `subscribe()`. With unsigned pings every 100 ms from A right after B's join, the first ~1 s of them never reached B (first live: a ping sent 0.76–1.1 s after `subscribe()` returned, 4 of 4 runs), and all later ones did: the Edge filter debounce above. With `first-move.sh EARLY=1` (roster and first act 0.1–0.9 s after B's subscribe): before the fix 3 of 3 such runs stalled 60.2–60.5 s (one more run, with the roster sent just before B subscribed, got both from the join's Store catch-up in 136 ms); after it, 6 of 6 got both from the 2.5 s Store catch-up, the first move 2.7–2.9 s after it was made. When the roster goes out after B's node listens (`two-node.sh`), the first move comes live: 349, 93 ms (Nim) and 379, 176 ms (Highbid, at A). Still open: a node that re-subscribes later (Delivery restarted, `DeliveryNode` rebuilt) has the same blind second, and nothing tells the player; the need/re-post path covers it at half the deadline.

## As built (joining, 2026-12-16)

The `join` from the Lobby section, without the tables topic yet (step 4 adds the table ads):

- **`join`:** kind `join`, round 0, seat 0, slot `""`, state `""`, `prev` = the room id, body `{}` or `{"name"}` (plain text, at most 128 bytes). It needs no open, so a joiner can ask before the open reaches it. A room keeps one join per key ("already asked to join" for another one) and at most `kMaxJoins` (64). Joins never touch the game or the state hash.
- **`Player::requestSeat(name)`** signs and sends it. **`Room::joins()`** lists them, oldest `when` first, the creator left out. Only the creator acts on them, by signing the roster, so their order needs no agreement; a game seats whom it likes (Coo d'État seats the first).
- **Cost while waiting:** with no roster yet, `tick()` asks the Store on the `storeLookDue()` schedule (both sides: a join or a roster sent before the subscription listened), and sends the player's own join again once a minute until a roster comes. A join that reached only the Store is found within seconds at no message cost; one lost everywhere goes out again after 60 s.
- **Tests:** `testJoin` in `sdk/test/mp_test.cpp` (343 checks in all).

**A second roster in a two-seat room (2026-12-16).** Voiding the room on a second roster let a creator about to lose escape: sign another roster, and nobody wins (found in the Battleship 0.3 review). Now, in a two-seat room where seat 1 has played on exactly one of the rosters (a seat message from seat 1's key with `prev` = that roster), that roster stands and the creator is out from round 0, so seat 1 wins. With more seats the room is still void: taking the creator out from round 0 would undo the states the others signed. Also void: nobody but the creator has played yet, or seat 1 played on both. Test: `attackSecondRoster2p`.
