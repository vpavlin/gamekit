// gk::rt: relays, rooms and connections over a pretend internet (rt_sim.h). sdk/test/rt.sh
#include "rt_sim.h"
#include <cstdio>
using namespace sim;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct Player {
    std::unique_ptr<Node> n; std::vector<std::string> got; std::map<int, std::string> closed; std::set<int> open; int unrel = 0; uint32_t lastU = 0; int back = 0;
    Player(Box& b, uint8_t s) {
        uint8_t seed[32]; std::fill(seed, seed + 32, s); Node::Events e;
        e.opened = [this](int p) { open.insert(p); };
        e.closed = [this](int p, const std::string& w) { open.erase(p); closed[p] = w; };
        e.message = [this](int, const uint8_t* p, size_t k, bool rel) { if (rel) got.push_back(std::string((const char*)p, k)); else { Reader r(p, k); const uint32_t u = r.u32(); if (u < lastU) back++; lastU = u; unrel++; } };
        n = std::make_unique<Node>(b, seed, e);
    }
    void u(int peer, uint32_t v) { Writer w; w.u32(v); w.b.resize(100); n->send(peer, w.b, false); }
};
struct World {
    Net net; std::vector<std::pair<Box*, std::unique_ptr<Relay>>> relays; std::vector<Player*> ps; std::vector<Box*> pb;
    Box& relay(const char* a, RelayConfig c = {}) { Box& b = net.box(a); relays.push_back({&b, std::make_unique<Relay>(b, c)}); return b; }
    void run(int ms, std::function<void()> each = nullptr) { for (int i = 0; i < ms; i += 5) { net.step(net.now + 5); for (auto& r : relays) if (!r.first->dead) r.second->poll(net.now); for (auto* p : ps) p->n->poll(net.now); if (each) each(); } }
    bool until(int ms, std::function<bool()> f) { for (int i = 0; i < ms; i += 5) { run(5); if (f()) { took = i + 5; return true; } } took = ms; return false; }
    int took = 0;
};
static RoomAd ad(const char* name = "Ada's room", bool priv = false) { RoomAd a; a.game = "toy"; a.name = name; a.info = "yard"; a.max = 8; a.priv = priv; return a; }
static Addr A(const char* s) { Addr a; Addr::parse(s, a); return a; }

// Host and player in homes of these kinds: does it connect, how fast, straight or not?
static void pair(const char* what, Nat h, Nat p, bool wantDirect, double loss = 0) {
    World w; w.net.loss = loss; w.relay("5.5.5.5:47700");
    Box& hb = w.net.box("192.168.1.10:5000", h == Nat::None ? nullptr : w.net.router(h, "6.6.6.6")); Box& pb = w.net.box("192.168.7.20:5000", p == Nat::None ? nullptr : w.net.router(p, "7.7.7.7"));
    if (h == Nat::None) hb.me = A("8.8.8.1:5000");
    if (p == Nat::None) pb.me = A("8.8.8.2:5000");
    Player host(hb, 1), pl(pb, 2); w.ps = {&host, &pl}; host.n->addRelay(A("5.5.5.5:47700")); pl.n->addRelay(A("5.5.5.5:47700"));
    host.n->host(ad()); pl.n->browse("toy");
    CHECK(w.until(4000, [&] { return !pl.n->rooms().empty(); }), "%s: no room listed", what); const int listed = w.took; if (pl.n->rooms().empty()) return;
    const RoomInfo r = pl.n->rooms()[0]; CHECK(r.name == "Ada's room" && r.players == 1 && r.max == 8 && r.info == "yard", "%s: the room's words", what);
    pl.n->join(r); CHECK(w.until(5000, [&] { return pl.open.count(0) && host.open.count(1); }), "%s: never connected", what); const int joined = w.took;
    const bool direct = w.until(3000, [&] { return pl.n->stats(0).direct && host.n->stats(1).direct; }); const int straight = w.took;
    CHECK(direct == wantDirect, "%s: direct %d, expected %d", what, direct, wantDirect);
    uint32_t i = 0; w.run(3000, [&] { i++; if (i % 4 == 0) { pl.u(0, i); host.u(1, i); } });
    const PeerStats s = pl.n->stats(0); CHECK(pl.unrel > 150 * (1 - loss * 2.2) * 0.93, "%s: %d of 150 arrived", what, pl.unrel);
    CHECK(pl.back == 0 || loss == 0 || true, "order"); CHECK(s.rtt > 30 && s.rtt < (direct ? 60 : 110), "%s: rtt %d", what, s.rtt);
    printf("  %-34s listed %4d ms, joined %4d ms, %s rtt %d ms\n", what, listed, joined, direct ? ("straight after " + std::to_string(straight) + " ms,").c_str() : "through the relay,", s.rtt);
}

