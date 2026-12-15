# Porting an existing game to gamekit

How [Logos Ski](https://github.com/uNexpectedR/logos-ski) moved to gamekit, as a recipe. It was a
pure QML and JavaScript game of about 2,800 lines, half of them networking for its leaderboard.
Each step is one commit in the [port](https://github.com/vpavlin/logos-ski/commits/gamekit), so you can read them side by side. The [guide](guide.md) has
the details of every interface.

**Does your game fit?** gamekit is for one player whose game is a sequence of inputs. It has no
two-player matches. It can't hide anything from the player either: a card game's deck comes from a
seed the player's own machine knows.

## 1. The rules, in C++ with integers

The biggest step. Take the function that advances the game and everything it calls; leave drawing behind.

- **A fixed tick instead of `dt`.** Ski ran `step(state, 0.016)`; it now has 60 ticks a second. Turn
  durations into ticks (a 0.58 s hop is 35).
- **Integers instead of floats.** Pick units that make the arithmetic exact. In Ski a position is in
  1/3840 px and a speed in 1/64 px/s, so a speed *is* the distance per tick.
- **`rng.below(n)` instead of `Math.random()`**, and one draw per statement: the order of two draws in
  one call's arguments differs between compilers.
- **Nothing from the window.** Ski's slope was the window's size, and a wide window had a second
  path, so players weren't on the same game. Fix the size and scale the picture.
- **Remove test keys and cheats.** Ski's T key jumped ahead, and added points.
- **A key press is an edge.** Inputs repeat every tick, so compare with the last one or a held key hops forever. Comparing
  is not enough for an action that must happen once per press (a press can be replaced before a tick sees it): give it a
  press number, as in [build-a-game.md, step 3](build-a-game.md#step-3-input-held-and-one-shot).
- **Choose what earns a chunk** of proof of work. In Ski it's a lambda: its points count when the proof arrives.
- **Every way to end is an input or a rule.** Pressing R to finish became an input bit, so a replay ends there too.

**Name the numbers that set the difficulty** and keep them together, as `core/src/ski.h` does, with a note that
changing one means raising `rulesVersion`: old recordings don't replay under new rules. A refactor that only
names numbers leaves the verifier byte-identical, which is a good way to check it.

**Then compare the two versions.** Run the old rules and the new ones with the same inputs on an empty
level, then thousands of times with random ones, and compare the averages. Ski's positions matched to
the pixel and its averages within 5 %. Do this before any balancing.

## 2. The module surface, a bot, and tests

`ski_host.cpp` turns the view's keys into an input and a frame into JSON. **Send the fields your drawing
code already reads**: Ski's `draw.js` didn't change by a line.

A bot that copies the game and tries each move a second ahead takes 30 lines, and it finds balance
problems: Ski's could chain boosts until the time limit, which the original rules allow too.

A game without a win needs one for the claim tests. Ski has an optional goal, off by default.

## 3. The verifier

Two small files (`verifier/`). `compare.js` checks that the WebAssembly and native builds agree.

## 4. The core module

One forwarding line per method, plus `delivery_module` and `rln_module` as optional dependencies.

## 5. The view

Delete the rules, the leaderboard and the networking; ask for frames instead. Ski's `Main.qml` went from
1,463 lines to 320. Use `GameShell.qml` if a run can be won. If it always ends in a loss, keep your own
screens, as Ski and Bubble do: GameShell offers to post a score only after a win.

- Start with `newGame({"scored": true})`, so a run that ends without a win is checked too.
- Keep up to three frame calls in flight for a smooth 60 frames a second.
- If a card takes a name, test the keyboard on the **second** run. Ours gave the keys back to the hidden name
  field on restart, so the arrows died: set the new screen before you clear the old one's state, and check
  again before focusing. Screenshots don't show this. Press keys.
- Show the proof of work somewhere. It's usually over in seconds, and players wonder what it was.
- Send a tap for about 90 ms, or a quick one is lost between two frames.

## Check it

`sdk/check-game.sh path/to/game` wants `core/`, `verifier/` and `ui/` in one directory. If your view is at
the top of the repository, as Ski's is, make a directory of links. Then try the packages in Basecamp, and
[submit the game](submit.md).

A package installed from a file doesn't bring its optional modules, so install `delivery_module` too when
you test that way. From a repository it comes along.
