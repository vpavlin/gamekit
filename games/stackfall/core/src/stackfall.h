#pragma once
// Stackfall, on gamekit (the Logos game SDK). Deterministic by construction: integers only, seeded
// randomness from the game seed (a 7-bag), a fixed 30 Hz tick, and a fixed order of updates. The core
// runs the rules live; the check (the core's own, the gifter's WASM verifier, the Arcade's) replays a
// record with the same code, so a claimed win is provable rather than trusted.
//
// The work: clearing lines earns chunks, a chunk only counts once the player's machine has found its
// proof of work, and a win needs `goal` lines with every chunk of them digested. Topping out is a
// setback: the queued chunks go and the digested ones are cut from the end, so they must be earned
// again with new proofs.

#include <cstdint>
#include <climits>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "game.h"

namespace stackfall {

constexpr int kRulesVersion = 2;   // rules 2: the 7-bag deals all seven (rules 1 skipped each later bag's
                                  // first piece), NEXT looks into the following bag, a held direction
                                  // acts every kRepeat ticks (rules 1: ticks 0,3,4,7,8...) and a new
                                  // direction or press acts at once.
                                  // rules 1: a press is the level until the player does something else,
                                  // the leaderboard is a won game's ticks, summary has ticks/seconds
constexpr int kCols = 10;
constexpr int kRows = 20;              // visible rows; row 0 is the top
constexpr int kPieces = 7;
constexpr int kTickHz = 30;

// One input per tick. The view sends a key state, the host turns it into one of these.
//  0 none · 1 left · 2 right · 3 rotate clockwise · 4 rotate anticlockwise · 5 soft drop
//  6 hard drop · 7 hold · 8 give up (ends the game where it stands, as a recorded input)
constexpr int kNone = 0, kLeft = 1, kRight = 2, kRotCw = 3, kRotCcw = 4, kSoft = 5, kHard = 6, kHold = 7,
              kGiveUp = 8;
// AN INPUT IS action + kActs * pressNumber. The SDK applies an input as a LEVEL — right for a held
// direction, wrong for a one-shot, which then fires on every tick inside one frame's round trip (Václav
// played 0.1.0 and got presses that registered twice, not at all, or skipped). The press number makes the
// two cases distinguishable inside the rules: the same one-shot with the SAME number is the level
// repeating, a different number is a new press. The host counts presses, the bot counts ticks.
constexpr int kActs = 16;
constexpr int kPressMod = 1024;
constexpr int kInputMax = kActs * kPressMod - 1;
inline int makeInput(int act, int64_t press) { return act + kActs * (int)(press & (kPressMod - 1)); }
inline int actOf(int input) { return input % kActs; }

// A held button re-sends its action every kRepeat ticks: the tick is the game's only clock, and a
// button held for 200 ms must move the piece more than once or the game feels broken.
constexpr int64_t kRepeat = 4;

struct Params {
    int64_t goal = 30;        // lines cleared for a win
    int64_t chunk = 5;        // lines per chunk of provable work
    int64_t minTicks = 0;     // a win before this many ticks is refused
    int64_t maxTicks = 36000; // 20 minutes at 30 Hz
    // Endless: no goal, no chunks, no claim — you play until the well fills (or you give up), and the
    // score is the lines you cleared. Every game on gamekit has this and so must this one: a membership
    // is for claiming, not for playing.
    bool endless = false;
    // A claim needs exactly goal/chunk chunks. Endless claims nothing, so it has no ceiling — but it does
    // keep digesting, because the score it posts has to cost something to fake.
    int64_t chunksNeeded() const { return endless ? INT64_MAX / 2 : (goal + chunk - 1) / chunk; }
    static Params endlessDefaults() {
        Params p;
        p.endless = true;
        p.goal = 0;
        p.chunk = 5;
        p.minTicks = 0;
        p.maxTicks = 216000;   // two hours: an endless game ends when the well fills, not on a clock
        return p;
    }
    nlohmann::json toJson() const;
    static bool fromJson(const nlohmann::json& j, Params& out);
};

// A piece in its box: type 0..6 (I, J, L, O, S, T, Z), rotation 0..3, and the four cells that are
// filled, as offsets (dx, dy) in a 4x4 box with (0,0) at its top-left.
struct Shape { int8_t x, y; };
const Shape* cells(int type, int rot);   // 4 cells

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

    // For the picture (the view draws; it never decides anything).
    int at(int row, int col) const { return board[(size_t)(row * kCols + col)]; }
    int pieceType() const { return type; }
    int pieceRot() const { return rot; }
    int pieceX() const { return px; }
    int pieceY() const { return py; }
    int holdType() const { return hold; }
    // The i-th piece after the current one: this bag's rest, then the next bag (already shuffled).
    int nextType(int i) const {
        const size_t k = bagPos + (size_t)i;
        return k < bag.size() ? bag[k] : nextBag[(k - bag.size()) % nextBag.size()];
    }
    int64_t lines() const { return linesCleared; }
    int64_t dealt() const { return dealt_; }          // pieces drawn from the bags so far (the first included)
    int lastDealt() const { return lastDealt_; }      // the type of the last one drawn
    // Accepted one-shots (rotate, hard drop, hold). "Ten taps are ten actions" is proved on this counter:
    // cells cannot prove it, because a 20-row well tops out after five pieces.
    int64_t oneShots() const { return oneShotsApplied; }
    int64_t level() const { return 1 + linesCleared / 10; }
    int64_t score() const { return scorePoints; }
    int64_t goalLines() const { return p.goal; }
    int64_t chunkLines() const { return p.chunk; }
    int64_t pending() const { return (int64_t)q_.size(); }
    bool canHold() const { return !heldThisPiece; }
    bool isEndless() const { return p.endless; }

  private:
    void shuffle(std::vector<int>& b);
    int draw();                          // the next piece out of the bag
    bool collide(int x, int y, int t, int r) const;
    void spawn(int t);
    void lockPiece();
    void clearLines();

    Params p;
    gk::Rng rng;
    std::vector<uint8_t> board;          // kCols * kRows, 0 empty, 1..7 the piece that settled there
    std::vector<int> bag;                // the 7-bag, in draw order
    std::vector<int> nextBag;            // the one after it, shuffled ahead so NEXT can show it
    size_t bagPos = 0;                   // the next piece to draw from `bag`
    int64_t dealt_ = 0;                  // for tests and the view; follows from the state, so not hashed
    int lastDealt_ = -1;

    int type = 0, rot = 0, px = 0, py = 0;
    int hold = -1;
    bool heldThisPiece = false;

    int64_t t_ = 0, linesCleared = 0, scorePoints = 0, deaths = 0;
    int64_t oneShotsApplied = 0;
    int64_t fallTicks = 0;               // ticks since the piece last moved down
    int lastInput = kNone;
    int repeatTicks = 0;                 // ticks left until a held direction acts again; 0 = not held
    int repeatAct = kNone;               // the direction being held, and its press number
    int64_t repeatPress = -1;
    int64_t lastShotPress = -1;   // the press number of the last one-shot that was applied

    std::vector<gk::Queued> q_;
    std::vector<gk::Queued> digested;

    bool over_ = false, won_ = false;
    std::string why_;
};

gk::Spec spec();

}
