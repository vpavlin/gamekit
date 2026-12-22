#include "discovery.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <random>

using nlohmann::json;
namespace gk::rt {

namespace {
int64_t wallMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }
constexpr int64_t kForgetMs = 3 * 24 * 3600 * 1000LL;
json unwrap(json r) { for (int i = 0; i < 3 && r.is_string(); i++) { json p = json::parse(r.get<std::string>(), nullptr, false); if (p.is_discarded()) break; r = p; } return r; }
std::string b64d(const std::string& s) {
    std::string o; uint32_t a = 0; int b = 0;
    for (char c : s) { const int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52 : c == '+' || c == '-' ? 62 : c == '/' || c == '_' ? 63 : -1; if (v < 0) break; a = a << 6 | (uint32_t)v; b += 6; if (b >= 8) { b -= 8; o += (char)(a >> b & 255); } }
    return o;
}
}

std::vector<std::string> Discovery::defaultBootstrap() {
    // logos.dev (networks_config.nim, kadBootstrapNodes, 2026-12-21). logos.test's didn't answer on
    // 2026-12-22, and every dead peer costs a lookup five seconds.
    return {
        "/dns4/delivery-01.do-ams3.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAmKYzoQ6DTm4yaJVCCA9dYyjnXhG3Ze9h8fbGYiPZY9E3J",
        "/dns4/delivery-02.do-ams3.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAm58RfEGocJFHmcfvu92dc7dbYRCrrLHhX3k5PFyF5h7sR",
        "/dns4/delivery-01.gc-us-central1-a.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAmJYZBvD2xZHqMmDb5vV5c82Dyz9gSc5MrRFLnigvGfnjm",
        "/dns4/delivery-02.gc-us-central1-a.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAkwghod8vyCD7atQR8QWEweTVgtXAckr9tXYDq9zKA9zMJ",
        "/dns4/delivery-01.ac-cn-hongkong-c.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAm14nnpPRL8TEgJipCN9cm2oG7JAfvVj7cg1sYic76EEhV",
        "/dns4/delivery-02.ac-cn-hongkong-c.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAky2TSoAdg1UUBj8yNduw5AjBUVpYoameUyP1B7hW2CjNR",
    };
}

// "gk1" + 12 hex digits: address and port. At most 33 bytes fit in an advert.
std::string Discovery::encode(const Addr& a) { char b[24]; std::snprintf(b, sizeof b, "gk1%08x%04x", a.ip, a.port); return b; }
bool Discovery::decode(const std::string& d, Addr& a) {
    if (d.size() < 15 || d.compare(0, 3, "gk1") != 0) return false;
    uint64_t v = 0; for (size_t i = 3; i < 15; i++) { const char c = d[i]; const int h = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; if (h < 0) return false; v = v << 4 | (uint64_t)h; }
    a.ip = (uint32_t)(v >> 16); a.port = (uint16_t)v; return a.ok() && a.ip >> 28 < 14;      // nothing multicast or broadcast
}

Discovery::Discovery(Call call, Config c) : call_(std::move(call)), c_(std::move(c)) { load(); st_.state = "starting"; t_ = std::thread([this] { run(); }); }
Discovery::~Discovery() { stop_ = true; cv_.notify_all(); if (t_.joinable()) t_.join(); for (auto& t : more_) t.join(); }
void Discovery::advertise(const Addr& at) { { std::lock_guard<std::mutex> l(m_); want_ = at; } cv_.notify_all(); }
DiscoveryStatus Discovery::status() const { std::lock_guard<std::mutex> l(m_); DiscoveryStatus s = st_; s.found = (int)seen_.size(); return s; }
std::vector<Addr> Discovery::relays() const {
    std::lock_guard<std::mutex> l(m_); std::vector<std::pair<int64_t, Addr>> v; static thread_local std::minstd_rand any{std::random_device{}()};
    for (auto& [a, t] : seen_) v.push_back({good_.count(a) ? -t : 1 + (int64_t)any(), a});
    std::sort(v.begin(), v.end());      // the unproven ones in turn: false adverts can't stand in front of a real one for long
    std::vector<Addr> o; for (auto& x : v) if (o.size() < 32) o.push_back(x.second); return o;
}
void Discovery::answered(const Addr& a) { std::lock_guard<std::mutex> l(m_); if (seen_.count(a) && good_.insert(a).second) dirty_ = true; }
// Anybody can advertise anything, so what hasn't answered yet gives way to what's new.
bool Discovery::take(const Addr& a, int64_t t) {
    if (!seen_.count(a)) {
        int same = 0; for (auto& [x, y] : seen_) same += x.ip == a.ip && !good_.count(x); if (same >= 4) return false;
        if (seen_.size() >= 64) { auto old = seen_.end(); for (auto i = seen_.begin(); i != seen_.end(); ++i) if (!good_.count(i->first) && (old == seen_.end() || i->second < old->second)) old = i; if (old == seen_.end()) return false; seen_.erase(old); }
    }
    seen_[a] = t; return true;
}
void Discovery::load() {
    if (c_.cacheFile.empty()) return;
    std::ifstream f(c_.cacheFile); json j = json::parse(std::string(std::istreambuf_iterator<char>(f), {}), nullptr, false); if (!j.is_object()) return;
    const int64_t now = wallMs(); for (auto& [k, t] : j.items()) { Addr a; if (t.is_number_integer() && now - t.get<int64_t>() < kForgetMs && decode(k, a) && take(a, t.get<int64_t>())) good_.insert(a); }
}
void Discovery::save() {
    if (c_.cacheFile.empty()) return;
    json j = json::object(); { std::lock_guard<std::mutex> l(m_); dirty_ = false; for (auto& [a, t] : seen_) if (good_.count(a)) j[encode(a)] = t; }
    static std::mutex one; std::lock_guard<std::mutex> only(one); const std::string t = c_.cacheFile + ".new"; { std::ofstream f(t); f << j.dump(); if (!f.flush()) return; } std::rename(t.c_str(), c_.cacheFile.c_str());
}

