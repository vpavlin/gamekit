// Ohmageddon between real players: host, relay and players on gk::rt's pretend internet.
#include "../src/play.h"
#include "rt_sim.h"
#include <cstdio>
using namespace sim; using namespace arena;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

struct Host {
    std::unique_ptr<Node> n; std::unique_ptr<HostSide> h; std::unique_ptr<ClientSide> me; int64_t now = 0; Input in;
    Host(Box& b, Rules r) {
        uint8_t seed[32] = {1}; Node::Events e; e.opened = [](int) {}; e.closed = [this](int p, const std::string&) { h->gone(p); }; e.message = [this](int p, const uint8_t* d, size_t k, bool rel) { h->message(p, d, k, rel, now); }; n = std::make_unique<Node>(b, seed, e);
        h = std::make_unique<HostSide>(5, r, [this](int p, const Bytes& m, bool rel) { if (p == 0) me->message(m.data(), m.size(), rel, now); else { if (m.size() > Node::kMaxMessage) { printf("too big: %zu\n", m.size()); fails++; } n->send(p, m, rel); } });
        me = std::make_unique<ClientSide>("Hosty", [this](const Bytes& m, bool rel) { h->message(0, m.data(), m.size(), rel, now); }); me->hello();
    }
    void poll(int64_t t) { now = t; n->poll(t); h->poll(t); me->poll(t, in); for (int p = 1; p < 20; p++) if (n->stats(p).open) h->ping(p, n->stats(p).rtt); }
};
struct Guest {
    std::unique_ptr<Node> n; std::unique_ptr<ClientSide> c; int64_t now = 0; Input in; std::string closed; std::string name;
    Guest(Box& b, uint8_t s, std::string nm) : name(nm) {
        uint8_t seed[32] = {s}; seed[1] = 9; Node::Events e; e.opened = [this](int) { c = std::make_unique<ClientSide>(name, [this](const Bytes& m, bool rel) { n->send(0, m, rel); }); c->hello(); }; e.closed = [this](int, const std::string& w) { closed = w; c.reset(); }; e.message = [this](int, const uint8_t* d, size_t k, bool rel) { if (c) c->message(d, k, rel, now); }; n = std::make_unique<Node>(b, seed, e);
    }
    void poll(int64_t t) { now = t; n->poll(t); if (c) c->poll(t, in); }
};
struct World {
    Net net; std::unique_ptr<Relay> relay; Box* rb; std::unique_ptr<Host> host; std::vector<std::unique_ptr<Guest>> g;
    World(Rules r, Nat nat = Nat::Cone) { rb = &net.box("5.5.5.5:47700"); relay = std::make_unique<Relay>(*rb, RelayConfig()); Addr a; Addr::parse("5.5.5.5:47700", a); host = std::make_unique<Host>(net.box("192.168.1.10:5000", net.router(nat, "6.6.6.6")), r); host->n->addRelay(a); RoomAd ad; ad.game = "ohmageddon"; ad.name = "test"; host->n->host(ad); }
    Guest& guest(const char* name, Nat nat = Nat::Cone) { const int i = (int)g.size() + 1; g.push_back(std::make_unique<Guest>(net.box(("192.168." + std::to_string(i + 1) + ".20:5000").c_str(), net.router(nat, ("7.7.7." + std::to_string(i)).c_str())), (uint8_t)(i + 1), name)); Addr a; Addr::parse("5.5.5.5:47700", a); g.back()->n->addRelay(a); g.back()->n->browse("ohmageddon"); return *g.back(); }
    void run(int ms, std::function<void()> each = nullptr) { for (int i = 0; i < ms; i += 2) { net.step(net.now + 2); relay->poll(net.now); host->poll(net.now); for (auto& x : g) x->poll(net.now); if (each) each(); } }
    bool in(Guest& x) { for (int i = 0; i < 6000; i += 10) { run(10); if (!x.n->rooms().empty()) break; } if (x.n->rooms().empty()) return false; x.n->join(x.n->rooms()[0]); for (int i = 0; i < 6000; i += 10) { run(10); if (x.c && x.c->playing() && x.c->alive()) return true; } return false; }
};

