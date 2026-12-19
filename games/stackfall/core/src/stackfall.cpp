// Stackfall's rules. See stackfall.h for the shape of the contract with gamekit.
//
// Determinism notes that cost real bugs elsewhere in this SDK, so they are written down here:
//  * one random draw per statement — `f(rng.below(3), rng.below(5))` is read right-to-left by GCC and
//    left-to-right by Clang, and the WASM verifier would then disagree with the native build;
//  * integers only, no floats, no clocks, no globals that survive a game;
//  * `-1` as an input means "the same input as the last tick", every bit of it.

#include "stackfall.h"
#include <algorithm>
#include <cstdio>
#include <cstring>

using nlohmann::json;

namespace stackfall {

namespace {

// The seven pieces, four rotations each, as offsets in a 4x4 box. Written out rather than rotated at
// run time, because a rotation rule that is a computation invites a rounding difference.
constexpr Shape kShapes[kPieces][4][4] = {
    // I
    {{{0, 1}, {1, 1}, {2, 1}, {3, 1}}, {{2, 0}, {2, 1}, {2, 2}, {2, 3}},
     {{0, 2}, {1, 2}, {2, 2}, {3, 2}}, {{1, 0}, {1, 1}, {1, 2}, {1, 3}}},
    // J
    {{{0, 0}, {0, 1}, {1, 1}, {2, 1}}, {{1, 0}, {2, 0}, {1, 1}, {1, 2}},
     {{0, 1}, {1, 1}, {2, 1}, {2, 2}}, {{1, 0}, {1, 1}, {0, 2}, {1, 2}}},
    // L
    {{{2, 0}, {0, 1}, {1, 1}, {2, 1}}, {{1, 0}, {1, 1}, {1, 2}, {2, 2}},
     {{0, 1}, {1, 1}, {2, 1}, {0, 2}}, {{0, 0}, {1, 0}, {1, 1}, {1, 2}}},
    // O — the same in every rotation
    {{{1, 0}, {2, 0}, {1, 1}, {2, 1}}, {{1, 0}, {2, 0}, {1, 1}, {2, 1}},
     {{1, 0}, {2, 0}, {1, 1}, {2, 1}}, {{1, 0}, {2, 0}, {1, 1}, {2, 1}}},
    // S
    {{{1, 0}, {2, 0}, {0, 1}, {1, 1}}, {{1, 0}, {1, 1}, {2, 1}, {2, 2}},
     {{1, 1}, {2, 1}, {0, 2}, {1, 2}}, {{0, 0}, {0, 1}, {1, 1}, {1, 2}}},
    // T
    {{{1, 0}, {0, 1}, {1, 1}, {2, 1}}, {{1, 0}, {1, 1}, {2, 1}, {1, 2}},
     {{0, 1}, {1, 1}, {2, 1}, {1, 2}}, {{1, 0}, {0, 1}, {1, 1}, {1, 2}}},
    // Z
    {{{0, 0}, {1, 0}, {1, 1}, {2, 1}}, {{2, 0}, {1, 1}, {2, 1}, {1, 2}},
     {{0, 1}, {1, 1}, {1, 2}, {2, 2}}, {{1, 0}, {0, 1}, {1, 1}, {0, 2}}},
};

// Wall kicks, tried in this order: as-is, one left, one right, two left, two right, one up. Enough to
// make a rotation in a narrow slot work; a deterministic order, so the check agrees.
constexpr int kKicks[6][2] = {{0, 0}, {-1, 0}, {1, 0}, {-2, 0}, {2, 0}, {0, -1}};

// Points for 1, 2, 3 or 4 lines at once, times the level.
constexpr int kLinePoints[5] = {0, 100, 300, 500, 800};
constexpr int kHardDropPoint = 2, kSoftDropPoint = 1;

}  // namespace

const Shape* cells(int type, int rot) { return kShapes[type][rot & 3]; }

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
           get("minTicks", o.minTicks, 0, 1000000) && get("maxTicks", o.maxTicks, 1, 10000000) &&
           o.minTicks <= o.maxTicks;   // else no claim game could ever be won, and nothing would say why
}

