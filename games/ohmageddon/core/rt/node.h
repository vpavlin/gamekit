#pragma once
// A player's end of real-time multiplayer: it finds relays' rooms, hosts one or joins one, and keeps a
// sealed connection to each peer on the best path there is: straight when the two networks let it,
// through a relay when they don't, changing over without the game noticing.
//
// Topology: a star. One player hosts and the others connect to them. Everything runs in poll(), on
// the caller's thread; time is passed in (milliseconds, any steady clock).
#include "proto.h"
#include <deque>
#include <functional>
#include <map>
#include <optional>

namespace gk::rt {

struct RelayInfo {
    Addr at; std::string name; int rtt = -1; int rooms = 0, links = 0;
    bool up = false, allowlist = false, lan = false;
    Addr you;                            // our address as it sees it
    std::string refused;                 // why it won't list our room ("" = it does, or we don't host)
};
struct RoomAd { std::string game, name, info; int players = 1, max = 8; bool priv = false, open = true; };
struct RoomInfo {
    uint64_t id = 0; uint8_t key[32] = {0}; std::string name, info; int players = 0, max = 0; bool open = true;
    int ping = -1;                       // through the best relay; a direct path is usually faster
    std::vector<Addr> relays;            // best first
    std::string idText() const;
};
struct PeerStats { bool open = false, direct = false; Addr via; int rtt = -1; float loss = 0; uint64_t bytesIn = 0, bytesOut = 0; int switches = 0; };

class Node {
public:
    struct Events {
        std::function<void(int peer)> opened;        // a player who then sends nothing for ten seconds is let go: say hello first
        std::function<void(int peer, const std::string& why)> closed;
        std::function<void(int peer, const uint8_t* p, size_t n, bool reliable)> message;
    };
    static constexpr size_t kMaxMessage = 1100;

    // seed: 32 random bytes that make this player's room key. Keep them and your room keeps its id.
    Node(Wire& w, const uint8_t seed[32], Events ev);

    void addRelay(const Addr& a);
    void hintRelay(const Addr& a) { hint(a); }       // somebody says there's one: a few hellos, and forgotten if it doesn't answer
    void removeRelay(const Addr& a);
    std::vector<RelayInfo> relays() const;           // nearest first
    std::vector<Addr> publicRelays() const;          // the ones that answer now, for relays to pass on

    void browse(const std::string& game);            // "" stops
    std::vector<RoomInfo> rooms() const;             // fullest first

    void host(const RoomAd& ad);                     // or change the ad
    void unhost(const std::string& why = "the host left");
    bool hosting() const { return ad_.has_value(); }
    int listedOn() const;                            // relays that list the room now
    std::string code() const;                        // what a friend types to join; "" until a relay has us
    static bool homeCode(const std::string& code);   // its relay has a private address: it only works on this network
    static bool readCode(const std::string& s, uint64_t& id, Addr& relay);

    void join(const RoomInfo& r);                    // peer 0 opens, or closes with why
    bool joinCode(const std::string& code, const std::string& game);
    void leave(int peer, const std::string& why = "left");

    // Unreliable: may be lost, never late behind an older one. Reliable: arrives once and in order.
    bool send(int peer, const uint8_t* p, size_t n, bool reliable);
    bool send(int peer, const Bytes& b, bool reliable) { return send(peer, b.data(), b.size(), reliable); }
    PeerStats stats(int peer) const;
    int peers() const { return (int)conns_.size(); }
    std::vector<int> peerIds() const { std::vector<int> v; for (auto& [p, c] : conns_) v.push_back(p); return v; }      // a number is never used twice

    // Ask other relays to knock on this port of ours from outside (relay.h: probed()). False: nobody to ask.
    bool check(uint16_t port, uint64_t nonce);
    Addr outside() const;                            // our public address, if a relay out there told us

