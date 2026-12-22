# Ohmageddon

An electric arena shooter for up to eight, on gamekit's real-time network. Open it, see who's playing, join.

- **Blaster** and **taser** are always with you; **railgun** and **EMP** wait in the arena. The taser stuns, an
  EMP throws people about, eats insulation and jams whoever it hits.
- First to 20 or five minutes, then the next round. Bots keep you company until people come.
- *Friends only* matches aren't listed: send the code.

`core/` rules and bots (`arena`), netcode (`play`), the module (`game`); `ui/` the view; `map/` the arena
as data (`map.py`), its picture (`arena.frag.in`, one shader; Basecamp has no 3D module) and `film.sh`,
which makes a smooth video of a recorded match. After changing the map or the shader: `map/build.sh`.

Tests: `core/test/run.sh`. For tests with real sockets, `core/test/player.cpp` plays without a picture.
Environment: `OHMAGEDDON_RELAYS`, `OHMAGEDDON_NO_DISCOVERY`, `OHMAGEDDON_PILOT` (plays by itself),
`OHMAGEDDON_LOG` (a line of numbers a second), `OHMAGEDDON_TAPE` (for `film.sh`), `OHMAGEDDON_PATH`
(`direct` or `relay` only).