Game::Game(const std::string& seedHex, const Params& params) : p(params) {
    rng.seed(seedHex);
    board.assign((size_t)(kCols * kRows), 0);
    // A 7-bag: each piece once per bag, so no run of six S-pieces, and the same bag everywhere.
    bag.resize(kPieces);
    for (int i = 0; i < kPieces; i++) bag[(size_t)i] = i;
    shuffle(bag);
    nextBag = bag;
    shuffle(nextBag);
    bagPos = 0;
    const int first = draw();
    spawn(first);
}

void Game::shuffle(std::vector<int>& b) {
    // Fisher-Yates over the 7 pieces: one draw per statement, into a named variable.
    for (int i = kPieces - 1; i > 0; i--) {
        const int64_t r = rng.below(i + 1);
        const int j = (int)r;
        const int tmp = b[(size_t)i];
        b[(size_t)i] = b[(size_t)j];
        b[(size_t)j] = tmp;
    }
}

int Game::draw() {
    const int t = bag[bagPos];
    bagPos++;
    dealt_++;
    lastDealt_ = t;
    if (bagPos == bag.size()) {   // this bag is dealt: the next one (all seven of it) takes over
        bag = nextBag;
        shuffle(nextBag);
        bagPos = 0;
    }
    return t;
}

bool Game::collide(int x, int y, int t, int r) const {
    const Shape* c = cells(t, r);
    for (int i = 0; i < 4; i++) {
        const int cx = x + c[i].x, cy = y + c[i].y;
        if (cx < 0 || cx >= kCols || cy >= kRows) return true;
        if (cy < 0) continue;   // above the well: empty by definition
        if (board[(size_t)(cy * kCols + cx)] != 0) return true;
    }
    return false;
}

void Game::spawn(int t) {
    type = t;
    rot = 0;
    px = 3;
    py = 0;
    fallTicks = 0;
    heldThisPiece = false;
    // A piece that cannot be placed at the top: the well is full.
    if (collide(px, py, type, rot)) {
        over_ = true;
        won_ = false;
        why_ = "topped out";
        deaths++;
    }
}

void Game::lockPiece() {
    const Shape* c = cells(type, rot);
    for (int i = 0; i < 4; i++) {
        const int cx = px + c[i].x, cy = py + c[i].y;
        if (cy < 0 || cy >= kRows || cx < 0 || cx >= kCols) continue;
        board[(size_t)(cy * kCols + cx)] = (uint8_t)(type + 1);
    }
    clearLines();
    // The next piece comes out of the bag; a new bag is shuffled when it runs out.
    const int nxt = draw();
    spawn(nxt);
}

void Game::clearLines() {
    int cleared = 0;
    for (int row = kRows - 1; row >= 0; row--) {
        bool full = true;
        for (int col = 0; col < kCols; col++)
            if (board[(size_t)(row * kCols + col)] == 0) { full = false; break; }
        if (!full) continue;
        // Shift everything above down by one.
        for (int r = row; r > 0; r--)
            for (int col = 0; col < kCols; col++)
                board[(size_t)(r * kCols + col)] = board[(size_t)((r - 1) * kCols + col)];
        for (int col = 0; col < kCols; col++) board[(size_t)col] = 0;
        row++;          // the row that just moved down has to be looked at again
        cleared++;
    }
    if (cleared > 0) {
        linesCleared += cleared;
        const int64_t lvl = 1 + linesCleared / 10;
        scorePoints += (int64_t)kLinePoints[cleared] * lvl;
    }
}