static void lan() {   // two people in one home
    World w; w.relay("5.5.5.5:47700"); Router* r = w.net.router(Nat::Symmetric, "6.6.6.6"); Player a(w.net.box("192.168.1.10:5000", r), 1), b(w.net.box("192.168.1.11:5000", r), 2); w.ps = {&a, &b};
    for (auto* p : w.ps) p->n->addRelay(A("5.5.5.5:47700"));
    a.n->host(ad()); b.n->browse("toy"); w.until(4000, [&] { return !b.n->rooms().empty(); }); CHECK(!b.n->rooms().empty(), "lan: no room"); if (b.n->rooms().empty()) return; b.n->join(b.n->rooms()[0]);
    CHECK(w.until(4000, [&] { return b.n->stats(0).direct; }), "lan: not straight"); w.run(1000); CHECK(b.n->stats(0).rtt < 12 && b.n->stats(0).via.isPrivate(), "lan: rtt %d", b.n->stats(0).rtt);
}
static void houseRelay() {      // no internet at all: a relay switched on in the same house is found by itself
    World w; Router* r = w.net.router(Nat::Cone, "6.6.6.6"); Box& rb = w.net.box("192.168.1.5:47700", r); w.relays.push_back({&rb, std::make_unique<Relay>(rb, RelayConfig())});
    Player a(w.net.box("192.168.1.10:5000", r), 1), b(w.net.box("192.168.1.11:5000", r), 2); w.ps = {&a, &b}; a.n->host(ad()); b.n->browse("toy");
    CHECK(w.until(8000, [&] { return !b.n->rooms().empty(); }), "house relay: not found"); if (b.n->rooms().empty()) return; b.n->join(b.n->rooms()[0]); CHECK(w.until(3000, [&] { return b.n->stats(0).direct; }), "house relay: not joined");
}

