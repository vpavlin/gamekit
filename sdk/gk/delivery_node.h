#pragma once
// This process's hold on the Basecamp's one Logos Delivery node. Loam's lifecycle handling
// (delivery_transport.hpp, vendored, no Loam needed) run by one thread: it creates the node or joins the
// one another app made, waits for nodeStarted, keeps the topics subscribed, dials again when there are no
// peers, notices a Delivery that stopped answering or was replaced, and measures (delivery_health.h).
// Needs the Logos SDK (logos_lp_client.h): list delivery_node.cpp only in the module's build.
#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace gk {

class DeliveryNode {
public:
    using OnMessage = std::function<void(const std::string& hash, std::vector<unsigned char> bytes)>;
    // The process's node, started on first use. me: the calling module's name (the first one counts).
    static DeliveryNode& get(const std::string& me);

    // Listen on a content topic; kept subscribed until leave(). Returns a handle for leave().
    uint64_t join(const std::string& topic, OnMessage on);
    void leave(uint64_t handle);
    // Subscribed on a running node? Else why not, for people.
    bool up(const std::string& topic, std::string& status);

    // True = accepted, and why is the id for outcome(); it isn't delivered yet. False: why not.
    bool send(const std::string& topic, const std::vector<unsigned char>& bytes, std::string& why);
    // "" = not known yet, "sent" = it reached the network, else what went wrong (with RLN's own reason).
    std::string outcome(const std::string& id);
    // What the network's Store nodes have for a topic since then, newest first. False if none answered.
    bool history(const std::string& topic, int64_t sinceMs, const OnMessage& on);
    // One stretch of it, for paging past that cap (gk::mp's catch-up): sinceMs <= timestamp <= untilMs
    // (unix ms; untilMs 0 = now), newest first, at most about 450, each with its timestamp (unix ms).
    // Returns how many came, -1 if none answered; more = the Store holds older ones in the stretch.
    using OnStored = std::function<void(const std::string& hash, std::vector<unsigned char> bytes, int64_t atMs)>;
    int history(const std::string& topic, int64_t sinceMs, int64_t untilMs, const OnStored& on, bool& more);

    std::string rln();          // "Ready (active membership)", "" = unknown
    nlohmann::json health();    // {"light", "text", "fix", "peers", "node", "version", "storeSecs", "log": [...]}
    void reconnect();           // stop and start the node, for a person who pressed the button

private:
    explicit DeliveryNode(std::string me);
    struct Impl;
    Impl* d;                    // lives as long as the process
};

}
