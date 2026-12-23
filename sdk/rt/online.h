#pragma once
// Everything a real-time game needs around its own play: the rooms people have open, hosting and
// joining, the relays (found through service discovery, in the house, or typed in), this player's
// settings, and the switch that runs a relay in this very Basecamp while they play.
//
//   gk::rt::Online net({"mygame", dataDir, gk::rt::libp2pCall("mygame_core")}, events);
//   loop: net.poll();                                  // on one thread, with your game
//   net.lobby()  -> JSON for the view                  net.command({"do": "host", ...}) from the view
#include "discovery.h"
#include "node.h"
#include "relay.h"
#include <nlohmann/json.hpp>

namespace gk::rt {

struct OnlineOptions {
    std::string game;                    // its id, as rooms carry it
    std::string dir;                     // where settings live; "" = nowhere (tests)
    Discovery::Call libp2p;              // null: no service discovery
    std::string envPrefix = "GK";        // <PREFIX>_RELAYS="host:port,..." and <PREFIX>_NO_DISCOVERY=1, for tests
    std::string service = "/gamekit/relay/1";
};

class Online {
public:
    Online(OnlineOptions o, Node::Events ev);
    ~Online();
    void poll();                         // call often; never blocks
    void wait(int ms) { wire_->wait(ms); }
    Node& node() { return *node_; }

    std::string name() const { return s_.value("name", std::string()); }
    // {"rooms": [{id name info players max open ping}], "relays": [...], "discovery": {...}, "relay": {...}, "code", "name", "listed"}
    nlohmann::json lobby() const;
    // {"do": "name", "name"} | {"do": "view", "v": {anything the view wants kept}} | {"do": "relay", "on", "port"?, "title"?, "open"?, "hosts"?, "public"?} | {"do": "addRelay", "at"} | {"do": "removeRelay", "at"}
    // -> {"ok"} or {"ok": false, "error"}; anything else is the game's. Joining and hosting: node().
    nlohmann::json command(const nlohmann::json& c);
    const RoomInfo* room(const std::string& idText);     // from the last lobby()

private:
    void save(); void startRelay(); void tickRelay(int64_t now);
    OnlineOptions o_; nlohmann::json s_;                 // the settings
    std::unique_ptr<Wire> wire_; std::unique_ptr<Node> node_; std::unique_ptr<Discovery> disc_; RelayRunner relay_;
    mutable std::vector<RoomInfo> rooms_;
    std::string relayWhy_, reach_ = "off"; uint64_t probe_ = 0; int64_t probeAt_ = 0, probeOk_ = 0, probeFrom_ = 0, took_ = 0; Addr told_;
};

}
