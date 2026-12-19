// The bot's aiming. It is compiled into the native tests only (the WASM verifier carries the rules
// alone), so std::atan2 is fair game here; its decisions are recorded as inputs either way, and the
// check replays the record, not the bot.
//
// Its manners matter as much as its aim: the record carries every input CHANGE, so the bot turns in
// deliberate bursts, holds the fire key instead of tapping it, keeps one target until it is gone, and
// does not flicker between modes at a threshold — a flickering bot loses twice, once to the rocks and
// once to the claim's size limit.
//
// The modes, in priority order: FLEE (a rock is close: nose away, thrust), BRAKE (drifting fast
// inside the fight range: shots would sail wide), APPROACH (the rock is out of shot range), ENGAGE
// (aim at the lead point, fire when the nose is on it — a 9-unit rock at 240 units is a 2° window,
// and the rules turn 8 units a tick, so the bot waits for the lead point to wander into the window
// instead of chasing it).
#include "bot.h"
#include "rockcracker.h"
#include <cmath>
#include <cstdint>
#ifdef ROCKCRACKER_BOT_TRACE
#include <cstdio>
#define BTRACE(...) std::fprintf(stderr, __VA_ARGS__)
#else
#define BTRACE(...) ((void)0)
#endif

namespace rockcracker {

namespace {

const double kTwoPi = 6.283185307179586;

// The angle to a point, in angle units (0..255, 0 = up, clockwise) — the same convention as
// kDirX/kDirY in the rules.
int angleTo(int dx, int dy) {
    const double a = std::atan2((double)dx, -(double)dy);
    int u = (int)std::llround(a * 256.0 / kTwoPi);
    return ((u % 256) + 256) % 256;
}

// The shortest signed turn from one angle to another, in angle units.
int turnTo(int from, int to) {
    int d = to - from;
    while (d > 128) d -= 256;
    while (d < -128) d += 256;
    return d;
}

}  // namespace

int bot(const gk::Game& g) {
    // State across ticks: a new game is the only reset a tick counter can give.
    static int64_t lastTick = -1;
    static bool fleeing = false;
    static bool haveTarget = false;
    static bool approaching = false;
    static bool braking = false;
    static int64_t progTick = -1, progDist = -1, coastUntil = -1;   // the frozen-chase breaker below
    static int tx = 0, ty = 0;   // the target rock's position last tick (it drifts; we follow it)
    if (g.tick() < lastTick) {
        fleeing = false; haveTarget = false; approaching = false; braking = false;
        progTick = -1; progDist = -1; coastUntil = -1;
    }
    lastTick = g.tick();

    const Game& ga = static_cast<const Game&>(g);
    // Endless is a test session for the bot, not a career: after five minutes it gives up through the
    // recorded input, so an endless record stays inside the kit's size limits. A claim game is never
    // given up on — the rules refuse it there — and isEndless() tells the two apart.
    if (ga.isEndless() && g.tick() > 9000) return kGiveUp;
    if (ga.over() || !ga.shipAlive() || ga.rocks().empty()) return 0;   // dead: wait for the respawn

    // The rules live in Q6 (rules 2); the bot's geometry speaks world units, as it always did, so the
    // rocks are converted once per tick and everything below reads units. The drift stays Q6: the
    // lead point multiplies it by ticks and divides by 64, exactly as before.
    struct RU { int x, y, vx, vy; uint8_t size; };
    std::vector<RU> rs;
    rs.reserve(ga.rocks().size());
    for (const Rock& r : ga.rocks()) rs.push_back({toUnit(r.x), toUnit(r.y), r.vx, r.vy, r.size});

    // Follow the target while it is still there (a rock drifts at most 4 units a tick, so 40 is
    // generous); pick the rock nearest the ship when it is gone. Keeping one target matters: two
    // equidistant rocks would flip the aim back and forth, and every flip is a record byte.
    int ti = -1;
    if (haveTarget) {
        int64_t bd = -1;
        for (size_t i = 0; i < rs.size(); i++) {
            const int64_t px = rs[i].x - tx, py = rs[i].y - ty;
            const int64_t d2 = px * px + py * py;
            if (bd < 0 || d2 < bd) { bd = d2; ti = (int)i; }
        }
        if (ti >= 0 && bd > 40 * 40) ti = -1;   // nothing near the old spot: the target is gone
    }
    if (ti < 0) {
        int64_t bd = -1;
        for (size_t i = 0; i < rs.size(); i++) {
            int dx = rs[i].x - ga.shipX();
            int dy = rs[i].y - ga.shipY();
            if (dx > kWorldW / 2) dx -= kWorldW;
            if (dx < -kWorldW / 2) dx += kWorldW;
            if (dy > kWorldH / 2) dy -= kWorldH;
            if (dy < -kWorldH / 2) dy += kWorldH;
            const int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;
            if (bd < 0 || d2 < bd) { bd = d2; ti = (int)i; }
        }
    }
    if (ti < 0) return 0;
    haveTarget = true;
    tx = rs[ti].x;
    ty = rs[ti].y;

    // The target's offset from the ship, the short way round the torus.
    int tdx = tx - ga.shipX();
    int tdy = ty - ga.shipY();
    if (tdx > kWorldW / 2) tdx -= kWorldW;
    if (tdx < -kWorldW / 2) tdx += kWorldW;
    if (tdy > kWorldH / 2) tdy -= kWorldH;
    if (tdy < -kWorldH / 2) tdy += kWorldH;
    const int64_t tdist = (int64_t)std::sqrt((int64_t)tdx * tdx + (int64_t)tdy * tdy);

    // The NEAREST rock decides when to flee — the tracked target may be a distant one while a
    // rock drifts silently toward the ship's nose.
    int64_t nearD2 = -1;
    int ndx = 0, ndy = 0;
    for (size_t i = 0; i < rs.size(); i++) {
        int dx = rs[i].x - ga.shipX();
        int dy = rs[i].y - ga.shipY();
        if (dx > kWorldW / 2) dx -= kWorldW;
        if (dx < -kWorldW / 2) dx += kWorldW;
        if (dy > kWorldH / 2) dy -= kWorldH;
        if (dy < -kWorldH / 2) dy += kWorldH;
        const int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;
        if (nearD2 < 0 || d2 < nearD2) { nearD2 = d2; ndx = dx; ndy = dy; }
    }
    const int64_t nearD = (int64_t)std::sqrt((double)nearD2);

    // Back off with hysteresis: flee inside 110, carry on until 190 — no flicker at the line. But
    // only while the swarm is still a swarm: with two rocks or fewer every rock is slower than the
    // ship (224 against 192), so fleeing one would only chase the fight it should be picking — the
    // nose points away, the guns stay cold, and the wave never ends.
    const bool swarm = rs.size() >= 3;
    if (fleeing) { if (nearD > 190 || !swarm) fleeing = false; }
    else if (nearD < 110 && swarm) fleeing = true;

    int keys = 0;
    if (fleeing) {
        // Sample sixteen headings and keep the one whose position 150 units on keeps the greatest
        // clearance from EVERY rock — "away from the nearest" alone walks into swarms, and a
        // repulsion field alone wanders in potential wells. A small bias rewards heading that
        // opens distance from the nearest rock right now.
        int bestDir = 0;
        int64_t bestScore = -1;
        for (int kk = 0; kk < 16; kk++) {
            const int a = kk * 16;
            int px = ga.shipX() + (int)kDirX[a] * 150 / 256;
            int py = ga.shipY() + (int)kDirY[a] * 150 / 256;
            px = ((px % kWorldW) + kWorldW) % kWorldW;
            py = ((py % kWorldH) + kWorldH) % kWorldH;
            int64_t minD2 = INT64_MAX;
            for (size_t i = 0; i < rs.size(); i++) {
                int dx = rs[i].x - px;
                int dy = rs[i].y - py;
                if (dx > kWorldW / 2) dx -= kWorldW;
                if (dx < -kWorldW / 2) dx += kWorldW;
                if (dy > kWorldH / 2) dy -= kWorldH;
                if (dy < -kWorldH / 2) dy += kWorldH;
                const int64_t d2 = (int64_t)dx * dx + (int64_t)dy * dy;
                if (d2 < minD2) minD2 = d2;
            }
            const int64_t bias = ((int64_t)(-ndx) * kDirX[a] + (int64_t)(-ndy) * kDirY[a]) / 16;
            const int64_t score = minD2 * 4 + bias;
            if (score > bestScore) { bestScore = score; bestDir = a; }
        }
        keys |= kThrust;
        const int diff = turnTo(ga.shipAngle(), bestDir);
        if (diff > 3) keys |= kRotR;
        else if (diff < -3) keys |= kRotL;
        BTRACE("t=%lld FLEE near=%lld v=(%d,%d) a=%d dir=%d ship=(%d,%d) nrocks=%zu in=%d\n",
               (long long)g.tick(), (long long)nearD, ga.shipVX(), ga.shipVY(), ga.shipAngle(),
               bestDir, ga.shipX(), ga.shipY(), rs.size(), keys);
        return keys;
    }

    // Lead the target: a shot takes tdist/7 ticks to arrive, and rocks drift up to 3.5 units a tick.
    const int64_t tt = tdist / 7 + 2;
    const int pdx = tdx + ga.rocks()[ti].vx * (int)tt / 64;
    const int pdy = tdy + ga.rocks()[ti].vy * (int)tt / 64;
    const int aim = angleTo(pdx, pdy);
    const int diff = turnTo(ga.shipAngle(), aim);

    // How close to get before opening fire: a 3-unit aim error is ~12 units wide at 160, which is
    // the whole margin a small rock (r=12) has — so small rocks are worth closing on, large ones
    // are not (they are hit squares away).
    const int closeAt = rs[ti].size == 1 ? 170 : 240;

    // Move to keep the fight at arm's length: away when too close, toward when too far, and a brake
    // on the drift when near enough that a drifting shot would sail wide (a shot keeps the ship's
    // drift). Between the lines the ship coasts, which is when the aim is best.
    const int64_t speed2 = (int64_t)ga.shipVX() * ga.shipVX() + (int64_t)ga.shipVY() * ga.shipVY();
    // Hysteresis on both lines, or the ship oscillates across them and every crossing is two record
    // bytes: brake starts above 96 inside the fight range, and only lets go below 64 or out of it.
    if (!braking && speed2 > 96 * 96 && tdist < 200) braking = true;
    else if (braking && (speed2 < 64 * 64 || tdist > 240)) braking = false;
    if (braking) {
        keys |= kThrust;                       // drifting fast in the fight range: brake, or the
        const int brake = angleTo(-ga.shipVX(), -ga.shipVY());   // shots go wide
        const int bd = turnTo(ga.shipAngle(), brake);
        if (bd > 4) keys |= kRotR;
        else if (bd < -4) keys |= kRotL;
        BTRACE("t=%lld BRAKE td=%lld v=(%d,%d) in=%d\n", (long long)g.tick(), (long long)tdist, ga.shipVX(), ga.shipVY(), keys);
        return keys;   // no firing while braking: the shots would sail wide
    }
    // The same for the approach line: start closing 25 units outside it, stop 25 inside.
    if (!approaching && tdist > closeAt + 25) approaching = true;
    else if (approaching && tdist < closeAt - 25) approaching = false;

    // The frozen chase: rules 1 quantised motion to whole units a tick, so a ship and a rock could
    // share the SAME integer velocity — a pursuit that closes at nothing, forever, past shot range.
    // Rules 2 (Q6) make that near-impossible, but the detector stays as a safety net: progress is
    // tracked while closing; four seconds without improvement buys thirty ticks of coasting, and
    // friction walks the ship's velocity off the rock's — the geometry breaks, the chase resumes
    // from a new angle, and the rock that could not be caught can be shot.
    if (tdist > closeAt) {
        if (progDist < 0 || tdist < progDist) { progDist = tdist; progTick = g.tick(); }
        else if (g.tick() - progTick > 120 && g.tick() > coastUntil) {
            coastUntil = g.tick() + 30; progTick = g.tick(); progDist = -1;
            BTRACE("t=%lld STALL coast td=%lld\n", (long long)g.tick(), (long long)tdist);
        }
    } else { progDist = -1; }
    if (g.tick() < coastUntil) {
        keys = 0;
        if (diff > 4) keys |= kRotR;
        else if (diff < -4) keys |= kRotL;
        if (std::abs(diff) <= 4 && tdist < 330) keys |= kFire;   // the shot flies anyway
        BTRACE("t=%lld COAST td=%lld v=(%d,%d) in=%d\n", (long long)g.tick(), (long long)tdist,
               ga.shipVX(), ga.shipVY(), keys);
        return keys;
    }

    if (approaching) {
        keys |= kThrust;                       // out of range: close it (a shot flies ~350)
        if (diff > 4) keys |= kRotR;
        else if (diff < -4) keys |= kRotL;
    }

    // Turn the shortest way, with a dead band, and fire when the nose is on the lead point — but
    // only near enough that a 2-unit aim error stays inside the smallest rock. Held, with the
    // rules' own cooldown: a stream of shots costs no extra record bytes.
    // The rotation line sits one step outside the fire window (turn while |diff| > 4, fire at
    // |diff| <= 3): a line inside the window would chatter across it a tick at a time — a rotation
    // step is 8 units, so the nose lands either side of any inner line and flips the key every tick.
    if (diff > 4) keys |= kRotR;
    else if (diff < -4) keys |= kRotL;
    // The fire window IS the dead band — every state must either turn or shoot, or the bot can stall
    // between the two. A tighter fire window leaves |diff| == 4 as a no-man's-land: no turn (the band
    // is wider), no shot (the window is narrower) — and an aim parked four units off the nose, which
    // a stationary rock's lead point does, freezes the bot for the rest of the game. The range is the
    // shot's own reach, not the rock's comfort zone: step6() quantises motion to whole units a tick,
    // so a ship and a rock can end up with the SAME integer velocity — a chase frozen at a constant
    // distance forever. A rock at that standoff is still killable from where it stands (the shot flies
    // ~350 and inherits the ship's drift), and the stream of held shots turns a few-percent hit into
    // a kill. A four-unit error is ~14 units wide at 170 — inside every rock but the smallest at the
    // far edge of the stream, and the stream is held: the misses cost ticks, not record bytes.
    if (std::abs(diff) <= 4 && tdist < 330) keys |= kFire;
    BTRACE("t=%lld ENG td=%lld sz=%d diff=%d aim=%d a=%d in=%d\n", (long long)g.tick(), (long long)tdist,
           rs[ti].size, diff, aim, ga.shipAngle(), keys);
    return keys;
}

}