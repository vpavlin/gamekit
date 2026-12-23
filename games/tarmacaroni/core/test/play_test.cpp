// Whole races over a pretend internet: does it feel right, and does junk do any harm?
#include "play.h"
#include "rt_sim.h"
#include <cstdio>
using namespace sim; using namespace race;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
struct Guest { std::unique_ptr<Node> n; std::unique_ptr<race::Player> c; std::string closed;
    Guest(Box& b, uint8_t s, std::string name) { uint8_t seed[32]; memset(seed, s, 32); Node::Events e; e.opened = [this, name](int) { c = std::make_unique<race::Player>(name, [this](const Bytes& x, bool r) { n->send(0, x, r); }); c->hello(); }; e.closed = [this](int, const std::string& w) { closed = w; c.reset(); }; e.message = [this, &b](int, const uint8_t* p, size_t k, bool r) { if (c) c->message(p, k, r, b.n->now); }; n = std::make_unique<Node>(b, seed, e); } };
struct World {
    Net net; std::unique_ptr<Relay> relay; Box* hb; std::unique_ptr<Node> hn; std::unique_ptr<Host> h; std::vector<std::unique_ptr<Guest>> g; Addr at; int64_t piloted = 0;
    World(int bots, Nat nat) { Addr::parse("5.5.5.5:47700", at); relay = std::make_unique<Relay>(net.box("5.5.5.5:47700"), RelayConfig()); hb = &net.box("192.168.1.10:5000", net.router(nat, "6.6.6.6")); uint8_t seed[32]; memset(seed, 1, 32); Node::Events e; e.closed = [this](int p, const std::string&) { h->gone(p); }; e.message = [this](int p, const uint8_t* d, size_t k, bool r) { h->message(p, d, k, r, net.now); }; hn = std::make_unique<Node>(*hb, seed, e); h = std::make_unique<Host>(5, bots, [this](int p, const Bytes& b, bool r) { hn->send(p, b, r); }); hn->addRelay(at); RoomAd a; a.game = "tarmacaroni"; a.name = "x"; hn->host(a); }
    Guest& guest(const char* name, Nat nat) { const int i = (int)g.size() + 1; g.push_back(std::make_unique<Guest>(net.box(("192.168." + std::to_string(i + 1) + ".20:5000").c_str(), net.router(nat, ("7.7.7." + std::to_string(i)).c_str())), (uint8_t)(i + 1), name)); Guest& x = *g.back(); x.n->addRelay(at); x.n->browse("tarmacaroni"); run(1500); CHECK(!x.n->rooms().empty(), "%s sees no race", name); if (!x.n->rooms().empty()) x.n->join(x.n->rooms()[0]); run(1500); CHECK(x.c && x.c->in(), "%s isn't in: %s", name, x.closed.c_str()); return x; }
    void run(int ms, std::function<void()> each = nullptr) { for (int i = 0; i < ms; i += 2) { net.step(net.now + 2); relay->poll(net.now); hn->poll(net.now); h->poll(net.now); for (auto& x : g) { x->n->poll(net.now); if (x->c && x->c->in()) { if (net.now - piloted >= 0) x->c->pilot(net.now); x->c->poll(net.now); } } if (each) each(); } }
};
static void feel(const char* what, int delay, int jitter, double loss, Nat nat) {
    World w(4, nat); w.net.delay = delay; w.net.jitter = jitter; w.net.loss = loss; Guest& a = w.guest("Ada", nat); w.guest("Bob", nat); if (!a.c) return; std::map<int, std::pair<double, double>> last; double worst = 0; int frames = 0, stops = 0; size_t big = 0; float pulled = 0; std::map<int, double> step;
    w.run(30000, [&] { if (w.net.now % 16 > 1 || !a.c) return; const auto j = a.c->frame(w.net.now, json{{"rv", 0}, {"track", 0}}); big = std::max(big, j.dump().size()); frames++; pulled = std::max(pulled, a.c->pulled());
        for (auto& c : j["cars"]) { const int id = c[0]; const double x = c[1], y = c[2]; if (last.count(id) && j["phase"] == 1) { const double d = std::hypot(x - last[id].first, y - last[id].second); worst = std::max(worst, d); if (d < 1e-3 && step[id] > 0.2) stops++; step[id] = d; } last[id] = {x, y}; } });
    CHECK(worst < 1.6, "%s: a car jumps %.1f", what, worst); CHECK(stops < 8, "%s: cars freeze %d times", what, stops); CHECK(pulled < 2.5f, "%s: pulled %.1f", what, pulled); CHECK(big < 9000, "frame of %zu", big); const PeerStats s = a.n->stats(0);
    printf("  %-26s ping %3d ms: pulled at most %.2f, biggest step of any car %.2f, %d freezes in %d frames; %.0f kbit/s down\n", what, s.rtt, pulled, worst, stops, frames, (double)s.bytesIn * 8 / 33000);
}
static void junk() {
    World w(3, Nat::Cone); Guest& a = w.guest("Eve", Nat::Cone); if (!a.c) return; std::mt19937 rng(1); for (int i = 0; i < 30000; i++) { Bytes b(rng() % 160); for (auto& c : b) c = (uint8_t)rng(); if (!b.empty() && rng() % 4) b[0] = (uint8_t)"HCTSWNR"[rng() % 7]; w.h->message(1, b.data(), b.size(), rng() % 2, w.net.now); w.h->message(9, b.data(), b.size(), true, w.net.now); if (b.empty() || b[0] != 'N') a.c->message(b.data(), b.size(), rng() % 2, w.net.now); if (i % 100 == 0) { w.run(10); if (a.c) a.c->frame(w.net.now, json{{"rv", (int)(rng() % 3)}}); } if (!a.c) break; }
    CHECK(w.h->race().cars() <= kCars, "%d cars", w.h->race().cars()); for (int i = 0; i < kCars; i++) if (w.h->race().at(i).used) CHECK(std::isfinite(w.h->race().at(i).c.p.x), "car %d is nowhere", i);
}
int main() { feel("same city", 8, 2, 0, Nat::Cone); feel("across a continent", 25, 6, 0.01, Nat::Cone); feel("through a relay, 2% loss", 20, 8, 0.02, Nat::Symmetric); feel("bad Wi-Fi, 5% loss", 25, 30, 0.05, Nat::Cone); junk(); printf(fails ? "FAILED (%d of %d checks)\n" : "ok (%d failures, %d checks)\n", fails, checks); return fails ? 1 : 0; }
