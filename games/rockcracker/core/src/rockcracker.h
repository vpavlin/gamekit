#pragma once
// Rockcracker, on gamekit (the Logos game SDK). Deterministic by construction: integers only, seeded
// randomness from the game seed, a fixed 30 Hz tick, a fixed order of updates, and a world that wraps
// like a torus. The core runs the rules live; the check (the core's own, the gifter's WASM verifier,
// the Arcade's) replays a record with the same code, so a claimed win is provable rather than trusted.
//
// The work: clearing a wave of rocks earns chunks, a chunk only counts once the player's machine
// has found its proof of work, and a win needs `goal` waves with every chunk of them digested. A ship
// lost is a setback: the chunks waiting for their proofs go, so those waves must be earned again.

#include <cstdint>
#include <climits>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "game.h"

namespace rockcracker {

constexpr int kRulesVersion = 3;   // rules 3: a cleared wave counts once per spawned wave — the
                                   // empty-field counter no longer runs up while the goal wave's
                                   // proof is held back (it fed the state hash and the summary).
                                   // Rules 2: positions in Q6, no per-tick drift rounding; the four
                                   // held keys, autofire, waves, points on the board, as in rules 1

// The world: an integer rectangle that wraps (a torus). Positions AND velocities are in 64ths of a
// unit (Q6), so no float ever enters the rules and nothing is rounded away tick by tick: a drift of
// 1/64 of a unit per tick accumulates into real motion instead of being snapped to whole units.
constexpr int kWorldW = 960;
constexpr int kWorldH = 640;
constexpr int kTickHz = 30;

// One input per tick: the four held keys as bits. A held key is a LEVEL (the SDK applies the input
// every tick until the next frame), which suits held controls — and keeps the record tiny: fire is a
// held key with a cooldown, not a one-shot, so a stream of shots costs no record bytes at all.
//  1 rotate left · 2 rotate right · 4 thrust · 8 fire · 16 give up (endless only; ends the game
//  where it stands, as a recorded input)
constexpr int kRotL = 1, kRotR = 2, kThrust = 4, kFire = 8, kGiveUp = 16;
constexpr int kInputMax = kGiveUp;

// Ship and motion. Angle: 0..255, 0 = up, clockwise (kDirX/kDirY below are the Q8 unit vectors).
constexpr int kRotStep = 8;            // angle per tick while a rotate key is held (~1 s per turn)
constexpr int kThrustAccel = 8;        // Q6 units/tick^2 added along the nose while thrusting
constexpr int kMaxSpeed = 320;         // Q6: 5 units/tick per component
constexpr int kFrictionEvery = 4;      // ticks between friction steps
constexpr int kShipR = 10;             // world units

// Guns: autofire while the key is held, one shot every kFireCooldown ticks, at most kMaxBullets in
// flight; a shot leaves the nose at kBulletSpeed plus the ship's own drift.
constexpr int kFireCooldown = 4;
constexpr int kMaxBullets = 6;
constexpr int kBulletSpeed = 448;      // Q6: 7 units/tick
constexpr int kBulletLife = 50;        // ticks
constexpr int kBulletFromNose = 16;    // spawn offset along the nose

// Rocks: three sizes. A hit splits a rock in two (one size smaller), with the parent's drift plus a
// seeded kick; the smallest are destroyed. Points reward the small ones.
constexpr int kRockR[4] = {0, 16, 22, 34};         // by size 1..3
constexpr int kRockPoints[4] = {0, 100, 50, 20};   // by size
constexpr int kRockSpeed = 96;                     // Q6: initial drift, +/- 1.5 units/tick per component
constexpr int kRockMaxSpeed = 192;                 // Q6 cap on a component (3 units/tick)
constexpr int kRockSpawnSafe = 320;                // no rock spawns within this distance of the ship
constexpr int kWaveMax = 8;                        // the biggest wave: 8 large rocks

// Lives and respawning: a ship lost costs a life, not the work — the waves already cleared keep
// their place in the queue. The next ship appears at the centre after kRespawnTicks, once the
// centre is clear, untouchable for kInvulnTicks.
constexpr int kLives = 3;
constexpr int kRespawnTicks = 60;
constexpr int kInvulnTicks = 120;
constexpr int kRespawnMaxWait = 150;   // ticks of waiting for a clear centre before spawning anyway,
                                       // invulnerable: a crowded centre must not stall the game

// Q6 -> world units, rounded to nearest. The picture and the bot speak units; the rules live in Q6.
inline int toUnit(int q6) { return q6 >= 0 ? (q6 + 32) >> 6 : (q6 - 32) >> 6; }

struct Params {
    int64_t goal = 6;         // waves cleared for a win
    int64_t chunk = 2;        // waves per chunk of provable work
    int64_t minTicks = 0;     // a win before this many ticks is refused
    int64_t maxTicks = 54000; // 30 minutes at 30 Hz
    // Endless: no goal, no claim — you play until the last ship is gone, and the score is the points
    // you scored. Every game on gamekit has this and so must this one: a membership is for claiming,
    // not for playing.
    bool endless = false;
    // A claim needs exactly goal/chunk chunks. Endless claims nothing, so it has no ceiling — but it
    // does keep digesting, because the score it posts has to cost something to fake.
    int64_t chunksNeeded() const { return endless ? INT64_MAX / 2 : (goal + chunk - 1) / chunk; }
    static Params endlessDefaults() {
        Params p;
        p.endless = true;
        p.goal = 0;
        p.chunk = 2;
        p.minTicks = 0;
        p.maxTicks = 216000;   // two hours: an endless game ends when the last ship is gone
        return p;
    }
    nlohmann::json toJson() const;
    static bool fromJson(const nlohmann::json& j, Params& out);
};

// A rock: position, drift (Q6), size 1..3, and a seed that gives it its (fixed) jagged outline.
struct Rock { int x, y, vx, vy; uint8_t size; uint32_t seed; };

// A shot: position and drift (Q6); it lives kBulletLife ticks.
struct Bullet { int x, y, vx, vy; int64_t life; };

// The direction table: angle 0 = up, clockwise, as Q8 unit vectors (generated once, integers only).
constexpr int16_t kDirX[256] = {
       0,    6,   13,   19,   25,   31,   38,   44,   50,   56,   62,   68,   74,   80,   86,   92,
      98,  104,  109,  115,  121,  126,  132,  137,  142,  147,  152,  157,  162,  167,  172,  177,
     181,  185,  190,  194,  198,  202,  206,  209,  213,  216,  220,  223,  226,  229,  231,  234,
     237,  239,  241,  243,  245,  247,  248,  250,  251,  252,  253,  254,  255,  255,  256,  256,
     256,  256,  256,  255,  255,  254,  253,  252,  251,  250,  248,  247,  245,  243,  241,  239,
     237,  234,  231,  229,  226,  223,  220,  216,  213,  209,  206,  202,  198,  194,  190,  185,
     181,  177,  172,  167,  162,  157,  152,  147,  142,  137,  132,  126,  121,  115,  109,  104,
      98,   92,   86,   80,   74,   68,   62,   56,   50,   44,   38,   31,   25,   19,   13,    6,
       0,   -6,  -13,  -19,  -25,  -31,  -38,  -44,  -50,  -56,  -62,  -68,  -74,  -80,  -86,  -92,
     -98, -104, -109, -115, -121, -126, -132, -137, -142, -147, -152, -157, -162, -167, -172, -177,
    -181, -185, -190, -194, -198, -202, -206, -209, -213, -216, -220, -223, -226, -229, -231, -234,
    -237, -239, -241, -243, -245, -247, -248, -250, -251, -252, -253, -254, -255, -255, -256, -256,
    -256, -256, -256, -255, -255, -254, -253, -252, -251, -250, -248, -247, -245, -243, -241, -239,
    -237, -234, -231, -229, -226, -223, -220, -216, -213, -209, -206, -202, -198, -194, -190, -185,
    -181, -177, -172, -167, -162, -157, -152, -147, -142, -137, -132, -126, -121, -115, -109, -104,
     -98,  -92,  -86,  -80,  -74,  -68,  -62,  -56,  -50,  -44,  -38,  -31,  -25,  -19,  -13,   -6,
};

constexpr int16_t kDirY[256] = {
    -256, -256, -256, -255, -255, -254, -253, -252, -251, -250, -248, -247, -245, -243, -241, -239,
    -237, -234, -231, -229, -226, -223, -220, -216, -213, -209, -206, -202, -198, -194, -190, -185,
    -181, -177, -172, -167, -162, -157, -152, -147, -142, -137, -132, -126, -121, -115, -109, -104,
     -98,  -92,  -86,  -80,  -74,  -68,  -62,  -56,  -50,  -44,  -38,  -31,  -25,  -19,  -13,   -6,
       0,    6,   13,   19,   25,   31,   38,   44,   50,   56,   62,   68,   74,   80,   86,   92,
      98,  104,  109,  115,  121,  126,  132,  137,  142,  147,  152,  157,  162,  167,  172,  177,
     181,  185,  190,  194,  198,  202,  206,  209,  213,  216,  220,  223,  226,  229,  231,  234,
     237,  239,  241,  243,  245,  247,  248,  250,  251,  252,  253,  254,  255,  255,  256,  256,
     256,  256,  256,  255,  255,  254,  253,  252,  251,  250,  248,  247,  245,  243,  241,  239,
     237,  234,  231,  229,  226,  223,  220,  216,  213,  209,  206,  202,  198,  194,  190,  185,
     181,  177,  172,  167,  162,  157,  152,  147,  142,  137,  132,  126,  121,  115,  109,  104,
      98,   92,   86,   80,   74,   68,   62,   56,   50,   44,   38,   31,   25,   19,   13,    6,
       0,   -6,  -13,  -19,  -25,  -31,  -38,  -44,  -50,  -56,  -62,  -68,  -74,  -80,  -86,  -92,
     -98, -104, -109, -115, -121, -126, -132, -137, -142, -147, -152, -157, -162, -167, -172, -177,
    -181, -185, -190, -194, -198, -202, -206, -209, -213, -216, -220, -223, -226, -229, -231, -234,
    -237, -239, -241, -243, -245, -247, -248, -250, -251, -252, -253, -254, -255, -255, -256, -256,
};

// A rock's outline for the view: 10 points around the centre, in world units, from its seed alone.
// Pure, so the picture is the same wherever it is drawn.
void rockOutline(uint32_t seed, int r, int out[20]);

struct Pending { int64_t tick; uint32_t hash; };   // a chunk waiting for its proof

struct Game : public gk::Game {
    explicit Game(const std::string& seedHex, const Params& p);