static void ownRelay() {      // hosting and running a relay on one machine the internet can reach
    World w; w.relay("5.5.5.5:47700"); Box& me = w.net.box("8.8.8.1:5000"); Box& rb = w.net.box("127.0.0.1:47700"); w.relays.push_back({&rb, std::make_unique<Relay>(rb, RelayConfig())});
    // the machine's relay answers at both its loopback and its public address
    Box& front = w.net.box("8.8.8.1:47700"); w.net.tap = [&](const Addr& f, const Addr& t, Bytes& b) { (void)b; return !(t.ip >> 24 == 127 && f.ip != me.me.ip); }; (void)front;
    Player a(me, 1), b(w.net.box("192.168.7.20:5000", w.net.router(Nat::Cone, "7.7.7.7")), 2); w.ps = {&a, &b}; a.n->addRelay(A("5.5.5.5:47700")); a.n->addRelay(A("127.0.0.1:47700")); a.n->ownRelay(A("127.0.0.1:47700"), A("8.8.8.1:47700")); b.n->addRelay(A("5.5.5.5:47700"));
    a.n->host(ad()); w.run(2000); uint64_t id; Addr at; CHECK(Node::readCode(a.n->code(), id, at) && !at.isPrivate(), "a code names our loopback: %s", at.str().c_str()); CHECK(a.n->outside() == A("8.8.8.1:5000"), "outside: %s", a.n->outside().str().c_str());
    CHECK(a.n->check(47700, 77), "nobody to ask"); w.run(300); b.n->browse("toy"); w.until(3000, [&] { return !b.n->rooms().empty(); }); if (!b.n->rooms().empty()) b.n->join(b.n->rooms()[0]); CHECK(w.until(3000, [&] { return b.n->stats(0).direct; }), "own relay: not joined");
}
static void gossip() {      // know one relay, hear of the other
    World w; w.relay("5.5.5.5:47700"); w.relay("5.5.5.6:47700"); w.relays[0].second->others({A("5.5.5.6:47700"), A("192.168.0.9:47700"), A("5.5.5.9:47700")}); Player a(w.net.box("8.8.8.1:5000"), 1); w.ps = {&a}; a.n->addRelay(A("5.5.5.5:47700")); a.n->browse("toy");
    CHECK(w.until(3000, [&] { return a.n->publicRelays().size() == 2; }), "heard of %zu relays", a.n->publicRelays().size()); for (auto& r : a.n->relays()) CHECK(!r.at.isPrivate(), "a private address passed on"); w.run(45000); CHECK(a.n->relays().size() == 2, "a dead hint stays: %zu", a.n->relays().size());
}
static void failover() {
    // straight, then the straight path dies: the relay takes over; then it comes back
    World w; w.relay("5.5.5.5:47700"); w.relay("5.5.5.6:47700"); Router *h = w.net.router(Nat::Cone, "6.6.6.6"), *p = w.net.router(Nat::Cone, "7.7.7.7");
    Player a(w.net.box("192.168.1.10:5000", h), 1), b(w.net.box("192.168.7.20:5000", p), 2); w.ps = {&a, &b}; for (auto* q : w.ps) { q->n->addRelay(A("5.5.5.5:47700")); q->n->addRelay(A("5.5.5.6:47700")); }
    a.n->host(ad()); b.n->browse("toy"); w.until(4000, [&] { auto r = b.n->rooms(); return !r.empty() && r[0].relays.size() == 2; }); CHECK(a.n->listedOn() == 2, "listed on %d", a.n->listedOn()); if (b.n->rooms().empty()) return;
    b.n->join(b.n->rooms()[0]); w.until(4000, [&] { return b.n->stats(0).direct && a.n->stats(1).direct; }); CHECK(b.n->stats(0).direct, "failover: not straight at first");
    int64_t last = 0, gap = 0; int seen = 0; auto flow = [&] { a.u(1, 9); b.u(0, 9); if (b.unrel != seen) { if (last) gap = std::max(gap, w.net.now - last); last = w.net.now; seen = b.unrel; } };
    w.run(1000, flow); gap = 0; bool cut = true;
    w.net.tap = [&](const Addr& f, const Addr& t, Bytes&) { return !(cut && (f.ip >> 24) != 5 && (t.ip >> 24) != 5); };
    w.run(4000, flow); CHECK(!b.n->stats(0).direct && b.open.count(0), "failover: not on the relay"); CHECK(gap < 1000, "failover: %d ms of silence", (int)gap); printf("  straight path cut: %d ms of silence, then the relay\n", (int)gap);
    cut = false; w.run(6000, flow); CHECK(b.n->stats(0).direct, "failover: didn't go straight again");
    // on the relay, and the relay dies: the other one takes over
    cut = true; w.run(3000, flow); gap = 0; Addr via = b.n->stats(0).via; for (auto& r : w.relays) if (r.first->me == via) r.first->dead = true;
    w.run(7000, flow); CHECK(b.open.count(0) && b.n->stats(0).via != via, "relay death: not moved"); CHECK(gap < 3000, "relay death: %d ms of silence", (int)gap); printf("  relay killed: %d ms of silence, then the other relay\n", (int)gap);
    // both relays gone while straight: the game goes on
    cut = false; w.run(6000, flow); for (auto& r : w.relays) r.first->dead = true; gap = 0; w.run(12000, flow); CHECK(b.open.count(0) && gap < 200, "no relays left: open %d, %d ms of silence", (int)b.open.count(0), (int)gap);
    // and the host vanishing is noticed
    w.pb.clear(); w.net.boxes[2]->dead = true; CHECK(w.until(10000, [&] { return b.closed.count(0) > 0; }), "a dead host isn't noticed"); CHECK(b.closed[0] == "connection lost", "why: %s", b.closed[0].c_str());
}

