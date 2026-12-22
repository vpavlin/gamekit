#include "node.h"
#include <sodium.h>
#include <algorithm>

namespace gk::rt {

namespace {
constexpr int64_t kLostMs = 8000, kSpeakMs = 10000, kDirectQuietMs = 700, kRelayQuietMs = 1500;
constexpr size_t kOverhead = 11 + 16, kPlainMax = kMaxPacket - 7 - kOverhead;      // a relay adds 7
enum : uint8_t { fData = 1, fRel, fAck, fPing, fPong, fClose, fHere };
void nonce12(uint8_t n[12], uint32_t seq, uint8_t what) { std::memset(n, 0, 12); std::memcpy(n, &seq, 4); n[11] = what; }
const char* kB32 = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
uint8_t check8(const uint8_t* p, size_t n) { uint8_t o[16]; crypto_generichash(o, 16, p, n, nullptr, 0); return o[0]; }      // a typo in a code
bool newer(uint32_t a, uint32_t b) { return (int32_t)(a - b) > 0; }
}

std::string RoomInfo::idText() const { char b[20]; std::snprintf(b, sizeof b, "%016llx", (unsigned long long)id); return b; }

Node::Node(Wire& w, const uint8_t seed[32], Events ev) : w_(w), ev_(std::move(ev)) {
    (void)!sodium_init();
    crypto_sign_seed_keypair(pk_, sk_, seed);
    (void)!crypto_sign_ed25519_pk_to_curve25519(cpk_, pk_); crypto_sign_ed25519_sk_to_curve25519(csk_, sk_);
}

// ---- relays and rooms

void Node::addRelay(const Addr& a) { if (a.ok() && relays_.size() < 64) { auto& r = relays_[a]; r.i.at = a; r.kept = true; } }
void Node::hint(const Addr& a) {
    if (!a.ok() || a.ip >> 28 >= 14 || a.ip >> 24 == 127 || a.ip >> 24 == 0 || relays_.count(a) || relays_.size() >= 40) return;
    auto d = deaf_.find(a.ip); if (d != deaf_.end() && now_ >= d->second.first) { deaf_.erase(d); d = deaf_.end(); }
    int same = d == deaf_.end() ? 0 : d->second.second; for (auto& [x, q] : relays_) same += x.ip == a.ip && !q.kept && !q.answered; if (same >= 2) return;      // one address, two guesses in ten minutes: false adverts can't drum on a stranger's ports
    auto& r = relays_[a]; r.i.at = a; r.told = now_;
}
void Node::removeRelay(const Addr& a) { relays_.erase(a); }

std::vector<Node::RelayState*> Node::near(size_t n) {
    std::vector<RelayState*> v; for (auto& [a, r] : relays_) if (r.i.up) v.push_back(&r);
    std::sort(v.begin(), v.end(), [](auto* x, auto* y) { return x->i.rtt < y->i.rtt; }); if (v.size() > n) v.resize(n); return v;
}
std::vector<RelayInfo> Node::relays() const {
    std::vector<RelayInfo> v; for (auto& [a, r] : relays_) v.push_back(r.i);
    std::sort(v.begin(), v.end(), [](const RelayInfo& x, const RelayInfo& y) { return x.up != y.up ? x.up : x.rtt < y.rtt; }); return v;
}

std::vector<Addr> Node::publicRelays() const { std::vector<Addr> v; for (auto& [a, r] : relays_) if (r.i.up && !a.isPrivate()) v.push_back(a); return v; }

void Node::browse(const std::string& game) { if (game != browse_) rooms_.clear(); browse_ = game; for (auto& [a, r] : relays_) r.listed = r.listOk = 0; }

std::vector<RoomInfo> Node::rooms() const {
    std::vector<RoomInfo> v;
    for (auto& [id, s] : rooms_) {
        RoomInfo r = s.r; std::vector<std::pair<int, Addr>> by; for (auto& [a, p] : s.by) by.push_back({p.first, a});
        std::sort(by.begin(), by.end()); r.ping = by.empty() ? -1 : by[0].first; r.relays.clear(); for (auto& b : by) r.relays.push_back(b.second);
        v.push_back(r);
    }
    std::sort(v.begin(), v.end(), [](const RoomInfo& x, const RoomInfo& y) { const bool fx = x.players >= x.max, fy = y.players >= y.max; return fx != fy ? fy : x.players != y.players ? x.players > y.players : x.ping != y.ping ? x.ping < y.ping : x.id < y.id; });
    return v;
}

void Node::hello(RelayState& r) {
    r.nonce = ((uint64_t)randombytes_random() << 32 | randombytes_random()); r.asked = now_; r.tries++;
    Writer w = packet(kHello); w.u64(r.cookie).u64(r.nonce); pad(w, 96); to(r.i.at, w);
}

void Node::host(const RoomAd& ad) {
    const bool changed = !ad_ || ad_->players != ad.players || ad_->info != ad.info || ad_->name != ad.name || ad_->priv != ad.priv || ad_->max != ad.max;
    ad_ = ad; if (changed) for (auto& [a, r] : relays_) r.hosted = 0;
}
void Node::unhost(const std::string& why) {
    if (!ad_) return;
    const uint64_t id = roomId(pk_, ad_->game);
    for (auto& [a, r] : relays_) if (r.hostOk) { Writer w = asked(kBye, r); w.u8(1).u64(id); pad(w, 64); to(a, w); r.hostOk = 0; r.i.refused.clear(); }
    ad_.reset(); std::vector<int> v; for (auto& [p, c] : conns_) if (c.host) v.push_back(p);
    for (int p : v) leave(p, why);
}
int Node::listedOn() const { int n = 0; for (auto& [a, r] : relays_) if (r.hostOk && now_ - r.hostOk < 7000) n++; return n; }

void Node::sendAd(RelayState& r) {
    Writer b; b.str(ad_->game, kGameMax).str(ad_->name, kNameMax).str(ad_->info, kInfoMax).u8((uint8_t)ad_->players).u8((uint8_t)ad_->max).u8((uint8_t)((ad_->priv ? kRoomPrivate : 0) | (ad_->open ? kRoomOpen : 0))).u16((uint16_t)std::max(0, r.i.rtt));
    std::vector<Addr> l; for (auto& a : w_.locals()) if (a.isPrivate() && l.size() < 3) l.push_back(a);
    if (r.i.at == own_) { Addr o = outside(); if (!o.ok() && ownPub_.ok() && !w_.locals().empty()) o = Addr{ownPub_.ip, w_.locals()[0].port}; if (o.ok()) l.push_back(o); }      // our own relay sees us from inside: tell it where others do
    b.u8((uint8_t)l.size()); for (auto& a : l) b.addr(a);
    Writer m; m.raw(kAdSig, sizeof kAdSig - 1).addr(r.i.at).u64(r.cookie).raw(b.b.data(), b.b.size()); uint8_t sig[64]; crypto_sign_detached(sig, nullptr, m.b.data(), m.b.size(), sk_);
    Writer w = asked(kHost, r); w.addr(r.i.at).raw(pk_, 32).raw(sig, 64).raw(b.b.data(), b.b.size()); to(r.i.at, w); r.hosted = now_;
}

std::string Node::code() const {
    if (!ad_) return "";
    auto pub = [&](const RelayState& r) { if (r.i.at != own_) return r.i.at; if (ownPub_.ok()) return ownPub_; Addr h; for (auto& a : w_.locals()) if (a.isPrivate()) { h = Addr{a.ip, own_.port}; break; } return h; };      // at least good in this house
    auto lanOnly = [&](const RelayState& r) { return pub(r).isPrivate(); };
    const RelayState* b = nullptr; for (auto& [a, r] : relays_) if (r.hostOk && now_ - r.hostOk < 7000 && pub(r).ok() && (!b || (lanOnly(*b) && !lanOnly(r)) || (lanOnly(*b) == lanOnly(r) && r.i.rtt < b->i.rtt))) b = &r;
    if (!b) return "";
    Writer w; w.u64(roomId(pk_, ad_->game)).u32(pub(*b).ip).u16(pub(*b).port); w.u8(check8(w.b.data(), 14));
    std::string s; uint32_t acc = 0; int bits = 0; int n = 0;
    for (uint8_t c : w.b) { acc = acc << 8 | c; bits += 8; while (bits >= 5) { bits -= 5; if (n && n % 4 == 0) s += '-'; s += kB32[acc >> bits & 31]; n++; } }
    return s;      // 15 bytes: 24 letters, 6 groups of 4
}
bool Node::homeCode(const std::string& s) { uint64_t id; Addr a; return readCode(s, id, a) && a.isPrivate(); }
bool Node::readCode(const std::string& s, uint64_t& id, Addr& relay) {
    Bytes b; uint32_t acc = 0; int bits = 0, n = 0;
    for (char ch : s) {
        if (ch == '-' || ch == ' ' || ch == '\n' || ch == '\r' || ch == '\t') continue;
        char c = (char)std::toupper((unsigned char)ch); if (c == 'O') c = '0'; if (c == 'I' || c == 'L') c = '1';
        const char* p = std::strchr(kB32, c); if (!p || !c) return false;
        acc = acc << 5 | (uint32_t)(p - kB32); bits += 5; n++; if (bits >= 8) { bits -= 8; b.push_back((uint8_t)(acc >> bits)); }
    }
    if (n != 24 || b.size() != 15 || b[14] != check8(b.data(), 14)) return false;
    Reader r(b); id = r.u64(); relay.ip = r.u32(); relay.port = r.u16(); return relay.ok();
}

bool Node::check(uint16_t port, uint64_t nonce) {
    int k = 0; for (RelayState* r : near(16)) { if (r->i.you.isPrivate() || r->i.at.isPrivate() || r->i.at.ip == r->i.you.ip || k >= 3) continue; Writer w = asked(kCheck, *r); w.u64(nonce).u16(port); pad(w, 64); to(r->i.at, w); k++; }
    return k > 0;
}
Addr Node::outside() const { for (auto& [a, r] : relays_) if (r.i.up && r.i.you.ok() && !r.i.you.isPrivate() && !a.isPrivate()) return r.i.you; return {}; }

// ---- joining

void Node::join(const RoomInfo& r) {
    if (conns_.count(0)) finish(0);
    Conn c; c.peer = 0; c.born = c.heard = now_; c.room = r.id; c.relays = r.relays; c.nonce = (uint64_t)randombytes_random() << 32 | randombytes_random();
    c.game = browse_; std::memset(c.hkey, 0, 32); crypto_box_keypair(c.epk, c.esk); do c.mine = randombytes_random(); while (!c.mine);
    conns_[0] = c; tickJoin(conns_[0]);
}
bool Node::joinCode(const std::string& code, const std::string& game) {
    RoomInfo r; Addr a; if (!readCode(code, r.id, a)) return false;
    addRelay(a); r.relays = {a}; join(r); conns_[0].game = game; conns_[0].code = a; return true;
}

void Node::tickJoin(Conn& c) {     // (re)introduce ourselves until a relay links us; also when that relay is gone
    bool relayAlive = false, direct = false;
    for (auto& p : c.paths) { if (p.relay && !p.dead && now_ - std::max(p.heard, p.since) < kRelayQuietMs) relayAlive = true; if (!p.relay && p.valid && now_ - p.heard < kDirectQuietMs) direct = true; }
    const bool stuck = !c.open && c.joinAt && now_ - c.joinedAt > 2500 && c.relays.size() > 1;      // linked, and still no host: another relay may do better
    if ((relayAlive && !stuck) || c.relays.empty()) return;
    if (now_ - c.joinAt < (direct ? 3000 : 250)) return;
    if (c.joinAt && now_ - c.joinedAt > (stuck ? 0 : 700)) { c.relayAt++; c.joinedAt = now_; c.offers = 0; }      // that one isn't answering: the next
    if (!c.joinAt) c.joinedAt = now_;
    c.joinAt = now_; const Addr a = c.relays[c.relayAt % c.relays.size()]; RelayState* r = relay(a);
    if (!r) { addRelay(a); r = relay(a); if (!r) return; }
    if (!r->cookie || now_ - r->answered > 60000) { if (now_ - r->asked > 200) hello(*r); return; }
    Writer w = asked(kJoin, *r); w.u64(c.room).u64(c.nonce); std::vector<Addr> l; for (auto& x : w_.locals()) if (x.isPrivate() && l.size() < 4) l.push_back(x);
    w.u8((uint8_t)l.size()); for (auto& x : l) w.addr(x); pad(w, 96); to(a, w);
}

void Node::addDirect(Conn& c, const Addr& a) {
    if (!a.ok()) return;
    if (a.ip >> 24 == 0 || a.ip >> 28 >= 14 || a.ip >> 16 == (169u << 8 | 254)) return;
    for (auto& l : w_.locals()) if (l == a) return;                     // that's us
    for (auto& p : c.paths) if (!p.relay && p.at == a) { p.told = true; return; }
    if (c.paths.size() < 12) { Path p{false, a}; p.since = now_; p.told = true; c.paths.push_back(p); }
}

// ---- packets

void Node::raw(const Path& via, const Bytes& b) {
    if (!only_.empty() && (only_ == "relay") != via.relay) return;
    if (!via.relay) { w_.send(via.at, b.data(), b.size()); return; }
    Writer w = packet(kData); w.u32(via.link).raw(b.data(), b.size()); to(via.at, w);
}

void Node::on(const Addr& from, const Bytes& b) {
    const uint8_t t = typeOf(b); if (!t) return;
    Reader r(b.data() + 3, b.size() - 3);
    if (t >= kInit) { onPeer(from, Path{false, from}, b.data(), b.size()); return; }
    if (t == kHelloOk) {
        const uint64_t n = r.u64(), c = r.u64(); const Addr you = r.addr(); const uint8_t proto = r.u8(), fl = r.u8(); const int rooms = r.u16(), links = r.u16(); const std::string name = r.str(kNameMax); if (!r.ok) return;
        RelayState* s = relay(from);
        if (!s) { if (n != shoutNonce_ || !shoutNonce_ || now_ - shout_ > 3000 || relays_.size() >= 64) return; if (own_.ok()) for (auto& l : w_.locals()) if (l.ip == from.ip) return;      // our own, seen from the street
         s = &relays_[from]; s->i.at = from; s->i.lan = true; s->nonce = n; s->asked = shout_; }
        if (n == 0) { if (s->answered && now_ - s->asked > 300) hello(*s); return; }      // our cookie is stale, says somebody: ask properly
        if (n != s->nonce) return;
        { const int rtt = (int)(now_ - s->asked); s->i.rtt = s->i.rtt < 0 ? rtt : (s->i.rtt * 3 + rtt) / 4; s->nonce = 0; }
        s->cookie = c; s->i.you = you; s->answered = now_; s->tries = 0; s->i.up = proto == kProto; s->i.name = cleanText(name, kNameMax); s->i.rooms = rooms; s->i.links = links; s->i.allowlist = fl & kRelayAllowlist; return;
    }
    RelayState* s = relay(from); if (!s) return;      // the rest only from relays we asked
    if (t == kData) { const uint32_t link = r.u32(); if (r.ok && r.left() > 3) { Path p{true, from}; p.link = link; onPeer(from, p, b.data() + 7, b.size() - 7); } return; }
    if (t == kRooms) {
        const uint64_t n = r.u64(); const int page = r.u8(), pages = r.u8(), k = r.u8(); if (!r.ok || !s->listNonce || n != s->listNonce || page != s->page || browse_.empty()) return;
        int from1 = 0; for (auto& [id, e] : rooms_) from1 += e.by.count(from) > 0;
        for (int i = 0; i < k && i < 8; i++) {
            RoomInfo q; r.raw(q.key, 32); q.name = cleanText(r.str(kNameMax), kNameMax); q.info = cleanText(r.str(kInfoMax), kInfoMax); q.players = r.u8(); q.max = r.u8(); const uint8_t f = r.u8(); const int rtt = r.u16(); if (!r.ok) return;
            q.id = roomId(q.key, browse_); q.open = f & kRoomOpen; if (ad_ && !std::memcmp(q.key, pk_, 32)) continue;      // our own
            if (!rooms_.count(q.id) && (rooms_.size() >= 600 || from1++ >= 48)) continue;      // no relay fills the list by itself
            auto& e = rooms_[q.id]; e.r = q; e.by[from] = {std::max(0, s->i.rtt) + rtt, now_};
        }
        s->listOk = now_;
        if (page + 1 < pages && page < 7) { s->page = page + 1; Writer w = asked(kList, *s); w.u64(s->listNonce).str(browse_, kGameMax).u8((uint8_t)(page + 1)); pad(w, 1000); to(from, w); }
        return;
    }
    if (t == kOthersOk) { const uint64_t n = r.u64(); const int k = r.u8(); if (!r.ok || !s->othersNonce || n != s->othersNonce) return;
        s->othersNonce = 0; for (int i = 0; i < k && i < 8; i++) { const Addr a = r.addr(); if (r.ok && !a.isPrivate()) hint(a); } return; }
    if (t == kHostOk) { r.u64(); r.addr(); const uint8_t st = r.u8(); if (!r.ok || !ad_) return; if (st == kOk) { s->hostOk = now_; s->i.refused.clear(); } else { s->hostOk = 0; s->i.refused = st == kFull ? "full" : "only for listed games and hosts"; } return; }
    if (t == kJoinOk) {
        const uint64_t n = r.u64(); const uint8_t st = r.u8(); auto it = conns_.find(0); if (it == conns_.end() || it->second.nonce != n || !r.ok || it->second.relays.empty()) return; Conn& c = it->second; if (from != c.relays[c.relayAt % c.relays.size()]) return;
        if (st != kOk && c.code.ok() && from != c.code) { c.relayAt++; c.joinedAt = now_; return; }      // it was only a guess
        if (st != kOk) { c.joinWhy = st == kNoRoom ? "that room is gone" : st == kFull ? "the relay is full" : "the relay refused"; c.relayAt++; c.joinedAt = now_; if (st == kNoRoom && !c.open && c.relayAt >= c.relays.size() * 3) finish(0); return; }
        const uint32_t link = r.u32(); uint8_t key[32]; r.raw(key, 32); const int k = r.u8(); std::vector<Addr> v; for (int i = 0; i < k && i < 6; i++) v.push_back(r.addr());
        if (!r.ok || roomId(key, c.game) != c.room) { c.joinWhy = "the relay answered with another room"; return; }      // a relay can't pass itself off as the host
        std::memcpy(c.hkey, key, 32); Path like{true, from}; like.link = link; const bool fresh = !find(c, like, false); if (fresh && ++c.offers > 3) return;
        Path* p = find(c, like, true); if (p && (fresh || p->dead)) { p->dead = false; p->since = now_; }
        if (!fresh) return;
        for (size_t i = 0; i < v.size(); i++) if ((i == 0 || v[i].isPrivate() || v[0].ip >> 24 == 127) && (v[i].ip >> 24 != 127 || from.ip >> 24 == 127)) addDirect(c, v[i]);      // loopback only from a relay on this machine
        c.initAt = 0; tick(c); return;
    }
    if (t == kPeer) {
        const uint32_t link = r.u32(); const int k = r.u8(); std::vector<Addr> v; for (int i = 0; i < k && i < 6; i++) { const Addr a = r.addr(); if ((i == 0 || a.isPrivate()) && (a.ip >> 24 != 127 || from.ip >> 24 == 127)) v.push_back(a); } if (!r.ok || !ad_) return;
        for (auto& [p, c] : conns_) for (auto& q : c.paths) if (q.relay && q.at == from && q.link == link) { for (auto& a : v) addDirect(c, a); return; }
        if (cands_.size() > 200) cands_.clear();
        cands_[{from, link}] = v; return;
    }
    if (t == kGone) { const uint32_t link = r.u32(); for (auto& [p, c] : conns_) for (auto& q : c.paths) if (q.relay && q.at == from && q.link == link) q.dead = true; }
}

void Node::onPeer(const Addr&, Path via, const uint8_t* p, size_t n) {
    if (n < 11 || p[0] != 'G' || p[1] != 'K') return;
    if (!only_.empty() && (only_ == "relay") != via.relay) return;
    if (p[2] == kSealed) onSealed(via, p, n);
    else if (p[2] == kInit) onInit(via, Reader(p + 3, n - 3), n);
    else if (p[2] == kResp) { auto it = conns_.find(0); if (it != conns_.end() && !it->second.host) onResp(it->second, via, Reader(p + 3, n - 3), p); }
}

// Noise NK in spirit: the player knows the host's key; the host proves it holds it; every
// connection has keys of its own that nobody can work out later.
void Node::keys(Conn& c, const uint8_t es[32], const uint8_t ee[32], const uint8_t ce[32], const uint8_t he[32]) {
    uint8_t o[64]; crypto_generichash_state s; crypto_generichash_init(&s, nullptr, 0, 64); crypto_generichash_update(&s, (const uint8_t*)"gk-rt-1", 7);
    crypto_generichash_update(&s, es, 32); crypto_generichash_update(&s, ee, 32); crypto_generichash_update(&s, ce, 32); crypto_generichash_update(&s, he, 32); crypto_generichash_update(&s, c.hkey, 32); crypto_generichash_final(&s, o, 64);
    std::memcpy(c.host ? c.rx : c.tx, o, 32); std::memcpy(c.host ? c.tx : c.rx, o + 32, 32); sodium_memzero(o, 64);
}

void Node::onInit(Path via, Reader r, size_t size) {
    if (!ad_ || size < 96) return;
    const uint32_t cid = r.u32(); uint8_t ce[32]; r.raw(ce, 32); if (!r.ok || !cid) return;
    for (auto& [p, c] : conns_) if (c.host && c.theirs == cid && !std::memcmp(c.esk, ce, 32)) { find(c, via, true); raw(via, c.resp); return; }     // again: our answer was lost
    if (!via.relay) { bool met = false; for (auto& [k, v] : cands_) for (auto& a : v) met |= a == via.at; if (!met) return; }      // never met: a relay introduces players first
    Addr knock{via.at.ip, (uint16_t)0}; if (via.relay) { auto it = cands_.find({via.at, via.link}); if (it == cands_.end() || it->second.empty()) return; knock.ip = it->second[0].ip; }      // whoever is behind the relay: it saw them. Its word comes first; the player knocks again
    int half = 0, same = 0, all = 0; for (auto& [p, o] : conns_) if (o.host) { half += !o.open; same += !o.open && o.knock == knock; all += o.knock == knock; }
    if (half >= 16 || same >= 3 || all >= 12) return;
    if (now_ - initSec_ > 1000) { initSec_ = now_; inits_ = 0; } if (++inits_ > 40 || conns_.size() >= 32) return;
    Conn c; c.host = true; c.knock = knock; c.theirs = cid; c.born = c.heard = now_; std::memcpy(c.hkey, pk_, 32);
    uint8_t hs[32], hp[32], es[32], ee[32]; crypto_box_keypair(hp, hs);
    if (crypto_scalarmult(es, csk_, ce) != 0 || crypto_scalarmult(ee, hs, ce) != 0) return;
    keys(c, es, ee, ce, hp); std::memcpy(c.esk, ce, 32); sodium_memzero(hs, 32);
    bool clash; do { c.mine = randombytes_random(); clash = !c.mine; for (auto& [p, o] : conns_) if (o.mine == c.mine) clash = true; } while (clash);
    Writer w = packet(kResp); w.u32(cid).u32(c.mine).raw(hp, 32); uint8_t n[12], tag[16]; nonce12(n, 0, 1); unsigned long long l = 0;
    crypto_aead_chacha20poly1305_ietf_encrypt(tag, &l, nullptr, 0, w.b.data(), w.b.size(), nullptr, n, c.tx); w.raw(tag, 16); c.resp = w.b;
    c.peer = nextPeer_++; auto& k = conns_[c.peer] = c; find(k, via, true);
    if (via.relay) { auto it = cands_.find({via.at, via.link}); if (it != cands_.end()) { for (auto& a : it->second) addDirect(k, a); cands_.erase(it); } }
    raw(via, k.resp);
}

void Node::onResp(Conn& c, Path via, Reader r, const uint8_t* p) {
    const uint32_t cid = r.u32(), sid = r.u32(); uint8_t he[32], tag[16]; r.raw(he, 32); r.raw(tag, 16); if (!r.ok || cid != c.mine || c.open) return;
    uint8_t hc[32], es[32], ee[32]; if (crypto_sign_ed25519_pk_to_curve25519(hc, c.hkey) != 0 || crypto_scalarmult(es, c.esk, hc) != 0 || crypto_scalarmult(ee, c.esk, he) != 0) return;
    keys(c, es, ee, c.epk, he); uint8_t n[12], none[1]; nonce12(n, 0, 1); unsigned long long l = 0;
    if (crypto_aead_chacha20poly1305_ietf_decrypt(none, &l, nullptr, tag, 16, p, 3 + 4 + 4 + 32, n, c.rx) != 0) return;
    c.theirs = sid; c.open = true; c.heard = now_; Path* q = find(c, via, true); if (q) q->heard = now_;
    if (ev_.opened) ev_.opened(c.peer);
}

void Node::sealed(Conn& c, const Path& via, const Bytes& plain) {
    Writer w = packet(kSealed); const uint32_t seq = ++c.txSeq; w.u32(c.theirs).u32(seq); const size_t h = w.b.size(); w.b.resize(h + plain.size() + 16);
    uint8_t n[12]; nonce12(n, seq, 0); unsigned long long l = 0; crypto_aead_chacha20poly1305_ietf_encrypt(w.b.data() + h, &l, plain.data(), plain.size(), w.b.data(), h, nullptr, n, c.tx);
    c.outB += w.b.size(); raw(via, w.b);
}

void Node::onSealed(Path via, const uint8_t* p, size_t n) {
    if (n < kOverhead) return;
    Reader r(p + 3, n - 3); const uint32_t id = r.u32(), seq = r.u32(); Conn* c = nullptr; for (auto& [k, q] : conns_) if (q.mine == id && (q.host || q.open)) { c = &q; break; }
    if (!c || !seq) return;
    const bool ahead = newer(seq, c->rxTop); if (!ahead && (c->rxTop - seq >= 64 || (c->window >> (c->rxTop - seq) & 1))) return;      // seen it, or too old to tell
    Bytes o(n - kOverhead); uint8_t nn[12]; nonce12(nn, seq, 0); unsigned long long l = 0;
    if (crypto_aead_chacha20poly1305_ietf_decrypt(o.data(), &l, nullptr, p + 11, n - 11, p, 11, nn, c->rx) != 0) return;
    if (ahead) { const uint32_t d = seq - c->rxTop; c->window = d >= 64 ? 1 : c->window << d | 1; c->rxTop = seq; } else c->window |= 1ull << (c->rxTop - seq);
    c->heard = now_; c->in += n; const bool first = !c->open; c->open = true; Path* v = find(*c, via, true); if (!v) return; v->heard = now_; v->dead = false;
    const int peer = c->peer; if (first && ev_.opened) { const uint32_t mine = c->mine; ev_.opened(peer); if (!still(peer, mine)) return; v = find(*c, via, true); if (!v) return; }
    // frames may close the connection: they get the packet's sequence through the conn
    c->unrelSeen = seq; frames(*c, *v, Reader(o));
}

void Node::frames(Conn& c, Path& via, Reader r) {      // via points into c.paths: nothing here may add a path until the end
    const int peer = c.peer; const uint32_t seq = c.unrelSeen, mine = c.mine; std::vector<Addr> here;
    int pongs = 0;
    while (r.left() > 0 && r.ok) {
        const uint8_t f = r.u8();
        if (f == fData) {
            const uint16_t no = r.u16(); const size_t k = r.u16(); if (!r.has(k)) return;
            const uint8_t* p = r.p + r.i; r.i += k; c.spoke = true; c.lossGot++; if (!c.dataAny) { c.dataAny = true; c.lossTop = c.dataTop = (uint16_t)(no - 1); } if ((int16_t)(no - c.dataTop) > 0) c.dataTop = no;
            if (seq + 32 > c.rxTop || seq > c.rxTop) { if (ev_.message) ev_.message(peer, p, k, false); if (!still(peer, mine)) return; }
        } else if (f == fRel) {
            const uint16_t id = r.u16(); const size_t k = r.u16(); if (!r.has(k)) return; const uint8_t* p = r.p + r.i; r.i += k; c.spoke = true; if (!c.ackDue) c.ackAt = now_; c.ackDue = true;
            const int16_t d = (int16_t)(id - c.relIn); if (d < 0 || d > 200) continue;
            c.early.emplace(id, Bytes(p, p + k));
            for (auto it = c.early.find(c.relIn); it != c.early.end(); it = c.early.find(c.relIn)) { Bytes b = std::move(it->second); c.early.erase(it); c.relIn++; if (ev_.message) ev_.message(peer, b.data(), b.size(), true); if (!still(peer, mine)) return; }
        } else if (f == fAck) {
            const uint16_t next = r.u16(); const uint32_t mask = r.u32(); if (!r.ok) return;
            for (auto it = c.out.begin(); it != c.out.end();) { const int16_t d = (int16_t)(it->id - next); const bool got = d < 0 || (d >= 1 && d <= 32 && (mask >> (d - 1) & 1)); it = got ? c.out.erase(it) : it + 1; }
        } else if (f == fPing) { const uint64_t n = r.u64(); if (!r.ok) return; if (++pongs > 4) continue; Writer w; w.u8(fPong).u64(n); sealed(c, via, w.b); if (!via.relay && !via.valid && now_ - via.pinged > 30) via.pinged = 0; }
        else if (f == fPong) { const uint64_t n = r.u64(); if (!r.ok) return; for (auto& q : via.asked) if (n && q.n == n) { q.n = 0; const int rtt = (int)(now_ - q.t); if (rtt >= 0 && rtt < 5000) { via.rtt = via.rtt < 0 ? rtt : (via.rtt * 3 + rtt + 2) / 4; via.valid = true; } } }
        else if (f == fHere) {      // where the player can be reached, from themselves: one address outside, and those at home
            const int k = r.u8(); const bool take = c.host && ++c.heres <= 24; for (int i = 0; i < k && i < 6; i++) { const Addr a = r.addr(); if (!r.ok || !take || a.ip >> 24 == 127 || here.size() > 8) continue; if (a.isPrivate()) here.push_back(a); else if (!c.outside) { c.outside = true; here.push_back(a); } }
        }
        else if (f == fClose) { c.closing = true; c.why = cleanText(r.str(80), 80); return; }
        else break;
    }
    for (auto& a : here) addDirect(c, a);
}

Node::Path* Node::find(Conn& c, const Path& like, bool add) {
    for (auto& p : c.paths) if (p.relay == like.relay && p.at == like.at && p.link == like.link) return &p;
    if (!add) return nullptr;
    if (c.paths.size() >= 12) { size_t w = c.paths.size(); for (size_t i = 0; i < c.paths.size(); i++) if ((int)i != c.cur && !c.paths[i].valid && (w == c.paths.size() || c.paths[i].heard < c.paths[w].heard)) w = i; if (w == c.paths.size()) return nullptr; c.paths[w] = like; c.paths[w].since = now_; return &c.paths[w]; }
    c.paths.push_back(like); c.paths.back().since = now_; return &c.paths.back();
}

int Node::best(const Conn& c) const {
    int b = -1;
    for (int i = 0; i < (int)c.paths.size(); i++) { const Path& p = c.paths[(size_t)i]; if (p.relay || !p.valid || now_ - p.heard > kDirectQuietMs) continue; if (b < 0 || p.rtt + (i == c.cur ? -5 : 0) < c.paths[(size_t)b].rtt + (b == c.cur ? -5 : 0)) b = i; }
    if (b >= 0) return b;
    for (int i = 0; i < (int)c.paths.size(); i++) { const Path& p = c.paths[(size_t)i]; if (!p.relay || p.dead) continue; if (b < 0 || p.heard > c.paths[(size_t)b].heard + 1500 || (i == c.cur && p.heard + 1500 > c.paths[(size_t)b].heard)) b = i; }
    if (b >= 0) return b;
    for (int i = 0; i < (int)c.paths.size(); i++) if (!c.paths[(size_t)i].dead && (b < 0 || c.paths[(size_t)i].heard > c.paths[(size_t)b].heard)) b = i;
    return b;
}

bool Node::send(int peer, const uint8_t* p, size_t n, bool reliable) {
    auto it = conns_.find(peer); if (it == conns_.end() || !it->second.open || it->second.closing || n > kMaxMessage) return false;
    Conn& c = it->second;
    if (reliable) { if (c.out.size() > 200) return false; c.out.push_back({c.relOut++, Bytes(p, p + n), 0}); return true; }     // tick() sends it
    const int b = best(c); if (b < 0) return false;
    Writer w; w.u8(fData).u16(++c.dataOut).u16((uint16_t)n).raw(p, n);
    if (c.ackDue && w.b.size() + 7 <= kPlainMax) { uint32_t m = 0; for (auto& [id, x] : c.early) { const int16_t d = (int16_t)(id - c.relIn); if (d >= 1 && d <= 32) m |= 1u << (d - 1); } w.u8(fAck).u16(c.relIn).u32(m); c.ackDue = false; }
    sealed(c, c.paths[(size_t)b], w.b); return true;
}

void Node::tick(Conn& c) {
    if (!c.host) tickJoin(c);
    if (!c.open) {
        if (!c.host && !c.paths.empty() && now_ - c.initAt >= 200) {      // knock everywhere at once: a host the internet can reach answers straight away
            c.initAt = now_; Writer w = packet(kInit); w.u32(c.mine).raw(c.epk, 32); pad(w, 96);
            for (auto& p : c.paths) if (!p.dead && (p.relay || p.pings++ < 15)) raw(p, w.b);
        }
        return;
    }
    for (size_t i = 0; i < c.paths.size(); i++) {
        Path& p = c.paths[i]; if (p.dead) continue; int64_t every;
        if (p.relay) every = c.cur >= 0 && !c.paths[(size_t)c.cur].relay ? 1000 : 300;
        else if (p.valid && now_ - p.heard < 4000) every = 300; else if (p.valid) every = 3000; else if (p.told) every = p.pings < 25 ? 100 : p.pings < 32 ? 1500 : 1 << 30; else every = p.pings < 5 ? 200 : 1 << 30;      // punching: hard, but not for long; hardly at all where a packet merely claims to come from
        if (p.pinged && now_ - p.pinged < every) continue;
        p.pinged = now_; p.pings++; const uint64_t n = ((uint64_t)randombytes_random() << 32 | randombytes_random()) | 1; p.asked[p.pings % 4] = {n, now_}; Writer w; w.u8(fPing).u64(n); sealed(c, p, w.b);
    }
    if (!c.host && now_ - c.hereAt >= 700 && (c.cur < 0 || c.paths[(size_t)c.cur].relay) && now_ - c.born < 15000) {      // the relay told the host once; that packet may be lost
        c.hereAt = now_; std::vector<Addr> v; for (auto& p : c.paths) if (p.relay) if (RelayState* r = relay(p.at)) if (r->i.you.ok()) { v.push_back(r->i.you); break; }
        bool home = false; for (auto& p : c.paths) home |= p.at.isPrivate() || (!v.empty() && !p.relay && p.at.ip == v[0].ip);      // same house as the host? Others don't need to know our addresses in there
        if (home) for (auto& a : w_.locals()) if (a.isPrivate() && v.size() < 5) v.push_back(a);
        Writer w; w.u8(fHere).u8((uint8_t)v.size()); for (auto& a : v) w.addr(a); const int q = best(c); if (q >= 0) sealed(c, c.paths[(size_t)q], w.b);
    }
    const int b = best(c); if (b != c.cur) { if (c.cur >= 0) c.switches++; c.cur = b; }
    if (b < 0) return;
    const int rtt = std::max(20, c.paths[(size_t)b].rtt); const int64_t again = std::min(1000, rtt + rtt / 4 + 30);
    Writer w; if (c.ackDue && now_ - c.ackAt >= 10) { uint32_t m = 0; for (auto& [id, x] : c.early) { const int16_t d = (int16_t)(id - c.relIn); if (d >= 1 && d <= 32) m |= 1u << (d - 1); } w.u8(fAck).u16(c.relIn).u32(m); c.ackDue = false; }
    int k = 0;
    for (auto& q : c.out) {
        if (++k > 32) break;
        if (q.sent && now_ - q.sent < again) continue;
        if (w.b.size() + q.b.size() + 5 > kPlainMax) { sealed(c, c.paths[(size_t)b], w.b); w.b.clear(); }
        q.sent = now_; w.u8(fRel).u16(q.id).u16((uint16_t)q.b.size()).raw(q.b.data(), q.b.size());
    }
    if (!w.b.empty()) sealed(c, c.paths[(size_t)b], w.b);
    if (now_ - c.lossAt >= 2000) { const uint32_t want = (uint16_t)(c.dataTop - c.lossTop); if (c.lossAt && want > 5) c.loss = c.loss * 0.5f + 0.5f * std::max(0.f, 1.f - (float)c.lossGot / (float)want); c.lossAt = now_; c.lossTop = c.dataTop; c.lossGot = 0; }
}

void Node::leave(int peer, const std::string& why) {
    auto it = conns_.find(peer); if (it == conns_.end()) return; Conn& c = it->second;
    if (c.open) for (int k = 0; k < 3; k++) for (auto& p : c.paths) if (!p.dead && (p.valid || p.relay)) { Writer w; w.u8(fClose).str(why, 80); sealed(c, p, w.b); }
    if (!c.host) for (auto& p : c.paths) if (p.relay && !p.dead) if (RelayState* r = relay(p.at)) { Writer w = asked(kBye, *r); w.u8(0).u64(p.link); pad(w, 64); to(p.at, w); }
    conns_.erase(it);
}
void Node::finish(int peer) { auto it = conns_.find(peer); if (it == conns_.end()) return; it->second.closing = true; if (it->second.why.empty()) it->second.why = !it->second.joinWhy.empty() && !it->second.open ? it->second.joinWhy : "connection lost"; }

PeerStats Node::stats(int peer) const {
    PeerStats s; auto it = conns_.find(peer); if (it == conns_.end()) return s; const Conn& c = it->second; s.open = c.open; s.bytesIn = c.in; s.bytesOut = c.outB; s.loss = c.loss; s.switches = c.switches;
    if (c.cur >= 0 && c.cur < (int)c.paths.size()) { const Path& p = c.paths[(size_t)c.cur]; s.direct = !p.relay; s.via = p.at; s.rtt = p.rtt; } return s;
}

void Node::poll(int64_t now) {
    now_ = now; Addr from; Bytes b;
    for (int i = 0; i < 2048 && w_.recv(from, b); i++) on(from, b);
    // relays: quick until they answer, then a ping now and then
    const bool active = !browse_.empty() || ad_ || !conns_.empty();
    if (active) {
        for (auto& [a, r] : relays_) {
            if (r.i.up && now - r.answered > 12000) { r.i.up = false; r.hostOk = 0; }
            if (!r.kept && !r.answered && r.tries >= 4) continue;           // a hint that doesn't answer
            const int64_t every = !r.answered ? (r.tries < 5 ? 300 : r.tries < 12 ? 2000 : 15000) : r.i.up ? 3000 : 5000;
            if (!r.asked || now - r.asked >= every) hello(r);
        }
        if (now - shout_ >= 3000 || !shout_) { shout_ = now; shoutNonce_ = (uint64_t)randombytes_random() << 32 | randombytes_random(); Writer w = packet(kHello); w.u64(0).u64(shoutNonce_); pad(w, 96); to(Addr{0xFFFFFFFFu, kRelayPort}, w); }      // a relay in this house
        for (auto it = relays_.begin(); it != relays_.end();) {
            const RelayState& q = it->second; if (q.kept || q.i.up || now - std::max(q.answered, q.told) <= 10000) { ++it; continue; }
            if (deaf_.size() > 2000) deaf_.clear();
            if (!q.answered) { auto& f = deaf_[it->first.ip]; f.first = now + 600000; f.second++; }
            it = relays_.erase(it);
        }
    }
    if (active) {      // a relay knows of others: ask, now and then
        for (RelayState* r : near(4)) if (!r->told || now - r->told > 60000) { r->told = now; r->othersNonce = ((uint64_t)randombytes_random() << 32 | randombytes_random()) | 1; Writer w = asked(kOthers, *r); w.u64(r->othersNonce); pad(w, 200); to(r->i.at, w); }
    }
    if (!browse_.empty()) {
        for (RelayState* r : near(16)) if (!r->listed || now - r->listed >= (r->listOk && now - r->listOk < 5000 ? (rooms_.empty() ? 600 : 1500) : 350)) { r->listed = now; r->listNonce = ((uint64_t)randombytes_random() << 32 | randombytes_random()) | 1; r->page = 0; Writer w = asked(kList, *r); w.u64(r->listNonce).str(browse_, kGameMax).u8(0); pad(w, 1000); to(r->i.at, w); }
        for (auto it = rooms_.begin(); it != rooms_.end();) { auto& by = it->second.by; for (auto k = by.begin(); k != by.end();) k = now - k->second.second > 5000 ? by.erase(k) : std::next(k); it = by.empty() ? rooms_.erase(it) : std::next(it); }
    }
    if (ad_) {
        int k = 0;      // the three nearest that take us, so one going away doesn't end the room
        for (RelayState* r : near(16)) { if (k >= 3) break; if (!r->i.refused.empty() && now - r->hosted < 15000) continue; k++; if (!r->hosted || now - r->hosted >= (r->hostOk || !r->i.refused.empty() ? 2000 : 300)) sendAd(*r); }
    }
    for (auto& [p, c] : conns_) {
        if (c.closing) continue;
        tick(c);
        if (c.host && c.open && !c.spoke && now - c.born > kSpeakMs) { for (auto& q : c.paths) if (!q.dead && (q.valid || q.relay)) { Writer w; w.u8(fClose).str("said nothing", 80); sealed(c, q, w.b); } c.closing = true; c.why = "said nothing"; continue; }      // a place is for somebody who plays
        if (c.txSeq > 0xFFFFFF00u) { c.closing = true; c.why = "connection worn out"; continue; }      // a sequence number seals one packet only
        if (c.code.ok() && !c.open && now - c.born > 1500 && !up(c.code)) for (RelayState* r : near(8)) if (std::find(c.relays.begin(), c.relays.end(), r->i.at) == c.relays.end()) c.relays.push_back(r->i.at);      // the relay in the code is silent: others may know the room
        if (now - c.heard > (c.open ? kLostMs : c.host ? 3000 : 10000)) { c.closing = true; c.why = c.open ? "connection lost" : !c.joinWhy.empty() ? c.joinWhy : c.host ? "" : c.code.ok() && !up(c.code) ? (c.code.isPrivate() ? "this code only works on the host's own network" : "the relay in this code doesn't answer") : "no answer from the host"; }
    }
    std::vector<std::pair<int, std::string>> gone; for (auto& [p, c] : conns_) if (c.closing) gone.push_back({p, c.why});
    for (auto& [p, why] : gone) { const bool was = conns_[p].open || !conns_[p].host; conns_.erase(p); if (was && ev_.closed) ev_.closed(p, why.empty() ? "left" : why); }
}

}
