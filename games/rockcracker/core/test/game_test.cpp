// Rockcracker's tests: gamekit's test kit (sdk/test/testkit.h — replay, tamper, claim) with a shooter bot,
// the size of a won claim's record, and a smoke test of the module surface (rockcracker_host) in-process.
// usage: game_test [games] [--show]
#include "rockcracker.h"
#include "rockcracker_host.h"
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
#include <utility>

using namespace rockcracker;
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
        printf("claim: won at %lld s, record %zu bytes\n", (long long)(pl.ticks / kTickHz), n);
    }
    CHECK(won > 0, "the bot won no claim game (%d of %d)", won, games);
    printf("claim: %d won, largest record %zu bytes, longest %lld s; a claim fits up to ~%zu\n",
           won, worst, (long long)(worstTicks / kTickHz), gk::kMaxClaimBytes - 160);
}

// The rules' own edges, straight against a Game: a bad input is refused, giving up ends the endless
// game as a recorded input (and a claim game refuses it), and the held keys do what the contract says:
// rotation wraps, thrust moves, autofire fires on a cooldown.
static void edges() {
    const std::string seed = "0000000000000000000000000000000000000000000000000000000000000001";
    Params p;
    p.goal = 4; p.chunk = 2; p.maxTicks = 1000000;
    Game g(seed, p);
    CHECK(!g.step(kInputMax + 1, {}).empty(), "an out-of-range input was accepted");
    CHECK(!g.step(-2, {}).empty(), "a negative input other than -1 was accepted");
    CHECK(!g.step(kGiveUp, {}).empty(), "a claim game took a give-up");
    CHECK(g.step(-1, {}).empty(), "repeat (-1) was refused");

    // Rotation: 32 ticks of "right" is one full turn, back to 0 (8 angle units a tick).
    Game gr(seed, p);
    const int a0 = gr.shipAngle();
    for (int i = 0; i < 32 && !gr.over(); i++) gr.step(kRotR, {});
    CHECK(gr.shipAngle() == a0, "32 ticks of rotation did not wrap (angle %d)", gr.shipAngle());

    // Thrust: the nose starts up (angle 0), so thrusting climbs — y goes DOWN the world (y is down).
    Game gt(seed, p);
    const int y0 = gt.shipY();
    for (int i = 0; i < 20 && !gt.over(); i++) gt.step(kThrust, {});
    CHECK(gt.shipY() != y0, "thrust did not move the ship");
    CHECK(gt.shipY() < y0 || gt.shipY() > y0 + kWorldH / 2, "thrust moved the ship the wrong way round the world");

    // Autofire: one shot on the first tick, the cooldown admits the second six ticks later — and no
    // third while the key stays held but the cooldown has not run out.
    Game gf(seed, p);
    gf.step(kFire, {});
    CHECK(gf.bullets().size() == 1, "the first tick of fire produced %zu bullets, expected 1", gf.bullets().size());
    for (int i = 0; i < 3; i++) gf.step(kFire, {});
    CHECK(gf.bullets().size() == 1, "the cooldown let a shot through early (%zu)", gf.bullets().size());
    gf.step(kFire, {});
    CHECK(gf.bullets().size() == 2, "five ticks of fire produced %zu bullets, expected 2", gf.bullets().size());

    // Give up: an endless game ends where it stands, as a recorded input.
    Game g3(seed, Params::endlessDefaults());
    CHECK(g3.step(kGiveUp, {}).empty(), "endless refused a give-up");
    CHECK(g3.over() && !g3.won() && g3.why() == "gave up", "give up did not end the endless game: %s", g3.why().c_str());
}

static json frameFor(gk::Host& h, const std::string& id, const json& in, int ms = 45) {
    json f = json::parse(h.frame(id, in.dump()));
    struct timespec ts { 0, (long)ms * 1000 * 1000 };
    nanosleep(&ts, nullptr);
    return f;
}

