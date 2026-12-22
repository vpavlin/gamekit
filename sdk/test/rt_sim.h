#pragma once
// A pretend internet for gk::rt's tests: addresses, home routers (NATs), delay, loss. Deterministic.
#include "../rt/node.h"
#include "../rt/relay.h"
#include <algorithm>
#include <functional>
#include <queue>
#include <random>
#include <set>

namespace sim {
using namespace gk::rt;
enum class Nat { None, Cone, Symmetric };       // Cone: one public port, open to whoever it wrote to. Symmetric: another port per destination.

struct Net;
struct Router { Nat kind; uint32_t pub; std::map<std::pair<Addr, Addr>, uint16_t> out; std::map<uint16_t, Addr> in; std::map<uint16_t, std::set<Addr>> wrote; uint16_t next = 40000; };
struct Box : Wire {
    Net* n; Addr me; Router* r; std::deque<std::pair<Addr, Bytes>> q; bool dead = false;
    void send(const Addr& to, const uint8_t* p, size_t k) override;
    bool recv(Addr& from, Bytes& b) override { if (q.empty()) return false; from = q.front().first; b = q.front().second; q.pop_front(); return true; }
    std::vector<Addr> locals() const override { return {me}; }
};
struct Net {
    int64_t now = 1000; int delay = 20, jitter = 3; double loss = 0; std::mt19937 rng{7};
    std::vector<std::unique_ptr<Box>> boxes; std::vector<std::unique_ptr<Router>> routers;
    struct Fly { int64_t at; uint64_t k; Addr from, to; Bytes b; Router* via; bool operator<(const Fly& o) const { return at != o.at ? at > o.at : k > o.k; } };
    std::priority_queue<Fly> air; uint64_t k = 0;
    std::function<bool(const Addr& from, const Addr& to, Bytes& b)> tap;      // public side; false drops
    Box& box(const char* addr, Router* r = nullptr) { auto b = std::make_unique<Box>(); b->n = this; Addr::parse(addr, b->me); b->r = r; boxes.push_back(std::move(b)); return *boxes.back(); }
    Router* router(Nat kind, const char* pub) { auto r = std::make_unique<Router>(); r->kind = kind; Addr a; Addr::parse(std::string(pub) + ":1", a); r->pub = a.ip; routers.push_back(std::move(r)); return routers.back().get(); }
    void deliver(const Fly& f) {
        if (f.via) { for (auto& b : boxes) if (b->me == f.to && b->r == f.via && !b->dead) b->q.push_back({f.from, f.b}); return; }
        for (auto& b : boxes) if (!b->r && b->me == f.to && !b->dead) { b->q.push_back({f.from, f.b}); return; }
        for (auto& r : routers) if (r->pub == f.to.ip) {
            auto i = r->in.find(f.to.port); if (i == r->in.end() || !r->wrote[f.to.port].count(f.from)) return;      // the router drops strangers
            for (auto& b : boxes) if (b->r == r.get() && b->me == i->second && !b->dead) b->q.push_back({f.from, f.b});
            return;
        }
    }
    void step(int64_t to) { while (!air.empty() && air.top().at <= to) { Fly f = air.top(); air.pop(); now = std::max(now, f.at); deliver(f); } now = to; }
};
inline void Box::send(const Addr& to, const uint8_t* p, size_t k) {
    if (dead) return;
    Net::Fly f; f.b.assign(p, p + k); f.k = n->k++; f.to = to; f.from = me; f.via = nullptr; int d = n->delay + (int)(n->rng() % (unsigned)(n->jitter + 1));
    if (to.ip == 0xFFFFFFFFu) { for (auto& b : n->boxes) if (b.get() != this && b->r == r && r && b->me.port == to.port) b->q.push_back({me, f.b}); return; }
    if (r && to.isPrivate()) { f.via = r; d = 1; }
    else if (r) {
        auto key = std::make_pair(me, r->kind == Nat::Symmetric ? to : Addr{}); auto i = r->out.find(key);
        if (i == r->out.end()) { i = r->out.emplace(key, r->next++).first; r->in[i->second] = me; }
        r->wrote[i->second].insert(to); f.from = Addr{r->pub, i->second};
        if (to.ip == r->pub) return;                 // no way round through the router's own front door
    }
    if (!f.via) { if ((double)(n->rng() % 100000) / 100000 < n->loss) return; if (n->tap && !n->tap(f.from, f.to, f.b)) return; }
    f.at = n->now + d; n->air.push(f);
}
}
