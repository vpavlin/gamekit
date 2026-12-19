// Rockcracker's rules. See rockcracker.h for the shape of the contract with gamekit.
//
// Determinism notes that cost real bugs elsewhere in this SDK, so they are written down here:
//  * one random draw per statement — `f(rng.below(3), rng.below(5))` is read right-to-left by GCC and
//    left-to-right by Clang, and the WASM verifier would then disagree with the native build;
//  * integers only, no floats, no clocks, no globals that survive a game;
//  * `-1` as an input means "the same input as the last tick", every bit of it;
//  * a fixed order of updates every tick: ship, guns, rocks, collisions, respawning, waves.

#include "rockcracker.h"
#include <algorithm>
#include <cstdio>

using nlohmann::json;

namespace rockcracker {

namespace {

// Wrap a Q6 coordinate into the world (torus). Coordinates stay bounded, so nothing overflows.
int wrapX(int v) { v %= kWorldW * 64; return v < 0 ? v + kWorldW * 64 : v; }
int wrapY(int v) { v %= kWorldH * 64; return v < 0 ? v + kWorldH * 64 : v; }

// The wrapped difference between two Q6 coordinates: the short way around the torus.
int diffX(int a, int b) { int d = a - b; if (d > kWorldW * 32) d -= kWorldW * 64; if (d < -kWorldW * 32) d += kWorldW * 64; return d; }
int diffY(int a, int b) { int d = a - b; if (d > kWorldH * 32) d -= kWorldH * 64; if (d < -kWorldH * 32) d += kWorldH * 64; return d; }

// Squared distance between two points on the torus — no square root anywhere in the rules.
// Cap a rock's speed by MAGNITUDE, not per component: two components each at the limit move at
// 192*sqrt(2) = 271, faster than the ship's terminal 224 — and a rock quicker than the ship can
// neither be caught nor shaken, so one last small rock would be a wave that never ends. The rules
// stay integer: the scale-down is an integer square root, and splits are rare enough for the loop.
void capRockSpeed(int& vx, int& vy) {
    const int64_t v2 = (int64_t)vx * vx + (int64_t)vy * vy;
    const int64_t cap2 = (int64_t)kRockMaxSpeed * kRockMaxSpeed;
    if (v2 <= cap2) return;
    int64_t r = 1;
    while (r * r < v2) r++;
    vx = (int)((int64_t)vx * kRockMaxSpeed / r);
    vy = (int)((int64_t)vy * kRockMaxSpeed / r);
}

int64_t dist2(int ax, int ay, int bx, int by) {
    const int64_t dx = diffX(ax, bx), dy = diffY(ay, by);
    return dx * dx + dy * dy;
}

// Friction: one eighth of the drift gone every kFrictionEvery ticks, and a drift below a whisker
// stops dead (otherwise it would creep forever).
int friction(int k) {
    k -= k / 8;
    if (k > -4 && k < 4) k = 0;
    return k;
}

int clampSpeed(int k) { return k > kMaxSpeed ? kMaxSpeed : (k < -kMaxSpeed ? -kMaxSpeed : k); }

// A rock at rest is a wall: it can sit on the respawn point for the rest of the game, and a field
// with a wall in it is a game that never ends. Every rock is born moving: one born at rest is given
// a seeded course instead. One draw, one statement, and the condition is the state's own — the
// sequence stays the sequence. (In Q6 there is no rounding that could hide a motionless rock: any
// nonzero drift accumulates into visible motion.)
void ensureRockMoves(int& vx, int& vy, gk::Rng& rng) {
    if (vx != 0 || vy != 0) return;
    const int a = (int)(rng.next() & 255);
    vx = (int)kDirX[a] * kRockSpeed / 256;
    vy = (int)kDirY[a] * kRockSpeed / 256;
}

}  // namespace

void rockOutline(uint32_t seed, int r, int out[20]) {
    // Ten points around the centre; the jag comes from the seed alone, so the outline is the rock's
    // fingerprint and every machine draws the same rock.
    for (int k = 0; k < 10; k++) {
        const int jag = 176 + (int)((seed >> ((k * 5) % 24)) & 7u) * 12;   // 176..260 of 256
        const int rr = r * jag / 256;
        const int a = (k * 256) / 10;
        out[2 * k] = (int)kDirX[a] * rr / 256;
        out[2 * k + 1] = (int)kDirY[a] * rr / 256;
    }
}

json Params::toJson() const {
    return {{"goal", goal}, {"chunk", chunk}, {"minTicks", minTicks}, {"maxTicks", maxTicks},
            {"endless", endless}};
}

bool Params::fromJson(const json& j, Params& o) {
    if (!j.is_object()) return false;
    auto get = [&](const char* k, int64_t& v, int64_t lo, int64_t hi) {
        if (!j.contains(k)) return true;
        if (!j[k].is_number_integer()) return false;
        v = j[k].get<int64_t>();
        return v >= lo && v <= hi;
    };
    if (j.contains("endless")) {
        if (!j["endless"].is_boolean()) return false;
        o.endless = j["endless"].get<bool>();
    }
    return get("goal", o.goal, 0, 10000) && get("chunk", o.chunk, 1, 1000) &&
           get("minTicks", o.minTicks, 0, 1000000) && get("maxTicks", o.maxTicks, 1, 10000000);
}

Game::Game(const std::string& seedHex, const Params& params) : p(params) {
    rng.seed(seedHex);
    spawnWave();
}

void Game::spawnRock(int x, int y, int vx, int vy, int size) {
    ensureRockMoves(vx, vy, rng);
    Rock r;
    r.x = wrapX(x);
    r.y = wrapY(y);
    r.vx = vx;
    r.vy = vy;
    r.size = (uint8_t)size;
    r.seed = rng.next();
    rk.push_back(r);
}

void Game::spawnWave() {
    wave_++;
    // The wave grows with its number, up to the cap: every rock a large one, drifting slowly.
    int n = std::min<int64_t>(2 + wave_, kWaveMax);
    for (int i = 0; i < n; i++) {
        // A seeded spot, away from the ship if the world allows it (a retry count, not a loop that
        // could spin forever: one draw per statement).
        int x = 0, y = 0;
        for (int tries = 0; tries < 32; tries++) {
            x = (int)rng.below(kWorldW * 64);
            y = (int)rng.below(kWorldH * 64);
            const int64_t safe = (int64_t)kRockSpawnSafe * 64;
            if (dist2(x, y, sx, sy) > safe * safe) break;
        }
        const int vx = (int)rng.below(2 * kRockSpeed + 1) - kRockSpeed;
        const int vy = (int)rng.below(2 * kRockSpeed + 1) - kRockSpeed;
        spawnRock(x, y, vx, vy, 3);
    }
}



void Game::killShip() {
    livesLeft--;
    shipUp = false;
    // The setback costs a life and nothing more: the waves already cleared keep their place in the
    // queue, proofs and all. A death must not un-earn work — a chunk lost to a death could only be
    // re-earned by clearing more waves, and a game whose goal went out of reach is a game that runs
    // forever. (The queue IS emptied when the game ends for good — a give-up — but not by dying.)
    bu.clear();
    if (livesLeft <= 0) {
        over_ = true;
        won_ = false;
        why_ = "destroyed";
    } else {
        respawnIn = kRespawnTicks;
        respawnWait = 0;
    }
}

void Game::respawn() {
    sx = (kWorldW / 2) * 64;   // Q6: the centre the clear-check above tests
    sy = (kWorldH / 2) * 64;
    kvx = 0;
    kvy = 0;
    sa = 0;
    shipUp = true;
    respawnWait = 0;
    invuln = kInvulnTicks;
}

std::string Game::step(int input, const std::vector<int64_t>& digests) {
    if (over_) return "the game is over";
    if (input != -1 && (input < 0 || input > kInputMax)) return "bad input at tick " + std::to_string(t_);
    const int in = input == -1 ? lastInput : input;

    if ((in & kGiveUp) && !p.endless) return "giving up is for endless games, at tick " + std::to_string(t_);

    // Proofs arriving: they must be the head of the queue, and the work must exist.
    for (int64_t c : digests) {
        if (c != (int64_t)digested.size()) return "chunk " + std::to_string(c) + " out of order at tick " + std::to_string(t_);
        if (q_.empty()) return "chunk " + std::to_string(c) + " with nothing to digest at tick " + std::to_string(t_);
        digested.push_back(q_.front());
        q_.erase(q_.begin());
    }

    // Every path that refused the tick left the state (and the last input) untouched.
    if (input != -1) lastInput = input;

    if (in & kGiveUp) {
        over_ = true;
        won_ = false;
        why_ = "gave up";
        q_.clear();     // the proofs being searched for are lost with the work
        t_++;
        return "";
    }

    // ── the ship: rotate, thrust, drift. One fixed order, every tick.
    if (shipUp) {
        if ((in & kRotL) && !(in & kRotR)) sa = (sa - kRotStep + 256) & 255;
        else if ((in & kRotR) && !(in & kRotL)) sa = (sa + kRotStep) & 255;
        if (in & kThrust) {
            kvx = clampSpeed(kvx + (int)kDirX[sa] * kThrustAccel / 256);
            kvy = clampSpeed(kvy + (int)kDirY[sa] * kThrustAccel / 256);
        }
        if (t_ % kFrictionEvery == kFrictionEvery - 1) { kvx = friction(kvx); kvy = friction(kvy); }
        sx = wrapX(sx + kvx);
        sy = wrapY(sy + kvy);
        if (invuln > 0) invuln--;
    } else if (respawnIn > 0) {
        respawnIn--;
        if (respawnIn == 0 && livesLeft > 0) {
            // Wait for the centre to be clear: respawning into a rock would be a death sentence,
            // and the invulnerability window is no comfort to a ship born inside a swarm. But the
            // wait is bounded: after kRespawnMaxWait ticks of crowding, spawn anyway, invulnerable —
            // a centre that never clears is a stall, and a stall is worse than a hot birth.
            const int cx = (kWorldW / 2) * 64, cy = (kWorldH / 2) * 64;
            const int64_t clearR = (int64_t)140 * 64;
            bool clear = true;
            if (respawnWait < kRespawnMaxWait) {
                for (const Rock& r : rk) {
                    if (dist2(r.x, r.y, cx, cy) < clearR * clearR) { clear = false; break; }
                }
            }
            if (clear) respawn();
            else { respawnIn = 1; respawnWait++; }   // re-check next tick; the rocks are always moving
        }
    }

    // ── the guns: autofire while the key is held, a shot every kFireCooldown ticks.
    if (fireCool > 0) fireCool--;
    if (shipUp && (in & kFire) && fireCool == 0 && (int)bu.size() < kMaxBullets) {
        Bullet b;
        b.x = wrapX(sx + (int)kDirX[sa] * (kBulletFromNose * 64) / 256);
        b.y = wrapY(sy + (int)kDirY[sa] * (kBulletFromNose * 64) / 256);
        b.vx = kvx + (int)kDirX[sa] * kBulletSpeed / 256;
        b.vy = kvy + (int)kDirY[sa] * kBulletSpeed / 256;
        b.life = kBulletLife;
        bu.push_back(b);
        fireCool = kFireCooldown;
        shots++;
    }

    // ── the rocks drift, and the shots fly.
    for (Bullet& b : bu) {
        b.x = wrapX(b.x + b.vx);
        b.y = wrapY(b.y + b.vy);
        b.life--;
    }
    for (Rock& r : rk) {
        r.x = wrapX(r.x + r.vx);
        r.y = wrapY(r.y + r.vy);
    }

    // ── collisions, in a fixed order: every shot against the rocks, then the rocks against the ship.
    // A hit rebuilds the lists rather than erasing mid-walk, so the order every machine agrees on is
    // obvious: shots in order, each against the first rock it reaches; rocks in order against the ship.
    std::vector<Bullet> bu2;
    bu2.reserve(bu.size());
    std::vector<bool> rockHit(rk.size(), false);
    for (const Bullet& b : bu) {
        if (b.life <= 0) continue;   // expired this tick: gone without a hit
        bool spent = false;
        for (size_t i = 0; i < rk.size(); i++) {
            if (rockHit[i]) continue;
            const int64_t rr = (int64_t)kRockR[rk[i].size] * 64;
            const int64_t r2 = rr * rr;
            if (dist2(b.x, b.y, rk[i].x, rk[i].y) <= r2) {
                rockHit[i] = true;
                points_ += kRockPoints[rk[i].size];
                spent = true;
                break;
            }
        }
        if (!spent) bu2.push_back(b);
    }
    bu.swap(bu2);
    // The hit rocks are replaced by their children in ONE rebuild pass, in rock order: survivors are
    // kept where they stand and a hit rock's children are appended where it stood — a deterministic
    // order with no erase-during-walk, and the seeded kicks are drawn in that same order.
    if (std::find(rockHit.begin(), rockHit.end(), true) != rockHit.end()) {
        size_t extra = 0;
        for (bool h : rockHit) if (h) extra += 2;
        std::vector<Rock> rk2;
        rk2.reserve(rk.size() + extra);
        for (size_t i = 0; i < rk.size(); i++) {
            if (!rockHit[i]) { rk2.push_back(rk[i]); continue; }
            const Rock parent = rk[i];
            if (parent.size <= 1) continue;   // the smallest are destroyed
            // The kick: the parent's drift plus a seeded scatter, one draw per statement.
            const int64_t k1 = rng.below(193) - 96;
            const int64_t k2 = rng.below(193) - 96;
            Rock c1;
            c1.x = parent.x; c1.y = parent.y;
            c1.vx = std::max(-kRockMaxSpeed, std::min(kRockMaxSpeed, parent.vx + (int)k1));
            c1.vy = std::max(-kRockMaxSpeed, std::min(kRockMaxSpeed, parent.vy + (int)k2));
            capRockSpeed(c1.vx, c1.vy);
            ensureRockMoves(c1.vx, c1.vy, rng);
            c1.size = parent.size - 1;
            c1.seed = rng.next();
            const int64_t k3 = rng.below(193) - 96;
            const int64_t k4 = rng.below(193) - 96;
            Rock c2;
            c2.x = parent.x; c2.y = parent.y;
            c2.vx = std::max(-kRockMaxSpeed, std::min(kRockMaxSpeed, parent.vx + (int)k3));
            c2.vy = std::max(-kRockMaxSpeed, std::min(kRockMaxSpeed, parent.vy + (int)k4));
            capRockSpeed(c2.vx, c2.vy);
            ensureRockMoves(c2.vx, c2.vy, rng);
            c2.size = parent.size - 1;
            c2.seed = rng.next();
            rk2.push_back(c1);
            rk2.push_back(c2);
        }
        rk.swap(rk2);
    }

    // ── the ship against the rocks.
    if (shipUp && invuln == 0) {
        for (const Rock& r : rk) {
            const int64_t sr = (int64_t)(kRockR[r.size] + kShipR) * 64;
            const int64_t rr = sr * sr;
            if (dist2(sx, sy, r.x, r.y) <= rr) {
                killShip();
                break;
            }
        }
    }

    t_++;

    // ── waves: an empty field is a wave cleared; the next one spawns at once. A cleared wave is
    // counted once per spawned wave: while the goal wave's proof is held back the field stays empty
    // and the next wave is not spawned, and without the guard the counter would run up one per tick
    // (a won screen once said "7 of 1 waves", and the summary of a verified claim repeated it).
    if (!over_ && rk.empty() && wavesCleared < wave_) {
        wavesCleared++;
        // ALL of the work that is already earned goes into the queue, bound to this tick and state,
        // so no proof can be searched for before the work exists (the same contract the other games
        // use: one push per boundary, however many boundaries a step crosses).
        int64_t earned = (int64_t)digested.size() + (int64_t)q_.size();
        if ((p.endless || earned < p.chunksNeeded()) && wavesCleared >= (earned + 1) * p.chunk) {
            const uint32_t h = stateHash32();
            while ((p.endless || earned < p.chunksNeeded()) && wavesCleared >= (earned + 1) * p.chunk) {
                q_.push_back({t_, h});
                earned++;
            }
        }
        // In a claim game the goal wave's proof still has to land: spawning the NEXT wave while the
        // last chunk digests would only offer a swarm to lose the last ship to in a window where the
        // game is already won on the waves. The field stays empty until the proof arrives.
        if (!over_ && (p.endless || wavesCleared < p.goal)) spawnWave();
    }

    // A win is DIGESTED work, not the waves that promised it: the last chunk is earned on the very
    // step the goal is reached, and its proof has not arrived yet.
    if (!over_ && !p.endless && wavesCleared >= p.goal && (int64_t)digested.size() >= p.chunksNeeded() &&
        t_ >= p.minTicks) {
        over_ = true;
        won_ = true;
        why_ = "goal";
    }
    if (!over_ && t_ >= p.maxTicks) {
        over_ = true;
        won_ = false;
        why_ = "time";
    }
    return "";
}

uint32_t Game::stateHash32() const {
    uint32_t h = 0x811c9dc5u;
    auto mix = [&](int64_t v) { h = (h ^ (uint32_t)v) * 16777619u; };
    mix(t_); mix(sx); mix(sy); mix(kvx); mix(kvy); mix(sa); mix(shipUp ? 1 : 0); mix(respawnIn); mix(respawnWait); mix(invuln);
    mix(points_); mix(wave_); mix(wavesCleared); mix(livesLeft); mix(shots);
    mix((int64_t)digested.size()); mix((int64_t)q_.size()); mix(fireCool); mix(lastInput);
    for (int i = 0; i < 4; i++) mix(rng.s[i]);
    for (const Bullet& b : bu) { mix(b.x); mix(b.y); mix(b.vx); mix(b.vy); mix(b.life); }
    for (const Rock& r : rk) { mix(r.x); mix(r.y); mix(r.vx); mix(r.vy); mix(r.size); mix(r.seed); }
    return h;
}

json Game::summary() const {
    json j = {{"points", points_}, {"waves", wavesCleared}, {"wave", wave_}, {"lives", livesLeft},
              {"shots", shots}, {"chunks", (int64_t)digested.size()},
              {"ticks", t_}, {"seconds", t_ / kTickHz}, {"endless", p.endless}};
    return j;
}

gk::Spec spec() {
    gk::Spec s;
    s.id = "rockcracker";
    s.rulesVersion = kRulesVersion;
    s.make = [](const std::string& seedHex, const json& params, gk::Limits& lim, std::string& why)
        -> std::unique_ptr<Game> {
        Params p;
        if (!Params::fromJson(params.is_object() ? params : json::object(), p)) { why = "bad params"; return nullptr; }
        lim.goalChunks = p.chunksNeeded();
        lim.minTicks = p.minTicks;
        lim.maxTicks = p.maxTicks;
        lim.tickHz = kTickHz;
        return std::make_unique<Game>(seedHex, p);
    };
    // ONLY ENDLESS IS SCORED — the same shape as Stackfall and Bubble, and the repo's convention: a
    // claim game is a CLAIM, not a score, and a board has one ordering so it cannot hold two modes.
    // The endless score is the points you scored; a claim game's time is still in its summary and on
    // the end screen, it is just not ranked.
    s.score = [](const gk::Game& gg, int64_t& score) {
        const Game& g = static_cast<const Game&>(gg);
        if (!g.isEndless() || !g.over()) return false;
        score = g.points();
        return true;
    };
    s.lowerIsBetter = false;
    s.scoreUnit = "points";
    return s;
}

}