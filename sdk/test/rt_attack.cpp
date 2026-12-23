// gk::rt under attack: each of these worked once (security review, 2026-12-22). They look inside Node to
// send what an honest one never would. sdk/test/rt.sh runs them, best with SAN=address,undefined.
#include <sodium.h>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <queue>
#include <random>
#include <set>
#include <string>
#include <thread>
#include <vector>
#define private public
#include "rt_sim.h"
#undef private
#include <cstdio>
using namespace sim;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static Addr A(const char* s) { Addr a; Addr::parse(s, a); return a; }
static const Addr R = A("5.5.5.5:47700"), V = A("99.9.9.9:53");      // the relay, and a stranger who never asked for anything
enum : uint8_t { fData = 1, fRel, fAck, fPing, fPong, fClose, fHere };
struct P {
    std::unique_ptr<Node> n; std::set<int> open; std::map<int, std::string> closed; int got = 0; Box* b; std::function<void(int)> on;
    P(Box& x, uint8_t s) : b(&x) { uint8_t seed[32]; memset(seed, s, 32); Node::Events e; e.opened = [this](int p) { open.insert(p); }; e.closed = [this](int p, const std::string& w) { open.erase(p); closed[p] = w; }; e.message = [this](int p, const uint8_t*, size_t, bool) { got++; if (on) on(p); }; n = std::make_unique<Node>(x, seed, e); }
};
struct W {
    Net net; std::vector<std::pair<Box*, std::unique_ptr<Relay>>> rs; std::vector<P*> ps; size_t in = 0, out = 0;
    Box& relay(const char* a, RelayConfig c = {}) { Box& b = net.box(a); rs.push_back({&b, std::make_unique<Relay>(b, c)}); return b; }
    void run(int ms, std::function<void()> f = nullptr) { for (int i = 0; i < ms; i += 5) { net.step(net.now + 5); for (auto& r : rs) r.second->poll(net.now); for (auto* p : ps) p->n->poll(net.now); if (f) f(); } }
    void watch(const Addr& v) { net.tap = [this, v](const Addr& f, const Addr& t, Bytes& b) { if (t.ip == v.ip) out += b.size() + 28; if (f.ip == v.ip) in += b.size() + 28; return true; }; }
};
static RoomAd ad(const char* n = "Ada") { RoomAd a; a.game = "toy"; a.name = n; a.max = 8; return a; }
struct Duo { W w; P h, a; Duo(bool speak = true) : h(w.net.box("8.8.8.1:5000"), 1), a(w.net.box("8.8.8.2:5000"), 2) { w.relay("5.5.5.5:47700"); w.ps = {&h, &a}; h.n->addRelay(R); a.n->addRelay(R); h.n->host(ad()); a.n->browse("toy"); w.run(2000); if (!a.n->rooms().empty()) a.n->join(a.n->rooms()[0]); w.run(2000); CHECK(h.open.size() == 1 && a.n->stats(0).direct, "setup"); if (speak) { a.n->send(0, Bytes(3), true); w.run(200); h.got = 0; } }
    Node::Conn& c() { return a.n->conns_[0]; } void say(const Writer& w_) { a.n->sealed(c(), c().paths[(size_t)a.n->best(c())], w_.b); }
    void sayAs(const Addr& from, const Writer& w_) { const Addr me = a.b->me; a.b->me = from; Node::Path p{false, h.b->me}; a.n->sealed(c(), p, w_.b); a.b->me = me; } };

