# Tarmacaroni

Toy cars racing across a kitchen table, for up to eight, on gamekit's real-time network. Macaroni for kerbs, chilli to go
faster, olive oil to slip on. Three laps, then the next track.

It's also the example for a new real-time game: the SDK does everything that isn't racing (`docs/realtime.md`).

`core/src/race` the rules, tracks and bots; `core/src/play` what goes over the network; `ui/` the table, painted once a
track, and the cars. Tests: `core/test/run.sh`. Environment: `TARMACARONI_RELAYS`, `_NO_DISCOVERY`, `_PILOT` (drives by
itself), `_LOG`, `_PATH` (docs/realtime.md).
