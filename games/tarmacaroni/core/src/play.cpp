#include "play.h"
#include <cstdlib>

using namespace gk::rt;
namespace race {
namespace {
json r2(float v) { return std::round(v * 100) / 100; }
uint16_t ang(float a) { const float t = a / (2 * (float)M_PI); return (uint16_t)(int)std::lround((t - std::floor(t)) * 65535.f); }
float unang(uint16_t a) { return (float)a / 65535.f * 2 * (float)M_PI; }
float turnTo(float a, float b, float k) { return a + std::remainder(b - a, 2 * (float)M_PI) * k; }
void put(Writer& w, V2 p) { w.u16((uint16_t)std::clamp(p.x * 400, 0.f, 65535.f)).u16((uint16_t)std::clamp(p.y * 400, 0.f, 65535.f)); }
V2 get(Reader& r) { V2 p; p.x = (float)r.u16() / 400; p.y = (float)r.u16() / 400; return p; }
}

// ---- the host

void Host::message(int peer, const uint8_t* p, size_t n, bool, int64_t now) {
    Reader r(p, n); const uint8_t t = r.u8();
    if (t == 'H') {
        const uint8_t proto = r.u8(); const std::string name = cleanText(r.str(20), 20); if (!r.ok || seats_.count(peer)) return;
        const int id = proto == kPlayProto ? r_.join(name.empty() ? "Player" : name) : -1;
        if (id < 0) { Writer w; w.u8('N').str(proto == kPlayProto ? "the race is full" : "this race runs another version of Tarmacaroni", 100); send_(peer, w.b, true); return; }
        seats_[peer] = id; Writer w; w.u8('W').u8((uint8_t)id); send_(peer, w.b, true); rosterAt_ = 0; return;
    }
    auto it = seats_.find(peer); if (it == seats_.end()) return; Driver& d = r_.at(it->second);
    if (t == 'C') { const uint32_t seq = r.u32(); const int k = r.u8(); for (int i = k - 1; i >= 0 && k <= 8; i--) { Cmd c; c.seq = seq - (uint32_t)i; c.buttons = r.u8() & 15; if (!r.ok) return; d.hands.add(c); } }
    else if (t == 'T') { const std::string x = cleanText(r.str(120), 120); if (now - saidAt_ > 5000) { saidAt_ = now; said_.clear(); } if (!r.ok || x.empty() || ++said_[peer] > 6) return; Writer w; w.u8('T').u8((uint8_t)it->second).str(x, 120); all(w.b); }
}
void Host::gone(int peer) { auto it = seats_.find(peer); if (it == seats_.end()) return; r_.leave(it->second); seats_.erase(it); rosterAt_ = 0; }
std::string Host::info() const { const int b = r_.cars() - r_.people(); return std::string(r_.phase() == kGo ? "racing" : "on the grid") + (b > 0 ? ", with " + std::to_string(b) + (b == 1 ? " bot" : " bots") : ""); }

void Host::roster() {
    Writer w; w.u8('R').u8((uint8_t)r_.cars()); for (int i = 0; i < kCars; i++) if (const Driver& d = r_.at(i); d.used) w.u8((uint8_t)(i | (d.bot ? 128 : 0))).u16((uint16_t)d.points).u16((uint16_t)d.wins).u16((uint16_t)std::min(9999, d.ping)).str(d.name, 20); all(w.b);
}
void Host::snapshot(int peer, int id, int64_t now) {
    const Driver& me = r_.at(id); Writer w; w.u8('S').u32((uint32_t)now).u32(me.hands.last().seq).u8((uint8_t)r_.phase()).u8((uint8_t)r_.round()).u32((uint32_t)std::max<int64_t>(0, r_.left(now)));
    w.f32(me.c.p.x).f32(me.c.p.y).f32(me.c.v.x).f32(me.c.v.y).f32(me.c.a).u16(me.c.piece).u8(me.c.hot).u8((uint8_t)r_.cars());
    for (int i = 0; i < kCars; i++) if (const Driver& d = r_.at(i); d.used) { w.u8((uint8_t)(i | (r_.lap(i) & 3) << 3 | (d.done ? 32 : 0) | (d.c.hot ? 64 : 0))).u8((uint8_t)d.place); put(w, d.c.p); w.u16(ang(d.c.a)); }
    send_(peer, w.b, false);
}
void Host::poll(int64_t now) {
    beat_.run(now, 250, [&](int64_t t) { r_.step(t); for (auto& [p, id] : seats_) if (p == 0 || beat_.steps() % 2) snapshot(p, id, t); });      // 30 a second over the network
    const int is = r_.phase() * 100 + r_.cars(); if (is != was_ || now - rosterAt_ > 2000) { was_ = is; rosterAt_ = now; roster(); }
}

// ---- a player

void Player::hello() { Writer w; w.u8('H').u8(kPlayProto).str(name_, 20); send_(w.b, true); }
void Player::chat(const std::string& t) { const std::string x = cleanText(t, 120); if (x.empty()) return; Writer w; w.u8('T').str(x, 120); send_(w.b, true); }

void Player::message(const uint8_t* p, size_t n, bool, int64_t now) {
    Reader r(p, n); const uint8_t t = r.u8(); auto say = [&](json j) { j["n"] = ++feedN_; feed_.push_back({now, j}); if (feed_.size() > 8) feed_.erase(feed_.begin()); };
    if (t == 'W') { const int id = r.u8(); if (r.ok && id < kCars) me_ = id; return; }
    if (t == 'N') { refused_ = cleanText(r.str(100), 100); if (refused_.empty()) refused_ = "refused"; return; }
    if (t == 'T') { const int id = r.u8() & 7; const std::string x = cleanText(r.str(120), 120); if (r.ok && !x.empty()) say({{"chat", x}, {"by", who_.count(id) ? who_[id].name : "?"}, {"byC", id}}); return; }
    if (t == 'R') {
        const int k = r.u8(); std::map<int, Who> v; for (int i = 0; i < k && i < kCars; i++) { const uint8_t q = r.u8(); Who w; w.bot = q & 128; w.points = r.u16(); w.wins = r.u16(); w.ping = r.u16(); w.name = cleanText(r.str(20), 20); if (!r.ok) return; v[q & 7] = w; }
        if (!who_.empty()) { for (auto& [i, w] : v) if (!w.bot && i != me_ && (!who_.count(i) || who_[i].name != w.name)) say({{"join", w.name}}); for (auto& [i, w] : who_) if (!w.bot && (!v.count(i) || v[i].name != w.name)) say({{"left", w.name}}); }
        for (auto& [i, w] : who_) if (!v.count(i)) seen_.erase(i); who_ = v; rv_++; return;
    }
    if (t != 'S') return;
    const uint32_t at = r.u32(), ack = r.u32(); const int phase = r.u8(), round = r.u8(); const uint32_t left = r.u32(); Car c; c.p.x = r.f32(); c.p.y = r.f32(); c.v.x = r.f32(); c.v.y = r.f32(); c.a = r.f32(); c.piece = r.u16(); c.hot = r.u8(); const int k = r.u8();
    if (!r.ok || k > kCars || phase > kOver || c.piece >= kPieces || !std::isfinite(c.p.len()) || !std::isfinite(c.v.len()) || !std::isfinite(c.a) || !line_.fresh(at)) return;
    if (!line_.arrived(at, now) || round != round_) for (auto& [i, s] : seen_) s.clear();
    const bool again = round != round_ || own_.seq() == 0; round_ = round; phase_ = phase; ends_ = now + left;
    const V2 shown = own_.body.p; const Track& tr = track(round_); const bool go = phase_ != kReady; own_.settle(c, ack, [&](Car& b, const Cmd& q) { drive(b, q, tr, go); });
    if (const V2 d = shown - own_.body.p; !again && d.len() < 6) slip_.moved(d); else slip_.clear();
    for (int i = 0; i < k; i++) { const uint8_t q = r.u8(); Seen s; s.t = at; s.lap = q >> 3 & 3; s.done = q & 32; s.hot = q & 64; s.place = r.u8(); s.p = get(r); s.a = unang(r.u16()); if (!r.ok) return; const int id = q & 7; if (id == me_) { lap_ = s.lap; place_ = s.place; done_ = s.done; } else seen_[id].add(s); }
}

void Player::poll(int64_t now) {
    if (me_ < 0) return; bool sent = false;
    beat_.run(now, 200, [&](int64_t) { Cmd c; c.buttons = keys_; const Track& t = track(round_); const bool go = phase_ != kReady; own_.go(c, [&](Car& b, const Cmd& k) { drive(b, k, t, go); }); slip_.step(); stepAt_ = now; sent = true; });
    if (sent) { Writer w; w.u8('C').u32(own_.last()->seq).u8((uint8_t)std::min(5, own_.unsettled())); own_.recent(5, [&](const Cmd& c) { w.u8(c.buttons); }); send_(w.b, false); }
}

void Player::pilot(int64_t) {      // for tests: follow the road
    const Track& t = track(round_); const Car& c = own_.body; const size_t q = (size_t)((c.piece + 4 + (int)(c.v.len() * 0.42f / t.piece)) % kPieces); const V2 to = t.at[q] - c.p; const float off = std::remainder(std::atan2(to.y, to.x) - c.a, 2 * (float)M_PI);
    keys_ = (uint8_t)((std::fabs(off) > 0.55f && c.v.len() > 12 ? kBrake : kGas) | (off > 0.05f ? kRight : 0) | (off < -0.05f ? kLeft : 0));
}

// {"cars": [[id, x, y, angle, lap, place, done, hot], …] with ours first, "speed", "lap", "laps", "place", "phase", "left", "round",
//  "track"?: {n, w, h, half, spill, pts: [x, y, …], oil: […], chilli: […]}, and what RtShell reads: rv, roster, feed, late, interp, pause}
json Player::frame(int64_t now, const json& q) {
    json j, cars = json::array(); const float k = std::clamp((float)(now - stepAt_) / 16.7f, 0.f, 1.f); const V2 p = own_.before.p + (own_.body.p - own_.before.p) * k + slip_.off();
    cars.push_back({me_, r2(p.x), r2(p.y), std::round(turnTo(own_.before.a, own_.body.a, k) * 1000) / 1000, lap_, place_, done_, own_.body.hot > 0});
    for (auto& [id, tr] : seen_) { const auto two = tr.at(line_.shown(now), 80); if (!two || !who_.count(id)) continue; const Seen &a = *two.a, &b = *two.b; const bool far = (b.p - a.p).len() > 6; const V2 at = far ? b.p : a.p + (b.p - a.p) * two.k; cars.push_back({id, r2(at.x), r2(at.y), std::round(turnTo(a.a, b.a, far ? 1 : two.k) * 1000) / 1000, b.lap, b.place, b.done, b.hot}); }
    j["cars"] = cars; j["speed"] = (int)std::lround(own_.body.v.len() * 4); j["lap"] = lap_; j["laps"] = kLaps; j["place"] = place_; j["done"] = done_; j["phase"] = phase_; j["pause"] = phase_ == kOver; j["left"] = std::max<int64_t>(0, ends_ - now); j["round"] = round_;
    j["late"] = line_.silence(now); j["interp"] = (int)line_.behind(); j["rv"] = rv_; json fd = json::array(); for (auto& [at, x] : feed_) if (now - at < 7000) fd.push_back(x); j["feed"] = fd;
    if (Room::num(q, "rv", -1, -1, 1 << 30) != rv_) { json v = json::array(); for (auto& [i, w] : who_) v.push_back({{"id", i}, {"name", w.name}, {"color", i}, {"bot", w.bot}, {"score", w.points}, {"deaths", w.wins}, {"ping", w.ping}, {"me", i == me_}}); std::stable_sort(v.begin(), v.end(), [](const json& a, const json& b) { return a["score"] > b["score"]; }); j["roster"] = v; }
    if (Room::num(q, "track", -1, -1, 1000) != round_ % kTracks) { const Track& t = track(round_); auto flat = [](const std::vector<V2>& v) { json o = json::array(); for (V2 a : v) { o.push_back(r2(a.x)); o.push_back(r2(a.y)); } return o; }; j["track"] = {{"n", round_ % kTracks}, {"w", kTableW}, {"h", kTableH}, {"half", kHalf}, {"spill", kSpill}, {"pts", flat(t.at)}, {"oil", flat(t.oil)}, {"chilli", flat(t.chilli)}}; }
    return j;
}
json Player::log() const { return {{"pulled", slip_.worst()}, {"interp", (int)line_.behind()}, {"lap", lap_}, {"place", place_}, {"phase", phase_}, {"round", round_}}; }

RoomOptions room(const std::string& dir, Discovery::Call libp2p) {
    RoomOptions o; o.game = "tarmacaroni"; o.envPrefix = "TARMACARONI"; o.dir = dir; o.libp2p = std::move(libp2p); o.max = kCars; o.word = "race";
    o.host = [](const json& c, bool practice, RoomOptions::HostSend s) { return std::make_unique<Host>((uint32_t)std::rand() ^ (uint32_t)steadyNow(), Room::num(c, "bots", practice ? 5 : 3, 0, kCars - 1), std::move(s)); };
    o.play = [](const std::string& name, RoomOptions::PlayerSend s) { return std::make_unique<Player>(name, std::move(s)); };
    return o;
}
}
