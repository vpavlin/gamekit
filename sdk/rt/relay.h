#pragma once
// The gaming relay. It introduces players to a room's host so they can connect directly, carries
// their packets when they can't, and lists the rooms that are open. It can't read or change the
// games: players seal their packets for each other (node.h).
//
// It needs a UDP port the internet can reach, and nothing else. The same class runs headless
// (relay/) and inside a game in Basecamp (RelayRunner, below).
#include "proto.h"
#include <atomic>
#include <map>
#include <mutex>
#include <set>
#include <thread>

namespace gk::rt {

struct RelayConfig {
    std::string name = "gamekit relay";
    int maxRooms = 200, maxLinks = 500;
    int roomsPerIp = 8, linksPerIp = 32, linksPerRoom = 64;     // one address can't take it all (a school or a mobile network shares one)
    int linkBytesPerSec = 48 * 1000;         // each way: three times what a full arena shooter needs, and no use for films
    int ipBytesPerSec = 250 * 1000;          // what one address may send in all: a host with a full match needs half
    int64_t totalBytesPerSec = 12 * 1024 * 1024;
    bool open = true;                        // false: only the hosts and games below
    std::set<std::string> hosts;             // host keys, hex
    std::set<std::string> games;             // game ids; empty: any
};

// carried, direct: minutes players spent in a match they met through us, with their game going through us, or straight to
// the host (then we only hear a ping a second). Totals, kept nowhere else: nobody's own.
struct RelayStats { int rooms = 0, links = 0; uint64_t bytes = 0, packets = 0, dropped = 0, joins = 0, carried = 0, direct = 0; };

class Relay {
public:
    // probe: a second wire (another port) for reachability checks; may be null.
    Relay(Wire& w, RelayConfig cfg, Wire* probe = nullptr);
    void poll(int64_t now);                  // everything waiting on the wire, and expiry
    RelayStats stats() const;
    // Where the internet knows us, once known. Hosts sign the relay they mean, so a crooked relay can't pass a
    // host's words on to us as its own.
    void self(const Addr& a) { std::lock_guard<std::mutex> l(m_); self_ = a; }
    void others(const std::vector<Addr>& up) { std::lock_guard<std::mutex> l(m_); others_ = up; }     // relays to tell players about
    void configure(const RelayConfig& c);    // open rooms stay
    uint64_t probed() const { std::lock_guard<std::mutex> l(m_); return probed_; }     // the last kProbe that got in from outside
private:
    struct Room { uint64_t id; uint8_t key[32]; std::string game, name, info; uint8_t players, max, flags; uint16_t rtt; Addr at; int64_t seen, since; std::vector<Addr> locals; };
    struct End { Addr at; double budget = 0; int64_t refill = 0; };
    struct Link { uint64_t room, nonce; End a, b; int64_t seen, since; bool met = false; uint64_t minute = 0; };    // a: the player, b: the host
    void on(const Addr& from, const Bytes& b, int64_t now);
    uint64_t cookie(const Addr& a, int64_t slot) const;
    bool known(const Addr& a, uint64_t c, int64_t now) const;
    void hello(const Addr& to, uint64_t nonce, int64_t now);
    void send(const Addr& to, const Writer& w) { w_.send(to, w.b.data(), w.b.size()); }
    bool allowed(const uint8_t key[32], const std::string& game) const;
    static bool sameHome(const Room& q, const Addr& a);
    bool meant(const Addr& a, int64_t now);
    bool spend(End& e, size_t n, int64_t now);
    void dropRoom(uint64_t id);
    Wire& w_; Wire* probe_; RelayConfig cfg_;
    uint8_t secret_[16];
    std::map<uint64_t, Room> rooms_;
    std::map<uint32_t, Link> links_;
    std::map<std::pair<Addr, uint64_t>, uint32_t> byJoin_;
    std::map<uint32_t, End> sent_;           // per address: what it may still send
    std::map<uint32_t, std::pair<int64_t, int>> work_;     // per address: signatures and lists this second
    double total_ = 0; int64_t totalAt_ = 0, sweep_ = 0, minute_ = 0;
    RelayStats st_; uint64_t probed_ = 0; std::vector<Addr> others_, locals_; Addr self_; int64_t localsAt_ = 0;
    mutable std::mutex m_;
};

// A relay on its own thread and port.
class RelayRunner {
public:
    ~RelayRunner() { stop(); }
    bool start(uint16_t port, const RelayConfig& c, std::string& why);
    void stop();
    bool running() const { return (bool)relay_; }
    uint16_t port() const { return port_; }
    uint64_t probed() const { return relay_ ? relay_->probed() : 0; }
    void self(const Addr& a) { if (relay_) relay_->self(a); }
    void others(const std::vector<Addr>& up) { if (relay_) relay_->others(up); }
    void configure(const RelayConfig& c) { if (relay_) relay_->configure(c); }
    RelayStats stats() const { return relay_ ? relay_->stats() : RelayStats(); }
private:
    std::unique_ptr<Wire> w_, p_; std::unique_ptr<Relay> relay_; std::thread t_; std::atomic<bool> stop_{false}; uint16_t port_ = 0;
};

int64_t steadyNow();
}