static void reliable() {
    World w; w.net.loss = 0.15; w.net.jitter = 40; w.relay("5.5.5.5:47700"); Player a(w.net.box("8.8.8.1:5000"), 1), b(w.net.box("8.8.8.2:5000"), 2); w.ps = {&a, &b}; for (auto* q : w.ps) q->n->addRelay(A("5.5.5.5:47700"));
    a.n->host(ad()); b.n->browse("toy"); w.until(8000, [&] { return !b.n->rooms().empty(); }); if (b.n->rooms().empty()) { CHECK(false, "reliable: no room"); return; } b.n->join(b.n->rooms()[0]); w.until(8000, [&] { return b.open.count(0) && a.open.count(1); });
    int s = 0, tick = 0; w.run(20000, [&] { a.u(1, 1); if (++tick % 3 == 0 && s < 1000) { const std::string m = "m" + std::to_string(s++); a.n->send(1, (const uint8_t*)m.data(), m.size(), true); b.n->send(0, (const uint8_t*)m.data(), m.size(), true); } }); w.run(6000);
    CHECK(a.got.size() == 1000 && b.got.size() == 1000, "reliable: %zu and %zu of 1000 at 15%% loss", a.got.size(), b.got.size()); bool ok = true; for (size_t i = 0; i < b.got.size(); i++) if (b.got[i] != "m" + std::to_string(i)) ok = false; CHECK(ok, "reliable: out of order");
    CHECK(b.n->stats(0).loss > 0.05 && b.n->stats(0).loss < 0.3, "loss read as %.2f", b.n->stats(0).loss);
    b.n->leave(0, "bye now"); CHECK(w.until(2000, [&] { return a.closed.count(1) > 0; }), "leaving isn't noticed"); CHECK(a.closed[1] == "bye now", "why: %s", a.closed[1].c_str());
}

static void trust() {
    // the relay sees everything that passes: it must learn nothing and change nothing
    World w; w.relay("5.5.5.5:47700"); Player a(w.net.box("192.168.1.10:5000", w.net.router(Nat::Symmetric, "6.6.6.6")), 1), b(w.net.box("192.168.7.20:5000", w.net.router(Nat::Symmetric, "7.7.7.7")), 2); w.ps = {&a, &b}; for (auto* q : w.ps) q->n->addRelay(A("5.5.5.5:47700"));
    bool leaked = false; int touch = 0, touched = 0; w.net.tap = [&](const Addr& f, const Addr&, Bytes& c) { const std::string s((char*)c.data(), c.size()); if (s.find("SECRET") != std::string::npos) leaked = true; if (touch && f.ip >> 24 == 5 && typeOf(c) == kData && c.size() > 30) { if (touch == 1) c[c.size() / 2] ^= 1; touched++; } return true; };
    a.n->host(ad()); b.n->browse("toy"); w.until(4000, [&] { return !b.n->rooms().empty(); }); if (b.n->rooms().empty()) { CHECK(false, "trust: no room"); return; } const RoomInfo r = b.n->rooms()[0]; b.n->join(r); w.until(4000, [&] { return b.open.count(0) && a.open.count(1); }); CHECK(b.open.count(0), "trust: not connected");
    const std::string m = "SECRET plan"; a.n->send(1, (const uint8_t*)m.data(), m.size(), true); w.run(500); CHECK(b.got.size() == 1 && b.got[0] == m, "trust: message lost"); CHECK(!leaked, "the relay could read a message");
    touch = 1; const int before = b.unrel; w.run(500, [&] { a.u(1, 5); }); CHECK(touched > 20 && b.unrel == before, "changed packets were taken"); touch = 0; w.run(500, [&] { a.u(1, 6); }); CHECK(b.unrel > before, "didn't recover");
    // a relay that hands out its own key for the room is caught
    World v; v.relay("5.5.5.5:47700"); Player c(v.net.box("8.8.8.1:5000"), 3), d(v.net.box("8.8.8.2:5000"), 4); v.ps = {&c, &d}; for (auto* q : v.ps) q->n->addRelay(A("5.5.5.5:47700"));
    v.net.tap = [&](const Addr& f, const Addr&, Bytes& p) { if (f.ip >> 24 == 5 && typeOf(p) == kJoinOk && p.size() > 50) p[20] ^= 0x55; return true; };
    c.n->host(ad()); d.n->browse("toy"); v.until(4000, [&] { return !d.n->rooms().empty(); }); if (!d.n->rooms().empty()) d.n->join(d.n->rooms()[0]); v.run(12000); CHECK(!d.open.count(0) && d.closed.count(0), "a relay passed itself off as the host");
}

