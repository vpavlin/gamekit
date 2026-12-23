#pragma once
// Tarmacaroni over a network: Host runs the Race and tells everyone, Player drives one car at once and shows
// the others a moment late. Both are plain gk::rt::Room parts; room() ties them together for the module.
//   host, practice: "bots" 0-7      frame: {"b": buttons, "rv": roster seen, "track": track seen}
#include "race.h"
#include "room.h"
#include <map>

namespace race {
using gk::rt::Bytes; using nlohmann::json;
constexpr uint8_t kPlayProto = 1;

class Host : public gk::rt::HostGame {
public:
    Host(uint32_t seed, int bots, gk::rt::RoomOptions::HostSend s) : r_(seed, bots), send_(std::move(s)) {}
    void message(int peer, const uint8_t* p, size_t n, bool reliable, int64_t now) override;
    void gone(int peer) override;
    void poll(int64_t now) override;
    int players() const override { return r_.people(); }
    std::string info() const override;
    void ping(int peer, int ms) override { auto i = seats_.find(peer); if (i != seats_.end()) r_.at(i->second).ping = std::max(0, ms); }
    Race& race() { return r_; }
private:
    void snapshot(int peer, int id, int64_t now); void roster(); void all(const Bytes& b) { for (auto& [p, id] : seats_) send_(p, b, true); }
    Race r_; gk::rt::RoomOptions::HostSend send_; std::map<int, int> seats_; gk::rt::Beat beat_; int64_t rosterAt_ = 0; int was_ = -1; std::map<int, int> said_; int64_t saidAt_ = 0;
};

class Player : public gk::rt::PlayerGame {
public:
    Player(std::string name, gk::rt::RoomOptions::PlayerSend s) : name_(std::move(name)), send_(std::move(s)) {}
    void hello() override;
    void message(const uint8_t* p, size_t n, bool reliable, int64_t now) override;
    void poll(int64_t now) override;
    bool in() const override { return me_ >= 0; }
    std::string refused() const override { return refused_; }
    void hands(const json& q) override { keys_ = (uint8_t)gk::rt::Room::num(q, "b", 0, 0, 15); }
    void letGo() override { keys_ = 0; }
    json frame(int64_t now, const json& q) override;
    void chat(const std::string& t) override;
    void pilot(int64_t now) override;
    json log() const override;
    float pulled() const { return slip_.worst(); }
private:
    struct Who { std::string name; bool bot = false; int points = 0, wins = 0, ping = 0; };
    struct Seen { uint32_t t; V2 p; float a; uint8_t lap, place; bool done, hot; };
    std::string name_, refused_; gk::rt::RoomOptions::PlayerSend send_; int me_ = -1; uint8_t keys_ = 0; std::map<int, Who> who_; int rv_ = 0;
    gk::rt::Timeline line_; gk::rt::Own<Car, Cmd> own_; gk::rt::Glide<V2> slip_; gk::rt::Beat beat_; std::map<int, gk::rt::Track<Seen>> seen_; int64_t stepAt_ = 0;
    int phase_ = 0, round_ = 0, lap_ = 1, place_ = 0; bool done_ = false; int64_t ends_ = 0; std::vector<std::pair<int64_t, json>> feed_; int feedN_ = 0;
};
gk::rt::RoomOptions room(const std::string& dir, gk::rt::Discovery::Call libp2p);
}
