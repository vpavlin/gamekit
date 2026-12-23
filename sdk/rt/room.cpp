#include "room.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>

using nlohmann::json;
namespace gk::rt {

namespace {
json no(const std::string& e) { return {{"ok", false}, {"error", e}}; }
std::string text(const json& j, const char* k) { return j.contains(k) && j[k].is_string() ? j[k].get<std::string>() : std::string(); }
const char* envOf(const std::string& p, const char* k) { return std::getenv((p + "_" + k).c_str()); }
}

int Room::num(const json& j, const char* k, int d, int lo, int hi) { if (!j.is_object() || !j.contains(k) || !j[k].is_number()) return d; const double v = j[k].get<double>(); return std::isfinite(v) ? (int)std::clamp(v, (double)lo, (double)hi) : d; }

Room::Room(RoomOptions o) : o_(std::move(o)) {
    OnlineOptions n; n.game = o_.game; n.dir = o_.dir; n.libp2p = o_.libp2p; n.envPrefix = o_.envPrefix; if (const char* s = envOf(o_.envPrefix, "SERVICE")) n.service = s;
    Node::Events e;
    e.opened = [this](int p) { if (p == 0 && state_ == "joining") { me_ = o_.play(me(), [this](const Bytes& b, bool rel) { net_->node().send(0, b, rel); }); me_->hello(); } };
    e.closed = [this](int p, const std::string& why) { if (host_ && p != 0) host_->gone(p); else if (p == 0 && !host_) { me_.reset(); error_ = state_ == "menu" ? "" : why; state_ = "menu"; } };
    e.message = [this](int p, const uint8_t* d, size_t k, bool rel) { if (host_) host_->message(p, d, k, rel, steadyNow()); else if (me_ && p == 0) me_->message(d, k, rel, steadyNow()); };
    net_ = std::make_unique<Online>(n, e); pilot_ = envOf(o_.envPrefix, "PILOT");
    if (const char* f = envOf(o_.envPrefix, "LOG")) log_ = f;
    if (const char* f = envOf(o_.envPrefix, "TAPE")) tape_ = f;
    if (const char* f = envOf(o_.envPrefix, "PATH")) net_->node().only(f);
    net_->node().browse(o_.game); t_ = std::thread([this] { run(); });
}
Room::~Room() { stop_ = true; if (t_.joinable()) t_.join(); { std::lock_guard<std::mutex> l(m_); stop("the host left"); } net_.reset(); }

std::string Room::me() const { return net_->name().empty() ? "Player" : net_->name(); }
void Room::run() { while (!stop_) { net_->wait(3); std::lock_guard<std::mutex> l(m_); tick(steadyNow()); } }
void Room::line(const std::string& file, const json& j) const { if (FILE* f = std::fopen(file.c_str(), "a")) { std::fprintf(f, "%s\n", j.dump().c_str()); std::fclose(f); } }

void Room::tick(int64_t now) {
    net_->poll();
    // The core outlives its view: a closed tab says nothing.
    if (state_ != "menu" && asked_ && now - asked_ > 20000) { stop("the host left"); error_.clear(); std::lock_guard<std::mutex> l(pm_); mouse_.release(); }
    if (host_) {
        for (int p : net_->node().peerIds()) { const PeerStats s = net_->node().stats(p); if (s.open) host_->ping(p, s.rtt); }
        host_->poll(now); const int n = host_->players(); const std::string i = host_->info();
        if ((n != ad_.players || i != ad_.info) && !practice_) { ad_.players = n; ad_.info = i; net_->node().host(ad_); }
    }
    if (me_) {
        if (pilot_ && me_->in()) { if (now - pilotAt_ >= 16) { pilotAt_ = now; me_->pilot(now); } } else if (now - framed_ > 400) me_->letGo();
        me_->poll(now); if (state_ == "joining" && me_->in()) state_ = "playing"; if (const std::string w = me_->refused(); !w.empty()) { stop(""); error_ = w; }
    }
    if (!tape_.empty() && me_ && me_->in() && (double)now >= tapeAt_) {      // every frame a view would get, to make a film from
        tapeAt_ = (tapeAt_ < (double)now - 100 ? (double)now : tapeAt_) + 1000.0 / 60; json j = me_->frame(now, lastQ_); if (j.contains("rv")) lastQ_ = {{"rv", j["rv"]}}; j["state"] = "playing"; j["mouse"] = nullptr; const PeerStats s = net_->node().stats(0); j["net"] = {{"path", host_ ? "host" : s.direct ? "direct" : "relay"}, {"rtt", s.rtt}, {"loss", std::lround(s.loss * 100)}}; line(tape_, j);
    }
    if (!log_.empty() && now - logAt_ >= 1000) {      // a line a second, for tests
        PeerStats s; if (!host_) s = net_->node().stats(0); else for (int p : net_->node().peerIds()) if ((s = net_->node().stats(p)).open) break;      // as host: the guest who has been here longest
        json j = {{"t", now}, {"state", state_}, {"host", (bool)host_}, {"open", s.open}, {"direct", s.direct}, {"via", s.via.str()}, {"rtt", s.rtt}, {"loss", s.loss}, {"in", s.bytesIn}, {"out", s.bytesOut}, {"switches", s.switches}, {"fps", fps_}, {"scale", scale_}, {"frames", frames_}};
        if (me_) j.update(me_->log()); if (host_) j.update(host_->log()); line(log_, j); logAt_ = now; frames_ = 0;
    }
}

void Room::stop(const std::string& why) {
    if (host_) { net_->node().unhost(why); host_.reset(); } else if (state_ != "menu") net_->node().leave(0);
    me_.reset(); state_ = "menu"; practice_ = false;
}

void Room::start(const json& c, bool practice) {
    stop("the host started another " + o_.word); error_.clear(); practice_ = practice;
    host_ = o_.host(c, practice, [this](int p, const Bytes& b, bool rel) { if (p == 0) { if (me_) me_->message(b.data(), b.size(), rel, steadyNow()); } else net_->node().send(p, b, rel); });
    me_ = o_.play(me(), [this](const Bytes& b, bool rel) { if (host_) host_->message(0, b.data(), b.size(), rel, steadyNow()); }); state_ = "playing"; me_->hello();
    if (practice) return;
    ad_ = RoomAd(); ad_.game = o_.game; ad_.name = cleanText(text(c, "title"), kNameMax); if (ad_.name.empty()) ad_.name = cleanText(me() + "'s " + o_.word, kNameMax);
    ad_.info = host_->info(); ad_.players = 1; ad_.max = o_.max; ad_.priv = c.contains("private") && c["private"].is_boolean() && c["private"].get<bool>(); net_->node().host(ad_);
}

std::string Room::lobby() {
    std::lock_guard<std::mutex> l(m_); asked_ = steadyNow(); json j = net_->lobby(); j["state"] = state_; j["error"] = error_;
    if (host_ && !practice_) j["match"] = {{"title", ad_.name}, {"private", ad_.priv}, {"players", ad_.players}, {"code", j["code"]}, {"homeCode", j["homeCode"]}, {"listed", j["listed"]}};
    return j.dump();
}

std::string Room::command(const std::string& s) {
    const json c = json::parse(s, nullptr, false); if (!c.is_object()) return no("not a command").dump();
    const std::string w = text(c, "do"); const std::string ok = json{{"ok", true}}.dump(); std::lock_guard<std::mutex> l(m_); asked_ = steadyNow();
    if (w == "host" || w == "practice") { start(c, w == "practice"); return ok; }
    if (w == "join") { const RoomInfo* r = net_->room(text(c, "id")); if (!r) return no("that " + o_.word + " is gone").dump(); const RoomInfo k = *r; stop(""); error_.clear(); state_ = "joining"; net_->node().join(k); return ok; }
    if (w == "code") { uint64_t id; Addr a; if (!Node::readCode(text(c, "code"), id, a)) return no("that isn't a " + o_.word + " code: check it for a typo").dump(); stop(""); error_.clear(); state_ = "joining"; net_->node().joinCode(text(c, "code"), o_.game); return ok; }
    if (w == "leave") { stop("the host closed the " + o_.word); error_.clear(); return ok; }
    if (w == "chat") { if (me_) me_->chat(text(c, "text")); return ok; }
    return net_->command(c).dump();
}

std::string Room::frame(const std::string& s) {
    const json q = json::parse(s, nullptr, false); json j, mouse; const bool grab = q.is_object() && q.contains("grab") && q["grab"].is_boolean() && q["grab"].get<bool>();
    { std::lock_guard<std::mutex> l(pm_); if (grab) { float x, y; if (mouse_.hold(x, y)) mouse = {x, y}; } else mouse_.release(); }
    std::lock_guard<std::mutex> l(m_); const int64_t now = steadyNow(); framed_ = asked_ = now; frames_++; fps_ = num(q, "fps", 0, 0, 1000); scale_ = num(q, "scale", 0, 0, 100);
    if (me_ && q.is_object() && !pilot_) me_->hands(q);
    if (me_ && me_->in()) {
        j = me_->frame(now, q.is_object() ? q : json::object()); const PeerStats t = host_ ? PeerStats() : net_->node().stats(0);
        j["net"] = {{"path", practice_ ? "practice" : host_ ? "host" : t.direct ? "direct" : "relay"}, {"rtt", host_ ? 0 : t.rtt}, {"loss", std::lround(t.loss * 100)}};
    }
    j["state"] = state_; j["mouse"] = mouse; if (!error_.empty()) j["error"] = error_; return j.dump();
}
}