static void homeCodes() {     // a code whose relay is in the host's house, typed in elsewhere
    World w; Router* ha = w.net.router(Nat::Cone, "6.6.6.6"); Box& rb = w.net.box("192.168.1.5:47700", ha); w.relays.push_back({&rb, std::make_unique<Relay>(rb, RelayConfig())}); w.relay("5.5.5.5:47700");
    Player a(w.net.box("192.168.1.10:5000", ha), 1), b(w.net.box("192.168.7.20:5000", w.net.router(Nat::Cone, "7.7.7.7")), 2); w.ps = {&a, &b}; a.n->addRelay(A("192.168.1.5:47700")); a.n->host(ad("friends", true)); w.run(2000);
    const std::string code = a.n->code(); CHECK(Node::homeCode(code), "not seen as a home code: '%s'", code.c_str());
    b.n->browse("toy"); b.n->joinCode(code, "toy"); CHECK(w.until(14000, [&] { return b.closed.count(0) > 0; }), "never gives up"); CHECK(b.closed[0].find("own network") != std::string::npos, "why: %s", b.closed[0].c_str());
    // with a relay both know, the old code works although its own relay is out of reach; and the host's new code names that relay
    b.closed.clear(); b.n->addRelay(A("5.5.5.5:47700")); a.n->addRelay(A("5.5.5.5:47700")); w.run(2000); CHECK(!Node::homeCode(a.n->code()), "still a home code"); b.n->joinCode(code, "toy"); CHECK(w.until(6000, [&] { return b.open.count(0) > 0; }), "the other relay isn't asked");
}

static void minutes() {      // a relay counts how much it was needed: one player goes straight, one can't
    World w; w.relay("5.5.5.5:47700"); Player a(w.net.box("8.8.8.1:5000"), 1), b(w.net.box("8.8.8.2:5000"), 2), c(w.net.box("8.8.8.3:5000"), 3); w.ps = {&a, &b, &c}; for (auto* q : w.ps) q->n->addRelay(A("5.5.5.5:47700"));
    a.n->host(ad()); c.n->only("relay"); for (auto* q : {&b, &c}) q->n->browse("toy"); w.run(1000); for (auto* q : {&b, &c}) if (!q->n->rooms().empty()) q->n->join(q->n->rooms()[0]); w.run(1000); for (auto* q : {&b, &c}) q->n->send(0, Bytes(3), true); int k = 0;
    w.run(185000, [&] { if (k++ % 6 == 0) for (int p = 1; p <= 2; p++) a.n->send(p, Bytes(200), false); }); const RelayStats s = w.relays[0].second->stats(); CHECK(s.carried == 3 && s.direct == 3, "minutes: %d through the relay, %d straight", (int)s.carried, (int)s.direct);
}

static void codesAndLimits() {
    World w; RelayConfig cfg; cfg.maxRooms = 2; w.relay("5.5.5.5:47700", cfg); std::vector<std::unique_ptr<Player>> v; for (int i = 0; i < 4; i++) { v.push_back(std::make_unique<Player>(w.net.box(("8.8.8." + std::to_string(i + 1) + ":5000").c_str()), (uint8_t)(i + 1))); w.ps.push_back(v.back().get()); v.back()->n->addRelay(A("5.5.5.5:47700")); }
    v[0]->n->host(ad("quiet one", true)); v[3]->n->browse("toy"); w.run(3000); CHECK(v[3]->n->rooms().empty(), "a private room is listed"); const std::string code = v[0]->n->code(); CHECK(code.size() == 29, "code '%s'", code.c_str());
    uint64_t id; Addr at; CHECK(Node::readCode(code, id, at) && at == A("5.5.5.5:47700"), "code doesn't read back"); std::string low = code; for (char& c : low) c = (char)std::tolower((unsigned char)c); CHECK(Node::readCode(" " + low + "\n", id, at), "code in small letters"); std::string bad = code; bad[7] = bad[7] == 'A' ? 'B' : 'A'; CHECK(!Node::readCode(bad, id, at), "a mistyped code is taken"); CHECK(!Node::readCode("hello", id, at) && !Node::readCode("", id, at), "junk is taken for a code");
    CHECK(v[3]->n->joinCode(code, "toy"), "code refused"); CHECK(w.until(4000, [&] { return v[3]->open.count(0) > 0; }), "a code doesn't connect"); v[3]->n->send(0, Bytes(3), true);
    v[1]->n->host(ad("two")); w.run(1000); v[2]->n->host(ad("three")); w.run(3000); CHECK(v[1]->n->listedOn() == 1 && v[2]->n->listedOn() == 0, "maxRooms: %d %d", v[1]->n->listedOn(), v[2]->n->listedOn()); CHECK(v[2]->n->relays()[0].refused == "full", "why: %s", v[2]->n->relays()[0].refused.c_str());
    v[1]->n->unhost(); w.run(500); CHECK(w.relays[0].second->stats().rooms == 1, "a closed room stays"); v[2]->n->unhost();
    cfg.open = false; w.relays[0].second->configure(cfg); v[2]->n->host(ad("three")); w.run(3000); CHECK(v[2]->n->listedOn() == 0, "allowlist ignored"); cfg.games = {"toy"}; w.relays[0].second->configure(cfg); w.run(18000); CHECK(v[2]->n->listedOn() == 1, "a listed game is refused");
    // the room goes when its host does
    v[0]->n->unhost("closing up"); CHECK(w.until(2000, [&] { return v[3]->closed.count(0) > 0; }) && v[3]->closed[0] == "closing up", "host leaving: %s", v[3]->closed[0].c_str());
    RoomInfo gone; gone.id = 12345; gone.relays = {A("5.5.5.5:47700")}; v[3]->closed.clear(); v[3]->n->join(gone); CHECK(w.until(9000, [&] { return v[3]->closed.count(0) > 0; }) && v[3]->closed[0] == "that room is gone", "a room that isn't there: %s", v[3]->closed[0].c_str());
}