static void feel(const char* what, int delay, int jitter, double loss, Nat nat) {
    Rules r; r.bots = 4; r.goal = 200; r.roundMs = 10 * 60000; World w(r, nat); w.net.delay = delay; w.net.jitter = jitter; w.net.loss = loss; Guest& a = w.guest("Ada", nat); const bool ok = w.in(a); CHECK(ok, "%s: not in the game", what); if (!ok) return;
    w.run(2000); uint32_t rnd = 3; int64_t next = 0; double jump = 0, rough = 0; int frames = 0, stops = 0; std::vector<float> steps; V3 last[8]; float lastL[8] = {0}; bool had[8] = {false}; V3 eye; bool hadEye = false; double eyeJump = 0; size_t big = 0;
    // run about like a person: turn, strafe, jump, shoot; look at every frame a view would draw
    w.run(20000, [&] {
        rnd = rnd * 1103515245 + 12345; if (w.net.now > next) { next = w.net.now + 300 + (rnd >> 16) % 700; a.in.yaw += (float)((int)(rnd >> 10 & 255) - 128) / 90.f; a.in.buttons = (uint8_t)(kFwd | (rnd >> 20 & 3 ? 0 : kUp) | (rnd >> 22 & 1 ? kLeft : 0) | kFire); }
        if (w.net.now % 16 > 1 || !a.c) return; const auto j = a.c->frame(w.net.now, 0); big = std::max(big, j.dump().size()); frames++;
        const V3 e{j["eye"][0], j["eye"][1], j["eye"][2]}; if (j["alive"].get<bool>() && hadEye) { const double d = (e - eye).len(); if (d < 4) eyeJump = std::max(eyeJump, d); } hadEye = j["alive"].get<bool>(); eye = e;
        for (int i = 0; i < 8; i++) { const float al = j["Q"][(size_t)i * 4 + 3]; const V3 p{j["P"][(size_t)i * 4], j["P"][(size_t)i * 4 + 1], j["P"][(size_t)i * 4 + 2]}; if (al > 0 && had[i]) { const float d = (p - last[i]).len(); if (d < 3) { steps.push_back(std::fabs(d - lastL[i])); if (d > 0.8f) jump++; if (d < 0.001f && lastL[i] > 0.05f) stops++; } lastL[i] = d; } had[i] = al > 0; last[i] = p; }
    });
    for (float s : steps) rough += s; rough /= std::max<size_t>(1, steps.size()); const PeerStats s = a.n->stats(0);
    CHECK(a.c && a.c->corrected() < 1.6f, "%s: pulled back %.2f m", what, a.c ? a.c->corrected() : -1); CHECK(rough < 0.05, "%s: others move unevenly (%.3f m a frame)", what, rough); CHECK(stops < (int)steps.size() / 60 + 3, "%s: others freeze %d times", what, stops); CHECK(big < 6000, "a frame of %zu bytes", big);
    printf("  %-30s ping %3d ms: pulled back at most %.2f m, others +%d ms late, unevenness %.3f m, %d hitches in %zu; %.0f kbit/s down, %.0f up, frame %zu B\n", what, s.rtt, a.c->corrected(), a.c->interp(), rough, stops + (int)jump, steps.size(), (double)s.bytesIn * 8 / 22000, (double)s.bytesOut * 8 / 22000, big);
}

static void aim() {      // at 120 ms of ping, what you aim at is what you hit
    Rules r; r.bots = 0; r.goal = 100; World w(r); w.net.delay = 60; Guest& a = w.guest("Ada"); CHECK(w.in(a), "not in"); if (!a.c) return; w.run(1500); Match& m = w.host->h->match(); const int me = a.c->me(), him = w.host->me->me();
    int shots = 0, hit = 0; int64_t last = 0; w.host->in.buttons = kFwd; w.host->in.yaw = (float)M_PI / 2; m.at(him).b.p = {0, 0.01f, -6.5f};
    w.run(26000, [&] {
        if (m.at(him).hp < 100) { hit++; m.at(him).hp = 100; } m.at(me).rails = 9; m.at(me).hp = 100; m.at(me).owned = 31; Body& h = m.at(him).b; h.p.z = -6.5f; h.v.z = 0; if (h.p.x > 4.5f) w.host->in.yaw = -(float)M_PI / 2; if (h.p.x < -4.5f) w.host->in.yaw = (float)M_PI / 2;
        m.at(me).b.p = {0, 0.01f, -11.5f}; m.at(me).b.v = {}; a.in.weapon = kRail; const auto j = a.c->frame(w.net.now, 0); const V3 e{j["eye"][0], j["eye"][1], j["eye"][2]}; const V3 t{j["P"][(size_t)him * 4], (float)j["P"][(size_t)him * 4 + 1] + 0.9f, j["P"][(size_t)him * 4 + 2]}; const V3 d = t - e; a.in.yaw = std::atan2(d.x, d.z); a.in.pitch = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z)); a.in.buttons = 0; if (w.net.now - last > 1300 && j["Q"][(size_t)him * 4 + 3] == 1 && (V3{d.x, 0, d.z}).len() > 2) { a.in.buttons = kFire; if (w.net.now - last > 1360) { last = w.net.now; shots++; } }
    });
    CHECK(shots >= 15 && hit >= shots * 8 / 10, "aimed at what's on screen: %d of %d hit", hit, shots); printf("  aiming at a running player, ping %d ms: %d of %d shots hit\n", a.n->stats(0).rtt, hit, shots);
}

