# Real-time multiplayer: gk::rt

For games where a tenth of a second matters: shooters, racing, anything that moves. Turn-based games keep
`gk::mp` (docs/multiplayer.md): it plays over Logos Delivery and needs nobody online at the same time.

**What you get:** a list of matches people have open, joining one with a click or a friend's code, and a
connection to its host that is direct when the two networks allow it and goes through a relay when they
don't. `games/ohmageddon` uses all of it.

| | `gk::mp` | `gk::rt` |
|---|---|---|
| Carries | moves, seconds apart | anything, 60 times a second |
| Travels over | Logos Delivery | UDP, straight or through a relay |
| Who decides | rules everybody replays | the host |
| Players online together | not needed | yes |
| Provable results, claims | yes | no |

## How a match comes together

1. **Relays** are found through Logos service discovery (`/gamekit/relay/1`), in the same house (a broadcast),
   or by address. Found ones are remembered. The first time usually takes 10 to 20 seconds, later starts are instant.
   A relay's announcement is a signed record at Logos' discovery nodes (`/logos/service-discovery/1.0.0`, libp2p over TCP),
   with its address inside. Matches and games never go that way.
2. **The host** opens a room on up to three nearby relays and repeats it every 2 s. A room's id is a hash of
   the host's key and the game, so nobody else can take it.
3. **A player** lists the rooms and joins one. The relay links the two and tells each where the other is.
4. **Both write to each other at once**, on every path: through the relay, to the public address (which opens
   most home routers) and to addresses inside the same home. The first answer starts the game, usually
   within 0.2 s. A direct path takes over as soon as it is proven, and the relay stays as a spare.
5. **If a path dies** the other takes over (0.7 s of silence, measured). If the relay dies, another one does
   (about 1.6 s). A direct match doesn't need relays any more.

Packets are sealed between player and host (X25519, ChaCha20-Poly1305, fresh keys per connection; the
player checks the host's key against the room id). A relay sees addresses and sizes, not the game.

## Making a game

`games/tarmacaroni` (toy cars, about 300 lines of core and 130 of view) is the one to copy; `games/ohmageddon` shows the
rest. A game writes its rules, what goes into a packet, and its picture. The SDK has everything around that:

| Part | What it does |
|---|---|
| `sdk/rt/room.h` | The core module behind `lobby()`, `command()` and `frame()`: a thread, hosting, practice, joining, leaving, closed tabs, test logs. You bring a `HostGame` and a `PlayerGame` |
| `sdk/rt/feel.h` | Your own body at once (`Own`, `Glide`), others evenly (`Timeline`, `Track`), inputs that can't outrun time (`Hands`), fixed steps (`Beat`) |
| `sdk/qml/RtShell.qml` | The view's root: open matches, codes, the relay switch, standings, chat, the Esc menu, the frame loop, holding the mouse. Your drawing goes inside |
| `sdk/rt/online.h` | One level down: rooms, relays, sealed connections. For a game that wants something else than a `Room` |

How a match runs: the host steps the game 60 times a second and sends each player a snapshot 30 times a second: the
host's time, the number of the last input it has used, that player's own body in full, and the others. A player sends its
last five inputs every step. On a snapshot: `Timeline::arrived`, `Own::settle`, `Glide::moved`, and the others go into
their `Track`s. The step function must be the same code on both sides.

`sdk/vendor.sh games/NAME/core --rt` and `sdk/vendor.sh games/NAME/ui --rt` copy the parts in (`--check` in tests).

What `RtShell` reads from a frame, besides what your picture needs: `rv` (a number that changes with the roster), `roster`
when the view's `rv` is old (`[{id, name, color, bot, score, deaths, ping, me}]`, best first), `feed` (`[{chat, by, byC}]`,
`{join}`, `{left}` or `{by, byC, who, whoC, mine, me}`), `pause` and `left` between rounds, `late` (ms since the last news).

## Going lower

Copy it into your core: `sdk/vendor.sh games/NAME/core --rt` (then `--rt --check` in tests). See
`games/ohmageddon/core/flake.nix` for libp2p, which service discovery needs.

