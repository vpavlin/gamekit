#pragma once
// Ohmageddon's rules: moving, shooting, items, bots and rounds. The host runs a Match; every player runs
// move() on their own body too, so your own steps are instant and the host only confirms them.
// No clocks, no threads, no network here: time comes in.
#include "arena_map.h"
#include <cmath>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace arena {

struct V3 {
    float x = 0, y = 0, z = 0;
    V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
    float dot(V3 o) const { return x * o.x + y * o.y + z * o.z; }
    float len() const { return std::sqrt(dot(*this)); }
    V3 unit() const { const float l = len(); return l > 1e-6f ? *this * (1 / l) : V3{0, 0, 1}; }
};
// yaw 0 looks along +z and turns towards +x; pitch up is positive.
inline V3 facing(float yaw, float pitch) { return {std::sin(yaw) * std::cos(pitch), std::sin(pitch), std::cos(yaw) * std::cos(pitch)}; }

constexpr int kMaxPlayers = 8;
constexpr uint8_t kAlways = 1 << 1 | 1 << 4;      // the blaster and the taser are always with you
constexpr int kTickHz = 60;
constexpr float kDt = 1.f / kTickHz;
constexpr float kRadius = 0.38f, kHeight = 1.8f, kEye = 1.62f, kStep = 0.52f;
constexpr float kRun = 8.6f, kJump = 7.4f;

enum Btn : uint8_t { kFwd = 1, kBack = 2, kLeft = 4, kRight = 8, kUp = 16, kFire = 32 };
enum Weapon : uint8_t { kNone = 0, kBlaster = 1, kRail = 2, kEmp = 3, kTaser = 4 };

struct Cmd { uint32_t seq = 0; uint8_t buttons = 0, weapon = kBlaster; float yaw = 0, pitch = 0; uint32_t seen = 0; };     // seen: the host time the player was looking at
// held: jump is still down from the last jump. shock: ticks left of a taser's or an EMP's shock: half speed,
// and hands that won't obey (jammed()). It's part of the body so a player's own prediction feels it too.
struct Body { V3 p, v; bool ground = false; bool held = false; uint8_t shock = 0; bool jammed() const { return shock > 12; } };
constexpr float kTaserReach = 2.7f;

void move(Body& b, const Cmd& c);                                   // one tick
float rayWorld(V3 o, V3 d, float far);                              // distance to the first wall, or far
float rayBody(V3 o, V3 d, V3 feet, float far);                      // to a player standing there, or far
bool clear(V3 a, V3 b);                                             // can a see b?

struct Player {
    int id = -1; bool used = false, bot = false, alive = false; std::string name; uint8_t color = 0;
    Body b; float yaw = 0, pitch = 0; int hp = 100, shield = 0; uint8_t weapon = kBlaster, owned = kAlways; int rails = 0, emps = 0;
    int score = 0, deaths = 0, streak = 0; int64_t back = 0, ready = 0, safe = 0, heard = 0; int ping = 0; int lastHitBy = -1; int64_t lastHitAt = 0, grit = 0;       // grit: until then no new shock
    std::deque<Cmd> cmds; Cmd last; double credit = 0;               // steps it may still take: nobody runs faster than time
    struct Past { int64_t t; V3 p; bool alive; }; std::deque<Past> past;
    // bots
    int node = -1, goal = -1; std::vector<int> path; int64_t think = 0, stuckAt = 0, strafeAt = 0, sawAt = 0; V3 stuckP; int foe = -1, strafe = 0; float aimX = 0, aimY = 0, skill = 0.5f;
};
struct Shot { uint16_t id = 0; uint8_t kind = 0; int8_t owner = -1; V3 p, v; int64_t born = 0; bool dead = true; };
enum Ev : uint8_t { eFire = 1, eBlast, eSpark, eSpawn, eHurt, eHit, ePickup, ePad };
struct Event { uint16_t id = 0; uint8_t kind = 0; int8_t a = -1, b = -1; uint8_t n = 0; V3 p, q; int64_t t = 0; };
struct Kill { int by, who; uint8_t weapon; };

struct Rules { int goal = 20; int64_t roundMs = 5 * 60000, pauseMs = 9000; int bots = 3; };      // bots: fill up to this many fighters with bots

class Match {
public:
    explicit Match(uint32_t seed, Rules r = Rules());
    int join(const std::string& name, bool bot = false);             // the id, or -1: full
    void leave(int id);
    void input(int id, const Cmd& c);
    void step(int64_t now);                                          // one tick; now: the host's milliseconds
    Player& at(int id) { return p_[id]; }
    const Player& at(int id) const { return p_[id]; }
    int humans() const; int fighters() const;
    std::vector<int> order() const;                                  // best first
    const std::vector<Shot>& shots() const { return shots_; }
    std::deque<Event>& events() { return ev_; }
    std::vector<Kill> takeKills() { auto k = std::move(kills_); kills_.clear(); return k; }
    uint32_t itemMask() const { return items_; }
    bool pause() const { return pause_; }
    int64_t left() const { return ends_ - now_; }                    // of the round, or of the pause
    int round() const { return round_; }
    const Rules& rules() const { return r_; }
    void setBots(int n) { r_.bots = n; }
    static const char* weaponName(int w) { return w == kRail ? "Railgun" : w == kEmp ? "EMP" : w == kTaser ? "Taser" : "Blaster"; }
private:
    uint32_t rnd() { s_ ^= s_ << 13; s_ ^= s_ >> 17; s_ ^= s_ << 5; return s_; }
    float rnd01() { return (float)(rnd() % 10000) / 10000.f; }
    void spawn(Player& p); void run(Player& p, const Cmd& c); void fire(Player& p, const Cmd& c);
    void hurt(Player& t, int by, int dmg, uint8_t weapon, V3 push, V3 from, int shock = 0); void blast(V3 at, int by, V3 n);
    Event& ev(uint8_t kind, V3 p, int a = -1, int b = -1, int n = 0);
    void fillBots(); Cmd think(Player& p); void newRound();
    V3 seenAt(const Player& t, uint32_t when) const;
    Player p_[kMaxPlayers]; std::vector<Shot> shots_; std::deque<Event> ev_; std::vector<Kill> kills_;
    Rules r_; uint32_t s_; int64_t now_ = 0, ends_ = 0; bool pause_ = false; int round_ = 1; uint16_t nextShot_ = 1, nextEv_ = 1;
    uint32_t items_ = 0; int64_t itemBack_[kItems] = {0};
};

// The bots' map: places and the ways between them, worked out by walking it (once, ~50 ms).
struct Way { int to; float cost; bool jump, pad; };
struct Ways { std::vector<V3> at; std::vector<std::vector<Way>> out; };
const Ways& ways();
int nearestPlace(V3 p);
std::vector<int> wayTo(int from, int to);        // the next step is at the back
}
