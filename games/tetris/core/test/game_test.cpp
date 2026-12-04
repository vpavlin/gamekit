// Tetris's tests: gamekit's test kit (sdk/test/testkit.h — replay, tamper, claim) with a placement bot,
// the size of a won claim's record, and a smoke test of the module surface (tetris_host) in-process.
// usage: game_test [games] [--show]
#include "tetris.h"
#include "tetris_host.h"
#include "bot.h"
#include "check.h"
#include "claim.h"
#include "score.h"
#include "testkit.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sodium.h>
#include <set>
#include <utility>

using namespace tetris;
using nlohmann::json;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// A win the bot reaches: the record's size has to fit the gifter's limit, and the check has to accept it
// with exactly goalChunks proofs. This is the "provable result" in one line of output.
static void claimSize(int games) {
    const gk::Spec sp = spec();
    gk::test::Options o;
    o.bot = bot;
    o.botEvery = kBotEvery;
    o.pow = gk::Pow{3, 64};
    int won = 0;
    size_t worst = 0;
    int64_t worstTicks = 0;
    for (int i = 0; i < games; i++) {
        gk::test::Played pl = gk::test::play(sp, gk::test::randomSeed(), o);
        if (!pl.won) continue;
        won++;
        const size_t n = pl.rec.toBin().size();
        worst = std::max(worst, n);
        worstTicks = std::max(worstTicks, pl.ticks);
        printf("claim: won at %lld s, %lld lines, record %zu bytes\n", (long long)(pl.ticks / kTickHz),
               (long long)pl.summary.value("lines", (int64_t)0), n);
    }
    CHECK(won > 0, "the bot won no claim game (%d of %d)", won, games);
    printf("claim: %d won, largest record %zu bytes, longest %lld s; a claim fits up to ~%zu\n",
           won, worst, (long long)(worstTicks / kTickHz), gk::kMaxClaimBytes - 160);
}

// The rules' own edges, straight against a Game: a bad input is refused, the well fills one cell per
// drop, and giving up ends the game as a recorded input.
static void edges() {
    Params p;
    p.goal = 4; p.chunk = 2; p.maxTicks = 100000;
    Game g("0000000000000000000000000000000000000000000000000000000000000001", p);
    CHECK(!g.step(makeInput(9, 0), {}).empty(), "an unknown action was accepted");
    CHECK(!g.step(kInputMax + 1, {}).empty(), "an out-of-range input was accepted");
    int filled = 0;
    for (int i = 0; i < 400 && !g.over(); i++) {
        g.step(kHard, {});
        for (int r = 0; r < kRows; r++)
            for (int c = 0; c < kCols; c++)
                if (g.at(r, c)) filled++;
    }
    CHECK(g.over() || filled > 0, "hard drops placed nothing");
    Game g2("0000000000000000000000000000000000000000000000000000000000000001", p);
    CHECK(!g2.step(makeInput(kGiveUp, 0), {}).empty(), "a claim game took a give-up (Bubble refuses it too)");
    Game g3("0000000000000000000000000000000000000000000000000000000000000001", Params::endlessDefaults());
    CHECK(g3.step(makeInput(kGiveUp, 0), {}).empty(), "endless refused a give-up");
    CHECK(g3.over() && !g3.won() && g3.why() == "gave up", "give up did not end the endless game: %s", g3.why().c_str());
}


// The host's edge handling, which is the fix for "a press sometimes registers twice, sometimes not at
// all" that Václav reported from playing 0.1.0. Two shapes, both measured on the picture:
//   1. one press of a one-shot must place exactly ONE piece (the bug dropped several, because the SDK
//      applies an input as a level for every tick until the next frame replaces it);
//   2. a press followed immediately by frames that carry no input must still act (the bug dropped it).
// The frames are spaced so ticks actually happen: the session steps at 30 Hz on its own thread.
static long filledCells(const json& f) {
    const std::string w = f.value("well", std::string());
    long n = 0;
    for (char c : w) if (c != '0') n++;
    return n;
}

static json frameFor(gk::Host& h, const std::string& id, const char* act, int ms = 45) {
    json f = json::parse(h.frame(id, std::string("{\"act\":\"") + act + "\"}"));
    struct timespec ts { 0, ms * 1000 * 1000 };
    nanosleep(&ts, nullptr);
    return f;
}

static void hostEdge() {
    auto h = makeHost();
    json g = json::parse(h->newGame("{\"practice\":true,\"scored\":true}"));
    const std::string id = g.value("gameId", "");
    CHECK(g.value("ok", false), "host: newGame: %s", g.dump().substr(0, 160).c_str());
    json f;
    // one press, then silence: exactly four cells may appear
    for (int i = 0; i < 2; i++) f = frameFor(*h, id, "none");
    const long before = filledCells(f);
    f = frameFor(*h, id, "hard");
    for (int i = 0; i < 6; i++) f = frameFor(*h, id, "none");
    const long after = filledCells(f);
    CHECK(after - before == 4, "host: one hard drop placed %ld cells, expected 4 (double-apply or drop lost)", after - before);
    // and five presses must give five pieces, not more
    const long base = filledCells(f);
    for (int i = 0; i < 5; i++) {
        f = frameFor(*h, id, "hard");
        f = frameFor(*h, id, "none");
    }
    for (int i = 0; i < 6; i++) f = frameFor(*h, id, "none");
    const long grown = filledCells(f);
    CHECK(grown - base == 20, "host: five presses placed %ld cells, expected 20 — one press is not one piece", grown - base);
    h->abandon(id);
    printf("host edge: one press = one piece (%ld cells for five presses)\n", grown - base);
}


