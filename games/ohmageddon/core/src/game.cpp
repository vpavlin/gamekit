#include "game.h"
#include <cstdlib>

using nlohmann::json; using namespace gk::rt;
namespace arena {
namespace {
class You : public PlayerGame {
public:
    You(const std::string& name, RoomOptions::PlayerSend s) : c_(name, std::move(s)) {}
    void hello() override { c_.hello(); }
    void message(const uint8_t* p, size_t n, bool rel, int64_t now) override { c_.message(p, n, rel, now); }
    void poll(int64_t now) override { c_.poll(now, in_); }
    bool in() const override { return c_.playing(); }
    std::string refused() const override { return c_.refused(); }
    void hands(const json& q) override { in_.buttons = (uint8_t)Room::num(q, "b", 0, 0, 255); in_.weapon = (uint8_t)Room::num(q, "w", 1, 0, 4); if (q.contains("y") && q["y"].is_number()) in_.yaw = q["y"].get<float>(); if (q.contains("p") && q["p"].is_number()) in_.pitch = q["p"].get<float>(); }
    void letGo() override { in_.buttons = 0; }
    json frame(int64_t now, const json& q) override { json j = c_.frame(now, Room::num(q, "rv", -1, -1, 1 << 30)); if (auto_) j["auto"] = {in_.yaw, in_.pitch}; return j; }
    void chat(const std::string& t) override { c_.chat(t); }
    void pilot(int64_t now) override { auto_ = true; in_ = c_.pilot(now); }
    json log() const override { return {{"pulled", c_.corrected()}, {"interp", c_.interp()}, {"score", c_.score(c_.me())}}; }
private:
    ClientSide c_; Input in_; bool auto_ = false;
};
}

RoomOptions room(const std::string& dir, Discovery::Call libp2p) {
    RoomOptions o; o.game = "ohmageddon"; o.envPrefix = "OHMAGEDDON"; o.dir = dir; o.libp2p = std::move(libp2p); o.max = kMaxPlayers;
    o.host = [](const json& c, bool practice, RoomOptions::HostSend s) {
        Rules r; r.bots = Room::num(c, "bots", practice ? 4 : 3, 0, kMaxPlayers); r.goal = Room::num(c, "goal", 20, 1, 100); r.roundMs = Room::num(c, "minutes", 5, 1, 60) * 60000;
        return std::make_unique<HostSide>((uint32_t)std::rand() ^ (uint32_t)steadyNow(), r, std::move(s));
    };
    o.play = [](const std::string& name, RoomOptions::PlayerSend s) { return std::make_unique<You>(name, std::move(s)); };
    return o;
}
}
