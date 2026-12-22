#include "race.h"
#include <array>

namespace race {
namespace {
// Control points of a closed curve, on a table of 150 x 96.
const std::vector<V2> kShape[kTracks] = {
    {{30, 14}, {62, 12}, {96, 13}, {128, 16}, {138, 32}, {126, 46}, {104, 42}, {90, 52}, {106, 64}, {130, 66}, {134, 82}, {108, 86}, {76, 82}, {62, 66}, {46, 56}, {34, 70}, {20, 82}, {12, 64}, {22, 46}, {12, 28}},
    {{40, 12}, {70, 20}, {98, 11}, {130, 14}, {140, 34}, {122, 44}, {96, 34}, {72, 40}, {84, 56}, {116, 60}, {138, 70}, {124, 86}, {92, 80}, {60, 86}, {48, 68}, {52, 48}, {36, 36}, {28, 54}, {30, 78}, {12, 76}, {10, 40}, {18, 18}},
};
V2 curve(const std::vector<V2>& p, float u) {      // Catmull-Rom
    const int n = (int)p.size(), i = (int)u; const float t = u - (float)i; auto at = [&](int k) { return p[(size_t)(((k % n) + n) % n)]; };
    const V2 a = at(i - 1), b = at(i), c = at(i + 1), d = at(i + 2);
    return (b * 2 + (c - a) * t + (a * 2 - b * 5 + c * 4 - d) * (t * t) + (b * 3 - a - c * 3 + d) * (t * t * t)) * 0.5f;
}
Track lay(int n) {
    const auto& p = kShape[n]; Track t; const int fine = (int)p.size() * 200; std::vector<V2> f; std::vector<float> l{0};
    for (int i = 0; i < fine; i++) f.push_back(curve(p, (float)i / 200));
    for (int k = 0; k < 5; k++) { std::vector<V2> g((size_t)fine); const int w = 78; V2 sum; for (int i = -w; i <= w; i++) sum = sum + f[(size_t)((i + fine) % fine)]; for (int i = 0; i < fine; i++) { g[(size_t)i] = sum * (1.f / (2 * w + 1)); sum = sum + f[(size_t)((i + w + 1) % fine)] - f[(size_t)((i - w + fine) % fine)]; } f = g; }      // rounder bends
    V2 lo = f[0], hi = f[0]; for (V2 q : f) { lo = {std::min(lo.x, q.x), std::min(lo.y, q.y)}; hi = {std::max(hi.x, q.x), std::max(hi.y, q.y)}; }
    for (V2& q : f) q = {9 + (q.x - lo.x) / (hi.x - lo.x) * (kTableW - 18), 9 + (q.y - lo.y) / (hi.y - lo.y) * (kTableH - 18)};      // and the whole table used
    f.push_back(f[0]); for (int i = 1; i <= fine; i++) { l.push_back(l.back() + (f[(size_t)i] - f[(size_t)i - 1]).len()); }
    t.piece = l.back() / kPieces; size_t k = 0;
    for (int i = 0; i < kPieces; i++) { while (l[k + 1] < t.piece * (float)i) k++; const float s = (t.piece * (float)i - l[k]) / std::max(1e-6f, l[k + 1] - l[k]); t.at.push_back(f[k] + (f[k + 1] - f[k]) * s); }
    for (int i = 0; i < kPieces; i++) { V2 d = t.at[(size_t)((i + 1) % kPieces)] - t.at[(size_t)((i + kPieces - 1) % kPieces)]; d = d * (1 / d.len()); t.out.push_back({-d.y, d.x}); }
    for (int i : {70, 188, 305}) t.oil.push_back(t.at[(size_t)i] + t.out[(size_t)i] * (i % 2 ? 2.f : -2.f));
    for (int i : {30, 130, 245, 350}) t.chilli.push_back(t.at[(size_t)i] + t.out[(size_t)i] * (i % 4 ? 2.2f : -2.2f));
    return t;
}
float turnBy(float d) { while (d > (float)M_PI) d -= 2 * (float)M_PI; while (d < -(float)M_PI) d += 2 * (float)M_PI; return d; }
}
const Track& track(int n) { static const std::array<Track, kTracks> t = [] { std::array<Track, kTracks> v; for (int i = 0; i < kTracks; i++) v[(size_t)i] = lay(i); return v; }(); return t[(size_t)(((n % kTracks) + kTracks) % kTracks)]; }
V2 nose(float a) { return {std::cos(a), std::sin(a)}; }

void drive(Car& c, const Cmd& k, const Track& t, bool go) {
    const V2 f = nose(c.a), s{-f.y, f.x}; float fwd = c.v.dot(f), side = c.v.dot(s); const uint8_t b = go ? k.buttons : 0;
    bool oil = false; for (V2 o : t.oil) oil |= (c.p - o).len() < kSpill; for (V2 o : t.chilli) if ((c.p - o).len() < kSpill) c.hot = 40;
    if (b & kGas) fwd += 17 * kDt; if (b & kBrake) fwd -= (fwd > 0 ? 34 : 9) * kDt; if (c.hot) { c.hot--; if (go) fwd += 22 * kDt; }
    fwd -= fwd * (b & kGas ? 0.62f : 0.95f) * kDt; if (fwd < -7) fwd = -7;
    const float steer = (float)((b & kRight ? 1 : 0) - (b & kLeft ? 1 : 0)), sp = std::fabs(fwd);
    c.a = turnBy(c.a + steer * (fwd < 0 ? -1.f : 1.f) * std::min(sp / 6, 1.f) * (3.1f - std::min(sp, 30.f) * 0.035f) * kDt);
    side *= std::exp(-(oil ? 0.8f : b & kBrake ? 3.2f : 6.5f) * kDt);      // tyres: braking lets the tail out, oil does it for you
    c.v = f * fwd + s * side; c.p = c.p + c.v * kDt;
    // which piece of road we're on: only ever the next ones along, so there's no way across the table
    int at = c.piece; float near = 1e9f; for (int i = -8; i <= 8; i++) { const int q = (c.piece + i + kPieces) % kPieces; const float d = (c.p - t.at[(size_t)q]).len(); if (d < near) { near = d; at = q; } }
    c.piece = (uint16_t)at; const V2 out = t.out[(size_t)at]; const float off = (c.p - t.at[(size_t)at]).dot(out), room = kHalf - kCar * 0.7f;
    if (std::fabs(off) > room) {      // macaroni: it gives a little, and takes some speed
        const float w = off > 0 ? 1.f : -1.f; c.p = c.p - out * (off - w * room); const float into = c.v.dot(out) * w; if (into > 0) c.v = (c.v - out * (into * 1.35f * w)) * (1 - std::min(0.25f, into * 0.02f));
    }
}

int Race::people() const { int n = 0; for (auto& d : d_) n += d.used && !d.bot; return n; }
int Race::cars() const { int n = 0; for (auto& d : d_) n += d.used; return n; }
void Race::place(int id, int slot) {
    const Track& t = on(); Driver& d = d_[id]; const int at = kPieces - 3 - slot / 2 * 5 - (slot % 2) * 2; const V2 o = t.out[(size_t)at]; d.c = Car(); d.c.p = t.at[(size_t)at] + o * (slot % 2 ? 1.9f : -1.9f); d.c.a = std::atan2(-o.x, o.y); d.c.piece = (uint16_t)at; d.way = at - kPieces; d.done = 0; d.hands.clear();
}
void Race::line() { phase_ = kReady; last_ = false; int n = 0; for (int i = 0; i < kCars; i++) if (d_[i].used) place(i, n++); rank(); }
int Race::join(const std::string& name, bool bot) {
    int id = -1; for (int i = 0; i < kCars && id < 0; i++) if (!d_[i].used) id = i;
    if (id < 0 && !bot) for (int i = kCars - 1; i >= 0 && id < 0; i--) if (d_[i].bot) id = i;      // a person takes a bot's car
    if (id < 0) return -1;
    d_[id] = Driver(); d_[id].used = true; d_[id].bot = bot; d_[id].name = name; d_[id].skill = 0.82f + rnd() * 0.16f; d_[id].lane = rnd() * 4 - 2; place(id, cars() - 1); rank(); return id;
}
void Race::leave(int id) { if (id >= 0 && id < kCars) { d_[id] = Driver(); rank(); } }
void Race::fill() {
    static const char* kNames[] = {"Penne", "Fusilli", "Rigatoni", "Orzo", "Farfalle", "Ziti", "Gnocco", "Ditalini"}; const int want = std::min(kCars, std::max(people(), std::min(kCars, bots_ + (bots_ ? 1 : 0))));
    while (cars() < want) { const char* n = kNames[0]; for (const char* k : kNames) { bool taken = false; for (auto& d : d_) taken |= d.used && d.name == k; if (!taken) { n = k; break; } } if (join(n, true) < 0) break; }
    for (int i = kCars - 1; i >= 0 && cars() > want; i--) if (d_[i].bot) leave(i);
}
void Race::rank() {
    std::vector<int> v; for (int i = 0; i < kCars; i++) if (d_[i].used) v.push_back(i);
    std::stable_sort(v.begin(), v.end(), [&](int a, int b) { const Driver &x = d_[a], &y = d_[b]; return (x.done > 0) != (y.done > 0) ? x.done > 0 : x.done ? x.done < y.done : x.way > y.way; });
    for (size_t i = 0; i < v.size(); i++) d_[v[i]].place = (int)i + 1;
}
Cmd Race::think(Driver& d) {      // a bot looks down the road and steers for it; it brakes when it's pointing far off
    const Track& t = on(); Cmd k; const float sp = d.c.v.len(); const int far = 4 + (int)(sp * 0.42f / t.piece); const size_t q = (size_t)((d.c.piece + far) % kPieces); const V2 to = t.at[q] + t.out[q] * d.lane - d.c.p;
    const float off = turnBy(std::atan2(to.y, to.x) - d.c.a); k.buttons = (uint8_t)((off > 0.05f ? kRight : 0) | (off < -0.05f ? kLeft : 0));
    if (std::fabs(off) > 0.55f && sp > 12) k.buttons |= kBrake; else if (sp < 27 * d.skill || d.c.hot) k.buttons |= kGas;
    if (sp > 2) d.stuck = now_; else if (now_ - d.stuck > 1200) { k.buttons = (uint8_t)(kBrake | (off > 0 ? kLeft : kRight)); if (now_ - d.stuck > 2000) d.stuck = now_; }
    return k;
}
void Race::step(int64_t now) {
    if (!ends_) ends_ = now + 4000;
    now_ = now; if (now % 500 < 17) fill();
    if (now >= ends_) { if (phase_ == kReady) { phase_ = kGo; ends_ = now + 240000; } else if (phase_ == kGo) { phase_ = kOver; ends_ = now + 9000; static const int kPoints[] = {10, 8, 6, 5, 4, 3, 2, 1}; for (auto& d : d_) if (d.used) { d.points += d.done || d.way >= kPieces ? kPoints[d.place - 1] : 0; d.wins += d.place == 1; } } else { round_++; line(); ends_ = now + 4000; } }
    const Track& t = on(); const bool go = phase_ != kReady;
    for (auto& d : d_) if (d.used) {
        const int was = d.c.piece; auto one = [&](const Cmd& c) { drive(d.c, c, t, go); return true; };
        if (d.bot) one(think(d)); else if (!d.hands.run(now, one)) one(Cmd());
        int by = d.c.piece - was; if (by > kPieces / 2) by -= kPieces; if (by < -kPieces / 2) by += kPieces; d.way += by;
        if (phase_ == kGo && !d.done && d.way >= kPieces * kLaps) { d.done = now; if (!last_) { last_ = true; ends_ = std::min(ends_, now + 25000); } }
    }
    for (int i = 0; i < kCars; i++) for (int j = i + 1; j < kCars; j++) if (d_[i].used && d_[j].used) {      // bumping
        Car &a = d_[i].c, &b = d_[j].c; const V2 g = b.p - a.p; const float l = g.len(); if (l >= kCar * 2 || l < 1e-4f) continue;
        const V2 n = g * (1 / l); const float in = (kCar * 2 - l) / 2, hit = (a.v - b.v).dot(n); a.p = a.p - n * in; b.p = b.p + n * in; if (hit > 0) { a.v = a.v - n * (hit * 0.8f); b.v = b.v + n * (hit * 0.8f); }
    }
    if (phase_ == kGo) { bool all = people() > 0; for (auto& d : d_) all &= !d.used || d.bot || d.done; if (all && last_) ends_ = std::min(ends_, now + 1500); rank(); }
}
}
