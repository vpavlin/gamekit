#include "arena.h"
#include <algorithm>
#include <queue>

namespace arena {

namespace {
bool overlaps(V3 p, const MapBox& b) { return p.x + kRadius > b.x0 && p.x - kRadius < b.x1 && p.z + kRadius > b.z0 && p.z - kRadius < b.z1 && p.y + kHeight > b.y0 && p.y < b.y1; }
bool hits(V3 p) { for (const auto& b : kBox) if (overlaps(p, b)) return true; return false; }
// Slide one axis, stopping at the first box; true if something was in the way.
bool slide(V3& p, int axis, float d) {
    if (d == 0) return false;
    float V3::*ax = axis == 0 ? &V3::x : axis == 1 ? &V3::y : &V3::z; V3 q = p; q.*ax += d; bool hit = false;
    for (const auto& b : kBox) if (overlaps(q, b)) {
        hit = true; const float lo = axis == 0 ? b.x0 - kRadius : axis == 1 ? b.y0 - kHeight : b.z0 - kRadius, hi = axis == 0 ? b.x1 + kRadius : axis == 1 ? b.y1 : b.z1 + kRadius;
        q.*ax = d > 0 ? std::min(q.*ax, lo - 0.001f) : std::max(q.*ax, hi + 0.001f);
    }
    p = q; return hit;
}
float wrap(float a) { while (a > (float)M_PI) a -= 2 * (float)M_PI; while (a < -(float)M_PI) a += 2 * (float)M_PI; return a; }
}

void move(Body& b, const Cmd& c) {
    const V3 f{std::sin(c.yaw), 0, std::cos(c.yaw)}, r{std::cos(c.yaw), 0, -std::sin(c.yaw)};
    V3 w = f * (float)((c.buttons & kFwd ? 1 : 0) - (c.buttons & kBack ? 1 : 0)) + r * (float)((c.buttons & kRight ? 1 : 0) - (c.buttons & kLeft ? 1 : 0));
    if (w.x != 0 || w.z != 0) w = w.unit(); else w = {};
    V3 h{b.v.x, 0, b.v.z};
    if (b.ground) { const float s = h.len(); if (s > 0) h = h * (std::max(0.f, s - std::max(s, 3.f) * 8.f * kDt) / s); }        // friction
    if (b.shock) b.shock--;
    const float want = (b.ground ? kRun : 2.6f) * (b.shock ? 0.5f : 1.f), acc = (b.ground ? 11.f : 9.f) * kRun * kDt, add = want - h.dot(w);                    // in the air you steer, not stop
    if ((w.x != 0 || w.z != 0) && add > 0) h = h + w * std::min(acc, add);
    b.v.x = h.x; b.v.z = h.z;
    const bool up = c.buttons & kUp; if (up && b.ground && !b.held) { b.v.y = kJump; b.ground = false; b.held = true; } if (!up) b.held = false;
    b.v.y -= kGravity * kDt; if (b.v.y < -40) b.v.y = -40;
    const float sp = b.v.len(); if (sp > 45) b.v = b.v * (45 / sp);

    const bool was = b.ground; V3 p = b.p, step = b.v * kDt; V3 q = p; const bool hx = slide(q, 0, step.x), hz = slide(q, 2, step.z);
    if ((hx || hz) && was) {      // a step up?
        V3 u = p; if (!slide(u, 1, kStep)) { const bool ux = slide(u, 0, step.x), uz = slide(u, 2, step.z); slide(u, 1, -kStep - 0.02f); const V3 a = u - p, k = q - p; if (a.x * a.x + a.z * a.z > k.x * k.x + k.z * k.z + 1e-6f) { q = u; if (!ux) b.v.x = b.v.x; else b.v.x = 0; if (uz) b.v.z = 0; b.p = q; b.ground = true; b.v.y = std::min(b.v.y, 0.f); goto pads; } }
    }
    if (hx) b.v.x = 0;
    if (hz) b.v.z = 0;
    { const float dy = step.y; const bool hy = slide(q, 1, dy); if (hy) { b.ground = dy < 0; b.v.y = 0; } else b.ground = false; }
    if (was && !b.ground && b.v.y <= 0) { V3 d = q; if (slide(d, 1, -kStep)) { q = d; b.ground = true; b.v.y = 0; } }        // walking down steps keeps your feet on them
    b.p = q;
pads:
    if (b.ground) for (const auto& k : kPad) { const float dx = b.p.x - k.x, dz = b.p.z - k.z; if (dx * dx + dz * dz < 1.0f && std::fabs(b.p.y - k.y) < 0.2f) { b.v = {k.vx, k.vy, k.vz}; b.p.x = k.x; b.p.z = k.z; b.ground = false; break; } }
}

float rayWorld(V3 o, V3 d, float far) {
    const float ix = 1 / (d.x == 0 ? 1e-9f : d.x), iy = 1 / (d.y == 0 ? 1e-9f : d.y), iz = 1 / (d.z == 0 ? 1e-9f : d.z); float best = far;
    for (const auto& b : kBox) {
        const float ax = (b.x0 - o.x) * ix, bx = (b.x1 - o.x) * ix, ay = (b.y0 - o.y) * iy, by = (b.y1 - o.y) * iy, az = (b.z0 - o.z) * iz, bz = (b.z1 - o.z) * iz;
        const float n = std::max({std::min(ax, bx), std::min(ay, by), std::min(az, bz)}), f = std::min({std::max(ax, bx), std::max(ay, by), std::max(az, bz)});
        if (f >= std::max(n, 0.f) && n < best) best = std::max(n, 0.f);
    }
    return best;
}
float rayBody(V3 o, V3 d, V3 feet, float far) {       // an upright capsule, a little generous
    constexpr float r = 0.46f; const float a = d.x * d.x + d.z * d.z, ox = o.x - feet.x, oz = o.z - feet.z, b = ox * d.x + oz * d.z, c = ox * ox + oz * oz - r * r; float best = far;
    if (a > 1e-9f) { const float h = b * b - a * c; if (h >= 0) { const float t = std::max(0.f, (-b - std::sqrt(h)) / a), y = o.y + d.y * t - feet.y; if (((-b + std::sqrt(h)) / a) > 0 && y > 0.1f && y < kHeight && t < best) best = t; } }
    for (float cy : {kHeight - 0.25f, 0.4f}) { const V3 q{ox, o.y - feet.y - cy, oz}; const float B = q.dot(d), C = q.dot(q) - 0.2f, H = B * B - C; if (H >= 0) { const float t = -B - std::sqrt(H); if (t > 0 && t < best) best = t; } }
    return best;
}
bool clear(V3 a, V3 b) { const V3 d = b - a; const float l = d.len(); return l < 0.01f || rayWorld(a, d * (1 / l), l) >= l - 0.01f; }

// ---- the match

Match::Match(uint32_t seed, Rules r) : r_(r), s_(seed ? seed : 1) { items_ = (1u << kItems) - 1; ends_ = r_.roundMs; for (int i = 0; i < kMaxPlayers; i++) p_[i].id = i; }

Event& Match::ev(uint8_t kind, V3 p, int a, int b, int n) { Event e; e.id = nextEv_++; e.kind = kind; e.a = (int8_t)a; e.b = (int8_t)b; e.n = (uint8_t)std::clamp(n, 0, 255); e.p = p; e.t = now_; ev_.push_back(e); while (ev_.size() > 300) ev_.pop_front(); return ev_.back(); }

int Match::humans() const { int n = 0; for (auto& p : p_) n += p.used && !p.bot; return n; }
int Match::fighters() const { int n = 0; for (auto& p : p_) n += p.used; return n; }

int Match::join(const std::string& name, bool bot) {
    int id = -1; for (auto& p : p_) if (!p.used) { id = p.id; break; }
    if (id < 0 && !bot) for (auto& p : p_) if (p.bot) { id = p.id; break; }          // a person takes a bot's place
    if (id < 0) return -1;
    Player& p = p_[id]; p = Player(); p.id = id; p.used = true; p.bot = bot; p.name = name; p.color = (uint8_t)id; p.back = now_ + (bot ? 600 : 0); p.skill = 0.30f + 0.45f * rnd01(); return id;
}
void Match::leave(int id) { if (id >= 0 && id < kMaxPlayers) { p_[id] = Player(); p_[id].id = id; } }

void Match::fillBots() {
    static const char* names[] = {"Fuse", "Ohm", "Sparrow", "Relay Ray", "Kilo", "Static", "Ampere", "Dynamo", "Breaker", "Wattson"};
    const int want = humans() ? std::min(kMaxPlayers, r_.bots) : 0;
    if (fighters() < want) { std::string n; for (int k = 0; k < 20; k++) { n = names[rnd() % 10]; bool taken = false; for (auto& p : p_) if (p.used && p.name == n) taken = true; if (!taken) break; } join(n, true); }
    else if (fighters() > want) for (int i = kMaxPlayers - 1; i >= 0; i--) if (p_[i].used && p_[i].bot && !(p_[i].alive && fighters() - want < 1)) { leave(i); break; }
}

void Match::input(int id, const Cmd& c) {
    if (id < 0 || id >= kMaxPlayers || !p_[id].used || p_[id].bot) return;
    Player& p = p_[id]; const uint32_t top = p.cmds.empty() ? p.last.seq : p.cmds.back().seq; if ((int32_t)(c.seq - top) <= 0) return;
    Cmd k = c; if (!std::isfinite(k.yaw) || !std::isfinite(k.pitch)) return; k.yaw = wrap(std::fmod(k.yaw, 2 * (float)M_PI)); k.pitch = std::clamp(k.pitch, -1.54f, 1.54f); p.cmds.push_back(k); while (p.cmds.size() > 30) p.cmds.pop_front();
}

void Match::spawn(Player& p) {
    int best = 0; float far = -1e9f;
    for (int i = 0; i < kSpawns; i++) { const V3 s{kSpawn[i].x, kSpawn[i].y, kSpawn[i].z}; float d = 40 + rnd01() * 14; for (auto& o : p_) if (o.used && o.alive && o.id != p.id) { const float k = (o.b.p - s).len(); d = std::min(d, k + (clear(o.b.p + V3{0, kEye, 0}, s + V3{0, 1, 0}) ? 0 : 9) + rnd01() * 5); } if (d > far) { far = d; best = i; } }
    p.b = Body(); p.b.p = {kSpawn[best].x, kSpawn[best].y + 0.01f, kSpawn[best].z}; p.yaw = kSpawn[best].yaw; p.pitch = 0; p.hp = 100; p.shield = 0; p.weapon = kBlaster; p.owned = kAlways; p.rails = p.emps = 0; p.alive = true; p.streak = 0; p.ready = now_ + 250; p.safe = now_ + 1500; p.past.clear(); p.foe = -1; p.path.clear(); p.lastHitBy = -1;
    ev(eSpawn, p.b.p, p.id);
}

V3 Match::seenAt(const Player& t, uint32_t when) const {       // where this one was on the shooter's screen (at most 300 ms ago)
    const int64_t w = std::clamp<int64_t>((int64_t)when, now_ - 300, now_); const Player::Past* a = nullptr;
    for (const auto& q : t.past) { if (q.t >= w) { if (!a || !a->alive || !q.alive || q.t == a->t || (q.p - a->p).len() > 3) return q.p; const float k = (float)(w - a->t) / (float)(q.t - a->t); return a->p + (q.p - a->p) * k; } a = &q; }
    return t.b.p;
}

void Match::hurt(Player& t, int by, int dmg, uint8_t weapon, V3 push, V3 from, int shock) {
    if (!t.alive || pause_) return;
    t.b.v = t.b.v + push; if (push.y > 1) t.b.ground = false;
    if (now_ < t.safe && by != t.id) return;
    if (shock && by != t.id && now_ >= t.grit) { t.b.shock = (uint8_t)shock; t.grit = now_ + 1700; }      // nobody is held in shock
    if (weapon == kEmp && by != t.id) t.shield = std::max(0, t.shield - dmg / 2);                          // an EMP eats insulation
    const int sh = std::min(t.shield, dmg * 2 / 3); t.shield -= sh; t.hp -= dmg - sh; if (by >= 0 && by != t.id) { t.lastHitBy = by; t.lastHitAt = now_; }
    { Event& e = ev(eHurt, t.b.p, t.id, by, dmg); e.q = from; } if (by >= 0 && by != t.id) ev(eHit, t.b.p, by, t.id, dmg);
    if (t.hp > 0) return;
    t.alive = false; t.deaths++; t.streak = 0; t.back = now_ + 2200; t.cmds.clear();
    const int k = by == t.id && t.lastHitBy >= 0 && now_ - t.lastHitAt < 4000 ? t.lastHitBy : by;
    if (k >= 0 && k != t.id) { p_[k].score++; p_[k].streak++; } else t.score--;
    kills_.push_back({k, t.id, weapon}); ev(eBlast, t.b.p + V3{0, 0.9f, 0}, k, t.id, 2);
}

void Match::blast(V3 at, int by, V3 n) {
    constexpr float R = 3.6f; ev(eBlast, at + n * 0.1f, by, -1, 1);
    for (auto& t : p_) if (t.used && t.alive) {
        const V3 c = t.b.p + V3{0, 0.9f, 0}; const V3 d = c - at; const float l = std::max(0.f, d.len() - 0.4f); if (l >= R || !clear(at + n * 0.15f, c)) continue; const float k = 1 - l / R; const V3 u = (d + V3{0, 0.35f, 0}).unit();
        hurt(t, by, (int)(k * (t.id == by ? 38 : 62)) + 6, kEmp, u * ((t.id == by ? 15.f : 11.f) * (0.35f + 0.65f * k)), at, k > 0.35f ? 30 : 0);
    }
}

void Match::fire(Player& p, const Cmd& c) {
    if (now_ < p.ready || pause_ || p.b.jammed()) return;
    const V3 eye = p.b.p + V3{0, kEye, 0}, d = facing(c.yaw, c.pitch), r{std::cos(c.yaw), 0, -std::sin(c.yaw)}, from = eye + d * 0.5f + r * 0.18f + V3{0, -0.16f, 0};
    if (p.weapon == kRail && p.rails <= 0) p.weapon = kBlaster;
    if (p.weapon == kEmp && p.emps <= 0) p.weapon = kBlaster;
    p.safe = 0;
    if (p.weapon == kTaser) {
        p.ready = now_ + 850; int who = -1; float best = kTaserReach; V3 to = eye + d * std::min(kTaserReach, rayWorld(eye, d, kTaserReach));
        for (auto& t : p_) if (t.used && t.alive && t.id != p.id) { const V3 c0 = seenAt(t, c.seen) + V3{0, 1.0f, 0}, k = c0 - eye; const float l = std::max(0.01f, k.len() - 0.4f); if (l < best && k.unit().dot(d) > 0.80f && clear(eye, c0)) { best = l; who = t.id; to = c0; } }      // it finds its mark: close is enough
        Event& e = ev(eFire, from, p.id, who, kTaser); e.q = to; if (who >= 0) hurt(p_[who], p.id, 36, kTaser, d * 2.f, eye, 42); return;
    }
    if (p.weapon == kRail) {
        p.rails--; p.ready = now_ + 1050; float far = rayWorld(eye, d, 120); int who = -1;
        for (auto& t : p_) if (t.used && t.alive && t.id != p.id) { const float k = rayBody(eye, d, seenAt(t, c.seen), far); if (k < far) { far = k; who = t.id; } }
        Event& e = ev(eFire, from, p.id, who, kRail); e.q = eye + d * far; if (who >= 0) hurt(p_[who], p.id, 72, kRail, d * 5.f + V3{0, 1.5f, 0}, eye); return;
    }
    Shot s; s.id = nextShot_++; s.kind = p.weapon == kEmp ? 2 : 1; s.owner = (int8_t)p.id; s.born = now_; s.dead = false; const float aim = rayWorld(eye, d, 60); const V3 to = eye + d * std::max(aim, 4.f); s.p = from; if (!clear(eye, from)) s.p = eye;
    s.v = (to - s.p).unit() * (s.kind == 2 ? 24.f : 46.f); if (p.weapon == kEmp) { p.emps--; p.ready = now_ + 750; } else p.ready = now_ + 115;
    // The shooter saw the others where they were a moment ago: let the shot catch up with that moment.
    const float lag = p.bot ? 0 : std::min(0.12f, (float)std::max<int64_t>(0, now_ - (int64_t)c.seen) / 1000.f * 0.5f); const float ahead = std::min(s.v.len() * lag, std::max(0.f, rayWorld(s.p, s.v.unit(), 60) - 0.3f)); bool near = false; for (auto& t : p_) if (t.used && t.alive && t.id != p.id && (t.b.p - s.p).len() < ahead + 2) near = true; if (!near) s.p = s.p + s.v.unit() * ahead;
    Event& e = ev(eFire, s.p, p.id, -1, p.weapon); e.q = s.v; e.b = -1; shots_.push_back(s); if (shots_.size() > 60) shots_.erase(shots_.begin());
}

void Match::run(Player& p, const Cmd& c) {
    p.yaw = c.yaw; p.pitch = c.pitch; const Body before = p.b; move(p.b, c); if (before.ground && !p.b.ground && p.b.v.y > kJump + 0.5f) ev(ePad, before.p, p.id);
    if (c.weapon >= kBlaster && c.weapon <= kTaser && (p.owned >> c.weapon & 1) && (c.weapon != kRail || p.rails > 0) && (c.weapon != kEmp || p.emps > 0) && c.weapon != p.weapon) { p.weapon = c.weapon; p.ready = std::max(p.ready, now_ + 180); }
    if (c.buttons & kFire) fire(p, c);
}

void Match::newRound() { pause_ = false; round_++; ends_ = now_ + r_.roundMs; shots_.clear(); items_ = (1u << kItems) - 1; for (auto& p : p_) if (p.used) { p.score = p.deaths = p.streak = 0; p.alive = false; p.back = now_; p.cmds.clear(); } }

std::vector<int> Match::order() const { std::vector<int> v; for (auto& p : p_) if (p.used) v.push_back(p.id); std::sort(v.begin(), v.end(), [&](int a, int b) { return p_[a].score != p_[b].score ? p_[a].score > p_[b].score : p_[a].deaths != p_[b].deaths ? p_[a].deaths < p_[b].deaths : a < b; }); return v; }

void Match::step(int64_t now) {
    if (!now_) { ends_ += now; for (auto& p : p_) if (p.used) p.back = now; }
    now_ = now;
    if (now_ >= ends_) { if (pause_) newRound(); else { pause_ = true; ends_ = now_ + r_.pauseMs; } }
    if (now_ % 500 < 17) fillBots();
    for (auto& p : p_) if (p.used) {
        if (!p.alive) { p.credit = 0; if (now_ >= p.back && !pause_) spawn(p); else { while (!p.cmds.empty()) { p.last = p.cmds.front(); p.cmds.pop_front(); } continue; } }
        if (p.bot) { const Cmd c = think(p); run(p, c); p.last = c; }
        else {
            // The player's own ticks, as they come: usually one, two after a hiccup, never more than time allows.
            p.credit = std::min(p.credit + 1.0, 12.0); int n = 0;
            while (!p.cmds.empty() && p.credit >= 0.5 && n < 4 && p.alive) { const Cmd c = p.cmds.front(); p.cmds.pop_front(); run(p, c); p.last = c; p.credit -= 1; n++; if (p.cmds.size() < 3) break; }
            if (n) p.heard = now_; else if (p.alive && now_ - p.heard > 250) { Cmd c; c.seq = p.last.seq; c.yaw = p.yaw; c.pitch = p.pitch; c.weapon = p.weapon; run(p, c); }      // gone quiet: the world goes on without their hands
        }
        for (int i = 0; i < kItems; i++) if (p.alive && (items_ >> i & 1)) {
            const MapItem& k = kItem[i]; const float dx = p.b.p.x - k.x, dz = p.b.p.z - k.z; if (dx * dx + dz * dz > 1.2f || std::fabs(p.b.p.y - k.y) > 1.3f) continue; int64_t back = 15000;
            if (k.kind == kHealth) { if (p.hp >= 100) continue; p.hp = std::min(100, p.hp + 40); } else if (k.kind == kShield) { if (p.shield >= 100) continue; p.shield = std::min(100, p.shield + 40); back = 20000; } else if (k.kind == kBigShield) { if (p.shield >= 100) continue; p.shield = 100; back = 40000; }
            else if (k.kind == kRailItem) { if (p.rails >= 10) continue; const bool had = p.owned >> kRail & 1; p.owned |= 1 << kRail; p.rails = std::min(10, p.rails + 5); if (!had && p.bot) p.weapon = kRail; back = 20000; } else { if (p.emps >= 16) continue; p.owned |= 1 << kEmp; p.emps = std::min(16, p.emps + 8); if (p.bot && p.weapon == kBlaster) p.weapon = kEmp; }
            items_ &= ~(1u << i); itemBack_[i] = now_ + back; ev(ePickup, {k.x, k.y + 0.7f, k.z}, p.id, i, k.kind);
        }
        p.past.push_back({now_, p.b.p, p.alive}); while (p.past.size() > 30) p.past.pop_front();
    }
    for (int i = 0; i < kItems; i++) if (!(items_ >> i & 1) && now_ >= itemBack_[i]) items_ |= 1u << i;
    for (auto& s : shots_) if (!s.dead) {
        const float l = s.v.len() * kDt; const V3 d = s.v.unit(); float far = rayWorld(s.p, d, l); int who = -1; for (auto& t : p_) if (t.used && t.alive && t.id != s.owner) { const float k = rayBody(s.p, d, t.b.p, far); if (k < far) { far = k; who = t.id; } }
        const V3 at = s.p + d * far;
        if (who >= 0) { s.dead = true; if (s.kind == 2) { hurt(p_[who], s.owner, 20, kEmp, d * 5.f, at - d * 3.f); blast(at, s.owner, d * -1.f); } else { hurt(p_[who], s.owner, 11, kBlaster, d * 1.2f, at - d * 4.f); ev(eSpark, at, s.owner, who); } }
        else if (far < l) { s.dead = true; if (s.kind == 2) blast(at, s.owner, d * -1.f); else ev(eSpark, at, s.owner); } else s.p = at;
        if (now_ - s.born > 4000) s.dead = true;
    }
    shots_.erase(std::remove_if(shots_.begin(), shots_.end(), [](const Shot& s) { return s.dead; }), shots_.end());
    if (!pause_) for (auto& p : p_) if (p.used && p.score >= r_.goal) { pause_ = true; ends_ = now_ + r_.pauseMs; break; }
}

// ---- the bots

const Ways& ways() {
    static const Ways w = [] {
        Ways g; auto add = [&](V3 p) { if (hits(p + V3{0, 0.05f, 0})) return; for (auto& q : g.at) if ((q - p).len() < 1.4f) return; g.at.push_back(p); };
        for (auto& p : kPad) add({p.x, p.y, p.z});
        for (auto& s : kSpawn) add({s.x, s.y, s.z});
        for (auto& i : kItem) add({i.x, i.y, i.z});
        for (float y : {0.f, 3.2f}) for (float x = -18; x <= 18; x += 4.5f) for (float z = -18; z <= 18; z += 4.5f) { V3 p{x, y, z}; if (!hits(p + V3{0, 0.05f, 0}) && (y == 0 || rayWorld(p + V3{0, 0.5f, 0}, {0, -1, 0}, 2) < 0.6f)) add(p); }
        for (float z : {4.f, 7.f, 10.f, 14.f}) { add({-18.5f, 0, z}); add({18.5f, 0, -z}); } add({-18.5f, 3.2f, 14.5f}); add({18.5f, 3.2f, -14.5f}); add({0, 3.2f, 8}); add({0, 3.2f, -8}); add({0, 0, 6}); add({0, 0, -6}); add({-9.75f, 0.85f, 0});
        for (auto& p : g.at) { V3 d = p; for (int i = 0; i < 8 && !slide(d, 1, -0.5f); i++) {} p = d; }          // onto the floor
        g.out.resize(g.at.size());
        for (size_t a = 0; a < g.at.size(); a++) {
            for (auto& k : kPad) if ((g.at[a] - V3{k.x, k.y, k.z}).len() < 0.9f) {      // a pad: see where it throws you
                Body b; b.p = {k.x, k.y, k.z}; b.v = {k.vx, k.vy, k.vz}; int n = 0; for (; n < 240 && !(b.ground && n > 5); n++) move(b, Cmd()); int c = -1; float m = 3.5f; for (size_t i = 0; i < g.at.size(); i++) if (std::fabs(g.at[i].y - b.p.y) < 0.6f && (g.at[i] - b.p).len() < m) { m = (g.at[i] - b.p).len(); c = (int)i; } if (c >= 0 && c != (int)a) g.out[a].push_back({c, (float)n * kDt, false, true});
            }
            if (!g.out[a].empty()) continue;
            for (size_t z = 0; z < g.at.size(); z++) {
                const float dist = (g.at[z] - g.at[a]).len(); if (a == z || dist > 9.5f) continue;
                for (bool jump : {false, true}) {
                    Body b; b.p = g.at[a] + V3{0, 0.02f, 0}; b.ground = true; bool ok = false; int n = 0;
                    for (; n < (int)(dist / kRun * 60 * 2.2f) + 25; n++) { const V3 d = g.at[z] - b.p; if (d.x * d.x + d.z * d.z < 0.35f && std::fabs(d.y) < 0.6f) { ok = true; break; } Cmd c; c.yaw = std::atan2(d.x, d.z); c.buttons = kFwd | (jump && n % 34 < 4 && n > 2 ? kUp : 0); move(b, c); if (b.v.y > kJump + 1) break; }
                    if (ok) { g.out[a].push_back({(int)z, (float)n * kDt + (jump ? 0.5f : 0), jump, false}); break; }
                }
            }
        }
        return g;
    }();
    return w;
}

namespace {
int nearest(const Ways& w, V3 p) { int b = 0; float m = 1e9f; for (size_t i = 0; i < w.at.size(); i++) { const V3 d = w.at[i] - p; const float k = std::sqrt(d.x * d.x + d.z * d.z) + std::fabs(d.y) * 4; if (k < m) { m = k; b = (int)i; } } return b; }
std::vector<int> route(const Ways& w, int a, int z) {
    std::vector<float> c(w.at.size(), 1e9f); std::vector<int> from(w.at.size(), -1); std::priority_queue<std::pair<float, int>> q; c[(size_t)a] = 0; q.push({0, a});
    while (!q.empty()) { auto [k, i] = q.top(); q.pop(); if (i == z) break; if (-k > c[(size_t)i]) continue; for (auto& o : w.out[(size_t)i]) if (c[(size_t)i] + o.cost < c[(size_t)o.to]) { c[(size_t)o.to] = c[(size_t)i] + o.cost; from[(size_t)o.to] = i; q.push({-c[(size_t)o.to], o.to}); } }
    std::vector<int> r; if (from[(size_t)z] < 0) return r; for (int i = z; i != a; i = from[(size_t)i]) r.push_back(i); return r;       // the next step is at the back
}
}

int nearestPlace(V3 p) { return nearest(ways(), p); }
std::vector<int> wayTo(int a, int z) { return route(ways(), a, z); }

Cmd Match::think(Player& p) {
    const Ways& w = ways(); Cmd c; c.seq = p.last.seq + 1; c.seen = (uint32_t)now_; c.weapon = p.weapon; const V3 eye = p.b.p + V3{0, kEye, 0};
    if (now_ >= p.think) {      // look around, ten times a second or so
        p.think = now_ + 90 + rnd() % 60; int foe = -1; float best = 1e9f;
        for (auto& t : p_) if (t.used && t.alive && t.id != p.id) { const V3 at = t.b.p + V3{0, 1.1f, 0}, d = at - eye; const float l = d.len(); const bool front = d.unit().dot(facing(p.yaw, p.pitch)) > 0.25f || l < 6 || t.id == p.foe || (t.id == p.lastHitBy && now_ - p.lastHitAt < 1500); if (!front || !clear(eye, at)) continue; const float k = l + (t.id == p.foe ? -6 : 0); if (k < best) { best = k; foe = t.id; } }
        if (foe != p.foe) { p.foe = foe; p.sawAt = now_; p.aimX = (rnd01() - 0.5f) * 0.30f; p.aimY = (rnd01() - 0.5f) * 0.16f; }
        const bool rails = p.rails > 0, emps = p.emps > 0; p.weapon = foe >= 0 && best < 2.4f ? kTaser : foe >= 0 && emps && best < 16 && best > 3.5f ? kEmp : rails && best > 9 ? kRail : kBlaster; c.weapon = p.weapon;
    }
    // where to go: something useful, or wherever the fight is
    if (p.path.empty()) {
        const int a = nearest(w, p.b.p); int goal = -1; float best = -1e9f;
        for (int i = 0; i < kItems; i++) { const int k = kItem[i].kind; float v = !(items_ >> i & 1) ? -30 : k == kHealth ? (100 - p.hp) * 0.7f - 8 : k == kBigShield ? 34 : k == kShield ? 14 - p.shield * 0.3f : k == kEmpItem ? (p.emps ? 2 : 30) : (p.rails ? 2 : 24); v -= ((V3{kItem[i].x, kItem[i].y, kItem[i].z}) - p.b.p).len() * 0.7f; v += rnd01() * 16; if (v > best) { best = v; goal = nearest(w, {kItem[i].x, kItem[i].y, kItem[i].z}); } }
        if (best < 2 || goal == a) goal = (int)(rnd() % w.at.size());
        p.path = route(w, a, goal); p.node = a; if (p.path.empty() && goal == a) p.path = {(int)(rnd() % w.at.size())};
    }
    if (now_ - p.stuckAt > 900) { if ((p.b.p - p.stuckP).len() < 0.7f) p.path.clear(); p.stuckAt = now_; p.stuckP = p.b.p; }
    V3 go = p.b.p; bool jump = false;
    if (!p.path.empty()) { const int n = p.path.back(); go = w.at[(size_t)n]; const V3 d = go - p.b.p; if (d.x * d.x + d.z * d.z < 0.5f && std::fabs(d.y) < 0.8f) { p.node = n; p.path.pop_back(); } else for (auto& o : w.out[(size_t)p.node]) if (o.to == n) jump = o.jump; }
    const float walk = std::atan2(go.x - p.b.p.x, go.z - p.b.p.z);
    float yaw = walk, pitch = 0; const bool fight = p.foe >= 0 && p_[p.foe].alive;
    if (fight) {
        const Player& t = p_[p.foe]; V3 at = t.b.p + V3{0, p.weapon == kEmp ? 0.35f : 1.05f, 0}; const float l = (at - eye).len(); if (p.weapon != kRail) at = at + V3{t.b.v.x, t.b.ground ? 0 : t.b.v.y * 0.5f, t.b.v.z} * (l / (p.weapon == kEmp ? 24.f : 46.f) * (0.4f + 0.6f * p.skill));
        const V3 d = at - eye; const float miss = 1.25f - p.skill; p.aimX += (rnd01() - 0.5f) * 0.022f * miss - p.aimX * 0.03f; p.aimY += (rnd01() - 0.5f) * 0.012f * miss - p.aimY * 0.03f; yaw = std::atan2(d.x, d.z) + p.aimX; pitch = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z)) + p.aimY;
    }
    const float turn = (3.2f + 6.f * p.skill) * kDt * (fight ? 1.f : 1.2f), dy = wrap(yaw - p.yaw), dp = pitch - p.pitch; c.yaw = wrap(p.yaw + std::clamp(dy * 0.28f, -turn, turn)); c.pitch = p.pitch + std::clamp(dp * 0.25f, -turn, turn);
    // legs go their own way, whatever the eyes do
    const float rel = wrap(walk - c.yaw); uint8_t b = 0; const float cf = std::cos(rel), sf = std::sin(rel); if (cf > 0.38f) b |= kFwd; if (cf < -0.38f) b |= kBack; if (sf > 0.38f) b |= kRight; if (sf < -0.38f) b |= kLeft;
    if (fight) { if (now_ >= p.strafeAt) { p.strafeAt = now_ + 350 + rnd() % 700; p.strafe = (int)(rnd() % 3) - 1; } const float side = wrap(std::atan2(p_[p.foe].b.p.x - p.b.p.x, p_[p.foe].b.p.z - p.b.p.z) - c.yaw); if (std::fabs(side) < 1 && p.path.size() < 2 && p.strafe) { b &= (uint8_t)~(kLeft | kRight); b |= p.strafe > 0 ? kRight : kLeft; }
        if (now_ - p.sawAt > 420 - (int)(300 * p.skill) && std::fabs(dy) < (p.weapon == kRail ? 0.05f : p.weapon == kTaser ? 0.5f : 0.16f) && std::fabs(dp) < 0.16f && (p.weapon != kBlaster || rnd() % 100 < 45 + (uint32_t)(45 * p.skill))) b |= kFire; }
    if (jump && p.b.ground && now_ % 560 < 60) b |= kUp;
    if (fight && p.b.ground && rnd() % 260 == 0) b |= kUp;
    c.buttons = b; return c;
}

}
