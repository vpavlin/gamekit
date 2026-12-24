// Proof of Present's tests: gamekit's test kit (sdk/test/testkit.h: replay, tamper, claim) with a bot,
// the rules one by one, endless scores (checked, forged, given up), the size of a claim, and the module
// surface (chimney_host) in-process.
// usage: game_test [games] [--show]
#include "bot.h"
#include "check.h"
#include "chimney.h"
#include "chimney_host.h"
#include "claim.h"
#include "score.h"
#include "testkit.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sodium.h>

using namespace chimney;
using nlohmann::json;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// A game with a town of our own: one house 200 px ahead, no birds.
static Game with(House h, const Params& p = Params()) {
    Game g(std::string(64, '7'), p);
    h.x += g.x; h.cx += g.x;
    g.houses = {h};
    g.birds.clear();
    return g;
}
static House cottage(int64_t at, bool smoke = false) { return {1000, (at - 40) * kU, 80 * kU, kTownHouse, 60 * kU, 60 * kU, at * kU, 80 * kU, smoke, 0}; }

// Lets one present go at the tick that takes it down a chimney `at` px ahead; returns the game after it landed.
static Game dropAt(House h, bool twice = false) {
    Game best = with(h);
    for (int wait = 0; wait < 120; wait++) {
        Game g = with(h);
        g.step(makeInput(kLevel, 0), {});
        for (int t = 0; t < wait; t++) { g.houses.resize(1); g.step(-1, {}); }
        g.step(makeInput(kLevel, 1), {});
        if (twice) { for (int t = 0; t < kCooldown; t++) g.step(-1, {}); }
        for (int t = 0; t < 60 && !g.gifts.empty(); t++) { g.houses.resize(1); g.step(-1, {}); }
        best = g;
        if (g.delivered || (h.smoke && !g.events.empty() && g.events.back().what == kBurnt)) return g;
    }
    return best;
}

