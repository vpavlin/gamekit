#include "game.h"
#include <cstdlib>

using nlohmann::json; using namespace gk::rt;
namespace arena {
namespace { json no(const std::string& e) { return {{"ok", false}, {"error", e}}; } int num(const json& j, const char* k, int d, int lo, int hi) { return j.contains(k) && j[k].is_number() ? std::clamp((int)j[k].get<double>(), lo, hi) : d; } }

Game::Game(std::string dir, Discovery::Call p) : dir_(std::move(dir)), p2p_(std::move(p)) {
    OnlineOptions o; o.game = "ohmageddon"; o.dir = dir_; o.libp2p = p2p_; o.envPrefix = "OHMAGEDDON"; if (const char* s = std::getenv("OHMAGEDDON_SERVICE")) o.service = s;
    Node::Events e;
    e.opened = [this](int p) { if (p == 0 && state_ == "joining") { me_ = std::make_unique<ClientSide>(net_->name().empty() ? "Player" : net_->name(), [this](const Bytes& b, bool rel) { net_->node().send(0, b, rel); }); me_->hello(); } };
    e.closed = [this](int p, const std::string& why) { if (host_ && p != 0) host_->gone(p); else if (p == 0 && !host_) { me_.reset(); error_ = state_ == "playing" || state_ == "joining" ? why : ""; state_ = "menu"; } };
    e.message = [this](int p, const uint8_t* d, size_t n, bool rel) { if (host_) host_->message(p, d, n, rel, steadyNow()); else if (me_ && p == 0) me_->message(d, n, rel, steadyNow()); };
    net_ = std::make_unique<Online>(o, e); pilot_ = std::getenv("OHMAGEDDON_PILOT") != nullptr; if (const char* f = std::getenv("OHMAGEDDON_LOG")) log_ = f;
    if (const char* f = std::getenv("OHMAGEDDON_TAPE")) tape_ = f;
    if (const char* f = std::getenv("OHMAGEDDON_PATH")) net_->node().only(f);
    net_->node().browse("ohmageddon"); t_ = std::thread([this] { run(); });
}
Game::~Game() { stop_ = true; if (t_.joinable()) t_.join(); { std::lock_guard<std::mutex> l(m_); stopAll("the host left"); } net_.reset(); }

void Game::run() { while (!stop_) { net_->wait(3); std::lock_guard<std::mutex> l(m_); tick(steadyNow()); } }

void Game::tick(int64_t now) {
    net_->poll();
    // The core outlives its view: a closed tab says nothing. A view asks every two seconds, also behind another tab.
    if (state_ != "menu" && asked_ && now - asked_ > 20000) { stopAll("the host left"); error_.clear(); std::lock_guard<std::mutex> l(pm_); ptr_.release(); }
    if (host_) {
        for (int p : net_->node().peerIds()) { const PeerStats s = net_->node().stats(p); if (s.open) host_->ping(p, s.rtt); }
        host_->poll(now); if (host_) { const int n = host_->players(); const std::string i = info(); if ((n != ad_.players || i != ad_.info) && !practice_) { ad_.players = n; ad_.info = i; net_->node().host(ad_); } }
    }
    Input in = in_; if (now - framed_ > 400) in.buttons = 0;       // the view is hidden: hands off the keys
    if (me_ && pilot_ && me_->playing()) { if (now - pilotAt_ >= 16) { pilotAt_ = now; in_ = me_->pilot(now); } in = in_; }
    if (me_) { me_->poll(now, in); if (state_ == "joining" && me_->playing()) state_ = "playing"; if (!me_->refused().empty()) { const std::string w = me_->refused(); stopAll(""); error_ = w; } }
    if (!tape_.empty() && me_ && me_->playing() && (double)now >= tapeAt_) {      // every frame a view would get, for map/film.sh
        tapeAt_ = (tapeAt_ < (double)now - 100 ? (double)now : tapeAt_) + 1000.0 / 60; json j = me_->frame(now, tapeRv_); tapeRv_ = j["rv"]; j["auto"] = {in_.yaw, in_.pitch}; j["state"] = "playing"; j["mouse"] = nullptr; const PeerStats s = net_->node().stats(0); j["net"] = {{"path", host_ ? "host" : s.direct ? "direct" : "relay"}, {"rtt", s.rtt}, {"loss", std::lround(s.loss * 100)}};
        if (FILE* f = std::fopen(tape_.c_str(), "a")) { std::fprintf(f, "%s\n", j.dump().c_str()); std::fclose(f); }
    }
    if (!log_.empty() && now - logAt_ >= 1000) {      // a line a second, for tests
        PeerStats s; if (!host_) s = net_->node().stats(0); else for (int p : net_->node().peerIds()) if ((s = net_->node().stats(p)).open) break;      // as host: the guest who has been here longest
        json j = {{"t", now}, {"state", state_}, {"host", (bool)host_}, {"open", s.open}, {"direct", s.direct}, {"via", s.via.str()}, {"rtt", s.rtt}, {"loss", s.loss}, {"in", s.bytesIn}, {"out", s.bytesOut}, {"switches", s.switches}, {"fps", fps_}, {"scale", scale_}, {"frames", frames_}};
        if (me_) { j["pulled"] = me_->corrected(); j["interp"] = me_->interp(); j["score"] = me_->score(me_->me()); } if (host_) { json v = json::array(); for (int i : host_->match().order()) v.push_back({host_->match().at(i).name, host_->match().at(i).score}); j["board"] = v; }
        if (FILE* f = std::fopen(log_.c_str(), "a")) { std::fprintf(f, "%s\n", j.dump().c_str()); std::fclose(f); } logAt_ = now; frames_ = 0;
    }
}

void Game::stopAll(const std::string& why) {
    if (host_) { net_->node().unhost(why); host_.reset(); } else if (state_ != "menu") net_->node().leave(0);
    me_.reset(); state_ = "menu"; practice_ = false; in_ = Input();
}

std::string Game::info() const { const int b = host_->match().fighters() - host_->match().humans(); return "first to " + std::to_string(host_->match().rules().goal) + (b > 0 ? ", with " + std::to_string(b) + (b == 1 ? " bot" : " bots") : ""); }

void Game::startHost(const json& c, bool practice) {
    stopAll("the host started another match"); error_.clear(); practice_ = practice; const std::string name = net_->name().empty() ? "Player" : net_->name();
    Rules r; r.bots = num(c, "bots", practice ? 4 : 3, 0, kMaxPlayers); r.goal = num(c, "goal", 20, 1, 100); r.roundMs = num(c, "minutes", 5, 1, 60) * 60000;
    host_ = std::make_unique<HostSide>((uint32_t)std::rand() ^ (uint32_t)steadyNow(), r, [this](int p, const Bytes& b, bool rel) { if (p == 0) { if (me_) me_->message(b.data(), b.size(), rel, steadyNow()); } else net_->node().send(p, b, rel); });
    me_ = std::make_unique<ClientSide>(name, [this](const Bytes& b, bool rel) { if (host_) host_->message(0, b.data(), b.size(), rel, steadyNow()); }); me_->hello(); state_ = "playing";
    if (practice) return;
    ad_ = RoomAd(); ad_.game = "ohmageddon"; ad_.name = cleanText(c.contains("title") && c["title"].is_string() ? c["title"].get<std::string>() : "", kNameMax); if (ad_.name.empty()) ad_.name = cleanText(name + "'s match", kNameMax);
    ad_.info = info(); ad_.players = 1; ad_.max = kMaxPlayers; ad_.priv = c.contains("private") && c["private"].is_boolean() && c["private"].get<bool>(); net_->node().host(ad_);
}

std::string Game::lobby() {
    std::lock_guard<std::mutex> l(m_); asked_ = steadyNow(); json j = net_->lobby(); j["state"] = state_; j["error"] = error_;
    if (host_ && !practice_) j["match"] = {{"title", ad_.name}, {"private", ad_.priv}, {"players", ad_.players}, {"code", j["code"]}, {"homeCode", j["homeCode"]}, {"listed", j["listed"]}};
    return j.dump();
}

std::string Game::command(const std::string& s) {
    const json c = json::parse(s, nullptr, false); if (!c.is_object()) return no("not a command").dump();
    const std::string w = c.contains("do") && c["do"].is_string() ? c["do"].get<std::string>() : ""; std::lock_guard<std::mutex> l(m_); asked_ = steadyNow(); auto str = [&](const char* k) { return c.contains(k) && c[k].is_string() ? c[k].get<std::string>() : std::string(); };
    if (w == "host" || w == "practice") { startHost(c, w == "practice"); return json{{"ok", true}}.dump(); }
    if (w == "join") { const RoomInfo* r = net_->room(str("id")); if (!r) return no("that match is gone").dump(); const RoomInfo k = *r; stopAll(""); error_.clear(); state_ = "joining"; net_->node().join(k); return json{{"ok", true}}.dump(); }
    if (w == "code") { uint64_t id; Addr a; if (!Node::readCode(str("code"), id, a)) return no("that isn't a match code: check it for a typo").dump(); stopAll(""); error_.clear(); state_ = "joining"; net_->node().joinCode(str("code"), "ohmageddon"); return json{{"ok", true}}.dump(); }
    if (w == "leave") { stopAll("the host closed the match"); error_.clear(); return json{{"ok", true}}.dump(); }
    if (w == "chat") { if (me_) me_->chat(str("text")); return json{{"ok", true}}.dump(); }
    return net_->command(c).dump();
}

std::string Game::frame(const std::string& s) {
    const json q = json::parse(s, nullptr, false); json j; bool grab = false; int rv = -1; json mouse;
    if (q.is_object()) { grab = q.contains("grab") && q["grab"].is_boolean() && q["grab"].get<bool>(); rv = num(q, "rv", -1, -1, 1 << 30); }
    { std::lock_guard<std::mutex> l(pm_); if (grab) { float x, y; if (ptr_.hold(x, y)) mouse = {x, y}; } else ptr_.release(); }
    std::lock_guard<std::mutex> l(m_); const int64_t now = steadyNow(); framed_ = asked_ = now; frames_++;
    if (q.is_object()) { fps_ = num(q, "fps", 0, 0, 1000); scale_ = num(q, "scale", 0, 0, 100); }
    if (q.is_object() && !pilot_) { in_.buttons = (uint8_t)num(q, "b", 0, 0, 255); in_.weapon = (uint8_t)num(q, "w", 1, 0, 4); if (q.contains("y") && q["y"].is_number()) in_.yaw = q["y"].get<float>(); if (q.contains("p") && q["p"].is_number()) in_.pitch = q["p"].get<float>(); }
    if (me_ && me_->playing()) { j = me_->frame(now, rv); if (!host_) { const PeerStats t = net_->node().stats(0); j["net"] = {{"path", t.direct ? "direct" : "relay"}, {"rtt", t.rtt}, {"loss", std::lround(t.loss * 100)}}; } else j["net"] = {{"path", practice_ ? "practice" : "host"}, {"rtt", 0}, {"loss", 0}}; }
    if (pilot_ && me_) j["auto"] = {in_.yaw, in_.pitch};
    j["state"] = state_; j["mouse"] = mouse; if (!error_.empty()) j["error"] = error_; return j.dump();
}
}
