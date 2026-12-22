#pragma once
// gamekit's own small libp2p node, for service discovery only. It speaks to discovery.h in the same calls
// as Basecamp's libp2p_module, over the same library, and exists for two reasons: a lookup for a rare
// service takes 20 to 40 seconds and the module (1.1.2) gives up on it after 10; and the module has one
// node and answers one call at a time, so our waiting would hold up everybody else's.
#include "discovery.h"
#include <memory>

namespace gk::rt {
// server: also keep adverts for others (a headless relay does; a player's Basecamp doesn't).
Discovery::Call libp2pNode(bool server);
}
