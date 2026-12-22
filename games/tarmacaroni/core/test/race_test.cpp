// The rules: the track is drivable, bots get round, nobody cuts the corner, nobody outruns time.
#include "race.h"
#include <cstdio>
using namespace race;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main() {
    for (int n = 0; n < kTracks; n++) {
        const Track& t = track(n); float close = 1e9f, tight = 1e9f; CHECK((int)t.at.size() == kPieces, "pieces");
        for (int i = 0; i < kPieces; i++) { const V2 p = t.at[(size_t)i]; CHECK(p.x > kHalf + 1 && p.y > kHalf + 1 && p.x < kTableW - kHalf - 1 && p.y < kTableH - kHalf - 1, "track %d leaves the table at %.0f %.0f", n, p.x, p.y);
            for (int j = i + 24; j < kPieces && j < i + kPieces - 24; j++) close = std::min(close, (p - t.at[(size_t)j]).len()); const V2 a = t.out[(size_t)i], b = t.out[(size_t)((i + 1) % kPieces)]; const float turn = std::acos(std::clamp(a.dot(b), -1.f, 1.f)); if (turn > 1e-4f) tight = std::min(tight, t.piece / turn); }
        CHECK(close > 2 * kHalf + 1, "track %d: two roads are %.1f apart", n, close); CHECK(tight > kHalf + 0.2f, "track %d: a bend of radius %.1f", n, tight); printf("  track %d: %.0f long, roads %.1f apart, tightest bend %.1f\n", n, t.piece * kPieces, close, tight);
    }
    Race r(7, 5); int64_t now = 1000; const int me = r.join("Ada"); int finished = 0; double t0 = 0; bool over = false; for (int i = 0; i < 60 * 130 && !over; i++) { r.step(now += i % 3 ? 17 : 16); if (r.phase() == kGo && !t0) t0 = (double)now; over = r.phase() == kOver; }
    for (int i = 0; i < kCars; i++) if (r.at(i).used && r.at(i).done) { finished++; printf("  %s: %.1f s, place %d\n", r.at(i).name.c_str(), ((double)r.at(i).done - t0) / 1000, r.at(i).place); } CHECK(over && finished >= 4, "%d of the bots got round", finished); CHECK(r.at(me).place == r.cars() && !r.at(me).done, "a parked car is place %d", r.at(me).place); CHECK(r.at(me).points == 0, "points for parking");
    for (int i = 0; i < 60 * 10; i++) r.step(now += 16); CHECK(r.round() == 1 && r.phase() != kOver, "no next race"); while (r.phase() != kGo) r.step(now += 16);
    // full gas, straight into the macaroni, and a flood of inputs
    Cmd c; c.buttons = kGas; const V2 p0 = r.at(me).c.p; for (int i = 0; i < 60; i++) { for (int k = 0; k < 6; k++) { c.seq++; r.at(me).hands.add(c); } r.step(now += 16); } CHECK((r.at(me).c.p - p0).len() < 20, "six times the inputs: %.0f in a second", (r.at(me).c.p - p0).len());
    for (int i = 0; i < 3000; i++) { c.seq++; c.buttons = (uint8_t)(i * 7 % 16); r.at(me).hands.add(c); r.step(now += 16); const Car& q = r.at(me).c; const Track& t = r.on(); if (std::fabs((q.p - t.at[q.piece]).dot(t.out[q.piece])) > kHalf + 0.6f) { CHECK(false, "off the road by %.1f", std::fabs((q.p - t.at[q.piece]).dot(t.out[q.piece]))); break; } }
    int full = 0; for (int i = 0; i < 12; i++) full += r.join("p") < 0; CHECK(full > 0 && r.cars() == kCars, "%d cars", r.cars());
    printf(fails ? "FAILED (%d of %d checks)\n" : "ok (%d failures, %d checks)\n", fails, checks); return fails ? 1 : 0;
}