static void nearest() {      // what keys aim at: somebody in sight and near the crosshair, not somebody behind a wall
    Rules r; r.bots = 0; r.goal = 100; World w(r); Guest& a = w.guest("Ada"); CHECK(w.in(a), "not in"); if (!a.c) return; w.run(2500); Match& m = w.host->h->match(); const int me = a.c->me(), him = w.host->me->me(); nlohmann::json j;
    auto stand = [&](V3 mine, V3 his, float yaw) { a.in.yaw = yaw; a.in.pitch = 0; a.in.buttons = 0; w.run(700, [&] { m.at(me).b.p = mine; m.at(me).b.v = {}; m.at(him).b.p = his; m.at(him).b.v = {}; m.at(me).hp = m.at(him).hp = 100; }); return a.c->frame(w.net.now, 0); };
    j = stand({-12, 0.01f, -17}, {-4, 0.01f, -17}, (float)M_PI / 2 - 0.15f); CHECK(j.contains("near") && std::fabs((float)j["near"][0] - (float)M_PI / 2) < 0.05f, "in sight, 9 degrees off: %s", j.contains("near") ? j["near"].dump().c_str() : "nothing");
    j = stand({-12, 0.01f, -17}, {-4, 0.01f, -17}, (float)M_PI / 2 - 0.6f); CHECK(!j.contains("near"), "far off the crosshair");
    int seen = 0, behind = 0; for (float x = -17; x < 18; x += 3.5f) { const V3 e{x, 0.01f, -17}, t{x, 0.01f, 17}; const bool wall = !clear(e + V3{0, kEye, 0}, t + V3{0, 1.05f, 0}); j = stand(e, t, 0); if (wall) behind++; if (wall && j.contains("near")) seen++; } CHECK(behind > 2 && seen == 0, "seen through walls %d of %d times", seen, behind);
}

static void comings() {
    Rules r; r.bots = 3; World w(r); Guest& a = w.guest("Ada"); CHECK(w.in(a), "Ada isn't in"); Guest& b = w.guest("Bob\xE2\x80\xAE<b>"); CHECK(w.in(b), "Bob isn't in"); w.run(1500); auto j = a.c->frame(w.net.now, -1); int people = 0, bots = 0; bool bob = false; for (auto& p : j["roster"]) { (p["bot"].get<bool>() ? bots : people)++; bob |= p["name"] == "Bob<b>"; } CHECK(people == 3 && bots == 0, "%d people, %d bots", people, bots); CHECK(bob, "names: %s", j["roster"].dump().c_str()); CHECK(!a.c->frame(w.net.now, j["rv"]).contains("roster"), "the roster comes every frame");
    a.c->chat("hello \x01there"); w.run(300); auto f = b.c->frame(w.net.now, 0)["feed"]; bool heard = false; for (auto& x : f) heard |= x.value("chat", "") == "hello there" && x["by"] == "Ada"; CHECK(heard, "chat: %s", f.dump().c_str()); for (int i = 0; i < 40; i++) a.c->chat("spam"); w.run(500); f = b.c->frame(w.net.now, 0)["feed"]; int n = 0; for (auto& x : f) n += x.value("chat", "") == "spam"; CHECK(n <= 6, "%d of a flood got through", n);
    a.n->leave(0); w.run(1500); CHECK(w.host->h->players() == 2, "%d left", w.host->h->players()); w.host->n->unhost("the host closed the match"); w.run(500); CHECK(b.closed == "the host closed the match", "Bob sees: %s", b.closed.c_str());
}
static void junk() {      // anyone who joins can send anything
    Rules r; r.bots = 2; World w(r); Guest& a = w.guest("Eve"); CHECK(w.in(a), "not in"); std::mt19937 rng(1); const int id = a.c->me();
    for (int i = 0; i < 20000; i++) { Bytes b(rng() % 200); for (auto& c : b) c = (uint8_t)rng(); if (!b.empty() && rng() % 4) b[0] = (uint8_t)"HCTSWNRK"[rng() % 8]; w.host->h->message(1, b.data(), b.size(), rng() % 2, w.net.now); w.host->h->message(5, b.data(), b.size(), true, w.net.now); a.c->message(b.data(), b.size(), rng() % 2, w.net.now); if (i % 100 == 0) { w.run(10); a.c->frame(w.net.now, (int)(rng() % 3)); } } w.run(1000);
    const Body& b = w.host->h->match().at(id).b; CHECK(std::isfinite(b.p.x) && std::fabs(b.p.x) < 21 && std::fabs(b.p.z) < 21 && b.p.y > -1, "junk moved a player to %.1f %.1f %.1f", b.p.x, b.p.y, b.p.z); CHECK(w.host->h->match().fighters() <= kMaxPlayers, "too many");
}
int main() {
    feel("same city, straight", 8, 2, 0, Nat::Cone); feel("across a continent, straight", 25, 6, 0.01, Nat::Cone); feel("through a relay, 2% loss", 20, 8, 0.02, Nat::Symmetric); feel("bad Wi-Fi: 5% loss, 30 ms jitter", 25, 30, 0.05, Nat::Cone); aim(); nearest(); comings(); junk();
    printf(fails ? "FAILED (%d of %d checks)\n" : "ok (%d failures, %d checks)\n", fails, checks); return fails ? 1 : 0;
}
