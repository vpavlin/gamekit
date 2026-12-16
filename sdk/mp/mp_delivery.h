#pragma once
// gk::mp over this process's Logos Delivery node (gk::DeliveryNode, sdk/gk/delivery_node.h). For a
// module only: it needs the Logos SDK, so list mp_delivery.cpp (and gk/delivery_node.cpp) in the
// module's build, not in the SDK's tests.
//
//   gk::mp::LivePlayer p(spec, key, gk::mp::deliveryNet("mygame_core"), dataDir);
//   p.with([&](gk::mp::Player& pl) { pl.join(room); });
//
// Delivery calls back on its own threads: LivePlayer queues those and feeds its Player from one thread.
// A Core node doesn't hand a module the messages its node sent; an Edge node does. Either way the
// player holds its own messages before they go out, so an echo is only a duplicate.
#include <memory>
#include <string>
#include "mp.h"

namespace gk::mp {

// The room topics on the Delivery node; history() pages DeliveryNode::history back past its cap.
// me: the calling module's name.
std::unique_ptr<Net> deliveryNet(const std::string& me);

}
