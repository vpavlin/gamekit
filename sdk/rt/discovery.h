#pragma once
// Finding relays, and being found: Logos service discovery (libp2p_module's disco* calls), so nobody
// keeps a list and anyone can run one. A relay's advert carries 8 bytes that matter: its UDP address.
// Adverts are only a hint: a relay counts once it has answered a hello (node.h).
//
// Everything runs on a thread of its own: a lookup can take ten seconds. What was found is kept in a
// file, so the next start has relays at once.
#include "wire.h"
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <nlohmann/json.hpp>

namespace gk::rt {

struct DiscoveryStatus { std::string state = "off"; int found = 0; bool advertised = false; int64_t lookups = 0, hits = 0; int64_t lastHitMs = 0; std::string error; };

class Discovery {
public:
    // One call to libp2p_module: method and its arguments -> {"success", "value", "error"} (null: no module).
    using Call = std::function<nlohmann::json(const std::string& method, const nlohmann::json& args, int timeoutMs)>;
    struct Config {
        std::string service = "/gamekit/relay/1";
        // The Logos Delivery fleets keep adverts for any service.
        std::vector<std::string> bootstrap = defaultBootstrap();
        std::string cacheFile;           // "" = none
        std::string listen = "/ip4/0.0.0.0/tcp/0";
        int everyMs = 20000;
        int hurry = 8;                   // this many lookups one after another before everyMs applies
        int atOnce = 3;                  // overlapping lookups while nothing is found (one takes half a minute)
    };
    static std::vector<std::string> defaultBootstrap();      // "<multiaddr>/p2p/<peer id>"

    Discovery(Call call, Config c);
    ~Discovery();
    void advertise(const Addr& at);      // {} stops
    std::vector<Addr> relays() const;    // the ones that ever answered first; includes the cache's
    void answered(const Addr& at);       // it's really there: only such relays are remembered in the file, and they aren't crowded out
    DiscoveryStatus status() const;

    static std::string encode(const Addr& a);                 // the advert's data (hex text: it crosses JSON)
    static bool decode(const std::string& data, Addr& a);
private:
    void run();
    bool bringUp();
    void load(); void save(); int look();
    nlohmann::json call(const char* m, const nlohmann::json& a, int ms, std::string* why = nullptr);
    Call call_; Config c_;
    mutable std::mutex m_; std::condition_variable cv_; std::atomic<bool> stop_{false};
    bool take(const Addr& a, int64_t t);      // with m_ held
    std::map<Addr, int64_t> seen_; std::set<Addr> good_; bool dirty_ = false; Addr want_, have_; DiscoveryStatus st_;
    std::thread t_; std::vector<std::thread> more_; std::atomic<int> hits_{0};
};

}