static void rules() {
    {   // a held key is one present; each new press number another, but not during the cooldown
        Game g = with(cottage(4000));
        g.step(makeInput(kLevel, 5), {});
        CHECK(g.gifts.empty(), "the first input dropped a present");
        g.step(makeInput(kLevel, 6), {});
        for (int i = 0; i < 10; i++) g.step(makeInput(kLevel, 6), {});
        CHECK(g.gifts.size() == 1 && g.sack == kSack - 1, "a held key: %zu presents", g.gifts.size());
        g.step(makeInput(kUp, 7), {});
        g.step(makeInput(kUp, 8), {});
        CHECK(g.gifts.size() == 2, "the cooldown: %zu presents", g.gifts.size());
        CHECK(!g.step(kInputMax + 2, {}).empty(), "an unknown input passed");
        CHECK(!g.step(kGiveUp, {}).empty(), "a membership game took a give-up");
        CHECK(!g.step(-1, {0}).empty(), "a proof nobody asked for passed");
    }
    {   // hit, smoke, miss
        Game hit = dropAt(cottage(260));
        CHECK(hit.delivered == 1 && hit.streak == 1 && hit.points >= 10 && hit.sack == kSack && hit.missed == 0, "a hit: %s", hit.summary().dump().c_str());
        CHECK(!hit.events.empty() && hit.events.back().what == kDelivered && hit.houses[0].served, "a hit without its event");
        Game burnt = dropAt(cottage(260, true));
        CHECK(burnt.delivered == 0 && burnt.missed == 1 && burnt.points == 0 && burnt.sack == kSack - 1, "smoke: %s", burnt.summary().dump().c_str());
        Game g = with(cottage(4000));
        g.streak = 7;
        g.step(makeInput(kLevel, 0), {}); g.step(makeInput(kLevel, 1), {});
        for (int i = 0; i < 80; i++) g.step(-1, {});
        CHECK(g.missed == 1 && g.streak == 0 && g.sack == kSack - 1, "a miss: %s", g.summary().dump().c_str());
    }
    {   // the tenth in a row mends the sleigh, up to three lives
        for (int64_t lives : {1, 3}) {
            Game g = with(cottage(260));
            const House h = g.houses[0];
            g.lives = lives; g.streak = 9; g.sack = 3;
            g.gifts.push_back({999, h.cx * 16, h.top + 10, 0, -20, h.top + 10});
            g.step(-1, {});
            CHECK(g.streak == 10 && g.lives == std::min<int64_t>(3, lives + 1) && g.sack == 5, "ten in a row: %lld lives, sack %lld", (long long)g.lives, (long long)g.sack);
        }
    }
    {   // a second present to the same house is lost
        Game g = dropAt(cottage(260));
        const int64_t cx = g.houses[0].cx;
        g.gifts.push_back({999, (cx - 2 * kU) * 16, g.houses[0].top + 10, 16, -20, g.houses[0].top + 10});
        g.step(-1, {});
        CHECK(g.delivered == 1 && g.missed == 1 && g.events.back().what == kTwice, "twice: %s", g.summary().dump().c_str());
    }
    {   // an empty sack ends it
        Game g = with(cottage(4000));
        g.sack = 1;
        g.step(makeInput(kLevel, 0), {}); g.step(makeInput(kLevel, 1), {});
        for (int i = 0; i < 80 && !g.over(); i++) g.step(-1, {});
        CHECK(g.over() && g.why() == "the sack is empty" && !g.won(), "an empty sack: %s", g.why().c_str());
    }
    {   // a wall costs a life, the streak and pace, once; the third ends the game
        House wall{1000, 60 * kU, 4000 * kU, kTownHouse, 200 * kU, 200 * kU, 5000 * kU, 210 * kU, false, 0};
        Game g = with(wall);
        g.streak = 9; g.pace = 4000;
        for (int i = 0; i < 40; i++) g.step(-1, {});
        CHECK(g.crashes == 1 && g.lives == kLives - 1 && g.streak == 0 && g.pace < 3100 && !g.events.empty() && g.events.back().what == kCrash && g.events.back().points == kTownHouse, "a crash: %lld crashes, pace %lld", (long long)g.crashes, (long long)g.pace);
        for (int i = 0; i < 400 && !g.over(); i++) g.step(-1, {});
        CHECK(g.over() && g.why() == "crashed" && g.lives == 0, "three crashes: %s", g.why().c_str());
        Game done = with(wall);                      // all delivered: nothing hits you while the proofs finish
        done.delivered = done.p.goal;
        for (int i = 0; i < 400; i++) done.step(-1, {});
        CHECK(!done.over() && done.crashes == 0, "crashed after the last present");
    }
    {   // no height is safe to stay at, the ceiling least of all
        for (int64_t at : {120, 180, 252}) {
            int64_t hit = 0;
            for (int i = 0; i < 20; i++) {
                Game g(gk::test::randomSeed(), Params::endlessDefaults());
                g.y = at * kU;
                for (int t = 0; t < 2700; t++) { g.houses.clear(); g.lives = 9; g.step(-1, {}); if (g.sack == 0) g.sack = 1; }
                hit += g.crashes;
            }
            CHECK(hit > 40, "geese at %lld px: %lld crashes in 20 nights of 90 s", (long long)at, (long long)hit);
        }
    }
    {   // it only gets faster
        Game g = with(cottage(4000));
        int64_t last = 0;
        bool up = true;
        for (g.pace = 0; g.pace < 54000; g.pace += 300) { up = up && g.speed() >= last; last = g.speed(); }
        CHECK(up && last > 4 * kSpeed0, "speed at the end %lld", (long long)last);
    }
}

// Every town can be flown through: chimneys inside their house, nothing taller than the sky allows.
static void towns(int n) {
    int64_t open = 0, smoke = 0, all = 0;
    for (int i = 0; i < n; i++) {
        Game g(gk::test::randomSeed(), Params::endlessDefaults());
        int64_t last = -1, end = 0;
        for (int t = 0; t < 6000 && !g.over(); t++) {
            g.shield = 9; g.birds.clear();
            g.step(makeInput(kUp, 0), {});
            for (const auto& h : g.houses) {
                if (h.id <= last) continue;
                CHECK(h.id == last + 1 && h.x >= end, "house %lld overlaps the one before", (long long)h.id);
                last = h.id; end = h.x + h.w; all++;
                if (h.kind == kPark) continue;
                CHECK(h.cx - kStackHalf >= h.x && h.cx + kStackHalf <= h.x + h.w && h.top <= 200 * kU && h.top > h.wall, "house %lld: kind %d, chimney %lld of %lld, top %lld", (long long)h.id, h.kind, (long long)(h.cx - h.x), (long long)h.w, (long long)h.top);
                if (h.kind != kChurch) { (h.smoke ? smoke : open)++; if (h.id < 6) CHECK(!h.smoke, "smoke on house %lld", (long long)h.id); }
            }
        }
    }
    printf("towns: %lld houses, %lld open chimneys, %lld smoking\n", (long long)all, (long long)open, (long long)smoke);
}

