#pragma once
// gamekit's own small libp2p node, for service discovery only. It speaks to discovery.h in the same calls
// as Basecamp's libp2p_module, over the same library, and exists for one reason: the module answers one call
// at a time, so a search of ten seconds holds up everybody else's calls (logos-libp2p-module#149, measured with
// 1.1.2 and 2.0.0). Once that's solved, a game can depend on the module and hand its calls to Discovery instead.
#include "discovery.h"
#include <memory>

namespace gk::rt {
// server: also keep adverts for others (a headless relay does; a player's Basecamp doesn't).
Discovery::Call libp2pNode(bool server);
}