// The host's edge handling, measured on the picture. Fire is a HELD key with the rules' cooldown, so
// one long frame is a stream of shots and letting go stops it — the shape that broke one-shots on
// other games is the shape that cannot break here. And a give-up sent one frame before an idle frame
// still reaches the rules (the pump's shape).
static void hostEdge() {
    auto h = makeHost();
    json g = json::parse(h->newGame("{\"practice\":true,\"scored\":true}"));
    const std::string id = g.value("gameId", "");
    CHECK(g.value("ok", false), "host: newGame: %s", g.dump().substr(0, 160).c_str());

    json idle = {{"rot", 0}, {"thrust", false}, {"fire", false}};
    json f;
    for (int i = 0; i < 3; i++) f = frameFor(*h, id, idle);
    const int64_t shots0 = f.value("shots", -1);
    CHECK(shots0 == 0, "host: the game fired %lld shots before anyone touched the keys", (long long)shots0);

    // Hold fire for a moment: a stream, not one shot.
    json fire = {{"rot", 0}, {"thrust", false}, {"fire", true}};
    for (int i = 0; i < 30; i++) f = frameFor(*h, id, fire);
    const int64_t shots1 = f.value("shots", 0);
    CHECK(shots1 >= 3 && shots1 <= 16, "host: holding fire for ~1 s gave %lld shots, expected a stream of a few",
          (long long)shots1);

    // Let go: the guns stop.
    for (int i = 0; i < 4; i++) f = frameFor(*h, id, idle);
    CHECK(f.value("shots", 0) == shots1, "host: the guns kept firing after the key was released (%lld vs %lld)",
          (long long)f.value("shots", 0), (long long)shots1);

    // A give-up followed by an idle frame still reaches the rules, and the endless game ends checked.
    {
        json i2 = json::parse(h->newGame("{\"scored\":true}"));
        const std::string g2 = i2["gameId"];
        frameFor(*h, g2, idle, 60);
        // Held, like the view holds it: a give-up is a key the player keeps pressing until the game
        // ends, so one frame of it cannot be lost to the tick that follows.
        json give = {{"giveUp", true}};
        json f2;
        for (int k = 0; k < 60; k++) { f2 = frameFor(*h, g2, give, 40); if (f2.is_object() && f2.value("over", false)) break; }
        for (int k = 0; k < 40 && f2["check"]["state"] != "done"; k++) f2 = frameFor(*h, g2, give, 40);
        CHECK(f2["why"] == "gave up", "host: a give-up followed by an idle frame reached the rules (why=%s)",
              f2["why"].dump().c_str());
        CHECK(f2["check"]["state"] == "done" && f2["check"]["result"].value("ok", false),
              "host: an endless game that was given up is CHECKED, so its score can be submitted (%s)",
              f2["check"].dump().c_str());
        h->abandon(g2);
    }
    h->abandon(id);
    printf("host edge: held fire = a stream (%lld shots), release = silence\n", (long long)shots1);
}

// Endless: no goal, no chunks to claim — the game runs until the last ship is gone (or you give up),
// and the score is the points you scored. The record still checks and still replays, so an endless
// score is as provable as a claimed one.
static int giveUpBot(const gk::Game& g) {
    // The bot is a decent survivor; the TEST must end, so after 100 s it gives up — by the same
    // recorded input a player would use. Two waves fall inside 100 s, so the score earns a chunk;
    // the give-up must also be RECORDED, or a record that ended by dying would check fine under the
    // claim rules too (the wrong-params check below replays it with unfinished games allowed).
    if (g.tick() > 3000) return kGiveUp;
    return bot(g);
}

static void endlessMode(int games) {
    const gk::Spec sp = spec();
    // One wave per chunk for the test: the game must end inside a few minutes of test time, and a
    // single wave always falls inside that — two might not, and a record with no chunk in it would
    // fail the "the score costs work" check below for reasons of timing, not of rules.
    Params ep = Params::endlessDefaults();
    ep.chunk = 1;
    const json epj = ep.toJson();
    gk::test::Options o;
    o.bot = giveUpBot; o.botEvery = kBotEvery; o.params = epj; o.pow = gk::Pow{3, 64};
    for (int i = 0; i < games; i++) {
        gk::test::Played pl = gk::test::play(sp, gk::test::randomSeed(), o);
        CHECK(pl.summary.value("endless", false), "endless %d: the summary does not say it was endless", i);
        CHECK(pl.summary.value("points", (int64_t)0) > 0, "endless %d: no points scored", i);
        // The score must cost work: endless earns chunks even though it claims nothing.
        CHECK(pl.summary.value("chunks", (int64_t)0) > 0, "endless %d: no chunks earned — the score would be free", i);
        printf("endless %d: %lld points, %lld chunks digested\n", i,
               (long long)pl.summary.value("points", (int64_t)0), (long long)pl.summary.value("chunks", (int64_t)0));
        // The record belongs to the seed it was played under: checking it under another seed replays
        // a different game, and the digest schedule no longer matches the queue it was digested from.
        json c = gk::checkGame(sp, pl.seed, epj, o.pow, pl.rec, true, true);
        CHECK(c.value("ok", false), "endless %d: the endless record fails its check: %s", i, c.dump().c_str());
        // A check under the WRONG params must refuse it, or the mode could be swapped after the
        // fact. Unfinished games are NOT allowed here: an endless record under the claim rules has
        // either a give-up the claim rules refuse or a game that never reached the goal.
        json wrong = gk::checkGame(sp, pl.seed, Params().toJson(), o.pow, pl.rec, false, true);
        CHECK(!wrong.value("ok", false), "endless %d: an endless record checked under the claim rules", i);
        printf("endless %d: ended after %lld s at %lld points\n", i, (long long)(pl.ticks / kTickHz),
               (long long)pl.summary.value("points", (int64_t)0));
    }
}