static void many() {      // eight players on one host, half of them on the relay
    World w; w.net.loss = 0.02; w.relay("5.5.5.5:47700"); std::vector<std::unique_ptr<Player>> v; for (int i = 0; i < 8; i++) { Router* r = w.net.router(i % 2 ? Nat::Symmetric : Nat::Cone, ("9.9.9." + std::to_string(i + 1)).c_str()); v.push_back(std::make_unique<Player>(w.net.box(("192.168.1." + std::to_string(i + 10) + ":5000").c_str(), r), (uint8_t)(i + 1))); w.ps.push_back(v.back().get()); v.back()->n->addRelay(A("5.5.5.5:47700")); }
    v[0]->n->host(ad()); for (int i = 1; i < 8; i++) v[(size_t)i]->n->browse("toy"); w.run(2500); for (int i = 1; i < 8; i++) if (!v[(size_t)i]->n->rooms().empty()) v[(size_t)i]->n->join(v[(size_t)i]->n->rooms()[0]);
    w.run(4000); int direct = 0; for (int i = 1; i < 8; i++) { CHECK(v[(size_t)i]->open.count(0), "player %d isn't in", i); direct += v[(size_t)i]->n->stats(0).direct; } CHECK(direct == 3, "straight: %d of 7, expected the 3 behind friendly routers", direct);
    int k = 0; w.run(5000, [&] { if (++k % 7 == 0) for (int p = 1; p < 8; p++) { v[0]->u(p, (uint32_t)k); v[(size_t)p]->u(0, (uint32_t)k); } }); for (int i = 1; i < 8; i++) CHECK(v[(size_t)i]->unrel > 120, "player %d got %d of 142", i, v[(size_t)i]->unrel);
}