static void onePacket() {      // addresses, then a ping: the list of paths moved under the ping's feet
    Duo d; for (int round = 0; round < 6; round++) { Writer w; for (int k = 0; k < 4; k++) { w.u8(fHere).u8(5); for (int i = 0; i < 5; i++) w.addr(Addr{0x0A000001u + (uint32_t)(round * 40 + k * 5 + i), (uint16_t)(1000 + i)}); } w.u8(fPing).u64(7); w.u8(fPong).u64(9); d.say(w); d.w.run(50); }
    d.w.run(500); CHECK(d.h.open.count(1), "the game ended"); CHECK(d.h.n->conns_[1].paths.size() <= 12, "paths grow: %zu", d.h.n->conns_[1].paths.size());
}
static void callbacks() {      // a game may leave, or start over, from inside a message
    Duo d; d.h.on = [&](int p) { d.h.n->leave(p, "out"); }; Writer w; for (int i = 0; i < 5; i++) w.u8(fRel).u16((uint16_t)i).u16(3).raw("abc", 3); d.say(w); d.w.run(300); CHECK(d.h.got == 1 && d.h.n->peers() == 0, "after leaving: %d messages, %d peers", d.h.got, d.h.n->peers());
    Duo e; const RoomInfo r = e.a.n->rooms()[0]; int n = 0; e.a.on = [&](int) { if (n++ < 3) { e.a.n->leave(0); e.a.n->join(r); } }; for (int i = 0; i < 40; i++) { for (auto& [p, c] : e.h.n->conns_) e.h.n->send(p, Bytes(5), true); e.w.run(100); } CHECK(n > 0, "never happened");
}
static void aimAtStranger() {      // a player in the game points the host's stream at somebody else
    Duo d; Bytes snap(600); int64_t s = 0, p = 0; d.w.watch(V); uint32_t g = 1; d.w.run(12000, [&] { const int64_t n = d.w.net.now; if (n - s >= 33) { s = n; d.h.n->send(1, snap, false); } if (n - p >= 200) { p = n; Writer w; if (g % 5 == 0) w.u8(fHere).u8(1).addr(V); for (int i = 0; i < 20; i++) w.u8(fPong).u64(g++); w.u8(fPing).u64(3); d.sayAs(V, w); } });
    CHECK(d.h.n->stats(1).via.ip != V.ip, "the host sends its game to a stranger"); CHECK(d.w.out < d.w.in, "a stranger got %zu bytes for %zu sent in their name", d.w.out, d.w.in);
}
static void namedStranger() {      // only naming them, without forging anything
    Duo d; d.w.watch(V); for (int i = 0; i < 60; i++) { Writer w; w.u8(fHere).u8(5); for (int k = 0; k < 5; k++) w.addr(Addr{V.ip, (uint16_t)(i * 5 + k + 1)}); d.say(w); d.w.run(500); } CHECK(d.w.out < 3500, "naming a stranger sends them %zu bytes", d.w.out);
    size_t home = 0; d.w.net.tap = [&](const Addr&, const Addr& t, Bytes& b) { if (t.ip >> 24 == 127) home += b.size(); return true; }; Writer w; w.u8(fHere).u8(1).addr(A("127.0.0.1:631")); d.say(w); d.w.run(2000); CHECK(home == 0, "a player makes the host knock on its own services");
}
static void pingStorm() { Duo d; d.w.watch(V); Writer w; for (int i = 0; i < 125; i++) w.u8(fPing).u64(1); d.sayAs(V, w); d.w.run(9000); CHECK(d.w.out < d.w.in, "125 pings in a packet: %zu in, %zu out", d.w.in, d.w.out); }

static void strangersAtTheDoor() {      // junk handshakes from everywhere: a real player still gets in
    W w; w.relay("5.5.5.5:47700"); P h(w.net.box("8.8.8.1:5000"), 1), g(w.net.box("8.8.8.2:5000"), 2); Box& x = w.net.box("8.8.8.3:5000"); w.ps = {&h, &g}; h.n->addRelay(R); g.n->addRelay(R); h.n->host(ad()); g.n->browse("toy"); w.run(2000);
    auto flood = [&] { for (int i = 0; i < 3; i++) { Writer q = packet(kInit); uint8_t k[32], s[32]; crypto_box_keypair(k, s); q.u32(randombytes_random() | 1).raw(k, 32); while (q.b.size() < 96) q.u8(0); const Addr me = x.me; x.me = Addr{randombytes_random() | 0x01000000u, 1234}; x.send(h.b->me, q.b.data(), q.b.size()); x.me = me; } };
    w.run(3000, flood); CHECK(h.n->peers() == 0, "%d strangers hold a place", h.n->peers()); g.n->join(g.n->rooms().at(0)); w.run(3000, flood); CHECK(g.open.count(0), "a real player can't get in: %s", g.closed[0].c_str());
}

