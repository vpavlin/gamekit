#include "discovery.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <fstream>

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
    // logos.dev and logos.test (networks_config.nim, kadBootstrapNodes, 2026-12-21)
    return {
        "/dns4/delivery-01.do-ams3.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAmKYzoQ6DTm4yaJVCCA9dYyjnXhG3Ze9h8fbGYiPZY9E3J",
        "/dns4/delivery-02.do-ams3.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAm58RfEGocJFHmcfvu92dc7dbYRCrrLHhX3k5PFyF5h7sR",
        "/dns4/delivery-01.gc-us-central1-a.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAmJYZBvD2xZHqMmDb5vV5c82Dyz9gSc5MrRFLnigvGfnjm",
        "/dns4/delivery-02.gc-us-central1-a.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAkwghod8vyCD7atQR8QWEweTVgtXAckr9tXYDq9zKA9zMJ",
        "/dns4/delivery-01.ac-cn-hongkong-c.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAm14nnpPRL8TEgJipCN9cm2oG7JAfvVj7cg1sYic76EEhV",
        "/dns4/delivery-02.ac-cn-hongkong-c.logos.dev.status.im/tcp/30304/p2p/16Uiu2HAky2TSoAdg1UUBj8yNduw5AjBUVpYoameUyP1B7hW2CjNR",
        "/dns4/node-01.do-ams3.logos.test.status.im/tcp/30304/p2p/16Uiu2HAmPRGrrnz7MuSedbQhyPcSq3WhcEU8UoEL4i3F2P1n2zah",
        "/dns4/node-02.do-ams3.logos.test.status.im/tcp/30304/p2p/16Uiu2HAkx5NJcdztNbY9PXzkebJczz5hPLMzKxwEPUFT6Qzzxsxt",
        "/dns4/node-01.gc-us-central1-a.logos.test.status.im/tcp/30304/p2p/16Uiu2HAmPWyVUVYcMQkfUfUvUf1p41k1juvennoTBdRbYnoRUuPS",
        "/dns4/node-02.gc-us-central1-a.logos.test.status.im/tcp/30304/p2p/16Uiu2HAmNc1nzAbk5kDRXXUMYNDsJmrHampys3c85VxeCCGn7wLL",
        "/dns4/node-01.ac-cn-hongkong-c.logos.test.status.im/tcp/30304/p2p/16Uiu2HAmUPTW6pFsYi77gtaVEcSgnt9YGbFnWveGVoek2F1dXRe1",
        "/dns4/node-02.ac-cn-hongkong-c.logos.test.status.im/tcp/30304/p2p/16Uiu2HAm7fSsQ1Vhp9zyoGgJtiU4HfD8ciLtKiUV7C8W6asHucwq",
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
Discovery::~Discovery() { stop_ = true; cv_.notify_all(); if (t_.joinable()) t_.join(); }
void Discovery::advertise(const Addr& at) { { std::lock_guard<std::mutex> l(m_); want_ = at; } cv_.notify_all(); }
DiscoveryStatus Discovery::status() const { std::lock_guard<std::mutex> l(m_); DiscoveryStatus s = st_; s.found = (int)seen_.size(); return s; }
std::vector<Addr> Discovery::relays() const {
    std::lock_guard<std::mutex> l(m_); std::vector<std::pair<int64_t, Addr>> v; for (auto& [a, t] : seen_) v.push_back({-t, a}); std::sort(v.begin(), v.end());
    std::vector<Addr> o; for (auto& x : v) if (o.size() < 32) o.push_back(x.second); return o;
}
void Discovery::load() {
    if (c_.cacheFile.empty()) return;
    std::ifstream f(c_.cacheFile); json j = json::parse(std::string(std::istreambuf_iterator<char>(f), {}), nullptr, false); if (!j.is_object()) return;
    const int64_t now = wallMs(); for (auto& [k, t] : j.items()) { Addr a; if (t.is_number_integer() && now - t.get<int64_t>() < kForgetMs && decode(k, a) && seen_.size() < 64) seen_[a] = t.get<int64_t>(); }
}
void Discovery::save() {
    if (c_.cacheFile.empty()) return;
    json j = json::object(); { std::lock_guard<std::mutex> l(m_); for (auto& [a, t] : seen_) j[encode(a)] = t; }
    const std::string t = c_.cacheFile + ".new"; { std::ofstream f(t); f << j.dump(); if (!f.flush()) return; } std::rename(t.c_str(), c_.cacheFile.c_str());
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

void Discovery::run() {
    auto nap = [this](int ms) { std::unique_lock<std::mutex> l(m_); cv_.wait_for(l, std::chrono::milliseconds(ms), [this] { return stop_ || !(want_ == have_); }); };
    int tries = 0; while (!stop_ && !bringUp()) { std::unique_lock<std::mutex> l(m_); cv_.wait_for(l, std::chrono::seconds(std::min(60, 3 << std::min(tries++, 4))), [this] { return (bool)stop_; }); }
    int64_t next = 0; int empty = 0;
    while (!stop_) {
        Addr want; { std::lock_guard<std::mutex> l(m_); want = want_; }
        if (!(want == have_)) {
            if (have_.ok()) call("discoStopAdvertising", {c_.service}, 15000);
            std::string why; const bool ok = want.ok() && !call("discoStartAdvertising", {c_.service, encode(want), ""}, 20000, &why).is_null();
            std::lock_guard<std::mutex> l(m_); st_.advertised = ok; if (want.ok() && !ok) st_.error = "advertise: " + why;
            have_ = want;
        }
        if (wallMs() >= next && !stop_) {
            std::string why; const json v = call("discoLookup", {c_.service, ""}, 25000, &why); int hits = 0;
            if (v.is_array()) for (const auto& rec : v) if (rec.is_object() && rec.contains("services") && rec["services"].is_array())
                for (const auto& s : rec["services"]) { Addr a; if (s.is_object() && s.value("id", std::string()) == c_.service && s.contains("data") && s["data"].is_string() && decode(b64d(s["data"].get<std::string>()), a)) { std::lock_guard<std::mutex> l(m_); if (seen_.size() < 64 || seen_.count(a)) { seen_[a] = wallMs(); hits++; } } }
            { std::lock_guard<std::mutex> l(m_); st_.lookups++; if (hits) { st_.hits++; st_.lastHitMs = wallMs(); } st_.error = v.is_null() ? "lookup: " + why : ""; for (auto i = seen_.begin(); i != seen_.end();) i = wallMs() - i->second > kForgetMs ? seen_.erase(i) : std::next(i); }
            if (hits) save();
            empty = hits ? 0 : empty + 1; next = wallMs() + (hits ? c_.everyMs * 3 : empty < 6 ? c_.everyMs / 4 : c_.everyMs);
        }
        nap(500);
    }
    if (have_.ok()) call("discoStopAdvertising", {c_.service}, 4000);
}

}
