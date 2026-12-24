#include "bot.h"
#include "chimney.h"
#include <climits>

namespace chimney {

// Where a present let go in this state would land: the house whose chimney takes it, or -1.
static int64_t lands(const Game& g, Gift o) {
    for (int t = 0; t < 90; t++) {
        const int64_t x0 = o.x16, y0 = o.y;
        o.vx16 -= o.vx16 / 128; o.vy = std::max(-kFallMax, o.vy - kGravity);
        o.x16 += o.vx16; o.y += o.vy;
        int64_t solid = 0;
        for (const auto& h : g.houses) {
            if (h.top > 0 && h.kind != kChurch && y0 > h.top && o.y <= h.top) {
                const int64_t at = (x0 + (o.x16 - x0) * (y0 - h.top) / (y0 - o.y)) / 16;
                if (iabs(at - h.cx) <= kMouth - 3 * kU) return h.smoke || h.served ? -1 : h.id;
            }
            solid = std::max(solid, g.solidAt(h, o.x16 / 16));
        }
        if (o.y <= solid) return -1;
    }
    return -1;
}

int bot(const gk::Game& gg) {
    const Game& g = static_cast<const Game&>(gg);
    const int press = std::max(0, g.press());
    // The height: try each direction for a while, then level out, on a copy; no crash first, then as
    // low as is good for aiming.
    int best = kLevel;
    int64_t bestScore = INT64_MIN;
    for (int dir : {kLevel, kUp, kDown}) {
        for (int hold : {5, 14, 26}) {
            Game sim = g;
            sim.shield = 0;
            sim.lives = 9;
            const int64_t c0 = sim.crashes;
            int64_t at = 0;
            for (int t = 0; t < 46 && !sim.over(); t++) {
                sim.step(makeInput(t < hold ? dir : kLevel, press), {});
                if (sim.crashes > c0) { at = t + 1; break; }
            }
            const int64_t score = (at ? -10000000 + at * 100000 : 0) - iabs(sim.y - 140 * kU) - (dir == kLevel ? 0 : 60);
            if (score > bestScore) { bestScore = score; best = dir; }
            if (dir == kLevel) break;
        }
    }
    // The present: now, if a free chimney would take it and none on its way is meant for the same one.
    bool drop = false;
    if (g.press() >= 0 && g.cooldown <= 1 && g.sack > 0) {
        const int64_t id = lands(g, Gift{0, (g.x + g.speed()) * 16, g.y - 8 * kU, g.speed() * 16, 0, 0});
        drop = id >= 0;
        for (const auto& o : g.gifts) if (drop && lands(g, o) == id) drop = false;
    }
    return makeInput(best, press + (drop ? 1 : 0));
}

}
