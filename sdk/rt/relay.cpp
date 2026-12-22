#include "relay.h"
#include <sodium.h>
#include <algorithm>
#include <chrono>

namespace gk::rt {

namespace {
constexpr int64_t kRoomMs = 9000, kLinkMs = 20000, kMeetMs = 10000, kSlotMs = 300000;
std::string hex(const uint8_t* p, size_t n) { static const char* d = "0123456789abcdef"; std::string s; for (size_t i = 0; i < n; i++) { s += d[p[i] >> 4]; s += d[p[i] & 15]; } return s; }
}

int64_t steadyNow() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }

uint64_t roomId(const uint8_t key[32], const std::string& game) {
    uint8_t h[8]; crypto_generichash_state s; crypto_generichash_init(&s, nullptr, 0, 16);
    crypto_generichash_update(&s, (const uint8_t*)"gk-rt-room-1", 12); crypto_generichash_update(&s, key, 32); crypto_generichash_update(&s, (const uint8_t*)game.data(), game.size());
    uint8_t o[16]; crypto_generichash_final(&s, o, 16); std::memcpy(h, o, 8); uint64_t r; std::memcpy(&r, h, 8); return r ? r : 1;
}

Relay::Relay(Wire& w, RelayConfig cfg, Wire* probe) : w_(w), probe_(probe), cfg_(std::move(cfg)) { (void)!sodium_init(); randombytes_buf(secret_, sizeof secret_); }

RelayStats Relay::stats() const { std::lock_guard<std::mutex> l(m_); RelayStats s = st_; s.rooms = (int)rooms_.size(); s.links = (int)links_.size(); return s; }
void Relay::configure(const RelayConfig& c) { std::lock_guard<std::mutex> l(m_); cfg_ = c; }

// Proof that whoever asks can receive at that address: no state until it's shown, and nothing big
// is ever sent to an address that hasn't.
uint64_t Relay::cookie(const Addr& a, int64_t slot) const {
    uint8_t in[14]; std::memcpy(in, &a.ip, 4); std::memcpy(in + 4, &a.port, 2); std::memcpy(in + 6, &slot, 8);
    uint8_t o[8]; crypto_shorthash(o, in, sizeof in, secret_); uint64_t r; std::memcpy(&r, o, 8); return r;
}
bool Relay::known(const Addr& a, uint64_t c, int64_t now) const { return c == cookie(a, now / kSlotMs) || c == cookie(a, now / kSlotMs - 1); }

void Relay::hello(const Addr& to, uint64_t nonce, int64_t now) {
    Writer w = packet(kHelloOk); w.u64(nonce).u64(cookie(to, now / kSlotMs)).addr(to).u8(kProto).u8(cfg_.open ? 0 : kRelayAllowlist).u16((uint16_t)rooms_.size()).u16((uint16_t)links_.size()).str(cfg_.name, kNameMax);
    send(to, w);
}

bool Relay::allowed(const uint8_t key[32], const std::string& game) const {
    if (cfg_.open) return cfg_.games.empty() || cfg_.games.count(game);
    return cfg_.hosts.count(hex(key, 32)) || cfg_.games.count(game);
}

bool Relay::spend(End& e, size_t n, int64_t now) {
    const double cap = cfg_.linkBytesPerSec / 2.0;      // half a second of burst
    e.budget = std::min(cap, e.refill ? e.budget + (double)(now - e.refill) * cfg_.linkBytesPerSec / 1000 : cap); e.refill = now;
    End& ip = sent_[e.at.ip]; const double most = cfg_.ipBytesPerSec / 2.0; ip.budget = std::min(most, ip.refill ? ip.budget + (double)(now - ip.refill) * cfg_.ipBytesPerSec / 1000 : most); ip.refill = now;
    total_ = std::min((double)cfg_.totalBytesPerSec / 4, totalAt_ ? total_ + (double)(now - totalAt_) * (double)cfg_.totalBytesPerSec / 1000 : (double)cfg_.totalBytesPerSec / 4); totalAt_ = now;
    if (e.budget < (double)n || ip.budget < (double)n || total_ < (double)n) return false;
    e.budget -= (double)n; ip.budget -= (double)n; total_ -= (double)n; return true;
}