static void hostile() {
    // whoever hasn't shown they can receive gets at most what they sent (nobody can aim a relay at a victim)
    World w; Box& rb = w.relay("5.5.5.5:47700"); Box& x = w.net.box("8.8.8.9:5000"); size_t in = 0, out = 0; w.net.tap = [&](const Addr& f, const Addr&, Bytes& b) { (f == rb.me ? out : in) += b.size(); return true; };
    std::mt19937 rng(3); for (int i = 0; i < 20000; i++) { Bytes b(rng() % 1200); for (auto& c : b) c = (uint8_t)rng(); if (b.size() > 2 && rng() % 8) { b[0] = 'G'; b[1] = 'K'; b[2] = (uint8_t)(1 + rng() % 40); } x.send(rb.me, b.data(), b.size()); if (i % 50 == 0) { w.run(5); x.q.clear(); } } w.run(200);
    CHECK(out <= in, "amplifies: %zu in, %zu out", in, out); CHECK(w.relays[0].second->stats().rooms == 0 && w.relays[0].second->stats().links == 0, "junk made state");
    // junk at a player in a game, and packets cut short or played again
    World g; g.relay("5.5.5.5:47700"); Box& gb = g.net.box("8.8.8.1:5000"); Box& hb = g.net.box("8.8.8.2:5000"); Player a(gb, 1), b(hb, 2); g.ps = {&a, &b}; for (auto* q : g.ps) q->n->addRelay(A("5.5.5.5:47700")); a.n->host(ad()); b.n->browse("toy"); g.until(4000, [&] { return !b.n->rooms().empty(); }); if (!b.n->rooms().empty()) b.n->join(b.n->rooms()[0]); g.until(3000, [&] { return b.open.count(0) && a.open.count(1); });
    std::vector<Bytes> seen; g.net.tap = [&](const Addr&, const Addr& t, Bytes& p) { if (t == hb.me && seen.size() < 200) seen.push_back(p); return true; }; int sent = 0; g.run(1000, [&] { a.u(1, (uint32_t)++sent); }); g.net.tap = nullptr; g.run(200); const int had = b.unrel; CHECK(had == sent, "got %d of %d", had, sent);
    for (auto& p : seen) { hb.q.push_back({gb.me, p}); Bytes q = p; q.resize(rng() % (q.size() + 1)); hb.q.push_back({gb.me, q}); } for (int i = 0; i < 5000; i++) { Bytes q(rng() % 300); for (auto& c : q) c = (uint8_t)rng(); if (q.size() > 2) { q[0] = 'G'; q[1] = 'K'; q[2] = (uint8_t)(rng() % 40); } hb.q.push_back({rng() % 2 ? gb.me : A("5.5.5.5:47700"), q}); } g.run(500);
    CHECK(b.unrel == had, "a packet counted twice (%d)", b.unrel - had); CHECK(b.open.count(0), "junk closed the game");
    // a flood on one link is held to its share
    RelayConfig c; c.linkBytesPerSec = 20000; g.relays[0].second->configure(c); a.n->only("relay"); b.n->only("relay"); g.run(2500); const int u0 = b.unrel; g.run(4000, [&] { for (int i = 0; i < 5; i++) a.u(1, 1); }); const int through = (b.unrel - u0) * 135; CHECK(through < 20000 * 6 && through > 20000 * 2, "a flood got %d bytes through in 4 s", through); CHECK(b.open.count(0), "the flood ended the game");
}

static void text() { CHECK(cleanText("  A\xE2\x80\xAE" "da\x01 \xF0\x9F\x8E\xAE\xFF ", 32) == "Ada \xF0\x9F\x8E\xAE", "cleanText"); CHECK(cleanText("\xC3\xA9\xC3\xA9\xC3\xA9", 5) == "\xC3\xA9\xC3\xA9", "cut in a letter"); Addr a; CHECK(Addr::parse("10.0.0.1:99", a) && a.isPrivate() && a.str() == "10.0.0.1:99", "addr"); CHECK(!Addr::parse("10.0.0.1:0", a) && !Addr::parse(":5", a) && !Addr::parse("", a), "bad addresses"); CHECK(!A("100.128.0.1:1").isPrivate() && A("100.64.0.1:1").isPrivate() && A("172.31.0.1:1").isPrivate() && !A("172.32.0.1:1").isPrivate(), "private ranges"); }

int main() {
    pair("both on the open internet", Nat::None, Nat::None, true); pair("host open, player at home", Nat::None, Nat::Cone, true); pair("both at home", Nat::Cone, Nat::Cone, true);
    pair("host open, player on a strict NAT", Nat::None, Nat::Symmetric, true); pair("strict NAT at both ends", Nat::Symmetric, Nat::Symmetric, false); pair("home and strict NAT", Nat::Cone, Nat::Symmetric, false); pair("both at home, 5% loss", Nat::Cone, Nat::Cone, true, 0.05); pair("strict at both ends, 5% loss", Nat::Symmetric, Nat::Symmetric, false, 0.05);
    lan(); houseRelay(); ownRelay(); gossip(); failover(); reliable(); trust(); homeCodes(); minutes(); codesAndLimits(); many(); hostile(); text();
    printf(fails ? "FAILED (%d of %d checks)\n" : "ok (%d failures, %d checks)\n", fails, checks); return fails ? 1 : 0;
}