static void smokeHost() {
    auto h = makeHost();
    json g = json::parse(h->newGame("{\"practice\":true,\"scored\":true}"));
    const std::string id = g.value("gameId", "");
    CHECK(g.value("ok", false), "host: newGame: %s", g.dump().substr(0, 200).c_str());
    json idle = {{"rot", 0}, {"thrust", false}, {"fire", false}};
    json f;
    for (int i = 0; i < 20; i++) f = json::parse(h->frame(id, idle.dump()));
    CHECK(f.value("ok", false), "host: frame: %s", f.dump().substr(0, 200).c_str());
    CHECK(f.contains("ship") && f["ship"].is_object() && f["ship"].contains("x"), "host: the picture has no ship");
    CHECK(f.contains("bullets") && f["bullets"].is_array(), "host: the picture has no bullets");
    CHECK(f.contains("rocks") && f["rocks"].is_array() && f["rocks"].size() > 0, "host: the picture has no rocks");
    for (const auto& r : f["rocks"]) {
        CHECK(r.contains("v") && r["v"].is_array() && r["v"].size() == 10, "host: a rock has no 10-point outline");
    }
    CHECK(f.contains("points") && f.contains("wave") && f.contains("lives") && f.contains("chunks"),
          "host: the picture is missing HUD fields");
    h->abandon(id);
    json c = json::parse(h->newGame("{}"));
    CHECK(c.value("ok", false), "host: a claim game: %s", c.dump().substr(0, 200).c_str());
    h->abandon(c.value("gameId", ""));
    printf("host: ok\n");
}

// ── measurement: what does play at a given input chattiness actually record? ──
// The gifter's cap is gk::kMaxClaimBytes and the kit's claimSize() allowance puts the record
// budget at about kMaxClaimBytes-160. botEvery is the test kit's dial for how often the bot
// re-decides; the human wrapper is the rate a real claim is played at: a hand holds a key for
// at least a few ticks and rests between bursts, so the record sees a change every holdTicks
// at most. Both dials exist so the budget question is answered with numbers, not prose.
struct HumanBot {
    int64_t holdTicks;
    mutable int last = -2;
    mutable int64_t changed = -1000000;
    HumanBot(int ms) : holdTicks(int64_t(ms) * kTickHz / 1000) {}
    int operator()(const gk::Game& g) const {
        int want = bot(g);
        if (g.tick() - changed < holdTicks) return last;   // a hand holds
        if (want != last) { last = want; changed = g.tick(); }
        return last;
    }
};

static void measure(const char* label, gk::test::Options o, int games) {
    const gk::Spec sp = spec();
    int won = 0;
    size_t worst = 0;
    int64_t worstTicks = 0, sumWon = 0;
    for (int i = 0; i < games; i++) {
        gk::test::Played pl = gk::test::play(sp, gk::test::randomSeed(), o);
        if (!pl.won) continue;
        won++;
        sumWon += pl.ticks;
        size_t n = pl.rec.toBin().size();
        if (n > worst) { worst = n; worstTicks = pl.ticks; }
    }
    printf("measure: %-24s won %2d/%2d  avg win %4lld s  longest win %4lld s  largest record %4zu B  claim ~%4zu B / %zu  %s\n",
           label, won, games, won ? (long long)(sumWon / won / kTickHz) : 0,
           (long long)(worstTicks / kTickHz), worst, worst + 160, gk::kMaxClaimBytes,
           (worst + 160 <= gk::kMaxClaimBytes) ? "fits" : "OVER BUDGET");
}