// Did the host mean us? Our own interfaces and our public address are ours; behind a router whose address
// we don't know yet we can't tell, and take its word (we aren't advertised then).
bool Relay::meant(const Addr& a, int64_t now) {
    if (!localsAt_ || now - localsAt_ > 30000) { localsAt_ = now; locals_ = w_.locals(); }
    if (a.ip >> 24 == 127 || a == self_) return true;
    bool open = false; for (auto& l : locals_) { if (l == a) return true; open |= !l.isPrivate(); }
    return !self_.ok() && !open;
}

// Is that player in the host's own home (or on its machine)? Only they are told, or shown, addresses inside it.
bool Relay::sameHome(const Room& q, const Addr& a) {
    if (a.isPrivate()) return q.at.isPrivate();
    bool same = q.at.ip == a.ip; for (auto& l : q.locals) same |= l.ip == a.ip; return same;
}

void Relay::dropRoom(uint64_t id) {
    for (auto it = links_.begin(); it != links_.end();) {
        if (it->second.room != id) { ++it; continue; }
        send(it->second.a.at, packet(kGone).u32(it->first)); byJoin_.erase({it->second.a.at, it->second.nonce}); it = links_.erase(it);
    }
    rooms_.erase(id);
}

void Relay::poll(int64_t now) {
    std::lock_guard<std::mutex> l(m_);
    Addr from; Bytes b;
    for (int i = 0; i < 4096 && w_.recv(from, b); i++) on(from, b, now);
    if (now - sweep_ < 500) return;
    sweep_ = now; for (auto it = work_.begin(); it != work_.end();) it = now - it->second.first > 1000 ? work_.erase(it) : std::next(it);
    for (auto it = sent_.begin(); it != sent_.end();) it = now - it->second.refill > 5000 ? sent_.erase(it) : std::next(it);
    if (!minute_) minute_ = now;
    if (now - minute_ >= 60000) { for (auto& [id, l] : links_) { if (l.met && l.minute > 100000) st_.carried++; else if (l.met && l.minute) st_.direct++; l.minute = 0; } minute_ = now; }
    std::vector<uint64_t> old; for (auto& [id, r] : rooms_) if (now - r.seen > kRoomMs) old.push_back(id);
    for (uint64_t id : old) dropRoom(id);
    for (auto it = links_.begin(); it != links_.end();) {
        if (now - it->second.seen <= kLinkMs && (it->second.met || now - it->second.since <= kMeetMs)) { ++it; continue; }      // a link the host never answered doesn't keep its place
        byJoin_.erase({it->second.a.at, it->second.nonce}); it = links_.erase(it);
    }
}

