#include "tarmacaroni_core_impl.h"
#include "play.h"
#include "libp2p_node.h"
#include <mutex>

struct TarmacaroniCorePrivate {
    std::mutex m; std::unique_ptr<gk::rt::Room> g;
    gk::rt::Room& game(TarmacaroniCoreImpl* i, const std::string& dir) { (void)i; std::lock_guard<std::mutex> l(m); if (!g) g = std::make_unique<gk::rt::Room>(race::room(dir, gk::rt::libp2pNode(false))); return *g; }
};
TarmacaroniCoreImpl::TarmacaroniCoreImpl() : d(new TarmacaroniCorePrivate) {}
TarmacaroniCoreImpl::~TarmacaroniCoreImpl() { delete d; }
std::string TarmacaroniCoreImpl::lobby() { return d->game(this, instancePersistencePath()).lobby(); }
std::string TarmacaroniCoreImpl::command(const std::string& c) { return d->game(this, instancePersistencePath()).command(c); }
std::string TarmacaroniCoreImpl::frame(const std::string& i) { return d->game(this, instancePersistencePath()).frame(i); }