json Discovery::call(const char* m, const json& a, int ms, std::string* why) {
    json r = unwrap(call_(m, a, ms));
    if (r.is_object() && r.value("success", false)) return r.contains("value") && !r["value"].is_null() ? unwrap(r["value"]) : json(true);
    if (why) *why = !r.is_object() ? "libp2p_module doesn't answer" : r.contains("error") && r["error"].is_string() ? r["error"].get<std::string>() : "refused";
    return nullptr;
}

// The module has one node for everyone in this Basecamp. If somebody (Delivery, say) made it already we
// use theirs; otherwise we make one that can do discovery.
bool Discovery::bringUp() {
    json nodes = json::array();
    for (const auto& s : c_.bootstrap) { const size_t p = s.rfind("/p2p/"); if (p != std::string::npos) nodes.push_back({{"peerId", s.substr(p + 5)}, {"addrs", {s.substr(0, p)}}}); }
    const json cfg = {{"addrs", {c_.listen}}, {"transport", "tcp"}, {"mountKad", true}, {"mountServiceDiscovery", true}, {"mountGossipsub", false}, {"bootstrapNodes", nodes},
                      {"maxConnections", 200}, {"maxInConnections", 80}, {"maxOutConnections", 120}};
    std::string why; const json made = call("createNode", {cfg.dump()}, 20000, &why);
    if (made.is_null() && why.find("already created") == std::string::npos) { std::lock_guard<std::mutex> l(m_); st_.state = "error"; st_.error = why; return false; }
    // Starting twice breaks the node, so only the one who made it starts it. A timeout is fine: the
    // start goes on in the background.
    if (!made.is_null() && call("start", json::array(), 30000, &why).is_null() && why.find("timeout") == std::string::npos && why.find("timed out") == std::string::npos) { std::lock_guard<std::mutex> l(m_); st_.state = "error"; st_.error = why; return false; }
    call("discoRegisterInterest", {c_.service}, 15000);
    { std::lock_guard<std::mutex> l(m_); st_.state = "on"; st_.error.clear(); }
    return true;
}

int Discovery::look() {
    std::string why; const json v = call("discoLookup", {c_.service, ""}, 25000, &why); int hits = 0;
    if (v.is_array()) for (const auto& rec : v) if (rec.is_object() && rec.contains("services") && rec["services"].is_array())
        for (const auto& s : rec["services"]) { Addr a; if (s.is_object() && s.value("id", std::string()) == c_.service && s.contains("data") && s["data"].is_string() && decode(b64d(s["data"].get<std::string>()), a)) { std::lock_guard<std::mutex> l(m_); if (take(a, wallMs())) hits++; } }
    { std::lock_guard<std::mutex> l(m_); st_.lookups++; if (hits) { st_.hits++; st_.lastHitMs = wallMs(); } st_.error = v.is_null() ? "lookup: " + why : ""; for (auto i = seen_.begin(); i != seen_.end();) { if (wallMs() - i->second > kForgetMs) { good_.erase(i->first); i = seen_.erase(i); } else ++i; } if (hits) hits_++; }
    return hits;
}

void Discovery::run() {
    auto nap = [this](int ms) { std::unique_lock<std::mutex> l(m_); cv_.wait_for(l, std::chrono::milliseconds(ms), [this] { return stop_ || !(want_ == have_); }); };
    int tries = 0; while (!stop_ && !bringUp()) { std::unique_lock<std::mutex> l(m_); cv_.wait_for(l, std::chrono::seconds(std::min(60, 3 << std::min(tries++, 4))), [this] { return (bool)stop_; }); }
    int64_t next = 0; int empty = 0;
    // Each lookup asks a few peers at random along the way, so several at once find a rare service sooner.
    for (int i = 1; i < c_.atOnce; i++) more_.emplace_back([this, i] { std::unique_lock<std::mutex> l(m_); cv_.wait_for(l, std::chrono::seconds(6 * i), [this] { return (bool)stop_; }); while (!stop_ && !hits_ && st_.lookups < 40) { l.unlock(); look(); l.lock(); cv_.wait_for(l, std::chrono::seconds(1), [this] { return (bool)stop_; }); } });
    while (!stop_) {
        Addr want; { std::lock_guard<std::mutex> l(m_); want = want_; }
        if (!(want == have_)) {
            if (have_.ok()) call("discoStopAdvertising", {c_.service}, 15000);
            std::string why; const bool ok = want.ok() && !call("discoStartAdvertising", {c_.service, encode(want), ""}, 20000, &why).is_null();
            std::lock_guard<std::mutex> l(m_); st_.advertised = ok; if (want.ok() && !ok) st_.error = "advertise: " + why;
            have_ = want;
        }
        if (wallMs() >= next && !stop_) {
            const int hits = look();
            empty = hits ? 0 : empty + 1; next = wallMs() + (hits ? c_.everyMs * 6 : empty < c_.hurry ? 1000 : c_.everyMs);
        }
        bool d; { std::lock_guard<std::mutex> l(m_); d = dirty_; } if (d) save();
        nap(500);
    }
    if (have_.ok()) call("discoStopAdvertising", {c_.service}, 4000);
}

}
