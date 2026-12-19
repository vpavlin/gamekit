#pragma once
// A shooter bot (Rockcracker's own tests): aim at the nearest rock, fire while aligned, and back away
// when one gets close. Deterministic, and it only uses the rules' public picture, so it cannot cheat
// the check. (It is compiled into the native tests only — the WASM verifier carries the rules alone.)
#include "game.h"

namespace rockcracker {

constexpr int kBotEvery = 1;   // it decides every tick

int bot(const gk::Game& g);

}