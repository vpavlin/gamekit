// The bot: pick a target column and rotation by a placement heuristic, then take one step towards it
// each tick (rotate, slide, drop). Everything it reads is the public picture, so the same choices can be
// reproduced by anyone checking the record.
//
// The heuristic is the usual one, in integers: reward cleared lines, punish holes, aggregate height and
// bumpiness. Weights are hundredths, so no floats — the SDK builds this file to WASM too.

#include "bot.h"
#include "stackfall.h"
#include <climits>
#include <cstdint>
#include <vector>

namespace stackfall {

namespace {

struct Plan { int rot, x, score; bool valid; };

bool fits(const Game& g, int x, int y, int rot) {
    const Shape* c = cells(g.pieceType(), rot);
    for (int i = 0; i < 4; i++) {
        const int cx = x + c[i].x, cy = y + c[i].y;
        if (cx < 0 || cx >= kCols || cy >= kRows) return false;
        if (cy < 0) continue;
        if (g.at(cy, cx) != 0) return false;
    }
    return true;
}

// Score a placement: simulate it on a copy of the well.
int scorePlacement(const Game& g, int x, int rot) {
    std::vector<uint8_t> b((size_t)(kCols * kRows));
    for (int r = 0; r < kRows; r++)
        for (int c = 0; c < kCols; c++) b[(size_t)(r * kCols + c)] = (uint8_t)g.at(r, c);

    int y = -4;
    while (fits(g, x, y + 1, rot)) y++;
    if (y < -4) return INT_MIN;
    const Shape* c = cells(g.pieceType(), rot);
    for (int i = 0; i < 4; i++) {
        const int cx = x + c[i].x, cy = y + c[i].y;
        if (cy < 0 || cy >= kRows || cx < 0 || cx >= kCols) return INT_MIN;   // sticks out above the well
        b[(size_t)(cy * kCols + cx)] = 9;
    }

    // Clear full rows, exactly as the rules do.
    int lines = 0;
    for (int r = kRows - 1; r >= 0; r--) {
        bool full = true;
        for (int col = 0; col < kCols; col++)
            if (b[(size_t)(r * kCols + col)] == 0) { full = false; break; }
        if (!full) continue;
        for (int rr = r; rr > 0; rr--)
            for (int col = 0; col < kCols; col++)
                b[(size_t)(rr * kCols + col)] = b[(size_t)((rr - 1) * kCols + col)];
        for (int col = 0; col < kCols; col++) b[(size_t)col] = 0;
        r++;
        lines++;
    }

    int agg = 0, holes = 0, bump = 0, prevH = -1;
    for (int col = 0; col < kCols; col++) {
        int h = 0;
        bool seen = false;
        for (int r = 0; r < kRows; r++) {
            const bool filled = b[(size_t)(r * kCols + col)] != 0;
            if (filled && !seen) { h = kRows - r; seen = true; }
            else if (!filled && seen) holes++;
        }
        agg += h;
        if (prevH >= 0) bump += (h > prevH ? h - prevH : prevH - h);
        prevH = h;
    }
    return 76 * lines - 51 * (agg / 4) - 356 * holes - 18 * bump;
}

Plan bestPlan(const Game& g) {
    Plan best{0, 3, INT_MIN, false};
    for (int rot = 0; rot < 4; rot++)
        for (int x = -2; x < kCols; x++) {
            const int s = scorePlacement(g, x, rot);
            if (s == INT_MIN) continue;
            if (!best.valid || s > best.score || (s == best.score && x < best.x)) best = {rot, x, s, true};
        }
    return best;
}

}  // namespace

int bot(const gk::Game& gg) {
    const Game& g = static_cast<const Game&>(gg);   // the bot is part of the rules' own tests
    // Each decision is a NEW press: the press number is the tick, so a one-shot is never mistaken for
    // the SDK repeating the previous level.
    const Plan p = bestPlan(g);
    // A one-shot needs a press number that changes, or the rules would take it for the SDK repeating the
    // last level; a held direction keeps one number, so the record stays small (a change every tick
    // doubled the size of a won game's record).
    if (!p.valid) return makeInput(kHard, g.tick());     // nowhere good: get it out of the way
    if (g.pieceRot() != p.rot) return makeInput(kRotCw, g.tick());
    if (g.pieceX() < p.x) return makeInput(kRight, 0);
    if (g.pieceX() > p.x) return makeInput(kLeft, 0);
    return makeInput(kHard, g.tick());
}

}
