#pragma once
// Stackfall's module surface on gk::Host: the shared methods (a claim game, or an endless one with
// {"scored": true}); frame() takes the pointer and the view's size, steers, and returns the
// picture projected to the view. Plain C++, so the Basecamp module, the tests and the harness share it.
#include <functional>
#include <memory>
#include "host.h"

namespace stackfall {
// dataDir: where the leaderboard and nickname live; transport: how scores travel (none: no leaderboard);
// claimer: how a win claims an RLN membership (none: no claiming).
std::unique_ptr<gk::Host> makeHost(std::function<std::string()> dataDir = nullptr,
                                   std::function<std::unique_ptr<gk::ScoreTransport>()> transport = nullptr,
                                   std::function<std::unique_ptr<gk::Claimer>()> claimer = nullptr);
}
