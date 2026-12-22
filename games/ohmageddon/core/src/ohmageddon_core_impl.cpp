#include "ohmageddon_core_impl.h"
#include "game.h"
#include "libp2p_node.h"
#include <mutex>

struct OhmageddonCorePrivate {
    std::mutex m; std::unique_ptr<gk::rt::Room> g;
    gk::rt::Room& game(OhmageddonCoreImpl* i, const std::string& dir) { (void)i; std::lock_guard<std::mutex> l(m); if (!g) g = std::make_unique<gk::rt::Room>(arena::room(dir, gk::rt::libp2pNode(false))); return *g; }
};
OhmageddonCoreImpl::OhmageddonCoreImpl() : d(new OhmageddonCorePrivate) {}
OhmageddonCoreImpl::~OhmageddonCoreImpl() { delete d; }
std::string OhmageddonCoreImpl::lobby() { return d->game(this, instancePersistencePath()).lobby(); }
std::string OhmageddonCoreImpl::command(const std::string& c) { return d->game(this, instancePersistencePath()).command(c); }
std::string OhmageddonCoreImpl::frame(const std::string& i) { return d->game(this, instancePersistencePath()).frame(i); }
