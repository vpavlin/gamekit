# Proof of Present

Santa's sleigh flies over a snowy town, faster and faster, and presents go down the chimneys. A
single-player game on [gamekit](../../README.md); every night is a new town, made from the game seed.

- **↑ ↓** (or W S) change the height, **Space** drops a present, **L** shows or hides the aim line, **P**
  pauses, **Esc** goes home (an endless night's points count).
- A present keeps the sleigh's speed as it falls, so it has to be let go early. The dotted aim line is the
  way it would take now.
- A hit is worth 10 points, one more for every 10 px it fell, 5 more in the very middle, 10 more for a
  factory's tall stack; hits in a row multiply it, up to ×5. So flying high pays, but it is harder to aim
  and no height is safe from the geese; flying low is easy until a tower or a factory stands in the way.
- A miss costs the present and the row. The sack holds 12; every fifth hit in a row finds one more.
  A smoking chimney burns a present, and a house that has one doesn't want another. An empty sack ends the
  night, and so do three crashes. A crash also slows the sleigh by a quarter of the pace it had. Ten hits in a
  row mend one crash.
- **For a membership**: 60 presents delivered *and proven*: every two ask for one proof of work, found
  while you fly. A win takes 60 s at least, about a minute and a half with a steady hand.
- **Endless**: no goal; the points are the score on the leaderboard. One proof for every four presents, and
  points stop while eight proofs are owed.

The speed is `44 + 120·pace/(pace + 10800) + pace/400` units a tick (16 units = 1 px, 30 ticks a second): 1.5
times the first speed after a minute, 3 times after six, and never done. Towers and factories come after the
first twelve houses, geese after 25 seconds, and both get more frequent.

| Path | What |
|---|---|
| `core/` | `chimney_core` Basecamp module: the rules (`src/chimney.*`), its module surface (`src/chimney_host.*`, on `gk::Host`) and the Basecamp module that forwards to it; `gk/` is the vendored SDK |
| `core/test/run.sh` | the rules one by one, bot games on the test kit, endless scores, claim size, the module surface |
| `ui/` | `chimney` Basecamp view (QML): `Main.qml`, `House.qml` (each house drawn once, from the core's own measures) |
| `art/make.py` | writes the SVGs next to it and renders them to `ui/qml/img` and the icons (needs `rsvg-convert`) |
| `verifier/` | the rules as a WASM verifier (`build.sh`) and recorded games (`vectors.json`) |

An input is `direction + 3 × press number`: the view counts how often Space went down, so a quick tap between
two frames isn't lost, a held key is one present, and a press costs the record one entry.