static uint64_t cookieFor(W& w, Box& x, const Addr& r) { Writer q = packet(kHello); q.u64(0).u64(5); while (q.b.size() < 96) q.u8(0); x.q.clear(); x.send(r, q.b.data(), q.b.size()); w.run(100); for (auto& [f, b] : x.q) if (typeOf(b) == kHelloOk && f == r) { Reader rd(b.data() + 3, b.size() - 3); rd.u64(); return rd.u64(); } return 0; }
static void oneTakesAll() {      // one address opens rooms and links without end
    W w; w.relay("5.5.5.5:47700"); P h(w.net.box("8.8.8.1:5000"), 1), g(w.net.box("8.8.8.2:5000"), 2); Box& x = w.net.box("8.8.8.3:5000"); w.ps = {&h, &g}; const uint64_t c = cookieFor(w, x, R); CHECK(c, "no cookie"); std::vector<std::pair<Bytes, Bytes>> keys(150, {Bytes(32), Bytes(64)}); for (auto& k : keys) crypto_sign_keypair(k.first.data(), k.second.data()); size_t i = 0; int n = 0;
    auto rooms = [&] { if (++n % 5) return; auto& k = keys[i++ % keys.size()]; Writer b; b.str("toy", 24).str("x", 32).str("", 40).u8(255).u8(255).u8(2).u16(0).u8(0); Writer m; m.raw(kAdSig, sizeof kAdSig - 1).addr(R).u64(c).raw(b.b.data(), b.b.size()); uint8_t sig[64]; crypto_sign_detached(sig, nullptr, m.b.data(), m.b.size(), k.second.data()); Writer q = packet(kHost); q.u64(c).addr(R).raw(k.first.data(), 32).raw(sig, 64).raw(b.b.data(), b.b.size()); x.send(R, q.b.data(), q.b.size()); x.q.clear(); };
    w.run(7000, rooms); const int made = w.rs[0].second->stats().rooms; CHECK(made > 0 && made <= RelayConfig().roomsPerIp, "one address made %d rooms", made); h.n->addRelay(R); g.n->addRelay(R); h.n->host(ad("honest")); g.n->browse("toy"); w.run(3000, rooms); bool seen = false; for (auto& r : g.n->rooms()) seen |= r.name == "honest"; CHECK(h.n->listedOn() == 1 && seen, "an honest room is crowded out"); const RoomInfo* hr = nullptr; const auto rl = g.n->rooms(); for (auto& r : rl) if (r.name == "honest") hr = &r; if (!hr) return;
    auto links = [&] { if (++n % 4) return; Writer q = packet(kJoin); q.u64(c).u64(hr->id).u64((uint64_t)randombytes_random() << 32 | 1).u8(0); while (q.b.size() < 96) q.u8(0); x.send(R, q.b.data(), q.b.size()); x.q.clear(); }; w.run(9000, links); CHECK(w.rs[0].second->stats().links <= RelayConfig().linksPerIp, "one address holds %d links", w.rs[0].second->stats().links); g.n->only("relay"); h.n->only("relay"); g.n->join(*hr); w.run(4000, links); CHECK(g.open.count(0), "an honest player finds no link");
}
static void seatsThroughTheRelay() {      // half-open handshakes through a relay, all from one address: the relay's address hides them
    W w; w.relay("5.5.5.5:47700"); P h(w.net.box("8.8.8.1:5000"), 1), g(w.net.box("8.8.8.2:5000"), 2); Box& x = w.net.box("8.8.8.3:5000"); w.ps = {&h, &g}; const uint64_t c = cookieFor(w, x, R); h.n->addRelay(R); g.n->addRelay(R); h.n->host(ad()); g.n->browse("toy"); w.run(2000); const uint64_t room = roomId(h.n->pk_, "toy"); std::vector<uint32_t> links; int n = 0;
    auto M = [&] { if (n < 20 * 10 && n % 10 == 0) { Writer q = packet(kJoin); q.u64(c).u64(room).u64((uint64_t)n + 1).u8(0); while (q.b.size() < 96) q.u8(0); x.send(R, q.b.data(), q.b.size()); } n++;
        Addr f; Bytes b; while (x.recv(f, b)) if (typeOf(b) == kJoinOk) { Reader r(b.data() + 3, b.size() - 3); r.u64(); if (r.u8() == kOk) links.push_back(r.u32()); }
        if (n % 100 == 0) for (uint32_t l : links) { Writer q = packet(kData); q.u32(l); Writer i = packet(kInit); uint8_t k[32], sk[32]; crypto_box_keypair(k, sk); i.u32(randombytes_random() | 1).raw(k, 32); while (i.b.size() < 96) i.u8(0); q.raw(i.b.data(), i.b.size()); x.send(R, q.b.data(), q.b.size()); } };
    w.run(3000, M); CHECK(!links.empty(), "no links to attack with"); CHECK(h.n->peers() <= 4, "one address holds %d places through a relay", h.n->peers()); g.n->only("relay"); g.n->join(g.n->rooms().at(0)); w.run(4000, M); CHECK(g.open.count(0), "a real player can't get in: %s", g.closed[0].c_str());
}
static void silentGuest() {      // shakes hands, then never says a word: the place goes back
    Duo d(false); d.w.run(14000); CHECK(d.h.n->peers() == 0, "a guest who never spoke keeps their place"); Duo e; e.w.run(14000); CHECK(e.h.n->peers() == 1, "a quiet player was thrown out");
}
static void portByPort() {      // false adverts name one stranger on many ports, again and again
    W w; std::vector<Addr> v; for (int i = 0; i < 32; i++) v.push_back(Addr{V.ip, (uint16_t)(100 + i)}); P a(w.net.box("8.8.8.1:5000"), 1); w.ps = {&a}; a.n->browse("toy"); w.watch(V); int n = 0; w.run(120000, [&] { if (n++ % 200 == 0) for (auto& q : v) a.n->hintRelay(q); }); CHECK(w.out < 4 * 4 * 130, "adverts sent a stranger %zu bytes in two minutes", w.out);
}
static void homeAddresses() {      // addresses inside a home are for people in that home
    W w; w.relay("5.5.5.5:47700"); Router* ha = w.net.router(Nat::Cone, "6.6.6.6"); Router* hb = w.net.router(Nat::Cone, "7.7.7.7"); P h(w.net.box("192.168.1.10:5000", ha), 1), g(w.net.box("192.168.7.20:5000", hb), 2), s(w.net.box("192.168.1.11:5000", ha), 3); w.ps = {&h, &g, &s}; for (auto* p : w.ps) p->n->addRelay(R); h.n->host(ad()); g.n->browse("toy"); s.n->browse("toy"); w.run(2000);
    g.n->join(g.n->rooms().at(0)); w.run(3000); CHECK(g.n->stats(0).direct, "not direct"); int told = 0; for (auto& p : g.n->conns_[0].paths) told += p.at.isPrivate(); for (auto& [k, c] : h.n->conns_) for (auto& p : c.paths) told += p.at.isPrivate(); CHECK(told == 0, "%d home addresses went to another home", told);
    s.n->join(s.n->rooms().at(0)); w.run(3000); CHECK(s.n->stats(0).direct && s.n->stats(0).via.isPrivate(), "two in one home don't meet at home");
}
static void loudRooms() {      // four addresses fill the list with rooms that claim to be full of people
    W w; w.relay("5.5.5.5:47700"); std::vector<std::unique_ptr<P>> v; for (int i = 0; i < 32; i++) { v.push_back(std::make_unique<P>(w.net.box(("9.9.9." + std::to_string(1 + i / 8) + ":" + std::to_string(5000 + i)).c_str()), (uint8_t)(10 + i))); RoomAd a = ad("spam"); a.players = 200; a.max = 255; v.back()->n->addRelay(R); v.back()->n->host(a); w.ps.push_back(v.back().get()); }
    P h(w.net.box("8.8.8.1:5000"), 1), g(w.net.box("8.8.8.2:5000"), 2); w.ps.push_back(&h); w.ps.push_back(&g); h.n->addRelay(R); h.n->host(ad("honest")); g.n->addRelay(R); w.run(3000); int at = -1; w.net.tap = [&](const Addr& f, const Addr& t, Bytes& b) { if (f == R && t == g.b->me && typeOf(b) == kRooms && at < 0 && b[11] == 0) { const std::string z((const char*)b.data(), b.size()); at = z.find("honest") != std::string::npos; } return true; }; g.n->browse("toy"); w.run(2000); CHECK(at == 1, "an honest room isn't on the first page");
}
static void bulkData() {      // something that isn't a game, under a game's name: many links from one address, as fast as they go
    W w; w.relay("5.5.5.5:47700"); std::vector<std::unique_ptr<P>> v; for (int i = 0; i < 9; i++) { v.push_back(std::make_unique<P>(w.net.box((i ? "9.9.9.9:" + std::to_string(5000 + i) : std::string("8.8.8.1:5000")).c_str()), (uint8_t)(i + 1))); w.ps.push_back(v.back().get()); v.back()->n->addRelay(R); v.back()->n->only("relay"); }
    RoomAd a = ad(); a.max = 9; v[0]->n->host(a); for (int i = 1; i < 9; i++) v[(size_t)i]->n->browse("toy"); w.run(2000); for (int i = 1; i < 9; i++) if (!v[(size_t)i]->n->rooms().empty()) { v[(size_t)i]->n->join(v[(size_t)i]->n->rooms()[0]); w.run(300); } CHECK(v[0]->open.size() == 8, "%zu links", v[0]->open.size());
    Bytes lump(1000); const uint64_t was = w.rs[0].second->stats().bytes; w.run(10000, [&] { for (int i = 1; i < 9; i++) v[(size_t)i]->n->send(0, lump, false); }); const double kbit = (double)(w.rs[0].second->stats().bytes - was) * 8 / 10000; CHECK(kbit < 2600, "one address gets %.0f kbit/s through", kbit);
}
static void crookedRelay() {      // relay M hands the host relay R's cookie, and passes the host's signed words on to R as its own
    W w; w.relay("5.5.5.5:47700"); P h(w.net.box("8.8.8.1:5000"), 1); Box& m = w.net.box("6.6.6.6:47700"); w.ps = {&h}; h.n->addRelay(R); h.n->addRelay(m.me); h.n->host(ad()); uint64_t mc = 0; int64_t last = 0; const uint64_t id = roomId(h.n->pk_, "toy"); int stolen = 0, looked = 0;
    w.run(20000, [&] { if (w.net.now - last > 1000) { last = w.net.now; Writer q = packet(kHello); q.u64(0).u64(5); while (q.b.size() < 96) q.u8(0); m.send(R, q.b.data(), q.b.size()); } Addr f; Bytes b; while (m.recv(f, b)) { Reader r(b.data() + 3, b.size() - 3); if (f == R && typeOf(b) == kHelloOk) { r.u64(); mc = r.u64(); } else if (typeOf(b) == kHello && mc) { r.u64(); const uint64_t n = r.u64(); Writer q = packet(kHelloOk); q.u64(n).u64(mc).addr(f).u8(kProto).u8(0).u16(0).u16(0).str("M", 32); m.send(f, q.b.data(), q.b.size()); } else if (typeOf(b) == kHost) { m.send(R, b.data(), b.size()); Writer q = packet(kHostOk); q.u64(id).addr(f).u8(0); m.send(f, q.b.data(), q.b.size()); } } auto it = w.rs[0].second->rooms_.find(id); if (it != w.rs[0].second->rooms_.end()) { looked++; stolen += it->second.at == m.me; } });
    CHECK(looked > 2000 && stolen == 0, "the room was in M's hands %d of %d times", stolen, looked);
}
static void falseHints() {      // a relay names strangers as relays
    W w; Box& r = w.relay("5.5.5.5:47700"); std::vector<Addr> v; for (int i = 0; i < 24; i++) v.push_back(Addr{V.ip, (uint16_t)(100 + i)}); w.rs[0].second->others(v); P a(w.net.box("8.8.8.1:5000"), 1); w.ps = {&a}; a.n->addRelay(r.me); a.n->browse("toy"); w.watch(V); w.run(120000); CHECK(w.out < 8 * 5 * 130, "hints sent a stranger %zu bytes in two minutes", w.out);
}
static void notOurAnswer() {      // answers nobody asked for, in a stranger's name
    W w; w.relay("5.5.5.5:47700"); P g(w.net.box("8.8.8.2:5000"), 2); Box& x = w.net.box("6.6.6.6:47700"); w.ps = {&g}; g.n->addRelay(R); g.n->addRelay(V); g.n->browse("toy"); w.run(8000); w.watch(V); auto as = [&](const Writer& q) { const Addr me = x.me; x.me = V; x.send(g.b->me, q.b.data(), q.b.size()); x.me = me; };
    Writer o = packet(kHelloOk); o.u64(0).u64(1).addr(A("1.2.3.4:5")).u8(kProto).u8(0).u16(0).u16(0).str("", 32); for (int i = 0; i < 20; i++) as(o); const uint64_t ln = g.n->relays_[R].listNonce; for (int i = 0; i < 100; i++) { Writer z = packet(kRooms); z.u64(ln).u8(0).u8(2).u8(0); as(z); } w.run(10000); CHECK(w.out <= 5 * 124, "%zu bytes to a stranger for answers in their name", w.out); for (auto& r : g.n->relays()) CHECK(r.at != V || !r.up, "a relay is up that never answered");
}
static void stallingRelay() {      // a relay that offers a link to nowhere, first in the list; and one that floods it
    W w; w.relay("5.5.5.5:47700"); P h(w.net.box("8.8.8.1:5000"), 1), g(w.net.box("8.8.8.2:5000"), 2); Box& x = w.net.box("6.6.6.6:47700"); w.ps = {&h, &g}; h.n->addRelay(R); h.n->host(ad()); g.n->addRelay(R); g.n->browse("toy"); w.run(1500); uint8_t key[32]; memcpy(key, h.n->pk_, 32); int k = 0;
    auto M = [&] { Addr f; Bytes b; while (x.recv(f, b)) { Reader r(b.data() + 3, b.size() - 3); r.u64(); const uint64_t n = r.u64(); if (typeOf(b) == kHello) { Writer o = packet(kHelloOk); o.u64(n).u64(1).addr(f).u8(kProto).u8(0).u16(0).u16(0).str("M", 32); x.send(f, o.b.data(), o.b.size()); } if (typeOf(b) == kJoin) { const uint64_t jn = r.u64(); for (int i = 0; i < 40; i++) { Writer o = packet(kJoinOk); o.u64(jn).u8(0).u32((uint32_t)(77 + k)).raw(key, 32).u8(1).addr(Addr{V.ip, (uint16_t)(53 + k++)}); x.send(f, o.b.data(), o.b.size()); } } if (typeOf(b) == kList) for (int p = 0; p < 30; p++) { Writer o = packet(kRooms); o.u64(n).u8((uint8_t)p).u8(40).u8(8); for (int i = 0; i < 8; i++) { uint8_t kk[32] = {0}; kk[0] = (uint8_t)p; kk[1] = (uint8_t)(i + 1); o.raw(kk, 32).str("junk", 32).str("", 40).u8(1).u8(8).u8(2).u16(0); } x.send(f, o.b.data(), o.b.size()); } } };
    RoomInfo r = g.n->rooms().at(0); r.relays = {x.me, R}; g.n->addRelay(x.me); w.run(3000, M); bool seen = false; for (auto& q : g.n->rooms()) seen |= q.name == "Ada"; CHECK(seen && g.n->rooms().size() < 60, "one relay fills the list: %zu, the real one %s", g.n->rooms().size(), seen ? "there" : "gone"); w.watch(V); g.n->join(r); w.run(6000, M); CHECK(g.open.count(0), "a stalling relay keeps us out: %s", g.closed[0].c_str()); CHECK(w.out < 30000, "a flood of offers sends a stranger %zu bytes", w.out);
}
int main() { notOurAnswer(); stallingRelay(); onePacket(); callbacks(); aimAtStranger(); namedStranger(); pingStorm(); strangersAtTheDoor(); oneTakesAll(); crookedRelay(); falseHints(); seatsThroughTheRelay(); silentGuest(); portByPort(); homeAddresses(); loudRooms(); bulkData(); printf(fails ? "attacks: FAILED (%d of %d checks)\n" : "attacks: ok (%d failures, %d checks)\n", fails, checks); return fails ? 1 : 0; }
