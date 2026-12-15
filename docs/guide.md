# Building a game on gamekit

**New here? Follow [build-a-game.md](build-a-game.md)**: the model, the build step by step, and the
definition of done a release is held to. This page is the reference for the interfaces and formats.

A gamekit game is two Basecamp modules, like any Basecamp app: a **core** (C++, all the logic)
and a **view** (QML, draws and steers). The core links gamekit; the rules also build to a
WebAssembly **verifier** for the gifter. Porting a game you already have? See [porting.md](porting.md). Three worked examples: Grassroots
([`games/grassroots`](../games/grassroots), a maze chase), Skyway
([`games/skyway`](../games/skyway), an 8-bit racer; the best one to copy) and Bubble
([`games/bubble`](../games/bubble), its own view instead of `GameShell`, and an endless mode). Nothing in the SDK assumes a maze or a
track: a puzzle, a 2D adventure or a card game fits the same way (rules over integers, an input
per tick, work that earns chunks).

The short version, for a new game `mygame`:

1. `core/src/mygame.{h,cpp}`: the rules (`gk::Game` + `gk::Spec`).
2. `core/src/mygame_host.{h,cpp}`: `makeHost()`, the module surface (`gk::Host` + your input
   and picture, plus any methods of your own).
3. `core/src/mygame_core_impl.*`: the Basecamp module, one forwarding line per method.
4. `core/test/bot.{h,cpp}` + `game_test.cpp`: a bot, and `gk::test::run` does the checks.
5. `ui/qml/Main.qml`: a `GameShell` with your picture.
6. `verifier/`: `spec_entry.cpp` + `build.sh`.
7. `sdk/check-game.sh games/mygame` until it passes.

## The rules

Implement `gk::Game` ([`sdk/gk/game.h`](../sdk/gk/game.h)) and describe it with a `gk::Spec`:

```cpp
gk::Spec spec() {
    gk::Spec s;
    s.id = "mygame";          // [a-z0-9-], used in seeds, proofs, claims and the allowlist
    s.rulesVersion = 1;       // bump on any rules change: old records stop replaying
    s.make = [](const std::string& seedHex, const nlohmann::json& params, gk::Limits& lim, std::string& why)
        -> std::unique_ptr<gk::Game> { /* parse params, set lim.goalChunks/minTicks/maxTicks/tickHz */ };
    return s;
}
```

The rules must be **deterministic**: the same seed and inputs give the same state on every
machine and in WASM.

- integers only (no `float`/`double`), seeded randomness only (`gk::Rng`);
- a fixed tick: `step()` advances exactly one tick;
- no clocks, files, threads, globals that survive between games, or platform-dependent types
  (`int64_t`, not `long`);