```cpp
#include "online.h"
#include "libp2p_node.h"

gk::rt::Node::Events ev;
ev.opened  = [&](int peer) { ... };                                    // hosting: 1, 2, 3…; joining: 0 is the host
ev.closed  = [&](int peer, const std::string& why) { ... };            // why is fit to show
ev.message = [&](int peer, const uint8_t* p, size_t n, bool reliable) { ... };
gk::rt::Online net({"mygame", instancePersistencePath(), gk::rt::libp2pNode(false)}, ev);

// one thread, together with your game:
while (running) { net.wait(3); net.poll(); step(); }

net.lobby();                                   // JSON for the menu: rooms, relays, name, the relay switch
net.command({{"do", "relay"}, {"on", true}});  // and what the menu asks for (online.h lists them)
net.node().host({"mygame", "Ada's match", "first to 20", 1, 8});
net.node().join(*net.room(id));                // or net.node().joinCode(code, "mygame")
net.node().send(peer, bytes, false);           // unreliable: may be lost. true: arrives once, in order
```

At most 1100 bytes a message. Everything a peer sends is untrusted: check lengths, numbers and names
(`gk::rt::Reader`, `cleanText`), and draw names with `textFormat: Text.PlainText`.

What makes it feel fast (Ohmageddon's `play.cpp` shows each):

- Your own player moves at once; the host's word corrects it later (prediction).
- Others are drawn a moment late, between two known positions (25 to 200 ms, by how even the line is).
- The host judges a shot by what the shooter saw then (at most 300 ms back).
- Commands and events are repeated in the next few packets, so one lost packet costs nothing.
- Mouse look happens in the view and never waits for the core.

## Relays

Anyone can run one. It needs a UDP port the internet can reach (47700), and no account.

- **In Basecamp:** switch on "Help others connect" in the game. Other relays knock on the port from outside,
  and only if that works is it advertised. Settings: port, name, public address.
- **Headless:** `nix run "github:vpavlin/gamekit?dir=relay" -- --name "my relay"`. See `relay/README.md`.

A relay limits rooms, links and bandwidth, in all and per address, can be kept to certain hosts or games, and
answers strangers with no more bytes than they sent, so it can't be turned on somebody else. Players and hosts
send their game only to an address that has proven it receives there. Only relays that have answered are remembered.

What to know:

- Players who connect directly see each other's internet address, and a relay sees everyone's. Addresses inside a
  home are shown only to players in that home.
- A relay can't tell what it carries: packets are sealed, and a game's name is only what an app says it is. So
  `--allow-game` keeps out honest strangers, not dishonest ones. What holds is how little one address gets (384 kbit/s a
  player, 2 Mbit/s in all) and `--allow-host`, which goes by the host's key.
- A relay can lie about a room in its list (name, players) or leave it out. It can't take the room's place: the
  player checks the host's key.
- A code names one relay. If that one is silent, the player asks the others it knows. A code from a relay that only
  the host's home can reach says so (`homeCode` in the lobby).
- The host lets go of a player who connects and sends nothing for ten seconds: say hello first.

## Testing

- `sdk/test/rt.sh`: a pretend internet (`rt_sim.h`) with home routers, strict ones, loss, dying and lying
  relays; then `rt_attack.cpp`: attacks that worked once (crashing a host, aiming a game at a stranger, one
  person filling a relay or a match, crooked and stalling relays, false adverts); and `rt_discovery.cpp`. A new one belongs there with its fix. `SAN=address,undefined` or `SAN=thread` for sanitizers. Test your own game on it too:
  `games/ohmageddon/core/test/play_test.cpp`.
- `<GAME>_RELAYS=host:port,…` adds relays; `<GAME>_NO_DISCOVERY=1` turns discovery off.

## Limits, for now

- IPv4 only. Two strict routers (some mobile networks) always need a relay.
- The host is trusted, and when they leave, the match ends.
- No payment for relays yet; a relay can be open or keep a list.
- libp2p_module 1.1.2 gives up on lookups after 10 s and holds up its other callers meanwhile, so
  `libp2p_node` runs a small node of its own. When a release waits long enough, `Discovery` can use the
  module instead: both take the same calls.
