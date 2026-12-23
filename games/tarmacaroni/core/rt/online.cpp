#include "online.h"
#include <sodium.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>

using nlohmann::json;
namespace gk::rt {

namespace {
std::string hex(const uint8_t* p, size_t n) { std::string s(n * 2 + 1, 0); sodium_bin2hex(s.data(), s.size(), p, n); s.pop_back(); return s; }
std::string envOf(const std::string& p, const char* k) { const char* e = std::getenv((p + "_" + k).c_str()); return e ? e : ""; }
}

Online::Online(OnlineOptions o, Node::Events ev) : o_(std::move(o)), s_(json::object()) {
    (void)!sodium_init();
    if (!o_.dir.empty()) { std::error_code e; std::filesystem::create_directories(o_.dir, e); std::ifstream f(o_.dir + "/online.json"); json j = json::parse(std::string(std::istreambuf_iterator<char>(f), {}), nullptr, false); if (j.is_object()) s_ = j; }
    uint8_t seed[32]; const std::string h = s_.contains("seed") && s_["seed"].is_string() ? s_["seed"].get<std::string>() : "";
    if (h.size() != 64 || sodium_hex2bin(seed, 32, h.c_str(), 64, nullptr, nullptr, nullptr) != 0) { randombytes_buf(seed, 32); s_["seed"] = hex(seed, 32); save(); }
    std::string why; wire_ = udpWire(0, why); if (!wire_) throw std::runtime_error(why);
    node_ = std::make_unique<Node>(*wire_, seed, std::move(ev)); sodium_memzero(seed, 32);
    std::string r = envOf(o_.envPrefix, "RELAYS");
    for (size_t i = 0; i < r.size();) { size_t j = r.find(',', i); if (j == std::string::npos) j = r.size(); Addr a; if (Addr::parse(r.substr(i, j - i), a, kRelayPort)) node_->addRelay(a); i = j + 1; }
    if (s_.contains("relays") && s_["relays"].is_array()) for (const auto& x : s_["relays"]) { Addr a; if (x.is_string() && Addr::parse(x.get<std::string>(), a, kRelayPort)) node_->addRelay(a); }
    if (o_.libp2p && envOf(o_.envPrefix, "NO_DISCOVERY").empty()) { Discovery::Config c; c.service = o_.service; if (!o_.dir.empty()) c.cacheFile = o_.dir + "/relays.json"; const std::string b = envOf(o_.envPrefix, "BOOTSTRAP"); if (!b.empty()) c.bootstrap = {b}; disc_ = std::make_unique<Discovery>(o_.libp2p, c); }
    if (s_.contains("relay") && s_["relay"].is_object() && s_["relay"].value("on", false)) startRelay();
}
Online::~Online() { if (node_) node_->unhost(); disc_.reset(); relay_.stop(); }

void Online::save() {
    if (o_.dir.empty()) return;
    const std::string t = o_.dir + "/online.json.new"; { std::ofstream f(t); f << s_.dump(1); if (!f.flush()) return; } std::error_code e; std::filesystem::permissions(t, std::filesystem::perms::owner_read | std::filesystem::perms::owner_write, e); std::filesystem::rename(t, o_.dir + "/online.json", e);
}

void Online::startRelay() {
    const json& r = s_["relay"]; RelayConfig c; c.name = cleanText(r.value("title", std::string()), kNameMax); if (c.name.empty()) c.name = name().empty() ? "a player's relay" : cleanText(name() + "'s relay", kNameMax);
    c.open = r.value("open", true); c.maxRooms = 30; c.maxLinks = 64; c.linksPerIp = 12; c.linksPerRoom = 24; c.totalBytesPerSec = (int64_t)std::clamp(r.value("mbit", 20), 1, 1000) * 125000;
    if (r.contains("hosts") && r["hosts"].is_array()) for (const auto& h : r["hosts"]) if (h.is_string()) c.hosts.insert(h.get<std::string>());
    const int port = std::clamp(r.value("port", (int)kRelayPort), 1024, 65535); relayWhy_.clear(); probe_ = 0; probeAt_ = probeOk_ = probeFrom_ = 0; told_ = {};
    if (relay_.running() && relay_.port() == port) { relay_.configure(c); reach_ = "checking"; return; }
    if (!relay_.start((uint16_t)port, c, relayWhy_)) { reach_ = "error"; return; }
    reach_ = "checking";
}

// Is our relay any use to others? Other relays knock on it from outside; only then is it advertised.
void Online::tickRelay(int64_t now) {
    if (!relay_.running()) { if (told_.ok() && disc_) disc_->advertise({}); told_ = {}; return; }
    Addr at; const std::string pub = s_["relay"].value("public", std::string());
    if (!probeFrom_) probeFrom_ = now;
    if (!pub.empty() && Addr::parse(pub, at, relay_.port())) { if (reach_ != "public") reach_ = "public"; }
    else {
        if (probe_ && relay_.probed() == probe_) { probeOk_ = now; probe_ = 0; }
        const bool ok = probeOk_ && now - probeOk_ < 150000;
        if (now - probeAt_ > (ok ? 60000 : 5000)) { probeAt_ = now; probe_ = (uint64_t)randombytes_random() << 32 | randombytes_random(); if (!node_->check(relay_.port(), probe_)) { probe_ = 0; if (!ok) reach_ = now - probeFrom_ > 20000 ? "unknown" : "checking"; } else if (!ok && now - probeFrom_ > 12000) reach_ = "closed"; }
        if (ok) { reach_ = "public"; at = node_->outside(); at.port = relay_.port(); } else if (told_.ok()) reach_ = "closed";
        if (!ok) at = {};
    }
    if (at != told_) { told_ = at; if (disc_) disc_->advertise(at); }
}

void Online::poll() {
    const int64_t now = steadyNow(); node_->poll(now);
    if (now - took_ > 1000) { took_ = now; if (disc_) for (auto& r : node_->relays()) if (r.up) disc_->answered(r.at);
        if (disc_) for (auto& a : disc_->relays()) if (!(told_.ok() && a == told_)) node_->hintRelay(a); if (relay_.running()) { const Addr own{0x7F000001u, relay_.port()}; node_->addRelay(own); node_->ownRelay(own, told_); relay_.others(node_->publicRelays()); relay_.self(told_); } tickRelay(now); }
}

const RoomInfo* Online::room(const std::string& id) { if (rooms_.empty()) rooms_ = node_->rooms(); for (auto& r : rooms_) if (r.idText() == id) return &r; rooms_ = node_->rooms(); for (auto& r : rooms_) if (r.idText() == id) return &r; return nullptr; }

json Online::lobby() const {
    json j = {{"name", name()}, {"code", node_->code()}, {"homeCode", Node::homeCode(node_->code())}, {"listed", node_->listedOn()}, {"view", s_.contains("view") ? s_["view"] : json::object()}}; rooms_ = node_->rooms();
    json v = json::array(); for (auto& r : rooms_) v.push_back({{"id", r.idText()}, {"name", r.name}, {"info", r.info}, {"players", r.players}, {"max", r.max}, {"open", r.open}, {"ping", r.ping}}); j["rooms"] = v;
    json l = json::array(); int up = 0; for (auto& r : node_->relays()) { const bool mine = relay_.running() && r.at.ip == 0x7F000001u; up += r.up; l.push_back({{"at", r.at.str()}, {"name", r.name}, {"up", r.up}, {"rtt", r.rtt}, {"rooms", r.rooms}, {"links", r.links}, {"lan", r.lan}, {"mine", mine}, {"allowlist", r.allowlist}, {"refused", r.refused}}); } j["relays"] = l; j["relaysUp"] = up;
    if (disc_) { const DiscoveryStatus d = disc_->status(); j["discovery"] = {{"state", d.state}, {"found", d.found}, {"advertised", d.advertised}, {"lookups", d.lookups}, {"hits", d.hits}, {"error", d.error}}; } else j["discovery"] = {{"state", "off"}};
    json r = s_.contains("relay") && s_["relay"].is_object() ? s_["relay"] : json::object(); const RelayStats t = relay_.stats();
    j["relay"] = {{"on", r.value("on", false)}, {"running", relay_.running()}, {"port", r.value("port", (int)kRelayPort)}, {"title", r.value("title", std::string())}, {"open", r.value("open", true)}, {"public", r.value("public", std::string())}, {"mbit", r.value("mbit", 20)},
                  {"reach", relay_.running() ? reach_ : r.value("on", false) ? "error" : "off"}, {"error", relayWhy_}, {"address", told_.ok() ? told_.str() : ""}, {"rooms", t.rooms}, {"links", t.links}, {"bytes", t.bytes}};
    return j;
}

json Online::command(const json& c) {
    const std::string w = c.value("do", std::string()); auto no = [](const std::string& e) { return json{{"ok", false}, {"error", e}}; };
    if (w == "name") { s_["name"] = cleanText(c.value("name", std::string()), 20); save(); return {{"ok", true}, {"name", name()}}; }
    if (w == "view") { if (!c.contains("v") || !c["v"].is_object() || c["v"].dump().size() > 4000) return no("not settings"); s_["view"] = c["v"]; save(); return {{"ok", true}}; }
    if (w == "relay") {
        json& r = s_["relay"]; if (!r.is_object()) r = json::object();
        for (const char* k : {"on", "open"}) if (c.contains(k) && c[k].is_boolean()) r[k] = c[k];
        if (c.contains("port") && c["port"].is_number_integer()) { const int p = c["port"].get<int>(); if (p < 1024 || p > 65535) return no("the port must be 1024 to 65535"); r["port"] = p; }
        if (c.contains("mbit") && c["mbit"].is_number_integer()) r["mbit"] = std::clamp(c["mbit"].get<int>(), 1, 1000);
        if (c.contains("title") && c["title"].is_string()) r["title"] = cleanText(c["title"].get<std::string>(), kNameMax);
        if (c.contains("public") && c["public"].is_string()) { const std::string p = c["public"].get<std::string>(); Addr a; if (!p.empty() && (!Addr::parse(p, a, kRelayPort) || a.isPrivate())) return no("that isn't a public address"); r["public"] = p; }
        if (c.contains("hosts") && c["hosts"].is_array()) { json h = json::array(); for (const auto& x : c["hosts"]) if (x.is_string() && x.get<std::string>().size() == 64) h.push_back(x); r["hosts"] = h; }
        save(); if (r.value("on", false)) startRelay(); else { node_->ownRelay({}, {}); relay_.stop(); reach_ = "off"; relayWhy_.clear(); node_->removeRelay(Addr{0x7F000001u, (uint16_t)r.value("port", (int)kRelayPort)}); }
        return relayWhy_.empty() ? json{{"ok", true}} : no(relayWhy_);
    }
    if (w == "addRelay" || w == "removeRelay") {
        Addr a; if (!Addr::parse(c.value("at", std::string()), a, kRelayPort)) return no("no such address");
        json l = json::array(); if (s_.contains("relays") && s_["relays"].is_array()) for (const auto& x : s_["relays"]) if (x != a.str()) l.push_back(x);
        if (w == "addRelay") { l.push_back(a.str()); node_->addRelay(a); } else node_->removeRelay(a); s_["relays"] = l; save(); return {{"ok", true}};
    }
    return no("unknown: " + w);
}

}
