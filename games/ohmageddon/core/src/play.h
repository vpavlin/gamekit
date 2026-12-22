#pragma once
// Ohmageddon over a network (gk::rt). HostSide runs the Match and tells everyone; ClientSide shows one
// player their game: their own steps at once, everybody else a moment late and smooth. The host's own
// player is a ClientSide too, fed without a network. Time comes in; nothing here blocks.
#include "arena.h"
#include "room.h"
#include <functional>
#include <map>
#include <nlohmann/json.hpp>

namespace arena {
using gk::rt::Bytes;
constexpr uint8_t kPlayProto = 1;

class HostSide : public gk::rt::HostGame {
public:
    using Send = std::function<void(int peer, const Bytes&, bool reliable)>;     // peer 0: this machine's own player
    HostSide(uint32_t seed, Rules r, Send s) : m_(seed, r), send_(std::move(s)) {}
    void message(int peer, const uint8_t* p, size_t n, bool reliable, int64_t now) override;
    void gone(int peer) override;
    void ping(int peer, int ms) override;
    void poll(int64_t now) override;
    std::string info() const override;
    nlohmann::json log() const override;
    Match& match() { return m_; }
    int players() const override { return m_.humans(); }
private:
    struct Seat { int id = -1; uint16_t evFrom = 0; uint8_t spawns = 0; bool wasAlive = false; int64_t talked = 0; int said = 0; };
    void snapshot(int peer, Seat& s, int64_t now); void roster(); void all(const Bytes& b) { for (auto& [p, s] : seats_) send_(p, b, true); }
    Match m_; Send send_; std::map<int, Seat> seats_; gk::rt::Beat beat_; int64_t rosterAt_ = 0; bool rosterDue_ = true; bool wasPause_ = false; int fighters_ = 0;
};

struct Input { uint8_t buttons = 0, weapon = 1; float yaw = 0, pitch = 0; };

class ClientSide {
public:
    using Send = std::function<void(const Bytes&, bool reliable)>;
    ClientSide(std::string name, Send s) : name_(std::move(name)), send_(std::move(s)) {}
    void hello();
    void message(const uint8_t* p, size_t n, bool reliable, int64_t now);
    void poll(int64_t now, const Input& in);
    void chat(const std::string& t);
    // The picture and the numbers, for the view (ui/qml/View3D.qml has the layout). rv: the roster the view has.
    nlohmann::json frame(int64_t now, int rv);
    bool playing() const { return me_ >= 0; }
    const std::string& refused() const { return refused_; }
    int me() const { return me_; }
    Input pilot(int64_t now);            // plays by itself: for tests and recordings (OHMAGEDDON_PILOT=1)
    // for tests
    const Body& body() const { return own_.body; }
    float corrected() const { return slip_.worst(); }
    int interp() const { return (int)line_.behind(); }
    int hp() const { return hp_; }
    bool alive() const { return alive_; }
    int score(int id) const { auto i = who_.find(id); return i == who_.end() ? 0 : i->second.score; }
private:
    struct Who { std::string name; uint8_t color = 0; bool bot = false; int score = 0, deaths = 0, ping = 0; };
    struct Seen { uint32_t t; bool alive, ground, safe; uint8_t weapon; V3 p; float yaw, pitch; };
    struct Fx { uint8_t kind; int64_t t; V3 p, q; int color; };
    void snapshot(gk::rt::Reader& r, int64_t now); void event(uint8_t kind, int a, int b, int n, V3 p, V3 q, int64_t now);
    void fireLocal(const Cmd& c, int64_t now); bool pose(int id, double t, Seen& out) const; V3 eye(int64_t now) const;
    std::string name_; Send send_; std::string refused_; int me_ = -1; int goal_ = 20; std::string title_;
    std::map<int, Who> who_; int rv_ = 0;
    std::map<int, gk::rt::Track<Seen>> seen_; gk::rt::Timeline line_;
    gk::rt::Own<Body, Cmd> own_; gk::rt::Glide<V3> slip_; gk::rt::Beat beat_; int64_t tickAt_ = 0;
    bool alive_ = false, pause_ = false; int hp_ = 100, shield_ = 0, rails_ = 0, emps_ = 0, round_ = 0; uint8_t weapon_ = 1, owned_ = kAlways; int64_t backAt_ = 0, endsAt_ = 0; uint32_t items_ = 0; float lookYaw_ = 0; int lookN_ = -1; uint8_t spawnN_ = 255;
    struct Ghost { uint16_t id; uint8_t kind; int owner; V3 p, v; uint32_t t; int64_t last; }; std::vector<Ghost> shots_; std::vector<Shot> mine_; int64_t ready_ = 0; float recoil_ = 0; int64_t flash_ = 0;
    std::vector<Fx> fx_; uint16_t evSeen_ = 0; bool evAny_ = false; std::deque<uint16_t> evs_; int64_t myBlast_ = 0; V3 myBlastAt_;
    int hits_ = 0, hitDmg_ = 0, kills_ = 0; int64_t hurtAt_ = 0; float hurtYaw_ = 0; int hurtN_ = 0; std::deque<std::pair<int64_t, nlohmann::json>> feed_; int feedN_ = 0; std::string killer_; float stride_[kMaxPlayers] = {0}; V3 strideP_[kMaxPlayers]; float bob_ = 0; int pick_ = 0; int pickKind_ = 0;
    std::vector<int> way_; int64_t stuckAt_ = 0, strafeAt_ = 0; V3 stuckP_; int strafe_ = 0; float pYaw_ = 0, pPitch_ = 0; uint32_t prnd_ = 77;
};
}