    std::string step(int input, const std::vector<int64_t>& digests) override;
    int64_t tick() const override { return t_; }
    bool over() const override { return over_; }
    bool won() const override { return won_; }
    std::string why() const override { return why_; }
    int64_t chunks() const override { return digested.size(); }
    const std::vector<gk::Queued>& queue() const override { return q_; }
    uint32_t stateHash32() const override;
    nlohmann::json summary() const override;

    // For the picture (the view draws; it never decides anything) and for the bot: world units,
    // rounded. The rules' own positions are Q6 and stay that way.
    int shipX() const { return toUnit(sx); }
    int shipY() const { return toUnit(sy); }
    int shipVX() const { return kvx; }
    int shipVY() const { return kvy; }
    int shipAngle() const { return sa; }
    bool shipAlive() const { return shipUp; }
    bool shipInvuln() const { return invuln > 0; }
    const std::vector<Rock>& rocks() const { return rk; }
    const std::vector<Bullet>& bullets() const { return bu; }
    int64_t points() const { return points_; }
    int64_t wave() const { return wave_; }
    int64_t waves() const { return wavesCleared; }
    int64_t lives() const { return livesLeft; }
    int64_t goalWaves() const { return p.goal; }
    int64_t chunkWaves() const { return p.chunk; }
    int64_t chunksNeeded() const { return p.chunksNeeded(); }
    int64_t pending() const { return (int64_t)q_.size(); }
    bool isEndless() const { return p.endless; }
    int64_t shotsFired() const { return shots; }

  private:
    void spawnWave();
    void spawnRock(int x, int y, int vx, int vy, int size);
    void killShip();
    void respawn();

    Params p;
    gk::Rng rng;

    // The ship.
    int sx = (kWorldW / 2) * 64, sy = (kWorldH / 2) * 64;   // Q6, like every position: units × 64
    int kvx = 0, kvy = 0;                     // Q6 drift
    int sa = 0;                               // angle 0..255
    bool shipUp = true;
    int respawnIn = 0;
    int respawnWait = 0;   // ticks the centre has been crowding the respawn point
    int invuln = kInvulnTicks;

    std::vector<Bullet> bu;
    std::vector<Rock> rk;

    int fireCool = 0;
    int64_t t_ = 0, points_ = 0, wave_ = 0, wavesCleared = 0, livesLeft = kLives, shots = 0;
    int lastInput = 0;

    std::vector<gk::Queued> q_;
    std::vector<gk::Queued> digested;

    bool over_ = false, won_ = false;
    std::string why_;
};

gk::Spec spec();

}
