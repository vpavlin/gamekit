#include "basecamp_battleship_core_impl.h"
#include "bb_host.h"
#include "delivery_node.h"
#include "mp_delivery.h"
#include <memory>
#include <mutex>

using nlohmann::json;

namespace {

json err(const std::string& why) { return json{{"ok", false}, {"error", why}}; }

constexpr const char* kModule = "basecamp_battleship_core";

}  // namespace

struct BasecampBattleshipCorePrivate {
    std::mutex m;
    std::unique_ptr<bb::Host> host;
};

BasecampBattleshipCoreImpl::BasecampBattleshipCoreImpl() : d(new BasecampBattleshipCorePrivate) {}
BasecampBattleshipCoreImpl::~BasecampBattleshipCoreImpl() { delete d; }

namespace {
// Started on first use: the module's data directory is known once its context is ready.
bb::Host& getHost(std::mutex& m, std::unique_ptr<bb::Host>& slot, const std::string& dir) {
    std::lock_guard<std::mutex> l(m);
    if (!slot) {
        slot = std::make_unique<bb::Host>(
            dir,
            []() -> std::unique_ptr<gk::mp::Net> { return gk::mp::deliveryNet(kModule); },
            []() -> json { return gk::DeliveryNode::get(kModule).health(); });
    }
    return *slot;
}
}  // namespace

std::string BasecampBattleshipCoreImpl::snapshot() { return state(); }

std::string BasecampBattleshipCoreImpl::state() {
    bb::Host& h = getHost(d->m, d->host, instancePersistencePath());
    return h.state().dump();
}

std::string BasecampBattleshipCoreImpl::setName(const std::string& name) {
    bb::Host& h = getHost(d->m, d->host, instancePersistencePath());
    return json{{"ok", true}, {"name", h.setName(name)}}.dump();
}

std::string BasecampBattleshipCoreImpl::create() {
    bb::Host& h = getHost(d->m, d->host, instancePersistencePath());
    std::string why;
    if (h.create(why).empty()) return err(why.empty() ? "could not create a room" : why).dump();
    return h.state().dump();
}

std::string BasecampBattleshipCoreImpl::join(const std::string& code) {
    bb::Host& h = getHost(d->m, d->host, instancePersistencePath());
    std::string why;
    if (!h.joinRoom(code, why)) return err(why.empty() ? "could not join the room" : why).dump();
    return h.state().dump();
}

std::string BasecampBattleshipCoreImpl::start(const std::string& opponentPub) {
    (void)opponentPub;
    bb::Host& h = getHost(d->m, d->host, instancePersistencePath());
    return h.state().dump();
}

std::string BasecampBattleshipCoreImpl::place(const std::string& shipsJson) {
    bb::Host& h = getHost(d->m, d->host, instancePersistencePath());
    const json j = json::parse(shipsJson, nullptr, false);
    if (j.is_discarded() || !j.is_array()) return err("expected a JSON array of ships").dump();
    std::vector<bb::Ship> ships;
    for (const auto& x : j) {
        if (!x.is_object()) return err("bad ship").dump();
        bb::Ship s;
        s.type = x.value("type", -1);
        s.row = x.value("row", -1);
        s.col = x.value("col", -1);
        s.rot = x.value("rot", 0);
        ships.push_back(s);
    }
    std::string why;
    if (!h.place(ships, why)) return err(why.empty() ? "cannot place the fleet" : why).dump();
    return h.state().dump();
}

std::string BasecampBattleshipCoreImpl::shoot(const std::string& cell) {
    bb::Host& h = getHost(d->m, d->host, instancePersistencePath());
    int c = -1;
    try {
        size_t used = 0;
        c = std::stoi(cell, &used);
        if (used != cell.size()) c = -1;
    } catch (...) {
        c = -1;
    }
    if (c < 0 || c >= bb::kCells) return err("illegal cell").dump();
    std::string why;
    if (!h.shoot(c, why)) return err(why.empty() ? "cannot shoot" : why).dump();
    return h.state().dump();
}

std::string BasecampBattleshipCoreImpl::leave() {
    bb::Host& h = getHost(d->m, d->host, instancePersistencePath());
    h.leave();
    return h.state().dump();
}

std::string BasecampBattleshipCoreImpl::deliveryReconnect() {
    gk::DeliveryNode::get(kModule).reconnect();
    return json{{"ok", true}}.dump();
}
