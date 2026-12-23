// Ohmageddon's rules, without a network: moving, the map, shooting, fair play, bots, rounds.
#include "../src/arena.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
using namespace arena;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static Body at(float x, float y, float z) { Body b; b.p = {x, y + 0.01f, z}; b.ground = true; return b; }
static void go(Body& b, float yaw, uint8_t btn, int n) { Cmd c; c.yaw = yaw; c.buttons = btn; for (int i = 0; i < n; i++) move(b, c); }

static void moving() {
    Body b = at(-12, 0, -17); go(b, (float)M_PI / 2, kFwd, 120); const float x = b.p.x; go(b, (float)M_PI / 2, kFwd, 60); CHECK(std::fabs(b.p.x - x - kRun) < 0.9f, "runs %.1f m/s", b.p.x - x);
    go(b, 0, 0, 60); CHECK(b.v.len() < 0.1f, "doesn't stop: %.2f", b.v.len());
    b = at(14, 0, -7); float top = 0; Cmd c; c.buttons = kUp; for (int i = 0; i < 60; i++) { move(b, c); top = std::max(top, b.p.y); } CHECK(top > 1.2f && top < 1.45f, "jumps %.2f m", top); CHECK(b.ground, "holding jump keeps hopping");
    b = at(-18.5f, 0, 3); go(b, 0, kFwd, 130); CHECK(b.p.y > 3.1f && b.p.z > 12, "the stairs: at %.1f %.1f %.1f", b.p.x, b.p.y, b.p.z); float drop = 9; Cmd d; d.yaw = (float)M_PI; d.buttons = kFwd; int air = 0; for (int i = 0; i < 130; i++) { move(b, d); air += !b.ground; drop = std::min(drop, b.p.y); } CHECK(drop < 0.05f && air < 12, "down the stairs: %d ticks in the air, y %.2f", air, drop);
    b = at(-12, 0, -17); go(b, (float)M_PI, kFwd, 200); CHECK(b.p.z > -20 + kRadius - 0.01f, "through the wall: %.2f", b.p.z);
    for (const auto& k : kPad) { Body p = at(k.x, k.y, k.z); p.p.x += 0.5f; go(p, 0, 0, 1); int n = 0; while ((!p.ground || n < 5) && n < 300) { go(p, 0, 0, 1); n++; } CHECK(p.p.y > 3.1f, "a pad throws you to %.1f %.1f %.1f", p.p.x, p.p.y, p.p.z); }
    // nowhere to fall out of or get stuck in: a drunk walk for five minutes
    uint32_t r = 5; b = at(0, 0, 0); Cmd w; int still = 0, worst = 0; V3 last = b.p; for (int i = 0; i < 18000; i++) { r = r * 1103515245 + 12345; if (r >> 16 & 1 && i % 20 == 0) { w.yaw = (float)(r >> 8 & 1023) / 160.f; w.buttons = (uint8_t)(kFwd | (r >> 20 & 1 ? kUp : 0) | (r >> 21 & 1 ? kLeft : 0)); } move(b, w); CHECK(std::fabs(b.p.x) < 20 && std::fabs(b.p.z) < 20 && b.p.y > -0.1f && b.p.y < 10.9f, "left the arena at %.1f %.1f %.1f", b.p.x, b.p.y, b.p.z); if (fails) return; if (i % 60 == 0) { still = (b.p - last).len() < 0.05f ? still + 1 : 0; worst = std::max(worst, still); last = b.p; } } CHECK(worst < 8, "stuck for %d s", worst);
}
static void ground() {
    for (const auto& s : kSpawn) { Body b = at(s.x, s.y, s.z); const V3 p = b.p; go(b, 0, 0, 30); CHECK((b.p - p).len() < 0.05f && b.ground, "a spawn that moves you: %.1f %.1f %.1f", s.x, s.y, s.z); }
    const auto t = std::chrono::steady_clock::now(); const Ways& w = ways(); const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count();
    std::vector<char> seen(w.at.size(), 0); std::vector<int> q{0}; seen[0] = 1; while (!q.empty()) { const int i = q.back(); q.pop_back(); for (auto& o : w.out[(size_t)i]) if (!seen[(size_t)o.to]) { seen[(size_t)o.to] = 1; q.push_back(o.to); } }
    int n = 0; size_t e = 0; for (size_t i = 0; i < seen.size(); i++) { n += seen[i]; e += w.out[i].size(); if (!seen[i]) printf("  no way to %.1f %.1f %.1f\n", w.at[i].x, w.at[i].y, w.at[i].z); } CHECK(n == (int)w.at.size(), "bots reach %d of %zu places", n, w.at.size()); printf("  bots' map: %zu places, %zu ways, %.0f ms\n", w.at.size(), e, ms);
}
static void shooting() {
    Rules r; r.bots = 0; Match m(9, r); const int a = m.join("Ada"), b = m.join("Bob"); int64_t now = 1000; auto tick = [&](int n) { for (int i = 0; i < n; i++) { now += 16; m.step(now); } }; tick(2); CHECK(m.at(a).alive && m.at(b).alive, "not spawned");
    auto place = [&](int id, V3 p) { m.at(id).b = Body(); m.at(id).b.p = p; m.at(id).b.ground = true; }; uint32_t s = 0; auto shoot = [&](uint8_t w, float yaw, uint32_t seen) { Cmd c; c.seq = ++s; c.weapon = w; c.yaw = yaw; c.pitch = -0.05f; c.buttons = kFire; c.seen = seen; m.input(a, c); };
    tick(110); place(a, {-12, 0.01f, -17}); place(b, {-2, 0.01f, -17}); m.at(a).owned = 31; m.at(a).rails = 5; m.at(a).emps = 5; const float east = (float)M_PI / 2;
    m.at(a).weapon = kRail; m.at(a).ready = 0; tick(1); shoot(kRail, east, (uint32_t)now); tick(1); CHECK(m.at(b).hp == 28 && m.at(a).rails == 4, "lance: hp %d", m.at(b).hp); tick(3); shoot(kRail, east, (uint32_t)now); tick(1); CHECK(m.at(a).rails == 4, "the lance has no pause");
    // fair to the slow: aim at where they were on your screen 150 ms ago and you hit
    m.at(b).hp = 100; m.at(b).past.clear(); m.at(a).ready = 0; for (int i = 0; i < 20; i++) { place(b, {-2, 0.01f, -17.f + (i > 9 ? (float)(i - 9) * 0.35f : 0)}); place(a, {-12, 0.01f, -17}); now += 16; m.step(now); } shoot(kRail, east, (uint32_t)(now - 170)); tick(1); CHECK(m.at(b).hp < 100, "missed someone who was there on the shooter's screen");
    m.at(b).hp = 100; m.at(a).ready = 0; shoot(kRail, east, 0); tick(1); const int old = m.at(b).hp; m.at(a).ready = 0; shoot(kRail, east, 0xFFFFFF00u); tick(1); CHECK(old >= 28 && m.at(b).alive, "made-up times");
    place(b, {-2, 0.01f, -17}); place(a, {-12, 0.01f, -17}); m.at(b).hp = 100; m.at(b).past.clear(); m.at(a).ready = 0; m.at(a).weapon = kEmp; shoot(kEmp, east, (uint32_t)now); tick(1); CHECK(m.shots().size() == 1, "no rocket"); tick(40); CHECK(m.at(b).hp < 100 || !m.at(b).alive, "rocket: hp %d", m.at(b).hp);
    while (m.at(b).alive && s < 500) { place(a, {-12, 0.01f, -17}); place(b, {-6, 0.01f, -17}); shoot(kBlaster, east, (uint32_t)now); tick(1); } auto k = m.takeKills(); CHECK(!m.at(b).alive && m.at(a).score == 1 && k.size() == 1 && k[0].by == a && k[0].who == b, "a kill counts once: %d, %zu", m.at(a).score, k.size()); tick(200); CHECK(m.at(b).alive && m.at(b).hp == 100, "not back");
    // a rocket at your own feet lifts you; walls stop a blast
    place(a, {14, 0.01f, -7}); m.at(a).hp = 100; m.at(a).ready = 0; Cmd c; c.seq = ++s; c.weapon = kEmp; c.pitch = -1.5f; c.buttons = kFire; m.at(a).weapon = kEmp; m.input(a, c); float top = 0; for (int i = 0; i < 50; i++) { tick(1); top = std::max(top, m.at(a).b.p.y); } CHECK(top > 1.6f && m.at(a).hp < 100 && m.at(a).alive, "rocket jump: %.1f m, hp %d", top, m.at(a).hp);
}
static void taser() {
    Rules r; r.bots = 0; Match m(9, r); const int a = m.join("Ada"), b = m.join("Bob"); int64_t now = 1000; uint32_t s = 0; auto tick = [&](int n) { for (int i = 0; i < n; i++) m.step(now += 16); }; tick(120); const float east = (float)M_PI / 2;
    auto place = [&](float gap) { for (int i : {a, b}) { m.at(i).b = Body(); m.at(i).b.ground = true; m.at(i).past.clear(); } m.at(a).b.p = {12, 0.01f, -7}; m.at(b).b.p = {12 + gap, 0.01f, -7}; m.at(b).hp = 100; m.at(b).shield = 0; m.at(a).ready = 0; m.at(a).weapon = kTaser; }; auto zap = [&](int by, uint8_t w, float yaw) { Cmd c; c.seq = ++s; c.weapon = w; c.yaw = yaw; c.buttons = kFire; c.seen = (uint32_t)now; m.input(by, c); };
    place(2.2f); zap(a, kTaser, east + 0.3f); tick(1); CHECK(m.at(b).hp == 64 && m.at(b).b.shock > 35, "taser: hp %d, shock %d", m.at(b).hp, m.at(b).b.shock); m.at(b).ready = 0; zap(b, kBlaster, -east); tick(1); CHECK(m.shots().empty(), "shocked hands still fire");
    m.at(a).ready = 0; tick(20); const int left = m.at(b).b.shock; zap(a, kTaser, east); tick(1); CHECK(m.at(b).b.shock < left, "held in shock"); tick(60); CHECK(m.at(b).b.shock == 0, "shock doesn't pass"); m.at(b).ready = 0; zap(b, kBlaster, -east); tick(1); CHECK(m.shots().size() == 1, "still can't fire");
    place(4.0f); zap(a, kTaser, east); tick(1); CHECK(m.at(b).hp == 100, "the taser reaches 4 m"); place(2.2f); zap(a, kTaser, -east); tick(1); CHECK(m.at(b).hp == 100, "the taser hits behind you");
    Body k = at(-14, 0, -11), f = k; k.shock = 60; go(k, 0, kFwd, 40); go(f, 0, kFwd, 40); CHECK((k.p - V3{-14, 0, -11}).len() < (f.p - V3{-14, 0, -11}).len() * 0.65f, "shock doesn't slow");
    place(3.0f); m.at(b).shield = 60; m.at(a).owned = 31; m.at(a).emps = 4; m.at(a).weapon = kEmp; zap(a, kEmp, east); tick(20); CHECK(m.at(b).shield < 25 && m.at(b).hp > 25, "an EMP against insulation: %d, hp %d", m.at(b).shield, m.at(b).hp);
}
static void fairPlay() {
    Rules r; r.bots = 0; Match m(9, r); const int a = m.join("Ada"); int64_t now = 1000; for (int i = 0; i < 5; i++) m.step(now += 16); m.at(a).b = Body(); m.at(a).b.p = {-14, 0.01f, -17}; m.at(a).b.ground = true; uint32_t s = 0; Cmd c; c.yaw = (float)M_PI / 2; c.buttons = kFwd;
    for (int i = 0; i < 60; i++) { for (int k = 0; k < 5; k++) { c.seq = ++s; m.input(a, c); } m.step(now += 16); } CHECK(m.at(a).b.p.x + 14 < kRun * 1.35f, "five times the ticks runs %.1f m in a second", m.at(a).b.p.x + 14);
    c.yaw = NAN; c.seq = ++s; m.input(a, c); c.yaw = 1e30f; c.pitch = INFINITY; c.seq = ++s; m.input(a, c); m.step(now += 16); CHECK(std::isfinite(m.at(a).b.p.x) && std::isfinite(m.at(a).yaw), "NaN got in"); c.yaw = 0; c.pitch = 0; c.seq = 3; const size_t q = m.at(a).hands.waiting(); m.input(a, c); CHECK(m.at(a).hands.waiting() == q, "an old tick was taken"); m.input(99, c); m.input(-1, c);
}
static void bots() {
    Rules r; r.bots = 6; r.goal = 20; Match m(4, r); const int me = m.join("Ada"); int64_t now = 1000; int kills = 0, falls = 0, rounds = 0, stuck = 0, picks = 0; std::vector<V3> was(kMaxPlayers); float far = 0; const auto t = std::chrono::steady_clock::now(); int n = 0; std::vector<int> by(5, 0); bool pause = false; float walked = 0; int samples = 0;
    for (; n < 60 * 60 * 12; n++) { m.step(now += (n % 3 ? 17 : 16)); for (auto& k : m.takeKills()) { kills += k.by >= 0 && k.by != k.who; falls += k.by == k.who; by[k.weapon]++; } while (!m.events().empty()) { picks += m.events().front().kind == ePickup; m.events().pop_front(); } if (m.pause() && !pause) rounds++; pause = m.pause(); if (n % 120 == 0) for (int i = 0; i < kMaxPlayers; i++) if (m.at(i).used && m.at(i).bot && m.at(i).alive) { const float d = (m.at(i).b.p - was[(size_t)i]).len(); samples++; walked += d; stuck += d < 0.4f; was[(size_t)i] = m.at(i).b.p; far = std::max(far, m.at(i).b.p.y); } }
    const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t).count() / n; CHECK(m.fighters() == 6 && m.humans() == 1, "%d fighters", m.fighters()); CHECK(kills > 60, "12 minutes of bots: %d kills", kills); CHECK(stuck * 12 < samples, "bots stand still %d of %d times", stuck, samples); CHECK(rounds >= 2, "rounds: %d", rounds); CHECK(by[1] && by[2] && by[3] && by[4], "weapons used: %d %d %d %d", by[1], by[2], by[3], by[4]); CHECK(us < 2000, "a tick takes %.0f us", us);
    printf("  12 min, 5 bots and an idler: %d kills (blaster %d, railgun %d, EMP %d, taser %d), %d own goals, %d items, %d rounds, %.0f us a tick, still %d%%\n", kills, by[1], by[2], by[3], by[4], falls, picks, rounds, us, stuck * 100 / std::max(1, samples));
    m.leave(me); for (int i = 0; i < 1200; i++) m.step(now += 16); CHECK(m.fighters() == 0, "bots stay when everyone has gone: %d", m.fighters());
    Rules f; f.bots = 8; Match full(3, f); full.join("a"); for (int i = 0; i < 1000; i++) full.step(now += 16); CHECK(full.fighters() == 8, "%d of 8", full.fighters()); for (int i = 0; i < 7; i++) CHECK(full.join("p") >= 0, "a person can't take a bot's place"); CHECK(full.join("one too many") < 0 && full.humans() == 8, "nine players");
}
int main() { moving(); ground(); shooting(); taser(); fairPlay(); bots(); printf(fails ? "FAILED (%d of %d checks)\n" : "ok (%d failures, %d checks)\n", fails, checks); return fails ? 1 : 0; }