void Relay::on(const Addr& from, const Bytes& b, int64_t now) {
    const uint8_t t = typeOf(b); if (!t || !from.ok()) return;
    Reader r(b.data() + 3, b.size() - 3);
    if (t == kData) {           // the hot path
        const uint32_t id = r.u32(); auto it = links_.find(id);
        if (!r.ok) return;
        if (it == links_.end() || (it->second.a.at != from && it->second.b.at != from)) { if (b.size() >= 8) send(from, packet(kGone).u32(id)); return; }
        Link& l = it->second; const bool up = l.a.at == from; End& me = up ? l.a : l.b;
        if (!spend(me, b.size(), now)) { st_.dropped++; return; }
        l.seen = now; l.met |= !up; l.minute += b.size(); st_.packets++; st_.bytes += b.size(); w_.send(up ? l.b.at : l.a.at, b.data(), b.size()); return;
    }
    if (t == kProbe) { const uint64_t n = r.u64(); if (r.ok) probed_ = n; return; }
    if (t == kHello) { if (b.size() < 96) return; r.u64(); const uint64_t n = r.u64(); hello(from, n, now); return; }
    if (t != kList && t != kHost && t != kJoin && t != kBye && t != kCheck && t != kOthers) return;
    if (b.size() < 60) return;      // so the hello that answers a stale cookie is never bigger than the question
    const uint64_t c = r.u64(); if (!known(from, c, now)) { if (b.size() >= 96) hello(from, 0, now); return; }
    auto& wk = work_[from.ip]; if (now - wk.first > 1000) wk = {now, 0}; if (++wk.second > 60) { st_.dropped++; return; }
    if (t == kList) {
        const uint64_t nonce = r.u64(); const std::string game = r.str(kGameMax); const int page = r.u8(); if (!r.ok || b.size() < 1000) return;
        std::vector<const Room*> v; for (auto& [id, q] : rooms_) if (q.game == game && !(q.flags & kRoomPrivate)) v.push_back(&q);
        auto fuller = [](const Room* x, const Room* y) { return x->players != y->players ? x->players > y->players : x->since < y->since; }; std::sort(v.begin(), v.end(), fuller);
        std::map<uint32_t, int> nth; std::map<const Room*, int> turn; for (auto* q : v) turn[q] = nth[q->at.ip]++;      // one room of every address first, so nobody fills the page
        std::stable_sort(v.begin(), v.end(), [&](const Room* x, const Room* y) { return turn[x] < turn[y]; });
        constexpr int per = 6; const int pages = std::min(20, ((int)v.size() + per - 1) / per);
        Writer w = packet(kRooms); w.u64(nonce).u8((uint8_t)page).u8((uint8_t)pages);
        const int a = page * per, e = std::min((int)v.size(), a + per); w.u8((uint8_t)std::max(0, e - a));
        for (int i = a; i < e; i++) { const Room& q = *v[(size_t)i]; w.raw(q.key, 32).str(q.name, kNameMax).str(q.info, kInfoMax).u8(q.players).u8(q.max).u8(q.flags).u16(q.rtt); }
        send(from, w); return;
    }
    if (t == kHost) {
        const Addr us = r.addr(); if (!r.ok || !meant(us, now)) return;
        uint8_t key[32], sig[64]; r.raw(key, 32); r.raw(sig, 64); if (!r.ok) return;
        Writer sm; sm.raw(kAdSig, sizeof kAdSig - 1).addr(us).raw(b.data() + 3, 8).raw(b.data() + 3 + 8 + 6 + 32 + 64, b.size() - (3 + 8 + 6 + 32 + 64)); const Bytes& m = sm.b;      // relay + cookie + body: a signature is good here and now only
        if (crypto_sign_verify_detached(sig, m.data(), m.size(), key) != 0) return;
        Room q; q.game = r.str(kGameMax); q.name = cleanText(r.str(kNameMax), kNameMax); q.info = cleanText(r.str(kInfoMax), kInfoMax); q.players = r.u8(); q.max = r.u8(); q.players = std::min(q.players, q.max); q.flags = r.u8(); q.rtt = r.u16();
        const int n = r.u8(); for (int i = 0; i < n && i < 4; i++) { const Addr a = r.addr(); if (a.port && (a.isPrivate() || (from.ip >> 24 == 127 && a.ok()))) q.locals.push_back(a); }
        if (!r.ok || q.game.empty()) return;
        q.id = roomId(key, q.game); std::memcpy(q.key, key, 32); q.at = from; q.seen = q.since = now;
        auto it = rooms_.find(q.id); uint8_t status = kOk;
        if (!allowed(key, q.game)) status = kNotAllowed; else if (it == rooms_.end()) { int same = 0; for (auto& [id, o] : rooms_) same += o.at.ip == from.ip; if ((int)rooms_.size() >= cfg_.maxRooms || same >= cfg_.roomsPerIp) status = kFull; }
        if (status == kOk) {
            if (it != rooms_.end()) { q.since = it->second.since; if (it->second.at != from) for (auto& [id, l] : links_) if (l.room == q.id) l.b.at = from; }   // the host's NAT gave it a new port
            rooms_[q.id] = q;
        }
        send(from, packet(kHostOk).u64(q.id).addr(from).u8(status)); return;
    }
    if (t == kJoin) {
        const uint64_t room = r.u64(), nonce = r.u64(); const int n = r.u8(); std::vector<Addr> cand{from};
        for (int i = 0; i < n && i < 4; i++) { const Addr a = r.addr(); if (a.isPrivate() && a.port) cand.push_back(a); }    // only addresses inside a home: never a third party's
        if (!r.ok || b.size() < 96) return;
        auto it = rooms_.find(room); Writer w = packet(kJoinOk); w.u64(nonce);
        auto k = byJoin_.find({from, nonce}); uint32_t id = k == byJoin_.end() ? 0 : k->second;
        if (it == rooms_.end()) { send(from, w.u8(kNoRoom)); return; }
        if (!id) {
            int same = 0, here = 0; for (auto& [i, o] : links_) { same += o.a.at.ip == from.ip; here += o.room == room; } if ((int)links_.size() >= cfg_.maxLinks || same >= cfg_.linksPerIp || here >= cfg_.linksPerRoom) { send(from, w.u8(kFull)); return; }
            do id = randombytes_random(); while (!id || links_.count(id));
            Link l; l.room = room; l.nonce = nonce; l.a.at = from; l.b.at = it->second.at; l.seen = l.since = now; links_[id] = l; byJoin_[{from, nonce}] = id; st_.joins++;
        }
        const bool home = sameHome(it->second, from); std::vector<Addr> at{it->second.at}; for (auto& a : it->second.locals) if (home || !a.isPrivate()) at.push_back(a);
        if (!home) cand.resize(1);
        w.u8(kOk).u32(id).raw(it->second.key, 32).u8((uint8_t)at.size()); for (auto& a : at) w.addr(a);
        send(from, w);
        Writer p = packet(kPeer); p.u32(id).u8((uint8_t)cand.size()); for (auto& a : cand) p.addr(a); send(it->second.at, p); return;
    }
    if (t == kBye) {
        const uint8_t what = r.u8(); const uint64_t id = r.u64(); if (!r.ok) return;
        if (what == 1) { auto it = rooms_.find(id); if (it != rooms_.end() && it->second.at == from) dropRoom(id); }
        else { auto it = links_.find((uint32_t)id); if (it != links_.end() && (it->second.a.at == from || it->second.b.at == from)) { byJoin_.erase({it->second.a.at, it->second.nonce}); links_.erase(it); } }
        return;
    }
    if (t == kOthers) {
        const uint64_t nonce = r.u64(); if (!r.ok || b.size() < 200) return; Writer w = packet(kOthersOk); w.u64(nonce); uint8_t n = 0; for (auto& a : others_) if (!(a == from) && n < 24) n++; w.u8(n); for (auto& a : others_) if (!(a == from) && n) { w.addr(a); n--; } send(from, w); return;
    }
    if (t == kCheck && probe_) {      // can the internet reach that port? Only the asker's own address is ever tried.
        const uint64_t nonce = r.u64(); Addr to{from.ip, r.u16()}; if (r.ok && to.ok()) { Writer w = packet(kProbe); w.u64(nonce); probe_->send(to, w.b.data(), w.b.size()); }
    }
}

bool RelayRunner::start(uint16_t port, const RelayConfig& c, std::string& why) {
    stop(); w_ = udpWire(port, why); if (!w_) return false;
    std::string e; p_ = udpWire(0, e); relay_ = std::make_unique<Relay>(*w_, c, p_.get()); port_ = port; stop_ = false;
    t_ = std::thread([this] { while (!stop_) { w_->wait(50); relay_->poll(steadyNow()); } });
    return true;
}
void RelayRunner::stop() { stop_ = true; if (t_.joinable()) t_.join(); relay_.reset(); p_.reset(); w_.reset(); }

}
