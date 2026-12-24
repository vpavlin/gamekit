#pragma once
// Proof of Present, on gamekit (the Logos game SDK): a sleigh flies over a snowy town, faster and
// faster, and drops presents down the chimneys. Up/Down change the height, Space lets a present go.
//
// Deterministic by construction: integers only, seeded from the game seed, a fixed 30 Hz tick and a
// fixed order of updates. The core runs the rules live; every check (the core's own, the gifter's
// WASM verifier, the Arcade's) replays the recorded key presses with the same code.
//
// The work: every `chunk` delivered presents ask for one proof of work. A membership game is won when
// `goal` presents are delivered and proven; an endless game goes on until the sleigh or the sack is
// lost, and its points are its score.
//
// Units: 1 px = kU. x runs along the town, y is the height above the ground.

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "game.h"

namespace chimney {

constexpr int kRulesVersion = 1;
constexpr int kTickHz = 30;
constexpr int64_t kU = 16;
inline int64_t iabs(int64_t v) { return v < 0 ? -v : v; }   // int64_t is long here and long long in WASM: no llabs

// AN INPUT IS direction (0 level, 1 up, 2 down) + 3 * press number (mod 32). The press number changes
// each time Space goes down: a present falls when it changes, so a held key is one present, a quick tap
// is never lost, and a press costs the record one entry instead of two.
constexpr int kLevel = 0, kUp = 1, kDown = 2, kPresses = 32, kInputMax = 3 * kPresses - 1;
constexpr int kGiveUp = kInputMax + 1;   // endless: end the run here (a recorded input)
inline int makeInput(int dir, int64_t press) { return dir + 3 * (int)(press & (kPresses - 1)); }

// The sleigh.
constexpr int64_t kStartY = 170 * kU, kMaxY = 252 * kU;
constexpr int64_t kSleighHalf = 28 * kU, kSleighHalfH = 6 * kU;
constexpr int64_t kSpeed0 = 44, kSpeedMore = 120, kPaceHalf = 10800;   // speed = 44 + 120 * pace / (pace + 10800) + pace / 400 per tick: quickly at first, and never done
constexpr int kLives = 3;
constexpr int64_t kShield = 75;          // ticks nothing hits you after a crash
constexpr int64_t kCooldown = 6;         // ticks between two presents
constexpr int64_t kSack = 10, kSackMax = 12;
constexpr int64_t kStreakSack = 5;       // every 5th delivery in a row finds one more present
constexpr int64_t kStreakLife = 10;      // every 10th mends the sleigh: a life back
constexpr int64_t kMultStep = 5, kMultMax = 5;   // x2 after 5 in a row, x3 after 10, ... x5

// Presents.
constexpr int64_t kGravity = 5, kFallMax = 88;
constexpr int64_t kMouth = 13 * kU, kStackHalf = 11 * kU, kBullseye = 4 * kU;

// The town is made this far ahead of the sleigh, and forgotten this far behind it.
constexpr int64_t kAhead = 460 * kU, kBehind = 170 * kU;

// Endless: with this many proofs still owed, deliveries score nothing until one arrives, so a score
// always cost its work.
constexpr size_t kOwedMax = 8;

// The params are the checker's own (the gifter's entry, the board's): a claim or a score message carries
// none, and must never bring any, or a player could choose a cheap goal.
struct Params {
    int64_t goal = 60, chunk = 2, minTicks = 1800, maxTicks = 12600;
    bool endless = false;
    int64_t chunksNeeded() const { return endless ? INT64_MAX / 2 : (goal + chunk - 1) / chunk; }
    static Params endlessDefaults() { Params p; p.endless = true; p.goal = 0; p.chunk = 4; p.minTicks = 0; p.maxTicks = 54000; return p; }
    nlohmann::json toJson() const;
    static bool fromJson(const nlohmann::json& j, Params& out);
};

enum Kind { kCottage = 0, kTownHouse = 1, kFactory = 2, kChurch = 3, kPark = 4, kGoose = 5 };   // a goose is only something to crash into
struct House {
    int64_t id, x, w;        // left edge, width
    int kind;
    int64_t wall, ridge;     // the wall's height, the roof's top (factory: the hall; church: the nave)
    int64_t cx, top;         // the chimney's (church: the tower's) middle and top; top 0 = none
    bool smoke;              // a fire is lit: presents burn
    int look;                // for the picture only
    bool served = false;     // has its present
};
struct Gift { int64_t id, x16, y, vx16, vy, from; };   // x in 1/16 unit; from: the height it was let go at
struct Bird { int64_t id, x, y, v; };
// What happened last, for the picture: one ring of recent events.
enum What { kDelivered = 0, kMissed = 1, kBurnt = 2, kTwice = 3, kCrash = 4, kBonus = 5, kMended = 6 };
struct Event { int64_t id, tick, x, y; int what; int64_t points; bool bullseye; };   // points: for a crash, the Kind hit

class Game : public gk::Game {
public:
    Game(const std::string& seedHex, const Params& p);
    std::string step(int input, const std::vector<int64_t>& digests) override;
    int64_t tick() const override { return t_; }
    bool over() const override { return over_; }
    bool won() const override { return won_; }
    std::string why() const override { return why_; }
    int64_t chunks() const override { return nChunks; }
    const std::vector<gk::Queued>& queue() const override { return q_; }
    uint32_t stateHash32() const override;
    nlohmann::json summary() const override;

    int64_t speed() const { return kSpeed0 + kSpeedMore * pace / (pace + kPaceHalf) + pace / 400; }
    int64_t mult() const { return std::min(kMultMax, 1 + streak / kMultStep); }
    int64_t solidAt(const House& h, int64_t x) const;   // the height of what stands at x
    int press() const { return press_; }                // the last press number (-1: none yet)

    Params p;
    gk::Rng rng;
    int64_t t_ = 0, nChunks = 0;
    int64_t x = 0, y = kStartY, vy = 0, pace = 0;
    int64_t lives = kLives, shield = 0, cooldown = 0, sack = kSack;
    int64_t streak = 0, bestStreak = 0, delivered = 0, missed = 0, crashes = 0, points = 0, bullseyes = 0;
    std::vector<House> houses;
    std::vector<Gift> gifts;
    std::vector<Bird> birds;
    std::vector<Event> events;       // the last few; not part of the rules
    std::vector<gk::Queued> q_;
    bool over_ = false, won_ = false;
    std::string why_;

private:
    int dir_ = kLevel, press_ = -1;
    int64_t nextX_ = 0, nHouses_ = 0, sinceTall_ = 0, birdIn_ = 0, ids_ = 0, owed_ = 0;
    void build();
    void moveGifts();
    void crash(int64_t cx, int64_t cy, int into);
    void event(int what, int64_t ex, int64_t ey, int64_t pts = 0, bool bull = false);
};

gk::Spec spec();   // id "chimney"; the leaderboard is endless mode's points

}