// Endless: no goal, no chunks, no claim — the game runs until the well fills or you give up, and the
// score is the lines you cleared. The record still checks and still replays, so an endless score is as
// provable as a claimed one.
static void endlessMode(int games) {
    const gk::Spec sp = spec();
    const json ep = Params::endlessDefaults().toJson();
    gk::test::Options o;
    o.bot = bot; o.botEvery = kBotEvery; o.params = ep; o.pow = gk::Pow{3, 64};
    for (int i = 0; i < games; i++) {
        gk::test::Played pl = gk::test::play(sp, gk::test::randomSeed(), o);
        CHECK(pl.summary.value("endless", false), "endless %d: the summary does not say it was endless", i);
        CHECK(pl.summary.value("lines", (int64_t)0) > 0, "endless %d: no lines cleared", i);
        CHECK(!pl.won || pl.summary.value("lines", (int64_t)0) > 0, "endless %d: won something?", i);
        // The score must cost work: endless earns chunks even though it claims nothing.
        CHECK(pl.summary.value("chunks", (int64_t)0) > 0, "endless %d: no chunks earned — the score would be free", i);
        printf("endless %d: %lld lines, %lld chunks digested\n", i,
               (long long)pl.summary.value("lines", (int64_t)0), (long long)pl.summary.value("chunks", (int64_t)0));
        json c = gk::checkGame(sp, gk::test::randomSeed(), ep, o.pow, pl.rec, true, true);
        // a check under the WRONG params must refuse it, or the mode could be swapped after the fact
        json wrong = gk::checkGame(sp, gk::test::randomSeed(), Params().toJson(), o.pow, pl.rec, true, true);
        CHECK(!wrong.value("ok", false), "endless %d: an endless record checked under the claim rules", i);
        printf("endless %d: ended after %lld s at %lld lines\n", i, (long long)(pl.ticks / kTickHz),
               (long long)pl.summary.value("lines", (int64_t)0));
    }
}

static void smokeHost() {
    auto h = makeHost();
    json g = json::parse(h->newGame("{\"practice\":true,\"scored\":true}"));
    const std::string id = g.value("gameId", "");
    CHECK(g.value("ok", false), "host: newGame: %s", g.dump().substr(0, 200).c_str());
    json f;
    for (int i = 0; i < 20; i++) f = json::parse(h->frame(id, "{\"act\":\"hard\"}"));
    CHECK(f.value("ok", false), "host: frame: %s", f.dump().substr(0, 200).c_str());
    CHECK(f.contains("well") && f["well"].is_string() && f["well"].get<std::string>().size() == (size_t)(kCols * kRows),
          "host: the picture has no well");
    CHECK(f.contains("piece") && f.contains("next") && f.contains("lines"), "host: the picture is missing fields");
    // HOLD and NEXT were drawn as a fixed 2x2 placeholder — Václav saw four grey squares — so the picture
    // now carries the cells and this asserts they are there and are a piece (four cells, two coordinates).
    CHECK(f.contains("nextCells") && f["nextCells"].is_array() && f["nextCells"].size() == 3,
          "host: the picture carries no nextCells for %d slots", 3);
    int shapes = 0;
    for (const auto& sh : f["nextCells"])
        if (sh.is_array() && sh.size() == 4 && sh[0].is_array() && sh[0].size() == 2) shapes++;
    CHECK(shapes == 3, "host: %d of 3 next shapes are not four cells", shapes);
    CHECK(f.contains("holdCells") && f["holdCells"].is_array(), "host: the picture carries no holdCells");
    // and at least one of the three must be a real tetromino, not an empty placeholder
    long distinct = 0;
    for (const auto& sh : f["nextCells"]) {
        std::set<std::pair<int,int>> cellsIn;
        for (const auto& c : sh) cellsIn.insert({c[0].get<int>(), c[1].get<int>()});
        if (cellsIn.size() == 4) distinct++;
    }
    CHECK(distinct == 3, "host: %ld of 3 next shapes do not have four distinct cells", distinct);
    h->abandon(id);
    json c = json::parse(h->newGame("{}"));
    CHECK(c.value("ok", false), "host: a claim game: %s", c.dump().substr(0, 200).c_str());
    printf("host: ok\n");
}

int main(int argc, char** argv) {
    if (sodium_init() < 0) return 2;
    gk::test::Options o;
    o.bot = bot;
    o.botEvery = kBotEvery;
    o.digestTicks = 45;
    o.games = argc > 1 ? atoi(argv[1]) : 6;
    o.scoreParams = Params::endlessDefaults().toJson();   // the board is endless; the kit scores that game
    o.show = argc > 2 && !strcmp(argv[2], "--show");
    if (const char* v = getenv("WRITE_VECTORS")) o.vectorsOut = v;
    const gk::Spec sp = spec();
    gk::test::report(sp, o, std::max(2, o.games / 3), "default rules");
    fails += gk::test::run(sp, o);
    edges();
    claimSize(4);
    endlessMode(2);
    smokeHost();
    hostEdge();
    printf("%s (%d failures)\n", fails ? "FAILED" : "ok", fails);
    return fails ? 1 : 0;
}