    void poll(int64_t now);
    // The relay in this very process is reached at `local`; the rest of the world knows it as `pub` ({}: not at all).
    void ownRelay(const Addr& local, const Addr& pub) { own_ = local; ownPub_ = pub; }
    void only(const char* path) { only_ = path ? path : ""; }     // tests and "why is it slow": "direct", "relay" or ""

private:
    struct RelayState { RelayInfo i; uint64_t cookie = 0, nonce = 0, listNonce = 0, othersNonce = 0; int page = 0; int64_t asked = 0, answered = 0, listed = 0, listOk = 0, hosted = 0, hostOk = 0, told = 0; int tries = 0; bool kept = false; };
    // asked: the random numbers of our last pings there and when. Only somebody who receives at that address can
    // send one back, so nobody (not even a player in the game) can point our packets at a stranger.
    struct Path { bool relay; Addr at; uint32_t link = 0; int64_t heard = 0, pinged = 0, since = 0; int rtt = -1; bool valid = false, dead = false, told = false; int pings = 0; struct Ask { uint64_t n = 0; int64_t t = 0; }; Ask asked[4] = {}; };
    struct Rel { uint16_t id; Bytes b; int64_t sent = 0; };
    struct Conn {
        int peer = 0; bool host = false, open = false, closing = false, spoke = false; std::string why;
        uint32_t mine = 0, theirs = 0; uint8_t esk[32], epk[32], hkey[32], tx[32], rx[32]; Bytes resp;
        uint32_t txSeq = 0, rxTop = 0; uint64_t window = 0; int64_t born = 0, heard = 0, initAt = 0;
        std::vector<Path> paths; int cur = -1; int switches = 0;
        std::deque<Rel> out; uint16_t relOut = 0, relIn = 0; std::map<uint16_t, Bytes> early; bool ackDue = false; int64_t ackAt = 0;
        uint64_t in = 0, outB = 0; int64_t lossAt = 0; uint16_t dataOut = 0, dataTop = 0, lossTop = 0; uint32_t lossGot = 0; bool dataAny = false; float loss = 0;
        uint64_t room = 0, nonce = 0; std::string game; std::vector<Addr> relays; size_t relayAt = 0; int64_t joinAt = 0, joinedAt = 0, hereAt = 0; int heres = 0; bool outside = false; int offers = 0; Addr knock; std::string joinWhy; Addr code; uint32_t unrelSeen = 0;
    };
    void on(const Addr& from, const Bytes& b);
    void onPeer(const Addr& from, Path via, const uint8_t* p, size_t n);
    void onInit(Path via, Reader r, size_t size);
    void onResp(Conn& c, Path via, Reader r, const uint8_t* p);
    void onSealed(Path via, const uint8_t* p, size_t n);
    void frames(Conn& c, Path& via, Reader r);
    void keys(Conn& c, const uint8_t es[32], const uint8_t ee[32], const uint8_t ce[32], const uint8_t he[32]);
    void sealed(Conn& c, const Path& via, const Bytes& plain);
    void raw(const Path& via, const Bytes& b);
    Path* find(Conn& c, const Path& like, bool add);
    int best(const Conn& c) const;
    void tick(Conn& c);
    void tickJoin(Conn& c);
    void addDirect(Conn& c, const Addr& a);
    bool still(int peer, uint32_t mine) const { auto i = conns_.find(peer); return i != conns_.end() && i->second.mine == mine && !i->second.closing; }      // after a callback: is it the same connection?
    void hint(const Addr& a);
    bool up(const Addr& a) { RelayState* r = relay(a); return r && r->i.up; }
    RelayState* relay(const Addr& a) { auto i = relays_.find(a); return i == relays_.end() ? nullptr : &i->second; }
    void hello(RelayState& r);
    Writer asked(uint8_t type, const RelayState& r) const { Writer w = packet(type); w.u64(r.cookie); return w; }
    static void pad(Writer& w, size_t n) { while (w.b.size() < n) w.u8(0); }
    void sendAd(RelayState& r);
    std::vector<RelayState*> near(size_t n);
    void to(const Addr& a, const Writer& w) { w_.send(a, w.b.data(), w.b.size()); }
    void finish(int peer);

    Wire& w_; Events ev_; int64_t now_ = 1;
    uint8_t pk_[32], sk_[64], cpk_[32], csk_[32];
    std::map<Addr, RelayState> relays_;
    int64_t shout_ = 0; uint64_t shoutNonce_ = 0;
    std::string browse_;
    struct Seen { RoomInfo r; std::map<Addr, std::pair<int, int64_t>> by; };
    std::map<uint64_t, Seen> rooms_; std::map<uint32_t, std::pair<int64_t, int>> deaf_;      // addresses whose hints didn't answer: until when, how many
    std::optional<RoomAd> ad_;
    std::map<int, Conn> conns_; int nextPeer_ = 1;
    std::map<std::pair<Addr, uint32_t>, std::vector<Addr>> cands_;
    std::vector<std::pair<int, std::string>> closed_;
    int64_t initSec_ = 0; int inits_ = 0;
    std::string only_; Addr own_, ownPub_;
};

}