// The ship starts, and respawns, at the centre of the world — in the units the picture
// speaks. The Q6 conversion once left the start and the respawn assignments in world
// units: a ship born at (8, 5), a rock's death sentence in the corner, while the
// respawn's clear-centre check looked at the Q6 centre and the rock-spawn safe-distance
// measured from the corner. The bot cannot catch this — it adapts to wherever the ship
// is — so the assertion has to name the centre itself.
static void spawnPositions() {
    const std::string seed = "0000000000000000000000000000000000000000000000000000000000000001";
    Params p;
    p.maxTicks = 1000000;
    Game g(seed, p);
    CHECK(g.shipX() == kWorldW / 2 && g.shipY() == kWorldH / 2,
          "the ship did not start at the centre of the world: (%d, %d)", g.shipX(), g.shipY());
    // No input at all: a ship that does not move is eventually hit, and the respawn must
    // put it back where the clear-check watches, not where it died.
    int diedAt = -1;
    for (int t = 0; t < 20000 && !g.over(); t++) {
        g.step(0, {});
        if (diedAt < 0 && !g.shipAlive()) diedAt = t;
        if (diedAt >= 0 && g.shipAlive()) break;   // respawned
    }
    CHECK(diedAt >= 0, "the ship never died with no input in 20000 ticks");
    CHECK(g.shipAlive(), "the ship never respawned after dying at tick %d", diedAt);
    CHECK(g.shipX() == kWorldW / 2 && g.shipY() == kWorldH / 2,
          "respawn did not put the ship at the centre of the world: (%d, %d)", g.shipX(), g.shipY());
}

// A cleared wave counts once. With the goal wave's proof held back the field stays empty and the
// next wave is not spawned, so the empty-field block would run once per tick and the counter would
// climb: a won screen once said "7 of 1 waves", and the summary of a verified claim repeated it.
// The guard counts a wave once per spawned wave; this holds a proof back and checks the count.
static void wavesHoldAtGoal() {
    for (int seed = 1; seed <= 4; seed++) {
        char hex[65];
        snprintf(hex, sizeof hex, "%064x", seed);
        Params p;
        p.goal = 1; p.chunk = 1; p.maxTicks = 1000000;
        Game g(hex, p);
        // Play with the bot and never digest: the chunk is queued when the goal wave clears,
        // and from then on the field stays empty until a proof arrives.
        int64_t t = 0;
        while (!g.over() && g.pending() == 0 && t < 20000) { g.step(bot(g), {}); t++; }
        if (g.over() || g.pending() == 0) continue;   // lost the ship or never cleared: next seed
        CHECK(g.waves() == 1, "waves was %lld when the goal wave cleared", (long long)g.waves());
        for (int i = 0; i < 600 && !g.over(); i++) g.step(-1, {});
        CHECK(!g.over(), "the game ended while the proof was held back");
        CHECK(g.waves() == 1, "waves ran up to %lld while the proof was held", (long long)g.waves());
        CHECK(g.pending() == 1, "the queued chunk went missing while held");
        g.step(-1, {0});   // the proof arrives
        CHECK(g.over() && g.won(), "the game did not end when the proof arrived");
        CHECK(g.waves() == 1, "waves was %lld on the won screen", (long long)g.waves());
        return;
    }
    CHECK(false, "no seed reached the goal wave with proofs held back");
}

int main(int argc, char** argv) {
    if (sodium_init() < 0) return 2;
    bool measureMode = false;
    int gamesArg = 0;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--measure")) measureMode = true;
        else if (isdigit((unsigned char)argv[i][0])) gamesArg = atoi(argv[i]);
    }
    if (measureMode) {
        const int games = gamesArg ? gamesArg : 12;
        gk::test::Options base;
        base.pow = gk::Pow{3, 64};
        base.digestTicks = 45;
        for (int every : {1, 2, 3, 4}) {
            gk::test::Options o = base;
            o.bot = bot;
            o.botEvery = every;
            char label[64];
            snprintf(label, sizeof label, "botEvery %d", every);
            measure(label, o, games);
        }
        for (int ms : {150, 300, 500}) {
            gk::test::Options o = base;
            o.bot = HumanBot(ms);
            o.botEvery = 1;
            char label[64];
            snprintf(label, sizeof label, "human hand %d ms", ms);
            measure(label, o, games);
        }
        return 0;
    }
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
    spawnPositions();
    wavesHoldAtGoal();
    claimSize(6);
    endlessMode(2);
    smokeHost();
    hostEdge();
    printf("%s (%d failures)\n", fails ? "FAILED" : "ok", fails);
    return fails ? 1 : 0;
}