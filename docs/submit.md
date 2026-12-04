# Getting a game into the Logos Arcade

The Arcade has two lists. The **directory** (`arcade/index`) is what it shows: your game's name,
icon and blurb, and the WASM verifier its scores are checked with. The **repository**
(`arcade/repo`) is a Basecamp package repository: people add it once, and every approved game
installs with one click. We mirror approved packages there.

## What to send

Press *propose a game* in the Arcade (the form opens in WhisperBox and only the maintainers can read it), or open
an [issue](https://github.com/vpavlin/gamekit/issues/new), with:

- the game's name, one line about it and a short blurb, the controls, and a 256×256 icon;
- the source: a public repository and the exact commit to review;
- its core and view package names (`mygame_core`, `mygame`) and its licence. **We redistribute the
  packages**, so say that we may;
- the verifier's sha256 for each rules version, and where the `.wasm` is published;
- how scores rank (`lowerIsBetter`, the unit) and the `params` they are played under;
- that the game is yours: your own art, music, names and design, or ones you may use. We don't list
  copies of existing games;
- whether you'd like our gifter to pay RLN memberships for wins (a separate decision, see the
  [guide](guide.md#getting-allowlisted)).

## What we check

Installing a game runs its native code on the player's machine, so this is a code review and not
only a playtest.

1. `sdk/check-game.sh` passes: its own icon, new versions, tests, current SDK copy, every mode costs proof of work, a
   verifier without imports that agrees with the native rules. Send the [definition of done](build-a-game.md#3-definition-of-done) with it.
2. The verifier builds from your commit to the sha256 you sent.
3. We read the core and the view: what it opens, sends and stores, and that it uses nothing it doesn't need.
4. We play it.
5. We build the packages **from the reviewed commit** for linux-amd64, linux-arm64 and, when a runner is
   available, darwin-arm64. We mirror our build, not an uploaded binary.

Every update goes through the same review, for what changed.

## For maintainers: after the thumbs up

1. Build from the reviewed commit with the *Platform modules* workflow (linux-arm64, darwin-arm64) and
   `nix build …#lgx-portable` (linux-amd64), then merge each module's packages into one with `lgx merge`.
2. Add the game to `arcade/index/games.json`, with the repository below in `repos`, and bump `seq`.
3. Approve and publish the packages:

   ```
   arcade/repo/mirror.py add mygame --source github.com/them/mygame@<commit> mygame_core.lgx mygame.lgx
   arcade/repo/mirror.py publish
   ```
4. Sign the directory (`arcade/index/sign.py KEY`), commit, push, then `arcade/repo/mirror.py verify`.

`mirror.py` pins every package by sha256 and copies it to our own release, so it can't change after
approval. It refuses a package that isn't the game's own app or core, a name the official catalogue
uses, a dependency the repository doesn't hold, changed bytes under an approved version, and
packages without both Linux platforms. It can't tell whether code is malicious: step 3 of the review does that.

To take a game down: `mirror.py remove NAME` for its view, then its core, `publish`, remove it from the
directory, sign, push, and delete its files from the `arcade-repo` release. Installed copies stay
on people's machines: removing it stops new installs only.

Repository URL: `https://arcade.vpavlin.xyz/logos-repo.json`
