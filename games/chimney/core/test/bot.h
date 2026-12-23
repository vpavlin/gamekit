#pragma once
// Proof of Present's bot: plays the game for the tests (sdk/test/testkit) and drives the view harness
// (sdk/harness). It tries each height a second and a half ahead on a copy of the game, and lets a
// present go when the fall would end in a free chimney.
#include "game.h"

namespace chimney {
int bot(const gk::Game& g);
constexpr int kBotEvery = 2;   // decides every N ticks
}
