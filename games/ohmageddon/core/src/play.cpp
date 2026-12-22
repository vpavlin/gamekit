#include "play.h"
#include <algorithm>

using nlohmann::json;
namespace arena {
using gk::rt::Reader; using gk::rt::Writer; using gk::rt::cleanText;

namespace {
constexpr float kPi = (float)M_PI;
int16_t q16(float v, float k) { return (int16_t)std::clamp(std::lround(v * k), -32767L, 32767L); }
void put(Writer& w, V3 p, float k = 500) { w.u16((uint16_t)q16(p.x, k)).u16((uint16_t)q16(p.y, k)).u16((uint16_t)q16(p.z, k)); }
V3 get(Reader& r, float k = 500) { V3 p; p.x = (float)(int16_t)r.u16() / k; p.y = (float)(int16_t)r.u16() / k; p.z = (float)(int16_t)r.u16() / k; return p; }
uint16_t ang(float a) { a = std::fmod(a, 2 * kPi); if (a < 0) a += 2 * kPi; return (uint16_t)std::lround(a / (2 * kPi) * 65536.f); }
float unang(uint16_t a) { const float f = (float)a / 65536.f * 2 * kPi; return f > kPi ? f - 2 * kPi : f; }
int16_t tilt(float p) { return q16(p, 20000); }
float turnTo(float a, float b, float k) { float d = std::fmod(b - a, 2 * kPi); if (d > kPi) d -= 2 * kPi; if (d < -kPi) d += 2 * kPi; return a + d * k; }
V3 mix(V3 a, V3 b, float k) { return a + (b - a) * k; }
bool after(uint16_t a, uint16_t b) { return (int16_t)(a - b) > 0; }
json r3(float v) { return std::round(v * 1000) / 1000; }
}

// ---- the host

void HostSide::message(int peer, const uint8_t* p, size_t n, bool, int64_t now) {
    Reader r(p, n); const uint8_t t = r.u8();
    if (t == 'H') {
        const uint8_t proto = r.u8(); const std::string name = cleanText(r.str(20), 20); if (!r.ok || seats_.count(peer)) return;
        if (proto != kPlayProto) { Writer w; w.u8('N').str("this match runs another version of Ohmageddon", 100); send_(peer, w.b, true); return; }
        const int id = m_.join(name.empty() ? "Player" : name); if (id < 0) { Writer w; w.u8('N').str("the match is full", 100); send_(peer, w.b, true); return; }
        Seat s; s.id = id; s.evFrom = m_.events().empty() ? 0 : m_.events().back().id; seats_[peer] = s;
        Writer w; w.u8('W').u8(kPlayProto).u8((uint8_t)id).u8((uint8_t)m_.rules().goal); send_(peer, w.b, true); rosterDue_ = true; return;
    }
    auto it = seats_.find(peer); if (it == seats_.end()) return;
    if (t == 'C') {
        const uint32_t seq = r.u32(), seen = r.u32(); const int k = r.u8(); if (k > 8) return;
        for (int i = k - 1; i >= 0; i--) { Cmd c; c.seq = seq - (uint32_t)i; c.seen = seen - (uint32_t)(i * 1000 / kTickHz); c.buttons = r.u8(); c.weapon = r.u8(); c.yaw = unang(r.u16()); c.pitch = (float)(int16_t)r.u16() / 20000.f; if (!r.ok) return; m_.input(it->second.id, c); }
    } else if (t == 'T') {
        Seat& s = it->second; if (now - s.talked > 5000) { s.talked = now; s.said = 0; } if (++s.said > 6) return;      // no flooding
        const std::string x = cleanText(r.str(120), 120); if (!r.ok || x.empty()) return; Writer w; w.u8('T').u8((uint8_t)s.id).str(x, 120); all(w.b);
    }
}
void HostSide::gone(int peer) { auto it = seats_.find(peer); if (it == seats_.end()) return; m_.leave(it->second.id); seats_.erase(it); rosterDue_ = true; }
void HostSide::ping(int peer, int ms) { auto it = seats_.find(peer); if (it != seats_.end()) m_.at(it->second.id).ping = std::max(0, ms); }

void HostSide::roster() {
    Writer w; w.u8('R'); const auto o = m_.order(); w.u8((uint8_t)o.size());
    for (int i : o) { const Player& p = m_.at(i); w.u8((uint8_t)i).u8((uint8_t)(p.color | (p.bot ? 128 : 0))).u16((uint16_t)(int16_t)p.score).u16((uint16_t)p.deaths).u16((uint16_t)std::min(9999, p.ping)).str(p.name, 20); } all(w.b);
}

void HostSide::snapshot(int peer, Seat& s, int64_t now) {
    const Player& me = m_.at(s.id); if (me.alive && !s.wasAlive) s.spawns++; s.wasAlive = me.alive;
    Writer w; w.u8('S').u32((uint32_t)now).u32(me.last.seq).u8((uint8_t)((m_.pause() ? 1 : 0) | (me.alive ? 2 : 0) | (me.b.ground ? 4 : 0) | (me.b.held ? 8 : 0))).u8((uint8_t)m_.round()).u32((uint32_t)std::max<int64_t>(0, m_.left())).u16((uint16_t)m_.itemMask());
    w.u8((uint8_t)std::clamp(me.hp, 0, 255)).u8((uint8_t)me.shield).u8(me.weapon).u8(me.owned).u8((uint8_t)me.rails).u8((uint8_t)me.emps).u8(s.spawns).u16(ang(me.yaw)).u16((uint16_t)std::clamp<int64_t>(me.back - now, 0, 60000));
    w.f32(me.b.p.x).f32(me.b.p.y).f32(me.b.p.z).f32(me.b.v.x).f32(me.b.v.y).f32(me.b.v.z).u8(me.b.shock);
    int n = 0; for (int i = 0; i < kMaxPlayers; i++) n += m_.at(i).used && i != s.id; w.u8((uint8_t)n);
    for (int i = 0; i < kMaxPlayers; i++) { const Player& p = m_.at(i); if (!p.used || i == s.id) continue; w.u8((uint8_t)i).u8((uint8_t)((p.alive ? 1 : 0) | (p.b.ground ? 2 : 0) | (now < p.safe ? 4 : 0) | p.weapon << 4)); put(w, p.b.p, 1000); w.u16(ang(p.yaw)).u8((uint8_t)(int8_t)std::lround(p.pitch * 80)); }
    // nearest shots first, as many as fit with the events
    std::vector<const Shot*> v; for (auto& x : m_.shots()) v.push_back(&x); std::sort(v.begin(), v.end(), [&](const Shot* a, const Shot* b) { return (a->p - me.b.p).len() < (b->p - me.b.p).len(); });
    if (v.size() > 32) v.resize(32); w.u8((uint8_t)v.size()); for (auto* x : v) { w.u16(x->id).u8((uint8_t)(x->kind | (x->owner & 15) << 4)); put(w, x->p); put(w, x->v); }
    const size_t at = w.b.size(); w.u8(0); int k = 0;
    // events go out in every packet for 200 ms: one lost packet loses nothing
    for (auto it = m_.events().rbegin(); it != m_.events().rend() && k < 24 && w.b.size() < 1050; ++it) {
        const Event& e = *it; if (now - e.t > 200) break;
        if ((e.kind == eHurt && e.a != s.id) || (e.kind == eHit && e.a != s.id) || (e.kind == eFire && e.n != kRail && e.n != kTaser) || (e.kind == ePad && e.a == s.id)) continue;
        w.u16(e.id).u8(e.kind).u8((uint8_t)((e.a & 15) | (e.b & 15) << 4)).u8(e.n); put(w, e.p); put(w, e.q); k++;
    }
    w.b[at] = (uint8_t)k; send_(peer, w.b, false);
}

void HostSide::poll(int64_t now) {
    if (!tick_) tick_ = now;
    if (now - tick_ > 250) tick_ = now - 250;       // the machine slept: don't make up for it
    while (tick_ <= now) {
        m_.step(tick_); n_++;
        for (auto& [p, s] : seats_) if (p == 0 || n_ % 2 == 0) snapshot(p, s, tick_);      // 30 a second over the network, 60 at home
        tick_ = tick_ + (n_ % 3 ? 17 : 16);
    }
    for (auto& k : m_.takeKills()) { Writer w; w.u8('K').u8((uint8_t)(k.by < 0 ? 255 : k.by)).u8((uint8_t)k.who).u8(k.weapon); all(w.b); rosterDue_ = true; }
    if (m_.pause() != wasPause_) { wasPause_ = m_.pause(); rosterDue_ = true; }
    if (m_.fighters() != fighters_) { fighters_ = m_.fighters(); rosterDue_ = true; }
    if (rosterDue_ || now - rosterAt_ > 2000) { rosterDue_ = false; rosterAt_ = now; roster(); }
}

// ---- the player

void ClientSide::hello() { Writer w; w.u8('H').u8(kPlayProto).str(name_, 20); send_(w.b, true); }
void ClientSide::chat(const std::string& t) { const std::string x = cleanText(t, 120); if (x.empty()) return; Writer w; w.u8('T').str(x, 120); send_(w.b, true); }

void ClientSide::message(const uint8_t* p, size_t n, bool, int64_t now) {
    Reader r(p, n); const uint8_t t = r.u8();
    auto say = [&](json j) { j["n"] = ++feedN_; feed_.push_back({now, j}); while (feed_.size() > 8) feed_.pop_front(); };
    if (t == 'S') { snapshot(r, now); return; }
    if (t == 'W') { r.u8(); me_ = std::min<int>(r.u8(), kMaxPlayers - 1); goal_ = r.u8(); return; }
    if (t == 'N') { refused_ = cleanText(r.str(100), 100); if (refused_.empty()) refused_ = "refused"; return; }
    if (t == 'R') {
        const int k = r.u8(); std::map<int, Who> v; for (int i = 0; i < k && i < kMaxPlayers; i++) { const int id = r.u8() & 7; Who q; const uint8_t c = r.u8(); q.color = c & 7; q.bot = c & 128; q.score = (int16_t)r.u16(); q.deaths = r.u16(); q.ping = r.u16(); q.name = cleanText(r.str(20), 20); if (!r.ok) return; v[id] = q; }
        for (auto& [id, q] : v) if (!who_.empty() && !who_.count(id) && !q.bot) say({{"join", q.name}});
        for (auto& [id, q] : who_) if (!v.count(id)) { if (!q.bot) say({{"left", q.name}}); seen_.erase(id); }
        who_ = v; rv_++; return;
    }
    if (t == 'K') { const int by = r.u8(), who = r.u8() & 7, w = r.u8(); if (!r.ok) return; auto nm = [&](int i) { auto f = who_.find(i); return f == who_.end() ? std::string("?") : f->second.name; }; auto co = [&](int i) { auto f = who_.find(i); return f == who_.end() ? 7 : (int)f->second.color; };
        say({{"by", by == 255 || by == who ? "" : nm(by)}, {"byC", co(by)}, {"who", nm(who)}, {"whoC", co(who)}, {"w", w}, {"mine", by == me_ && who != me_}, {"me", who == me_}}); if (who == me_) killer_ = by == 255 || by == who ? "" : nm(by); if (by == me_ && who != me_) kills_++; return; }
    if (t == 'T') { const int id = r.u8() & 7; const std::string x = cleanText(r.str(120), 120); if (r.ok && !x.empty()) say({{"chat", x}, {"by", who_.count(id) ? who_[id].name : "?"}, {"byC", who_.count(id) ? (int)who_[id].color : 7}}); }
}

void ClientSide::snapshot(Reader& r, int64_t now) {
    const uint32_t t = r.u32(), ack = r.u32(); const uint8_t f = r.u8(); const int round = r.u8(); const uint32_t left = r.u32(); const uint16_t items = r.u16();
    const int hp = r.u8(), sh = r.u8(); const uint8_t w = r.u8(), own = r.u8(); const int la = r.u8(), ro = r.u8(); const uint8_t spawns = r.u8(); const float yaw = unang(r.u16()); const int back = r.u16();
    Body b; b.p.x = r.f32(); b.p.y = r.f32(); b.p.z = r.f32(); b.v.x = r.f32(); b.v.y = r.f32(); b.v.z = r.f32(); b.shock = r.u8(); b.ground = f & 4; b.held = f & 8; const int n = r.u8(); if (!r.ok || n > kMaxPlayers || !std::isfinite(b.p.len()) || !std::isfinite(b.v.len())) return;
    if (synced_ && (int32_t)(t - lastT_) <= 0) return;                 // an old one, overtaken
    // Host time, from the packets that came quickest; how uneven they are sets how late we show others.
    const double o = (double)t - (double)now; if (!synced_ || std::fabs(o - off_) > 1000) { off_ = o; synced_ = true; seen_.clear(); } else { const double d = o - off_; off_ += d > 0 ? d * 0.25 : d * 0.01; dev_ += ((d < 0 ? -d : 0) - dev_) * 0.05; gap_ += ((double)std::min<uint32_t>(200, t - lastT_) - gap_) * 0.05; }
    { const double want = std::clamp(gap_ * 1.25 + dev_ * 2.5 + 6, 25.0, 200.0); interp_ += std::clamp(want - interp_, -0.5, 3.0); }
    lastT_ = t; lastAt_ = now; const bool was = alive_; alive_ = f & 2; pause_ = f & 1; round_ = round; endsAt_ = now + left; items_ = items; hp_ = hp; shield_ = sh; owned_ = own; rails_ = la; emps_ = ro; backAt_ = now + back; if (w != weapon_) weapon_ = w;
    if (spawns != spawnN_) { spawnN_ = spawns; lookYaw_ = yaw; lookN_++; slip_ = {}; if (alive_) { b_ = prev_ = b; } }
    // our own body: the host's word, plus the ticks it hasn't had yet
    while (!mine_.empty() && (int32_t)(mine_.front().seq - ack) <= 0) mine_.pop_front();
    if (alive_) { const V3 shown = b_.p; Body k = b, kp = b; for (auto& c : mine_) { kp = k; move(k, c); } const V3 d = shown - k.p; if (was && d.len() < 3) { worst_ = std::max(worst_ * 0.98f, d.len()); slip_ = slip_ + d; if (slip_.len() > 3) slip_ = {}; prev_ = kp; prev_.p = prev_.p; } else { slip_ = {}; prev_ = kp; } b_ = k; }
    for (int i = 0; i < n; i++) { const int id = r.u8() & 7; const uint8_t q = r.u8(); Seen s; s.t = t; s.alive = q & 1; s.ground = q & 2; s.safe = q & 4; s.weapon = q >> 4 & 7; s.p = get(r, 1000); s.yaw = unang(r.u16()); s.pitch = (float)(int8_t)r.u8() / 80.f; if (!r.ok) return; auto& v = seen_[id]; v.push_back(s); while (v.size() > 40) v.pop_front(); }
    const int k = r.u8(); if (!r.ok || k > 40) return; std::vector<Ghost> g; for (int i = 0; i < k; i++) { Ghost x; x.id = r.u16(); const uint8_t q = r.u8(); x.kind = q & 15; x.owner = q >> 4; x.p = get(r); x.v = get(r); x.t = t; x.last = now; if (!r.ok) return; if (x.owner != me_) g.push_back(x); } shots_ = g;
    const int e = r.u8(); struct E { uint16_t id; uint8_t k, ab, n; V3 p, q; }; std::vector<E> es; for (int i = 0; i < e && i < 24; i++) { E x; x.id = r.u16(); x.k = r.u8(); x.ab = r.u8(); x.n = r.u8(); x.p = get(r); x.q = get(r); if (!r.ok) return; es.push_back(x); }
    for (auto it = es.rbegin(); it != es.rend(); ++it) { if (evAny_ && (!after(it->id, evSeen_) && (std::find(evs_.begin(), evs_.end(), it->id) != evs_.end() || after(evSeen_, (uint16_t)(it->id + 200))))) continue; if (!evAny_ || after(it->id, evSeen_)) evSeen_ = it->id; evAny_ = true; evs_.push_back(it->id); while (evs_.size() > 64) evs_.pop_front(); const int a = it->ab & 15, bb = it->ab >> 4; event(it->k, a == 15 ? -1 : a, bb == 15 ? -1 : bb, it->n, it->p, it->q, now); }
}

void ClientSide::event(uint8_t kind, int a, int b, int n, V3 p, V3 q, int64_t now) {
    auto color = [&](int i) { auto f = who_.find(i); return f == who_.end() ? 7 : (int)f->second.color; };
    if (kind == eFire) { if (a != me_) fx_.push_back({eFire, now, p, q, n == kTaser ? 8 : color(a)}); }
    else if (kind == eBlast) { if (n == 1 && a == me_ && now - myBlast_ < 500 && (p - myBlastAt_).len() < 2.5f) { myBlast_ = 0; return; } fx_.push_back({eBlast, now, p, {}, n == 2 ? 1 : 0}); }
    else if (kind == eSpark) { if (a != me_ || b >= 0) fx_.push_back({eSpark, now, p, {}, 0}); }
    else if (kind == eSpawn) { if (a != me_) fx_.push_back({eSpawn, now, p + V3{0, 0.9f, 0}, {}, 0}); }
    else if (kind == eHit) { hits_++; hitDmg_ = n; }
    else if (kind == eHurt) { hurtAt_ = now; hurtN_++; hurtYaw_ = std::atan2(q.x - p.x, q.z - p.z); }
    else if (kind == ePickup && a == me_) { pick_++; pickKind_ = n; }
}

// What the host will do with our shot, shown now: waiting for its answer is what makes a game feel slow.
void ClientSide::fireLocal(const Cmd& c, int64_t now) {
    if (now < ready_ || pause_ || b_.jammed()) return;
    uint8_t w = weapon_; if (w == kRail && rails_ <= 0) w = kBlaster; if (w == kEmp && emps_ <= 0) w = kBlaster;
    const V3 e = b_.p + V3{0, kEye, 0}, d = facing(c.yaw, c.pitch), rt{std::cos(c.yaw), 0, -std::sin(c.yaw)}; V3 from = e + d * 0.5f + rt * 0.18f + V3{0, -0.16f, 0}; if (!clear(e, from)) from = e;
    flash_ = now; recoil_ = w == kBlaster ? 0.35f : 1.f;
    if (w == kTaser) {
        ready_ = now + 850; float best = kTaserReach; V3 to = e + d * std::min(kTaserReach, rayWorld(e, d, kTaserReach)); const double t = (double)now + off_ - interp_; for (auto& [id, v] : seen_) { Seen s; if (!pose(id, t, s) || !s.alive) continue; const V3 c0 = s.p + V3{0, 1.0f, 0}, k = c0 - e; const float l = k.len() - 0.4f; if (l < best && k.unit().dot(d) > 0.80f && clear(e, c0)) { best = l; to = c0; } }
        fx_.push_back({eFire, now, from, to, 8}); return;
    }
    if (w == kRail) { rails_--; ready_ = now + 1050; float far = rayWorld(e, d, 120); const double t = (double)now + off_ - interp_; for (auto& [id, v] : seen_) { Seen s; if (pose(id, t, s) && s.alive) far = std::min(far, rayBody(e, d, s.p, far)); } fx_.push_back({eFire, now, from, e + d * far, who_.count(me_) ? (int)who_[me_].color : 7}); return; }
    Shot s; s.kind = w == kEmp ? 2 : 1; s.p = from; const V3 to = e + d * std::max(rayWorld(e, d, 60), 4.f); s.v = (to - from).unit() * (s.kind == 2 ? 24.f : 46.f); s.born = now; s.dead = false; own_.push_back(s); if (s.kind == 2) { emps_--; ready_ = now + 750; } else ready_ = now + 115;
}

void ClientSide::poll(int64_t now, const Input& in) {
    if (me_ < 0) return;
    if (!tick_) tick_ = now;
    if (now - tick_ > 200) tick_ = now - 100;
    bool sent = false;
    while (tick_ <= now) {
        tick_ += seq_ % 3 ? 17 : 16; tickAt_ = now; Cmd c; c.seq = ++seq_; c.buttons = in.buttons; c.weapon = in.weapon; c.yaw = unang(ang(in.yaw)); c.pitch = (float)tilt(std::clamp(in.pitch, -1.54f, 1.54f)) / 20000.f; c.seen = (uint32_t)std::max(0.0, (double)now + off_ - interp_); prev_ = b_;
        if (alive_) { move(b_, c); const uint8_t w = in.weapon; if (w != weapon_ && (owned_ >> w & 1) && (w != kRail || rails_ > 0) && (w != kEmp || emps_ > 0) && w >= 1 && w <= 4) { weapon_ = w; ready_ = std::max(ready_, now + 180); } if (c.buttons & kFire) fireLocal(c, now); }
        mine_.push_back(c); while (mine_.size() > 90) mine_.pop_front(); sent = true;
        slip_ = slip_ * 0.86f; recoil_ *= 0.86f; if (alive_ && b_.ground) bob_ += V3{b_.v.x, 0, b_.v.z}.len() * kDt * 1.1f;
        for (auto& s : own_) if (!s.dead) { const float l = s.v.len() * kDt; const V3 d = s.v.unit(); float far = rayWorld(s.p, d, l); bool who = false; const double t = (double)now + off_ - interp_; for (auto& [id, v] : seen_) { Seen q; if (pose(id, t, q) && q.alive) { const float k = rayBody(s.p, d, q.p, far); if (k < far) { far = k; who = true; } } } s.p = s.p + d * far; if (far < l) { s.dead = true; if (s.kind == 2) { fx_.push_back({eBlast, now, s.p - d * 0.1f, {}, 0}); myBlast_ = now; myBlastAt_ = s.p; } else if (!who) fx_.push_back({eSpark, now, s.p, {}, 0}); } if (now - s.born > 4000) s.dead = true; }
        own_.erase(std::remove_if(own_.begin(), own_.end(), [](const Shot& s) { return s.dead; }), own_.end());
    }
    if (sent) {      // the last few ticks every time, so a lost packet costs nothing
        Writer w; const int k = (int)std::min<size_t>(5, mine_.size()); w.u8('C').u32(seq_).u32(mine_.back().seen).u8((uint8_t)k); for (size_t i = mine_.size() - (size_t)k; i < mine_.size(); i++) { const Cmd& c = mine_[i]; w.u8(c.buttons).u8(c.weapon).u16(ang(c.yaw)).u16((uint16_t)tilt(c.pitch)); } send_(w.b, false);
    }
}

bool ClientSide::pose(int id, double t, Seen& o) const {
    auto it = seen_.find(id); if (it == seen_.end() || it->second.empty()) return false; const auto& v = it->second;
    if (t >= v.back().t) { o = v.back(); if (v.size() > 1 && o.alive) { const Seen& a = v[v.size() - 2]; const double dt = (double)(o.t - a.t); if (dt > 0 && (o.p - a.p).len() < 2.5f) o.p = o.p + (o.p - a.p) * (float)(std::min(t - o.t, 80.0) / dt); } return true; }      // a gap: carry on a little
    for (size_t i = v.size() - 1; i > 0; i--) if (v[i - 1].t <= t) { const Seen &a = v[i - 1], &b = v[i]; const float k = (float)((t - a.t) / std::max(1.0, (double)(b.t - a.t))); o = b; if (!a.alive && b.alive) { o = k > 0.5f ? b : a; return true; } if ((b.p - a.p).len() < 3) { o.p = mix(a.p, b.p, k); o.yaw = turnTo(a.yaw, b.yaw, k); o.pitch = a.pitch + (b.pitch - a.pitch) * k; } o.alive = a.alive; return true; }
    o = v.front(); return true;
}

V3 ClientSide::eye(int64_t now) const { const float k = std::clamp((float)(now - tickAt_) / 16.7f, 0.f, 1.f); return mix(prev_.p, b_.p, k) + slip_ + V3{0, alive_ ? kEye : 0.6f, 0}; }

// A stand-in for a person: it knows only what the screen shows.
Input ClientSide::pilot(int64_t now) {
    auto rnd = [&] { prnd_ ^= prnd_ << 13; prnd_ ^= prnd_ >> 17; prnd_ ^= prnd_ << 5; return prnd_; }; Input in; in.weapon = weapon_; if (!alive_) { way_.clear(); pYaw_ = lookYaw_; pPitch_ = 0; in.yaw = pYaw_; return in; }
    const V3 e = b_.p + V3{0, kEye, 0}; const double t = (double)now + off_ - interp_; V3 foe; float best = 1e9f; bool see = false; for (auto& [id, v] : seen_) { Seen s; if (!pose(id, t, s) || !s.alive || s.safe) continue; const V3 c = s.p + V3{0, 1.05f, 0}; const float l = (c - e).len(); if (l < best && clear(e, c)) { best = l; foe = c; see = true; } }
    if (now - stuckAt_ > 900) { if ((b_.p - stuckP_).len() < 0.8f) way_.clear(); stuckAt_ = now; stuckP_ = b_.p; }
    const auto& w = ways(); if (way_.empty()) { int to = (int)(rnd() % w.at.size()); if (rnd() % 3) for (int k = 0; k < 6; k++) { const int i = (int)(rnd() % kItems); if (items_ >> i & 1) { to = nearestPlace({kItem[i].x, kItem[i].y, kItem[i].z}); break; } } way_ = wayTo(nearestPlace(b_.p), to); }
    V3 go = b_.p; if (!way_.empty()) { go = w.at[(size_t)way_.back()]; const V3 d = go - b_.p; if (d.x * d.x + d.z * d.z < 0.6f && std::fabs(d.y) < 0.9f) way_.pop_back(); }
    const float walk = std::atan2(go.x - b_.p.x, go.z - b_.p.z); float yaw = walk, pitch = 0; if (see) { const V3 d = foe - e; yaw = std::atan2(d.x, d.z); pitch = std::atan2(d.y, std::sqrt(d.x * d.x + d.z * d.z)); if (best < 2.4f) in.weapon = kTaser; else if (emps_ > 0 && best > 4 && best < 15) { in.weapon = kEmp; pitch -= 0.05f; } else in.weapon = rails_ > 0 && best > 7 ? kRail : kBlaster; } else in.weapon = kBlaster;
    pYaw_ = turnTo(pYaw_, yaw, see ? 0.16f : 0.09f); pPitch_ += (pitch - pPitch_) * 0.14f; in.yaw = pYaw_; in.pitch = pPitch_; const float rel = walk - pYaw_, cf = std::cos(rel), sf = std::sin(rel); if (cf > 0.38f) in.buttons |= kFwd; if (cf < -0.38f) in.buttons |= kBack; if (sf > 0.38f) in.buttons |= kRight; if (sf < -0.38f) in.buttons |= kLeft;
    if (see && std::fabs(std::sin(yaw - pYaw_)) < 0.12f) in.buttons |= kFire; if (b_.ground && (rnd() % 90 == 0 || (go.y > b_.p.y + 0.3f && rnd() % 12 == 0))) in.buttons |= kUp; return in;
}

json ClientSide::frame(int64_t now, int rv) {
    json j; const double t = (double)now + off_ - interp_; const V3 e = eye(now); j["me"] = me_; j["eye"] = {r3(e.x), r3(e.y), r3(e.z)}; j["alive"] = alive_; j["hp"] = hp_; j["sh"] = shield_; j["w"] = weapon_; j["own"] = owned_; j["ammo"] = {-1, rails_, emps_, -1}; j["shock"] = b_.shock; j["items"] = items_;
    j["look"] = {lookN_, r3(lookYaw_)}; j["pause"] = pause_; j["left"] = std::max<int64_t>(0, endsAt_ - now); j["round"] = round_; j["goal"] = goal_; j["back"] = alive_ ? 0 : std::max<int64_t>(0, backAt_ - now); j["killer"] = killer_; j["late"] = now - lastAt_; j["interp"] = (int)interp_; j["speed"] = r3(V3{b_.v.x, 0, b_.v.z}.len());
    json P = json::array(), Q = json::array(), S = json::array(), E = json::array(), B = json::array(); float aimed = 60; std::string aim; int aimC = 7; const Cmd last = mine_.empty() ? Cmd() : mine_.back(); const V3 d = facing(last.yaw, last.pitch); const float wall = rayWorld(e, d, 60);
    for (int i = 0; i < kMaxPlayers; i++) {
        Seen s; const auto w = who_.find(i); if (i == me_ || w == who_.end() || !pose(i, t, s)) { for (int k = 0; k < 4; k++) { P.push_back(0); Q.push_back(0); } continue; }
        const V3 m = s.p - strideP_[i]; const float l = V3{m.x, 0, m.z}.len(); strideP_[i] = s.p; if (l < 1 && s.ground) stride_[i] += l * 2.6f;
        P.push_back(r3(s.p.x)); P.push_back(r3(s.p.y)); P.push_back(r3(s.p.z)); P.push_back(r3(s.yaw)); Q.push_back(r3(s.pitch)); Q.push_back(r3(stride_[i])); Q.push_back(w->second.color); Q.push_back(!s.alive ? 0 : s.safe ? 0.6 : 1);
        if (s.alive && alive_) { const float k = rayBody(e, d, s.p, 60); if (k < aimed && k < wall) { aimed = k; aim = w->second.name; aimC = w->second.color; } }
    }
    if (!aim.empty()) j["aim"] = {aim, aimC};
    auto shot = [&](V3 p, int kind) { if (S.size() < 64) { S.push_back(r3(p.x)); S.push_back(r3(p.y)); S.push_back(r3(p.z)); S.push_back(kind); } };
    for (auto& s : own_) shot(s.p + s.v * (std::clamp((float)(now - tickAt_) / 1000.f, 0.f, kDt)), s.kind);
    for (auto& g : shots_) { const float dt = std::clamp((float)((double)now + off_ - interp_ * 0.5 - g.t) / 1000.f, -0.1f, 0.15f); const V3 u = g.v.unit(); const float l = g.v.len() * dt; const float far = l > 0 ? rayWorld(g.p, u, l) : l; if (l > 0 && far < l) continue; shot(g.p + u * l, g.kind); }
    fx_.erase(std::remove_if(fx_.begin(), fx_.end(), [&](const Fx& f) { return now - f.t > (f.kind == eFire ? 420 : f.kind == eBlast ? 480 : f.kind == eSpark ? 160 : 500); }), fx_.end());
    for (auto it = fx_.rbegin(); it != fx_.rend(); ++it) { const Fx& f = *it; const float a = (float)(now - f.t) / (f.kind == eFire ? 420.f : f.kind == eBlast ? 480.f : f.kind == eSpark ? 160.f : 500.f); if (f.kind == eFire) { if (B.size() < 32) { for (float v : {f.p.x, f.p.y, f.p.z, std::min(a, 0.99f), f.q.x, f.q.y, f.q.z, (float)f.color}) B.push_back(r3(v)); } } else if (E.size() < 32) { const float k = f.kind == eBlast ? (f.color ? 4.f : 1.f) : f.kind == eSpark ? 2.f : 3.f; for (float v : {f.p.x, f.p.y, f.p.z, k + std::clamp(a, 0.f, 0.99f)}) E.push_back(r3(v)); } }
    j["P"] = P; j["Q"] = Q; j["S"] = S; j["E"] = E; j["B"] = B; const float run = alive_ && b_.ground ? std::min(1.f, V3{b_.v.x, 0, b_.v.z}.len() / kRun) : 0; j["hand"] = {r3(std::sin(bob_) * run), r3(std::fabs(std::cos(bob_)) * run), r3(recoil_), now - flash_ < 60 ? 1 : 0};
    j["hits"] = hits_; j["dmg"] = hitDmg_; j["kills"] = kills_; j["hurt"] = {hurtN_, r3(hurtYaw_), now - hurtAt_}; j["pick"] = {pick_, pickKind_}; json fd = json::array(); for (auto& [at, x] : feed_) if (now - at < 7000) fd.push_back(x); j["feed"] = fd; j["rv"] = rv_;
    if (auto w = who_.find(me_); w != who_.end()) { j["score"] = w->second.score; int best = -999; for (auto& [i, q] : who_) if (i != me_) best = std::max(best, q.score); j["rival"] = best == -999 ? 0 : best; }
    if (rv != rv_) { json v = json::array(); for (auto& [i, q] : who_) v.push_back({{"id", i}, {"name", q.name}, {"color", q.color}, {"bot", q.bot}, {"score", q.score}, {"deaths", q.deaths}, {"ping", q.ping}, {"me", i == me_}}); std::stable_sort(v.begin(), v.end(), [](const json& a, const json& b) { return a["score"] != b["score"] ? a["score"] > b["score"] : a["deaths"] < b["deaths"]; }); j["roster"] = v; }
    return j;
}
}