// Endless: the record checks, the points are the score, and a score message passes under the endless
// rules only; forged points don't. Without proofs, points stop.
static void endless(int games) {
    const gk::Spec sp = spec();
    const json ep = Params::endlessDefaults().toJson();
    gk::test::Options o;
    o.params = ep; o.pow = gk::Pow{3, 64};
    for (int i = 0; i < games; i++) {
        gk::Beacon b; b.id = 4242 + i; b.tsMs = 1000000; randombytes_buf(b.hash, 32);
        unsigned char pk[32], sk[64];
        crypto_sign_keypair(pk, sk);
        const std::string seed = gk::gameSeed("chimney", b, pk);
        const int64_t stop = 1500 + 900 * i;
        // Even games give up (a recorded input); odd ones let go of the reins and crash.
        gk::test::Options oi = o;
        oi.bot = [=](const gk::Game& g) { return g.tick() < stop ? (g.tick() % kBotEvery ? -1 : bot(g)) : i % 2 ? makeInput(kDown, 0) : kGiveUp; };
        oi.botEvery = 1;
        gk::test::Played pl = gk::test::play(sp, seed, oi);
        json c = gk::checkGame(sp, seed, ep, oi.pow, pl.rec, true, true);
        CHECK(c.value("ok", false) && c.value("why", "") == (i % 2 ? "crashed" : "gave up"), "endless %d: %s", i, c.dump().substr(0, 200).c_str());
        const int64_t pts = c["summary"].value("score", (int64_t)0);
        CHECK(pts > 0, "endless %d scored nothing", i);
        json msg = gk::makeScore(sp, b, pk, sk, pl.rec, pts, pl.ticks, 7, "bot");
        auto lookup = [&](uint64_t id, gk::Beacon& out, std::string& why, bool& un) { un = false; if (id != b.id) { why = "?"; return false; } out = b; return true; };
        json v = gk::verifyScore(sp, ep, oi.pow, msg, lookup);
        CHECK(v.value("ok", false) && v.value("score", (int64_t)0) == pts, "endless %d score refused: %s", i, v.dump().c_str());
        CHECK(!gk::verifyScore(sp, Params().toJson(), oi.pow, msg, lookup).value("ok", false), "endless %d passed under the membership rules", i);
        json forged = msg; forged["score"] = pts + 5;
        CHECK(!gk::verifyScore(sp, ep, oi.pow, forged, lookup).value("ok", false), "endless %d: forged points passed", i);
        // For the Arcade's check (arcade/core/test/check_msgs): the messages, with their beacon.
        if (const char* f = getenv("SCORES_OUT")) std::ofstream(f, std::ios::app) << json{{"msg", msg}, {"beacon", {{"id", b.id}, {"hash", gk::toHex(b.hash, 32)}, {"ts", b.tsMs}}}}.dump() << "\n";
        printf("endless %d: %s at %lld s, %lld points\n", i, c.value("why", "").c_str(), (long long)(pl.ticks / kTickHz), (long long)pts);
    }
    Game g(gk::test::randomSeed(), Params::endlessDefaults());     // nobody proves anything
    int64_t at = -1, owed = 0;
    for (int t = 0; t < 9000 && !g.over(); t++) {
        g.step(t % kBotEvery ? -1 : bot(g), {});
        if (g.queue().size() >= kOwedMax && at < 0) { at = g.points; owed = g.delivered; }
    }
    CHECK(at > 0 && g.points == at && g.delivered > owed && g.queue().size() == kOwedMax, "unproven points: %lld then %lld", (long long)at, (long long)g.points);
}

// A won game must fit a claim, even for someone who never leaves the keys alone.
static void claimSize() {
    const gk::Spec sp = spec();
    gk::test::Options o; o.pow = gk::Pow{3, 64}; o.botEvery = 1; o.digestTicks = 90;
    size_t worst = 0;
    int won = 0;
    for (int i = 0; i < 6; i++) {
        o.bot = [i](const gk::Game& g) { const int b = bot(g); return i % 2 && b % 3 == kLevel && g.tick() % 8 < 2 ? b + kUp : b; };   // odd games: a nervous hand
        gk::test::Played pl = gk::test::play(sp, gk::test::randomSeed(), o);
        if (!pl.won) continue;
        won++;
        worst = std::max(worst, pl.rec.toBin().size());
    }
    CHECK(won >= 3 && worst < gk::kMaxClaimBytes - 400, "claim: %d won, the largest record %zu bytes", won, worst);
    printf("claim: %d of 6 won, the largest record %zu bytes of %zu\n", won, worst, gk::kMaxClaimBytes);
}