std::string Game::step(int input, const std::vector<int64_t>& digests) {
    if (over_) return "the game is over";
    if (input != -1 && (input < 0 || input > kInputMax)) return "bad input at tick " + std::to_string(t_);
    const int raw = input == -1 ? lastInput : input;
    if (input != -1) lastInput = input;
    const int in = actOf(raw);
    const int64_t press = raw / kActs;
    if (input != -1 && in > kGiveUp) return "bad action " + std::to_string(in) + " at tick " + std::to_string(t_);

    if (in == kGiveUp) {
        if (!p.endless) return "giving up is for endless games, at tick " + std::to_string(t_);
        over_ = true;
        won_ = false;
        why_ = "gave up";
        q_.clear();     // the proofs being searched for are lost with the work
        t_++;
        return "";
    }

    // Proofs arriving: they must be the head of the queue, and the work must exist.
    for (int64_t c : digests) {
        if (c != (int64_t)digested.size()) return "chunk " + std::to_string(c) + " out of order at tick " + std::to_string(t_);
        if (q_.empty()) return "chunk " + std::to_string(c) + " with nothing to digest at tick " + std::to_string(t_);
        digested.push_back(q_.front());
        q_.erase(q_.begin());
    }

    // Repeat: a held button acts every kRepeat ticks, a fresh press acts at once. A one-shot acts only
    // when its PRESS NUMBER is one we have not applied yet — the SDK will keep handing us the same level
    // for the ticks inside a frame's round trip, and those ticks are the same press, not a second one.
    // A held direction acts on its first tick and then every kRepeat ticks (0, 4, 8, ...); another
    // direction, or the same one pressed again (a new press number), is a fresh press and acts at once.
    bool act = false;
    if (in == kNone) {
        repeatTicks = 0;
    } else if (in == kHard || in == kRotCw || in == kRotCcw || in == kHold) {
        if (press != lastShotPress) { act = true; lastShotPress = press; oneShotsApplied++; }
    } else if (in == kLeft || in == kRight || in == kSoft) {
        if (repeatTicks == 0 || in != repeatAct || press != repeatPress) {
            act = true;
            repeatTicks = (int)kRepeat;
            repeatAct = in;
            repeatPress = press;
        } else if (--repeatTicks == 0) {
            act = true;
            repeatTicks = (int)kRepeat;
        }
    }

    int softPoints = 0;
    if (act) {
        switch (in) {
            case kLeft:
                if (!collide(px - 1, py, type, rot)) px--;
                break;
            case kRight:
                if (!collide(px + 1, py, type, rot)) px++;
                break;
            case kRotCw:
            case kRotCcw: {
                const int nr = in == kRotCw ? (rot + 1) & 3 : (rot + 3) & 3;
                for (int k = 0; k < 6; k++) {
                    const int nx = px + kKicks[k][0], ny = py + kKicks[k][1];
                    if (!collide(nx, ny, type, nr)) { px = nx; py = ny; rot = nr; break; }
                }
                break;
            }
            case kHold: {
                if (!heldThisPiece) {
                    const int was = type;
                    if (hold < 0) {
                        hold = was;
                        const int nxt = draw();
                        spawn(nxt);
                    } else {
                        const int h = hold;
                        hold = was;
                        spawn(h);
                    }
                    heldThisPiece = true;
                }
                break;
            }
            case kHard: {
                int dropped = 0;
                while (!collide(px, py + 1, type, rot)) { py++; dropped++; }
                scorePoints += (int64_t)dropped * kHardDropPoint;
                lockPiece();
                break;
            }
            case kSoft:
                if (!collide(px, py + 1, type, rot)) { py++; softPoints = kSoftDropPoint; }
                break;
            default: break;
        }
        if (softPoints) scorePoints += softPoints;
    }

    // Gravity, its interval shrinking with the level.
    if (!over_) {
        const int64_t interval = std::max<int64_t>(3, 18 - (level() - 1) * 2);
        fallTicks++;
        if (fallTicks >= interval) {
            fallTicks = 0;
            if (!collide(px, py + 1, type, rot)) py++;
            else lockPiece();
        }
    }

    t_++;

    // Lines cleared since the queue last moved: every whole `chunk` of them is work waiting for its
    // proof, bound to this tick and to this state so no proof can be searched for in advance.
    if (!over_) {
        // ALL of the work that is already earned goes into the queue, in one step, bound to the same
        // tick and state — the same contract Bubble's digestion uses. A single push per tick was wrong
        // in an instructive way: clearing four lines can cross a chunk boundary AND reach the goal in
        // one step, and then the win arrived holding one chunk fewer than the claim promises, so the
        // check refused it ("a win must hold exactly the goal's chunks").
        int64_t earned = (int64_t)digested.size() + (int64_t)q_.size();
        // In endless the queue is UNCAPPED: no claim is made, but every chunk you earn is work a checker
        // can demand, so an endless score is not free to invent.
        if ((p.endless || earned < p.chunksNeeded()) && linesCleared >= (earned + 1) * p.chunk) {
            const uint32_t h = stateHash32();
            while ((p.endless || earned < p.chunksNeeded()) && linesCleared >= (earned + 1) * p.chunk) {
                q_.push_back({t_, h});
                earned++;
            }
        }
    }

    // A win is DIGESTED work, not the lines that promised it: the last chunk of a game is earned on the
    // very step the goal is reached, and its proof has not arrived yet. Winning on the line count ended
    // the game holding one chunk fewer than the claim promises, and the check refused it — correctly.
    if (!over_ && !p.endless && linesCleared >= p.goal && (int64_t)digested.size() >= p.chunksNeeded() &&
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
    mix(t_); mix(type); mix(rot); mix(px); mix(py); mix(hold); mix(linesCleared); mix(scorePoints);
    mix((int64_t)digested.size()); mix((int64_t)q_.size()); mix(fallTicks); mix(lastInput);
    for (int i = 0; i < 4; i++) mix(rng.s[i]);
    for (uint8_t v : board) mix(v);
    for (int v : bag) mix(v);
    for (int v : nextBag) mix(v);
    mix((int64_t)bagPos);
    mix(repeatTicks); mix(repeatAct); mix(repeatPress); mix(lastShotPress);
    return h;
}

json Game::summary() const {
    json j = {{"lines", linesCleared}, {"score", scorePoints}, {"level", level()},
              {"chunks", (int64_t)digested.size()}, {"deaths", deaths},
              {"ticks", t_}, {"seconds", t_ / kTickHz}, {"endless", p.endless}};
    if (p.endless) j["lines"] = linesCleared;   // endless scores the lines you cleared
    return j;
}

gk::Spec spec() {
    gk::Spec s;
    s.id = "stackfall";
    s.rulesVersion = kRulesVersion;
    s.make = [](const std::string& seedHex, const json& params, gk::Limits& lim, std::string& why)
        -> std::unique_ptr<gk::Game> {
        Params p;
        if (!Params::fromJson(params.is_object() ? params : json::object(), p)) { why = "bad params"; return nullptr; }
        lim.goalChunks = p.chunksNeeded();
        lim.minTicks = p.minTicks;
        lim.maxTicks = p.maxTicks;
        lim.tickHz = kTickHz;
        return std::make_unique<Game>(seedHex, p);
    };
    // ONLY ENDLESS IS SCORED — the same shape as Bubble, and the repo's convention: a claim game is a CLAIM,
    // not a score, and a board has one ordering so it cannot hold two modes. The endless score is the lines
    // you cleared; Board::better breaks a tie by ticks, so among equal lines the faster game wins. A claim
    // game's time is still in its summary and on the end screen, it is just not ranked.
    s.score = [](const gk::Game& gg, int64_t& score) {
        const Game& g = static_cast<const Game&>(gg);
        if (!g.isEndless() || !g.over()) return false;
        score = g.lines();
        return true;
    };
    s.lowerIsBetter = false;
    s.scoreUnit = "lines";
    return s;
}

}
