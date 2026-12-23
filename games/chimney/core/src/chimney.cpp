#include "chimney.h"
#include <algorithm>

using nlohmann::json;

namespace chimney {

json Params::toJson() const {
    json j = {{"goal", goal}, {"chunk", chunk}, {"minTicks", minTicks}, {"maxTicks", maxTicks}};
    if (endless) j["endless"] = true;
    return j;
}

bool Params::fromJson(const json& j, Params& o) {
    if (!j.is_object()) return false;
    if (j.contains("endless") && !j["endless"].is_boolean()) return false;
    o = j.value("endless", false) ? endlessDefaults() : Params();
    auto get = [&](const char* k, int64_t& v, int64_t lo, int64_t hi) {
        if (!j.contains(k)) return true;
        if (!j[k].is_number_integer()) return false;
        v = j[k].get<int64_t>();
        return v >= lo && v <= hi;
    };
    return get("goal", o.goal, o.endless ? 0 : 1, 10000) && get("chunk", o.chunk, 1, 1000)
        && get("minTicks", o.minTicks, 0, 1000000) && get("maxTicks", o.maxTicks, 1, 1000000);
}

Game::Game(const std::string& seedHex, const Params& params) : p(params) {
    rng.seed(seedHex);
    nextX_ = 220 * kU;   // open country first
    birdIn_ = 750;
    build();
}

void Game::event(int what, int64_t ex, int64_t ey, int64_t pts, bool bull) {
    events.push_back({ids_++, t_, ex, ey, what, pts, bull});
    if (events.size() > 8) events.erase(events.begin());
}

// The height of what stands at x (0 = the ground). Chimneys and towers are columns.
int64_t Game::solidAt(const House& h, int64_t at) const {
    if (at < h.x || at > h.x + h.w || h.kind == kPark) return 0;
    if (h.top > 0 && iabs(at - h.cx) <= (h.kind == kChurch ? 15 * kU : kStackHalf)) {
        if (h.kind != kChurch) return h.top;
        // The spire: from the tower's shoulders to the top, narrowing.
        const int64_t off = iabs(at - h.cx), spire = 44 * kU;
        return h.top - spire * off / (15 * kU);
    }
    if (h.ridge <= h.wall) return h.wall;
    const int64_t half = h.w / 2, off = std::min(half, iabs(at - (h.x + half)));
    return h.ridge - (h.ridge - h.wall) * off / half;
}

// Houses up to kAhead in front of the sleigh. Faster nights have wider gaps and more tall buildings.
// One random draw per statement: the order of draws is part of the rules.
void Game::build() {
    while (nextX_ < x + kAhead) {
        const int64_t v = speed();
        House h{};
        h.id = nHouses_++;
        const int64_t r = rng.below(100);
        const int64_t tall = 5 + pace / 400;                 // per cent each for factories and churches
        const int64_t lim = std::min<int64_t>(tall, 20);
        h.kind = r < lim ? kFactory : r < 2 * lim ? kChurch : r < 2 * lim + 10 ? kPark : r < 2 * lim + 10 + (90 - 2 * lim) / 2 ? kTownHouse : kCottage;
        if (h.id < 4) h.kind = kCottage;        // an easy start
        const bool isTall = h.kind == kFactory || h.kind == kChurch;
        if (isTall && (sinceTall_ < 3 || h.id < 12)) h.kind = kTownHouse;
        sinceTall_ = (h.kind == kFactory || h.kind == kChurch) ? 0 : sinceTall_ + 1;
        h.x = nextX_;
        const int64_t a = rng.below(37);
        const int64_t b = rng.below(100);
        const int64_t c = rng.below(100);
        const int64_t d = rng.below(100);
        const int64_t side = rng.below(2);
        h.look = (int)rng.below(1 << 16);
        switch (h.kind) {
        case kCottage:
            h.w = (68 + a) * kU; h.wall = (28 + b * 18 / 100) * kU; h.ridge = h.wall + (20 + c * 10 / 100) * kU;
            h.cx = h.x + (side ? h.w * 3 / 4 : h.w / 4);
            h.top = h.wall + (h.ridge - h.wall) / 2 + (16 + d * 14 / 100) * kU;
            break;
        case kTownHouse:
            h.w = (56 + a * 2 / 3) * kU; h.wall = (54 + b * 32 / 100) * kU; h.ridge = h.wall;
            h.cx = h.x + (side ? h.w * 2 / 3 : h.w / 3);
            h.top = h.wall + (16 + d * 14 / 100) * kU;
            break;
        case kFactory:
            h.w = (96 + a) * kU; h.wall = (40 + b * 14 / 100) * kU; h.ridge = h.wall;
            h.cx = h.x + (side ? h.w * 3 / 4 : h.w / 4);
            h.top = (118 + d * 44 / 100) * kU;
            break;
        case kChurch:
            h.w = (104 + a) * kU; h.wall = (40 + b * 10 / 100) * kU; h.ridge = h.wall + 26 * kU;
            h.cx = h.x + (side ? h.w - 18 * kU : 18 * kU);
            h.top = (142 + d * 44 / 100) * kU;
            break;
        default:
            h.w = (60 + a) * kU; h.wall = h.ridge = h.top = 0; h.cx = h.x;
        }
        const int64_t s = rng.below(100);
        const bool hearth = h.kind == kCottage || h.kind == kTownHouse || h.kind == kFactory;
        h.smoke = hearth && h.id >= 6 && s < std::min<int64_t>(26, 14 + pace / 450);
        const int64_t gap = rng.below(28);
        nextX_ = h.x + h.w + (8 + gap) * kU + (v - kSpeed0) * 8;
        houses.push_back(h);
    }
}

// A crash costs a life, the streak and a quarter of the pace; nothing hits the sleigh for a while.
void Game::crash(int64_t ex, int64_t ey, int into) {
    lives--; crashes++; streak = 0; shield = kShield;
    pace -= pace / 4;
    event(kCrash, ex, ey, into);
    if (lives <= 0) { over_ = true; why_ = "crashed"; }
}

void Game::moveGifts() {
    size_t keep = 0;
    for (size_t i = 0; i < gifts.size(); i++) {
        Gift g = gifts[i];
        const int64_t x0 = g.x16, y0 = g.y;
        g.vx16 -= g.vx16 / 128;                       // the air holds it back a little
        g.vy = std::max(-kFallMax, g.vy - kGravity);
        g.x16 += g.vx16; g.y += g.vy;
        const int64_t gx = g.x16 / 16;
        bool gone = false;
        int64_t solid = 0;
        for (auto& h : houses) {
            const bool hearth = h.top > 0 && h.kind != kChurch;
            if (hearth && y0 > h.top && g.y <= h.top) {
                // Where it was when it passed the chimney's rim.
                const int64_t at = (x0 + (g.x16 - x0) * (y0 - h.top) / (y0 - g.y)) / 16, off = iabs(at - h.cx);
                if (off <= kMouth) {
                    gone = true;
                    if (h.smoke || h.served) {
                        missed++; streak = 0;
                        event(h.smoke ? kBurnt : kTwice, h.cx, h.top);
                    } else {
                        h.served = true; delivered++; streak++; sack++;
                        bestStreak = std::max(bestStreak, streak);
                        const bool bull = off <= kBullseye;
                        if (bull) bullseyes++;
                        // 10, one more for every 10 px it fell, 5 for the very middle, 10 for a factory stack.
                        int64_t pts = 10 + (g.from - h.top) / (10 * kU) + (bull ? 5 : 0) + (h.kind == kFactory ? 10 : 0);
                        pts *= mult();
                        if (p.endless && q_.size() >= kOwedMax) pts = 0;
                        points += pts;
                        owed_++;
                        event(kDelivered, h.cx, h.top, pts, bull);
                        if (streak % kStreakSack == 0 && sack < kSackMax) { sack++; event(kBonus, h.cx, h.top); }
                        sack = std::min(sack, kSackMax);
                        if (streak % kStreakLife == 0 && lives < kLives) { lives++; event(kMended, h.cx, h.top); }
                    }
                    break;
                }
            }
            solid = std::max(solid, solidAt(h, gx));
        }
        if (!gone && g.y <= solid) {
            gone = true; missed++; streak = 0;
            event(kMissed, gx, std::max(solid, (int64_t)0));
        }
        if (!gone) gifts[keep++] = g;
    }
    gifts.resize(keep);
}

std::string Game::step(int input, const std::vector<int64_t>& digests) {
    if (over_) return "the game is over";
    if (input == kGiveUp) {
        if (!p.endless) return "giving up is for endless games, at tick " + std::to_string(t_);
        over_ = true; why_ = "gave up"; t_++;
        return "";
    }
    if (input < -1 || input > kInputMax) return "bad input at tick " + std::to_string(t_);
    for (int64_t c : digests) {
        if (c != nChunks || q_.empty()) return "chunk " + std::to_string(c) + " out of order at tick " + std::to_string(t_);
        q_.erase(q_.begin());
        nChunks++;
    }
    bool drop = false;
    if (input >= 0) {
        dir_ = input % 3;
        const int n = input / 3;
        drop = press_ >= 0 && n != press_;   // the first input only says where the counting starts
        press_ = n;
    }

    // The sleigh: quicker nights steer quicker, so a tower seen in time can be cleared at any speed.
    const int64_t v = speed(), climb = 44 + v / 3;
    const int64_t want = dir_ == kUp ? climb : dir_ == kDown ? -climb : 0, pull = 9 + v / 16;
    vy = want > vy ? std::min(want, vy + pull) : std::max(want, vy - pull);
    x += v;
    y += vy;
    if (y > kMaxY) { y = kMaxY; vy = std::min<int64_t>(vy, 0); }
    if (y < 14 * kU) { y = 14 * kU; vy = std::max<int64_t>(vy, 0); }
    if (cooldown > 0) cooldown--;
    if (shield > 0) shield--;
    if (drop && cooldown == 0 && sack > 0) {
        sack--; cooldown = kCooldown;
        gifts.push_back({ids_++, x * 16, y - 8 * kU, v * 16, 0, y - 8 * kU});
    }
    moveGifts();

    // Birds fly towards you; there are more of them the longer the night gets.
    for (auto& b : birds) b.x -= b.v;
    if (--birdIn_ <= 0) {
        const int64_t every = std::max<int64_t>(36, 180 - pace / 60);
        const int64_t any = 96 + rng.below(158);
        // One in three comes at the height you fly at: no height is safe to stay at.
        const int64_t by = rng.below(3) == 0 ? std::max<int64_t>(96, y / kU) : any;
        const int64_t bv = 10 + rng.below(16);
        birds.push_back({ids_++, x + kAhead, by * kU, bv});
        birdIn_ = every / 2 + rng.below(every);
    }

    // The last present of a membership game is down its chimney: nothing can take the night away any
    // more while the last proofs come in.
    if (!p.endless && delivered >= p.goal) shield = std::max<int64_t>(shield, 1);
    if (shield == 0) {
        for (const auto& h : houses) {
            if (h.x > x + kSleighHalf || h.x + h.w < x - kSleighHalf) continue;
            for (int64_t off = -kSleighHalf; off <= kSleighHalf && shield == 0; off += 7 * kU)
                if (y - kSleighHalfH < solidAt(h, x + off)) crash(x + off, y, h.kind);
            if (shield) break;
        }
    }
    if (shield == 0) {
        for (size_t i = 0; i < birds.size(); i++)
            if (iabs(birds[i].x - x) < kSleighHalf + 5 * kU && iabs(birds[i].y - y) < kSleighHalfH + 5 * kU) {
                const int64_t bx = birds[i].x, by = birds[i].y;
                birds.erase(birds.begin() + (long)i);
                crash(bx, by, kGoose);
                break;
            }
    }

    houses.erase(std::remove_if(houses.begin(), houses.end(), [&](const House& h) { return h.x + h.w < x - kBehind; }), houses.end());
    birds.erase(std::remove_if(birds.begin(), birds.end(), [&](const Bird& b) { return b.x < x - kBehind; }), birds.end());
    build();
    pace++;
    t_++;

    // Every `chunk` presents: one proof, bound to this tick and state.
    if (owed_ >= p.chunk && nChunks + (int64_t)q_.size() < p.chunksNeeded()) {
        const uint32_t h = stateHash32();
        while (owed_ >= p.chunk && nChunks + (int64_t)q_.size() < p.chunksNeeded()) {
            owed_ -= p.chunk;
            if (!p.endless || q_.size() < kOwedMax) q_.push_back({t_, h});
        }
    }
    if (!over_ && !p.endless && nChunks >= p.chunksNeeded() && t_ >= p.minTicks) { over_ = won_ = true; why_ = "goal"; }
    if (!over_ && sack == 0 && gifts.empty() && (p.endless || delivered < p.goal)) { over_ = true; why_ = "the sack is empty"; }
    if (!over_ && t_ >= p.maxTicks) { over_ = true; why_ = "time is up"; }
    return "";
}

uint32_t Game::stateHash32() const {
    uint32_t h = 0x811c9dc5u;
    auto mix = [&](int64_t v) { h = (h ^ (uint32_t)v) * 16777619u; h = (h ^ (uint32_t)((uint64_t)v >> 32)) * 16777619u; };
    for (int64_t v : {t_, nChunks, x, y, vy, pace, lives, shield, cooldown, sack, streak, bestStreak, delivered, missed, crashes, points, bullseyes,
                      (int64_t)dir_, (int64_t)press_, nextX_, nHouses_, sinceTall_, birdIn_, ids_, owed_, (int64_t)q_.size()}) mix(v);
    for (int i = 0; i < 4; i++) mix(rng.s[i]);
    for (const auto& o : houses) for (int64_t v : {o.id, o.x, o.w, (int64_t)o.kind, o.wall, o.ridge, o.cx, o.top, (int64_t)o.smoke, (int64_t)o.look, (int64_t)o.served}) mix(v);
    for (const auto& g : gifts) for (int64_t v : {g.id, g.x16, g.y, g.vx16, g.vy, g.from}) mix(v);
    for (const auto& b : birds) for (int64_t v : {b.id, b.x, b.y, b.v}) mix(v);
    return h;
}

json Game::summary() const {
    return {{"delivered", delivered}, {"missed", missed}, {"crashes", crashes}, {"bestStreak", bestStreak}, {"bullseyes", bullseyes}, {"score", points}, {"chunks", nChunks}};
}

gk::Spec spec() {
    gk::Spec s;
    s.id = "chimney";
    s.rulesVersion = kRulesVersion;
    s.make = [](const std::string& seedHex, const json& params, gk::Limits& lim, std::string& why) -> std::unique_ptr<gk::Game> {
        Params p;
        if (!Params::fromJson(params.is_object() ? params : json::object(), p)) { why = "bad params"; return nullptr; }
        lim.goalChunks = p.chunksNeeded();
        lim.minTicks = p.minTicks;
        lim.maxTicks = p.maxTicks;
        lim.tickHz = kTickHz;
        return std::make_unique<Game>(seedHex, p);
    };
    s.score = [](const gk::Game& gg, int64_t& score) {
        const Game& g = static_cast<const Game&>(gg);
        if (!g.p.endless || !g.over()) return false;
        score = g.points;
        return true;
    };
    s.lowerIsBetter = false;
    s.scoreUnit = "points";
    return s;
}

}