// More games for the WASM comparison (after the test kit's own): an endless night to the very last tick,
// and rules at the edge of what Params take.
static void longVectors(const char* path) {
    json all;
    { std::ifstream f(path); all = json::parse(f); }
    const gk::Spec sp = spec();
    auto add = [&](const json& params, const std::function<bool(const gk::test::Played&)>& good, const char* what) {
        gk::test::Options o; o.bot = bot; o.botEvery = kBotEvery; o.params = params; o.pow = gk::Pow{3, 64};
        for (int i = 0; i < 40; i++) {
            const gk::test::Played pl = gk::test::play(sp, gk::test::randomSeed(), o);
            if (!good(pl)) continue;
            const auto bin = pl.rec.toBin();
            all.push_back({{"seed", pl.seed}, {"params", params}, {"record", gk::toHex(bin.data(), bin.size())}, {"won", pl.won}, {"hash", pl.hash}});
            printf("vector: %s, %lld ticks, %zu bytes\n", what, (long long)pl.ticks, bin.size());
            return;
        }
        CHECK(false, "no %s game in 40 tries", what);
    };
    add(Params::endlessDefaults().toJson(), [](const gk::test::Played& p) { return p.ticks == Params::endlessDefaults().maxTicks; }, "a whole endless night");
    add({{"endless", true}, {"chunk", 1}, {"maxTicks", 1000000}}, [](const gk::test::Played& p) { return p.ticks > 20000; }, "an endless night without a clock");
    add({{"goal", 700}, {"chunk", 1}, {"minTicks", 0}, {"maxTicks", 1000000}}, [](const gk::test::Played& p) { return p.won; }, "seven hundred presents");
    std::ofstream(path) << all.dump() << "\n";
}

static void smokeHost() {
    auto h = makeHost();
    json c = json::parse(h->newGame("{\"practice\":true}"));
    CHECK(c.value("ok", false) && !c["params"].value("endless", false) && c["params"].value("goal", 0) == 60, "host: a membership game: %s", c.dump().substr(0, 200).c_str());
    json g = json::parse(h->newGame("{\"practice\":true,\"scored\":true}"));
    const std::string id = g.value("gameId", "");
    CHECK(g.value("ok", false) && g["params"].value("endless", false), "host: an endless game: %s", g.dump().substr(0, 200).c_str());
    json f;
    auto run = [&](const char* in, int ms) { for (int i = 0; i < ms / 20; i++) { f = json::parse(h->frame(id, in)); struct timespec ts{0, 20000000}; nanosleep(&ts, nullptr); } };
    run("{\"dir\":0,\"drops\":0}", 200);
    run("{\"dir\":1,\"drops\":1}", 400);
    CHECK(f.value("ok", false) && f["sleigh"]["y"].get<int64_t>() > kStartY && f["gifts"].size() == 1 && f["stats"]["sack"] == kSack - 1 && !f["houses"].empty(), "host: up and a present: %s", f.dump().substr(0, 400).c_str());
    for (const char* bad : {"{\"dir\":\"up\"}", "{\"drops\":-7}", "{\"dir\":99999,\"drops\":1e30}", "[]", "7", "{\"giveUp\":1}", "nonsense"}) h->frame(id, bad);
    run("{\"giveUp\":true}", 300);
    CHECK(f.value("over", false) && f.value("why", "") == "gave up", "host: giving up: %s", f.dump().substr(0, 300).c_str());
    CHECK(!json::parse(h->frame("nope", "{}")).value("ok", true), "host: an unknown game answered");
    h->abandon(id);
}

int main(int argc, char** argv) {
    if (sodium_init() < 0) return 2;
    gk::test::Options o;
    o.bot = bot;
    o.botEvery = kBotEvery;
    o.digestTicks = 45;
    o.games = argc > 1 ? atoi(argv[1]) : 6;
    o.scoreParams = Params::endlessDefaults().toJson();
    o.show = argc > 2 && !strcmp(argv[2], "--show");
    if (const char* v = getenv("WRITE_VECTORS")) o.vectorsOut = v;
    const gk::Spec sp = spec();
    rules();
    towns(12);
    gk::test::report(sp, o, std::max(2, o.games / 3), "default rules");
    fails += gk::test::run(sp, o);
    endless(4);
    claimSize();
    smokeHost();
    if (!o.vectorsOut.empty()) longVectors(o.vectorsOut.c_str());
    printf("%s (%d checks, %d failures)\n", fails ? "FAILED" : "ok", checks, fails);
    return fails ? 1 : 0;
}
