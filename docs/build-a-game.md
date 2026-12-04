# Build a game on gamekit: start here

This is the path from nothing to a game we can release: it **proves** (a win or a score costs proof
of work), it is **seeded properly** (from a public beacon), it **verifies** (anyone can replay it,
natively or in WASM), and it is **playable** (the controls do what the player pressed, and the
screen says what is going on). It is written to be followed in order by a person or an agent.

- Section 1 is the model. Read it once; every rule in section 2 follows from it.
- Section 2 is the build, step by step, with the MUSTs where they apply.
- Section 3 is the **definition of done**. Don't ask for a release until every box in it is ticked.

The interfaces and formats are in [guide.md](guide.md) (the reference); porting an existing game is
[porting.md](porting.md); getting into the Arcade is [submit.md](submit.md). The reference games:
[`games/skyway`](../games/skyway) (claim game, `GameShell` view, held inputs: copy this one),
[`games/grassroots`](../games/grassroots) (the same shape, a maze) and
[`games/bubble`](../games/bubble) (its own view, and an endless mode for the leaderboard).

## 1. The model

**Two modules.** A *core* (C++: the rules and `gk::Host`, the module surface) and a *view* (QML:
draws the frame it gets, sends the player's input). The view holds no rules and makes no blocking
calls; everything goes through `logos.callModuleAsync`.

**Deterministic rules.** `gk::Game::step(input, digests)` advances one tick. Same seed + same
inputs = same state on every machine and in WASM: integers only, `gk::Rng` only, no clocks, files,
threads or floats. This is what lets anyone replay a game from its record.

**The tick is the only clock.** The core's session runs ticks at `Limits::tickHz` *only while the
view keeps calling `frame`*; 400 ms without a frame and the game (and its proof of work) pauses.
So "time" in a game is `tick()`, and pausing a game is the view not calling `frame`.

**Input is a level.** `frame(gameId, input)` sets the current input; the session applies it on
*every* tick until the next `frame` replaces it, and the record stores only changes. A frame round
trip is 1 to 3 ticks, so a key sent once acts on 1 to 3 ticks, or on none if the next frame
replaces it before a tick runs. Held keys (steer, accelerate) want exactly this. One-shot actions
(rotate, jump, fire, hard drop) don't: see step 3.

**The seed comes from a public beacon.** `newGame` reads a drand round and makes a fresh game key;
the seed is `sha256(game, round, randomness, game key)`, so nobody can play a game before the round
exists. If the beacon can't be reached, or the player picks Practice, the game gets a random seed:
playable, but **not claimable and not postable** (nobody else can check where its seed came from).
`newGame`'s reply says which: `claimable`, `practice` (the reason), `beacon`.

**Work comes in chunks, and a chunk counts once its proof arrives.** When the player earns
something, the rules push `{tick, stateHash32()}` onto `queue()`. The session's workers search an
argon2id proof bound to that moment; when one is found, its chunk number arrives in `step`'s
`digests`, and the rules move it from the queue to `chunks()`. A proof can't be found before the
work exists, and it costs real CPU time.

**What the check verifies** (`gk::checkGame`, [`sdk/gk/check.cpp`](../sdk/gk/check.cpp)): the
record replays under the rules to the same end, and every digestion in it carries a valid proof.
For a claim, the win must hold exactly `goalChunks` proofs. **It checks the proofs a record
contains; it can't demand proofs a mode never asks for.** A mode that queues no chunks is checked
by replay alone, and a bot can produce a perfect replay offline in a second. That is why every
mode that counts must queue chunks.

**Two things a finished game can be worth:**

| | Claim game | Scored game |
|---|---|---|
| started with | `newGame("{}")`: `HostConfig::defaultParams` | `newGame("{\"scored\":true}")`: `HostConfig::scoreParams` (or the defaults if unset) |
| ends in | a win: `goalChunks` digested (and `minTicks` passed) | whatever `Spec::score` says has a score |
| buys | an RLN membership, through a gifter that checks it with the WASM verifier | a place on the leaderboard |
| must cost | `goalChunks > 0` proofs | chunks earned during play, **uncapped in an endless mode** |

A game has **one leaderboard with one ordering** (`Board::better`: the score, higher or lower
first per `Spec::lowerIsBetter`, then **fewer ticks**, then earlier). So pick one scored shape:

- *The claim game is the scored game* (Grassroots, Skyway): `Spec::score` = the win's ticks,
  `lowerIsBetter = true`, `scoreUnit = "ticks"` (shown in seconds). Only wins score.
- *A separate scored mode* (Bubble): an endless mode set in `HostConfig::scoreParams`;
  `Spec::score` returns a score only for that mode (`if (!g.p.endless || !g.over()) return false;`),
  so a claim game never reaches the board. Ties go to the faster game automatically.

**Posting a score.** After a game is over *and* its check is done and ok, `postScore(gameId)` signs a
message with the beacon round, the game key, the player's name, the score, the ticks and **the whole
record**, and sends it on Logos Delivery. Every copy of the game that receives it replays it under
`scoreParams`, checks every proof, and lists it only if the replay ends at exactly that score and
tick. The core refuses with a reason the view must show:

| `postScore` error | means |
|---|---|
| `a practice game isn't seeded from a block, so its score can't be checked by others` | not claimable: Practice, or the beacon was unreachable at `newGame` |
| `the game isn't over and checked yet` | wait for `frame`'s `check.state == "done"` |
| `this game has no score (it wasn't won)` | `Spec::score` returned false for this ending |
| `no leaderboard here (no transport)` | the module wasn't given `deliveryTransport` |

When Delivery is down, `postScore` still succeeds: the score is listed locally at once and sent when
the node comes up. `leaderboard()`'s `status` and `net` (`light`, `text`, `fix`) say what is wrong.

## 2. Build it

Names below use `mygame`; replace them everywhere (directory, namespace, `Spec::id`, `envPrefix`,
module names `mygame_core` / `mygame`).

### Step 1. Start from a reference game

```
cp -r games/skyway games/mygame          # GameShell view, claim game (games/bubble for an own view + endless)
cd games/mygame
for f in core/src/skyway*; do mv "$f" "${f/skyway/mygame}"; done; rm -f verifier/vectors.json
grep -rl skyway . | xargs sed -i 's/skyway/mygame/g; s/Skyway/Mygame/g; s/SKYWAY/MYGAME/g'
```

Then, before anything else:

- **MUST: draw your own icon**, `core/icon.png` and `ui/icon.png`, 256x256 PNG (they may be the
  same file). `sdk/check-game.sh` fails a byte-identical copy of any other game's icon.
- Set `"version": "0.1.0"` in `core/metadata.json` and `ui/metadata.json`, and write your own
  `description`, `display_name`.
- Replace the rules in `core/src/mygame.{h,cpp}`, the bot in `core/test/bot.cpp`, the picture
  in `ui/qml/Main.qml`. Keep the file layout: `check-game.sh`, the harness and the mode probe find
  `core/src/NAME.h`, `NAME::spec()`, `core/src/NAME_host.h`, `NAME::makeHost()`,
  `core/test/bot.h`, `NAME::bot()`, `NAME::kBotEvery` by those names.

### Step 2. The rules (`core/src/mygame.{h,cpp}`)

Implement `gk::Game` and a `gk::Spec` ([`sdk/gk/game.h`](../sdk/gk/game.h); Skyway's
`skyway.h` is the model: `Params` with `toJson`/`fromJson`, the named difficulty constants, `spec()`).

```cpp
gk::Spec spec() {
    gk::Spec s;
    s.id = "mygame";
    s.rulesVersion = 1;            // bump on ANY rules change: old records stop replaying
    s.make = [](const std::string& seedHex, const nlohmann::json& params, gk::Limits& lim, std::string& why)
        -> std::unique_ptr<gk::Game> {
        Params p;
        if (!Params::fromJson(params, p, why)) return nullptr;
        lim.goalChunks = p.chunksNeeded();   // a claim's proofs; endless: a ceiling no game reaches (Bubble's kEndlessMax)
        lim.minTicks = p.minTicks; lim.maxTicks = p.maxTicks; lim.tickHz = kTickHz;
        return std::make_unique<Game>(seedHex, p);
    };
    s.score = /* step 4 */;
    return s;
}
```

MUSTs for the rules:

- Deterministic as above; **one `rng` draw per statement** (argument order differs between
  compilers, and the WASM verifier then disagrees: `compare.js` catches it).
- `-1` as input means "the same as last tick": treat it exactly like the previous input.
- **Queue chunks in every mode that counts.** In an endless mode, keep queueing with no cap
  (Bubble's endless; Tetris 0.3.0 switched the queue off in endless and its scores became free).
- Every way a game ends is a rule or an input (giving up is an input, so the replay ends there too).
- `stateHash32()` covers everything the seed generated and everything input changed, including
  the one-shot counter of step 3.
- Keep `Game` copyable, so a bot can try moves on a copy.

### Step 3. Input: held and one-shot

In `core/src/mygame_host.cpp` (`HostConfig::input`), the rules, and the view.

Classify every control:

- **Held** (move, steer, accelerate, soft drop): send the level each frame, e.g.
  `{"left": true}`. The rules act on it every tick (or every N ticks for auto-repeat) while it is on.
  Skyway's `c.input` is the pattern.
- **One-shot** (rotate, jump, fire, hard drop, hold, give up): **MUST act exactly once per press**,
  never twice inside one frame's round trip, never lost when the next frame comes before a tick.
  Edge detection on the level ("pressed now, not last tick") is not enough: a press can be
  replaced before any tick sees it.

The pattern for one-shots (`seq` = the player's press count; verified under the real session with
two frame calls in flight and replies crossing: 300 presses, 300 applied, in order):

```cpp
// The input integer: held bits | the shot | the press's sequence number (mod 256).
constexpr int kShotShift = 4, kSeqShift = 8;
inline int makeInput(int held, int shot, int seq) { return held | (shot << kShotShift) | ((seq & 0xFF) << kSeqShift); }

// Rules (in step): a shot acts only when its seq is the NEXT one. Repeats of the same level
// (the same seq) and stale frames (an older seq) do nothing; a press is never lost, because the
// view keeps sending it until the frame shows it applied.
if (in >= 0) {
    held = in & 0x0F;
    const int shot = (in >> kShotShift) & 0x0F, seq = (in >> kSeqShift) & 0xFF;
    if (shot && seq == ((lastSeq + 1) & 0xFF)) { applyShot(shot); lastSeq = seq; }   // lastSeq is state: in stateHash32()
}

// Host: c.input reads {"held": bits, "shot": n, "seq": s}; c.picture reports out["shotSeq"] = g.lastSeq.
```

In the view (a `GameShell`; with your own view, the same in your frame loop and its callback):

```qml
property var shots: []      // one-shot presses not yet applied, oldest first
property int applied: 0     // presses the core has applied, counted forward
onStarted: { root.shots = []; root.applied = 0 }    // a new game starts at seq 0
inputFn: function () {
    return { held: root.heldBits, shot: root.shots.length ? root.shots[0] : 0, seq: (root.applied + 1) & 255 }
}
keyFn: function (e, down) {
    if (e.key === Qt.Key_Up) { if (down) root.shots = root.shots.concat([kRotate]); return true }
    // ... held keys set bits in root.heldBits on down, clear them on up
    return false
}
onFrame: function (f) {
    const d = (f.shotSeq - root.applied) & 255      // replies can arrive out of order: only count forward
    if (d > 0 && d < 128) { root.applied += d; root.shots = root.shots.slice(d) }
    // ... requestPaint() every canvas (step 7)
}
```

Presses faster than a frame queue up and go out one per frame (about 33 ms each). The bot uses the
same encoding: `makeInput(held, shot, g.lastSeq + 1)` when it wants a shot.

Also in the view: ignore `event.isAutoRepeat` (the rules do the repeat, in ticks), and send a short
tap for a held control as at least one frame (porting.md: about 90 ms).

### Step 4. The score and its modes

Decide the scored shape from section 1, and put **time in it**: either the score *is* ticks
(`scoreUnit = "ticks"`, fastest first), or ticks break ties (automatic). Show the elapsed time
during play (`frame`'s `seconds`) and on the end screen.

```cpp
// The claim game is scored: the time of a win.
s.score = [](const gk::Game& g, int64_t& score) { if (!g.won()) return false; score = g.tick(); return true; };
s.lowerIsBetter = true; s.scoreUnit = "ticks";

// Or an endless mode is scored (also set HostConfig::scoreParams = Params::endlessDefaults().toJson()):
s.score = [](const gk::Game& gg, int64_t& score) {
    const Game& g = static_cast<const Game&>(gg);
    if (!g.p.endless || !g.over()) return false;
    score = g.points; return true;
};
s.lowerIsBetter = false; s.scoreUnit = "points";
```

With an endless mode, giving up is an input of that mode (Bubble's `kGiveUp`, refused in a claim
game by the rules), and a claim game is ended with `abandon`.

### Step 5. The module surface (`core/src/mygame_host.{h,cpp}`)

`makeHost(dataDir, transport, claimer)` builds a `gk::HostConfig`: `spec`, `envPrefix`,
`defaultParams`, `scoreParams` (if any), `input`, `picture` (copy Skyway's or Bubble's).

- **The picture carries everything the view draws, every frame**, in game units (cells, metres),
  not pixels: the board, the HUD numbers, and small previews too (next piece, held item) as
  shapes the view can draw without knowing the rules.
- Anything fetched once per game (a maze, a track) is a method of your own (`h->on("track", ...)`)
  run with `withGame`.

Then `core/src/mygame_core_impl.{h,cpp}`: one forwarding line per method (Skyway's), with
`gk::deliveryTransport("mygame_core")` and `gk::RlnClaim`. In `core/metadata.json`, keep
`delivery_module` as a dependency and `rln_module` in `optional_dependencies`, as Skyway does; list
the SDK sources in `core/CMakeLists.txt` (copy Skyway's). `sdk/vendor.sh games/mygame/core` and
`sdk/vendor.sh games/mygame/ui` refresh the SDK copies; don't edit them by hand.

### Step 6. Tests and a bot (`core/test/`)

`game_test.cpp` gives `gk::test::run` the Spec, a bot and the params
([`sdk/test/testkit.h`](../sdk/test/testkit.h)): it plays games and checks replay, tampering, a
claim through the gifter's check and a score through a second board. Add:

- `o.scoreParams` = the host's `scoreParams`, so the kit scores the mode the board ranks.
- A test that a one-shot acts once: the same `seq` for several ticks applies once, `seq + 1`
  applies again, an older `seq` applies nothing.
- Your mode's specifics (Bubble's `endless()`: a give-up scores, a score posted under the claim
  params is refused).
- A host smoke test (`makeHost()`, `newGame("{\"practice\":true}")`, a few `frame`s, the picture's
  fields present: Skyway's `smokeHost`).

The bot should win a claim game under the test params, but not much faster than a person under the
defaults (`gk::test::report` prints how it does).

### Step 7. The view (`ui/qml/Main.qml`)

Use `GameShell` ([`sdk/qml/GameShell.qml`](../sdk/qml/GameShell.qml); Skyway's `Main.qml`) when
a run can be won; it gives the start and end screens, the frame loop, P / Esc / Enter, proof of
work, the claim, the board and Post score. With your own screens (an endless game; Bubble's
`Main.qml`) you write those yourself, and the same MUSTs apply:

- **Repaint every drawing on every frame.** Call `requestPaint()` on *every* `Canvas` in
  `onFrame` (GameShell) or in the frame callback, small ones too. A canvas painted once at creation
  painted with no frame (`fr` is null then) and stays blank all game (Tetris 0.2.0's HOLD/NEXT).
  Draw from the frame's data, never a placeholder shape.
- **The leaderboard is always on screen**, before, during and after a game, with an empty state
  ("No scores yet") and Delivery's light. Poll `leaderboard()` on a timer (GameShell: every 4 s,
  15 s while playing). Never hide the board until some reply arrives: show it empty.
- **Post / Submit is always shown after a finished game that has a score**, and when it can't be
  used it **says why**, in words: practice game (not seeded from a beacon), still checking, no
  score, or the core's error text from `postScore`. When Delivery is down, say the score will go
  out when it is up (`leaderboard().net.text`). Don't pre-gate it on a guess: call `postScore` and
  print its `error`.
- **Pause and stop.** P pauses (the view stops calling `frame`, so the clock and the proofs stop),
  Esc gives up / ends the game; say so in `help`. Give the mouse a way too: a clickable pause
  overlay (Bubble) or panel buttons (`root.paused = !root.paused`, `root.giveUp()` in GameShell).
- **Show time and mode**: the seconds, the claim goal or "endless", proofs found / needed, and
  whether the game is seeded from the beacon or practice (GameShell's panel does the last two).
- Keep keyboard focus on the game after typing a name, also on the **second** run (porting.md).
- Take mode from the core, not from what you asked for: `newGame`'s `scored`, `claimable`.

### Step 8. The verifier (`verifier/`)

`spec_entry.cpp` (one line: `gk::Spec gkGameSpec() { return mygame::spec(); }`) and `build.sh`
(Skyway's, with the name changed). It builds `mygame-verifier.wasm` (no imports) and a native twin.

### Step 9. The gate, then screenshots

```
sdk/check-game.sh games/mygame          # must end with "all checks passed"
BOT=1 sdk/harness/render.sh games/mygame "root.start(true);;;;"   # GameShell's start(practice); the bot plays
```

`check-game.sh` runs, in order: packaging (icon, versions, the view's pin), the SDK copies, your
tests, **the mode probe** (a claim win holds proofs, and the bot earns a chunk in the scored mode),
the WASM build and native-vs-WASM. Commit `verifier/vectors.json` from a passing run
(`WRITE_VECTORS=verifier/vectors.json core/test/run.sh`). Look at every harness screenshot.

### Step 10. Versions, pins and packages

- **Every package you build to publish has a version no earlier package had.** A signed package
  can't be republished at the same version, and a player's Basecamp won't update to it. Bump
  `version` in `core/metadata.json` when anything under `core/` changed (the vendored SDK included),
  in `ui/metadata.json` when anything under `ui/` changed. `check-game.sh` fails a module whose
  version is already in `arcade/repo/approved.json` with different code, and warns when it differs
  from the base branch at the same version.
- `rulesVersion` is separate: bump it when the rules change at all (old records stop replaying,
  and regenerate `verifier/vectors.json`).
- **The view pins its core by commit** (`ui/flake.nix`: `mygame_core.url =
  "github:OWNER/REPO/COMMIT?dir=games/mygame/core"`). A flake can't name the commit it is in, so:
  1. commit the core (with its new version);
  2. set the pin to that commit, `nix flake update mygame_core` in `ui/`, commit `flake.nix` + `flake.lock`;
  3. build both packages from commit 2, and change nothing in `core/` after step 1.

  `check-game.sh` fails a pin whose commit has no core, and warns when `core/` changed after the pin
  or the pin points at a fork. After a merge upstream, re-pin to the upstream commit.
- Build: `nix build .#lgx-portable` in `core/` and in `ui/` (linux-amd64); linux-arm64 and
  darwin-arm64 come from the *Platform modules* workflow. A release has both Linux platforms.
- Install the built packages in a real Basecamp (from a file: install `delivery_module` too) and do
  section 3 there.

## 3. Definition of done

Tick every box, in this order, before asking for a release. Report what you ran and what you saw.

**The gate** (mechanical)

- [ ] `sdk/check-game.sh games/mygame` ends with `all checks passed`; any `WARN` line is explained.
- [ ] The mode probe line says `claim rules: a win holds N proofs` (N > 0) and, for a game with
      scores, `scored rules: a chunk digested`.
- [ ] `core/metadata.json` and `ui/metadata.json` versions are new; `rulesVersion` bumped if the
      rules changed, with `verifier/vectors.json` regenerated.
- [ ] `ui/flake.nix` pins the commit of the core being released (not a fork, unless this is a test
      build), and the view builds with no `--override-input`.

**In a real Basecamp window** (installed from the packages you built, not the harness)

- [ ] The icon is the game's own, in the app list and on the start screen.
- [ ] Play: the start screen shows the leaderboard (empty is fine: it says so) and Delivery's light.
- [ ] A claim game says "Seeded from public randomness (round N)"; Practice says it isn't claimable.
- [ ] Every control does what it says. Tap each one-shot quickly ten times: exactly ten actions.
      Hold each held control: it repeats as designed. Press two different keys within one frame.
- [ ] Every drawing updates while playing: the main picture and every small box (next, hold, minimap).
- [ ] The elapsed time and the goal (or "endless") are visible while playing.
- [ ] P pauses (the time and the proof of work stop) and resumes; Esc ends the game; both work with
      the mouse too, and the help line says so.
- [ ] Proof of work shows: tries/s while a chunk is digesting, found / needed.
- [ ] Win a claim game: the end screen says it checks out, Claim RLN membership and Post score are
      there; post a score and see it on the board with your name and time.
- [ ] Finish a scored game (endless: lose or give up): the score and time show, Post works.
- [ ] Practice game end: Post is shown disabled (or refuses) **with the reason in words**.
- [ ] With Delivery off or not yet connected: the board says so and what to do; a posted score is
      listed locally and goes out once Delivery is up.
- [ ] Play a second game straight after the first: keys work without clicking, the board and the
      name are still there.
- [ ] Hide or close the view mid-game and come back: the game paused, nothing runs in between.

**What you report** with the release request: the `check-game.sh` summary (the bot line, the claim
size, the probe lines, the verifier hash), the versions, the pinned core commit, and screenshots of
the start screen, a game in play, and both end screens.