- **one random draw per statement**: in `f(rng.below(3), rng.below(5))` the compiler picks
  the order of the arguments (GCC goes right to left, Clang left to right), so the native build
  and the WASM verifier get different numbers. Draw into named variables first (braced lists
  `{a, b}` are the exception: they're always left to right). `sdk/wasm/compare.js` catches it.

What `step(input, digests)` must do:

- `input` is your own encoding (≥ 0); `-1` means "repeat the last input" (the record stores
  changes only, so treat `-1` exactly like the previous input, every bit of it);
- the input is a **level**: the session applies the last frame's input on every tick until the
  next frame, so one frame's input acts on 0 to 3 ticks. Right for held keys; a one-shot action
  (rotate, jump, fire) needs a press sequence number in the input, see
  [build-a-game.md, step 3](build-a-game.md#step-3-input-held-and-one-shot);
- `digests` are the chunk numbers whose proofs arrive at this tick, always the head of your
  `queue()` in order: move them from the queue into the digested chunks;
- earned work goes into `queue()` as `{tick, stateHash32()}`: the proof binds to that moment;
- `chunks()` is the number digested in the current life; a win holds exactly `goalChunks` of them.

A setback (being caught, dying) may drop queued chunks and cut digested ones from the end. The
claim proves the chunks the win holds; dropped ones must be earned again with new proofs.

## The core module

`gk::Host` ([`host.h`](../sdk/gk/host.h)) is the module surface every game shares: `snapshot`,
`newGame`, `frame`, `abandon`, `record`, `checkRecord`, `produce_auth`, `verify_auth`. It runs a
`gk::Session` per game (the game key, the beacon or a practice game, your rules at your tick rate
while the view keeps calling, proofs of work in background threads, the check at the end). You
give it three things in a `gk::HostConfig`:

```cpp
std::unique_ptr<gk::Host> makeHost() {
    gk::HostConfig c;
    c.spec = spec();
    c.envPrefix = "MYGAME";                       // MYGAME_POW_BITS, MYGAME_PARAMS={"goal":3}, ... for tests
    c.defaultParams = Params().toJson();
    c.input = [](const json& in) { return /* the view's input object -> your input, or -1 */; };
    c.picture = [](const gk::Game& g, json& out) { /* what a frame shows */ };   // or pictureView, which also gets the frame's input (e.g. the view's size)
    auto h = std::make_unique<gk::Host>(std::move(c));
    gk::Host* hp = h.get();
    h->on("level", [hp](auto& a) { return hp->withGame(a[0], [](const gk::Game& g) { return json{/* once per game */}; }); });
    return h;
}
```

Your Basecamp module then forwards (see `games/skyway/core/src/skyway_core_impl.cpp`): one line
per method, so the module, the tests and the harness all run the same code. Every frame's status
carries `claimBytes` / `maxClaimBytes`, so a view can warn before a game gets too long to claim.

Copy the SDK into the core with `sdk/vendor.sh path/to/core` and list `gk/*.cpp` in your
`CMakeLists.txt` (see Skyway's). Keep views thin: no logic and no blocking calls in QML.

## The view

`sdk/vendor.sh path/to/ui` copies [`GameShell.qml`](../sdk/qml/GameShell.qml) next to your
`Main.qml`. It has the start and end screens, the frame loop (about 30 frames a second, at most two
calls in flight, all `callModuleAsync`), P/Esc/Enter, and the side panel's common lines. Your view
is a `GameShell` with `coreName`, `title`, `blurb`, `help`, `inputFn()`, `keyFn(event, down)`,
`prepareFn(info, done, fail)` for anything fetched once per game, an `onFrame` handler, your
picture as its content and your own `panel` lines. Its `fr`, `info`, `screen`, `paused` and
`frameNo` are yours to read.

## Scores and the leaderboard

Give your Spec a score and the leaderboard comes with it:

```cpp
s.score = [](const gk::Game& g, int64_t& score) { if (!g.won()) return false; score = g.tick(); return true; };
s.lowerIsBetter = true;      // a time: fastest first
s.scoreUnit = "ticks";       // shown in seconds; or "points", "m", ...
```

After a checked win the view's **Post score** sends a signed score message ([`score.h`](../sdk/gk/score.h))
on Logos Delivery: the beacon, the game key, the player's name and the **whole record**. Every copy
of the game that receives it replays the record under the default rules with every proof of work,
and lists the score only if the replay ends at exactly that score. Nobody has to be trusted: not
the sender, not a server. The board ([`board.h`](../sdk/gk/board.h)) keeps the best 200, re-posts
the player's best every 30 minutes (so Delivery's Store hands it to newcomers), and remembers the
player's name. In the module, pass `gk::deliveryTransport("mygame_core")` and the module's data
directory to `makeHost`. Declare `delivery_module` and `rln_module` as **optional**
dependencies (`"optional_dependencies"` in metadata.json, plus `delivery_module` and
`rln_module` flake inputs so the builder gets their LIDL contracts; copy them from
games/skyway/core). The core calls them by name, and Basecamp loads a module only when an open
app declares it: without the declaration, the board says Delivery isn't available and a claim
never reaches `rln_module` unless Chat or Loam happens to be open. Optional dependencies are
installed with the game when a repository the player has offers them (Logos Official does, and
that stack is a few hundred MB), and the game still loads without them.

When a board comes online it also asks the logos.test fleet's Store for the last 14 days of scores.
Tests and the harness use a loopback (`gk::loopback`).

If scores are played under other rules than a claim (Bubble: a claim game has a goal, the
leaderboard is endless mode), set `HostConfig::scoreParams`: `newGame({"scored": true})` plays them,
the board checks against them, and any ending counts if `Spec::score` gives it a score. The
Arcade's directory entry then carries the same `params`. See `games/bubble`. A scored mode must still queue
chunks (uncapped, in an endless mode): the check verifies the proofs a record holds, so a mode
without chunks is checked by replay alone and its scores cost nothing to make. `sdk/check-game.sh`
plays the bot under `scoreParams` and fails if it earns no chunk.

## The beacon

A game's seed comes from public randomness that didn't exist before the game, plus the game's own
key: nobody can play a game in advance. By default that's **drand quicknet** (a round every 3 s,
over its public HTTP mirrors; the randomness is checked to be the hash of the round's signature).
A LEZ sequencer works too (`PREFIX_BEACON=https://…`). The gifter checks a claim against its own
source, so the player and the gifter must use the same one.

## Testing

- **The test kit** ([`sdk/test/testkit.h`](../sdk/test/testkit.h)): give `gk::test::run` your
  Spec, params and a bot, and it plays games and checks replay (JSON and binary), tampering, and a
  claim through the gifter's check, and prints the largest record. A bot that copies the game and
  tries each move a couple of seconds ahead is easy to write and plays well (see Skyway's): keep
  your `Game` copyable.
- **The harness** ([`sdk/harness/render.sh`](../sdk/harness/render.sh)): screenshots of your
  view against your real module surface, in-process, with your bot playing (`BOT=1`). No
  Basecamp needed: `sdk/harness/render.sh games/mygame "root.start(true);;;;"`.
- **`sdk/check-game.sh games/mygame`**: packaging (its own icon, new versions, the view's pin of
  its core), the SDK copies, the tests, the mode probe (every mode costs proof of work), the WASM
  build and the native-vs-WASM comparison, in one go. When the two builds disagree it traces both, tick by
  tick, and names the first tick that differs (tick 0: the game made from the seed already
  differs). Put everything generated from the seed into `stateHash32()` and it shows up at once.

## The verifier

Add a `spec_entry.cpp` that defines `gk::Spec gkGameSpec()`, and build with
[`sdk/wasm/build.sh`](../sdk/wasm/build.sh) (see `games/grassroots/verifier/build.sh`). You get:

- `NAME-verifier.wasm`: ABI v1, **no imports**: exports `memory`, `alloc`, `abi_version`, `verify`;
- `NAME-verify-native`: the same source, natively.

`sdk/wasm/compare.js` runs both on your recorded games plus tampered copies; they must agree
byte for byte. Pin `JSON_INCLUDE` (nlohmann_json 3.11.3) so the hash is reproducible.

## Getting into the Arcade

See [submit.md](submit.md): what to send, what we check, and how your game gets into the Arcade's
directory and its Basecamp repository. Being allowlisted by our gifter is a separate decision:

## Getting allowlisted

A gifter pays only for games on its allowlist. Our gifter runs [`gamekit_gifter`](../gifter),
which checks every game's claims with that game's WASM verifier (no game's native code runs
there). An entry pins your verifier and sets the price:

```json
{ "game": "mygame", "rulesVersion": 1, "verifierSha256": "…",
  "params": {}, "pow": {"bits": 10, "memKiB": 8192},
  "minChunks": 20, "minTicks": 1800, "perHour": 6, "total": 50 }
```

The review:

1. **Someone plays it.** A win should take human effort: a few minutes plus digestion.
2. **A bot test.** A scripted player must not win much faster than a person (both examples have
   one; the test kit reports how the bot does under the default rules).
3. **The verifier** builds from your published source to the same hash, has no imports, and
   agrees with the native build on your vectors.
4. **The price** (`pow`, `minChunks`, `minTicks`, caps) is the gifter's, not the game's. A lying
   verifier can at most claim a game was won; it can't skip the proofs, the beacon or the caps.

Claims are small: the allocator takes at most 4096 bytes per request, so a claim (header, the
whole record in binary, signature) may be at most `gk::kMaxClaimBytes` (3584). That is about 15
minutes of play with a key change every second or so, and about 10 for Bubble's mouse steering
(its host drops small changes of heading); keep inputs coarse.

## Formats

- seed = `sha256("gk1/" game "/seed" || u64le beacon id || beacon hash || game pubkey)`
- proof: `argon2id(pw = "gk1/" game "/digest" || seed || u32le chunk || u32le tick || u32le state || u32le nonce,
  salt = sha256("gk1/" game "/salt" || seed)[0..16], ops 1, mem memKiB)` with ≥ `bits` leading zero bits
- record (binary): `"GKR1" | var end | var n | n×(var Δtick, var input) | var m | m×(var Δtick, var chunk, var nonce)`
- claim: `"GKC1" | u8 len | game | u16le rulesVersion | u64le beacon id | pubkey(32) | u16le len | record | sig(64)`,
  Ed25519 over `sha256("logos/auth/" domain "/gk-play" || action || u8 len(aud) || aud || sha256(claim before sig))`
- the nullifier is the seed: one claim per game.
