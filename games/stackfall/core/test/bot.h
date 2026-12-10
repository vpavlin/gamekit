#pragma once
// A placement bot (Stackfall's own tests): it scores every rotation and column the current piece can
// reach, then walks to the best one — rotate, slide, drop. Deterministic, and it only uses the rules'
// public picture, so it cannot cheat the check.
#include "game.h"

namespace stackfall {

constexpr int kBotEvery = 1;   // a piece needs a sequence of actions, so it decides every tick

int bot(const gk::Game& g);

}
