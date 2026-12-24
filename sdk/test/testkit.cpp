#include "testkit.h"
#include "beacon.h"
#include "check.h"
#include "claim.h"
#include "record.h"
#include "score.h"
#include "board.h"
#include <chrono>
#include <thread>
#include <sodium.h>
#include <cstdio>
#include <algorithm>
#include <cstring>
#include <deque>
#include <fstream>

using nlohmann::json;

namespace gk::test {

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

std::string randomSeed() { unsigned char s[32]; randombytes_buf(s, 32); return toHex(s, 32); }

static uint32_t findNonce(const std::string& game, const unsigned char seed[32], int64_t chunk, const Queued& qd, const Pow& pow) {
    for (uint32_t n = 0;; n++) if (digestOk(game, seed, (uint32_t)chunk, (uint32_t)qd.tick, qd.hash, n, pow)) return n;
}

Played play(const Spec& spec, const std::string& seedHex, const Options& o) {
    Limits lim;
    std::string why;
    auto gp = spec.make(seedHex, o.params, lim, why);
    if (!gp) { printf("make: %s\n", why.c_str()); return {}; }
    Game& g = *gp;
    unsigned char seed[32];
    hex32(seedHex, seed);
    Record rec;
    int64_t readyAt = 0;
    while (!g.over()) {
        // Proofs arrive digestTicks apart, in queue order (the workers' time).
        std::vector<int64_t> ds;
        std::vector<std::pair<int64_t, uint32_t>> dg;
        if (!g.queue().empty() && g.tick() >= readyAt) {
            const int64_t c = g.chunks();
            ds.push_back(c);
            dg.push_back({c, findNonce(spec.id, seed, c, g.queue()[0], o.pow)});
            readyAt = g.tick() + o.digestTicks;
        }
        const int in = (o.botEvery <= 1 || g.tick() % o.botEvery == 0) ? o.bot(g) : -1;
        rec.add(g.tick(), in, dg);
        const std::string err = g.step(in, ds);
        if (!err.empty()) { printf("step error: %s\n", err.c_str()); break; }
    }
    rec.end = g.tick();
    return {seedHex, rec, g.stateHash32(), g.won(), g.tick(), g.summary()};
}

// The rules' ticks a second (seconds in what the kit prints, and a claim's age).
static double hzOf(const Spec& sp, const json& params) {
    Limits lim; std::string why;
    sp.make(std::string(64, '1'), params, lim, why);
    return std::max(1, lim.tickHz);
}

void report(const Spec& spec, const Options& o, int n, const char* label) {
    int won = 0;
    for (int i = 0; i < n; i++) {
        Played pl = play(spec, randomSeed(), o);
        won += pl.won ? 1 : 0;
        if (o.show) printf("%s: %s %.0f s %s, record %zu B\n", label, pl.won ? "WON " : "lost", pl.ticks / hzOf(spec, o.params), pl.summary.dump().c_str(), pl.rec.toBin().size());
    }
    printf("%s: the bot won %d/%d\n", label, won, n);
}

int run(const Spec& sp, const Options& o) {
    fails = 0;
    const double hz = hzOf(sp, o.params);
    if (sodium_init() < 0) return 1;
    int won = 0;
    int64_t sumTicks = 0;
    size_t maxBin = 0;
    Played last{};
    for (int i = 0; i < o.games; i++) {
        Played pl = play(sp, randomSeed(), o);
        if (pl.won) { won++; sumTicks += pl.ticks; last = pl; }
        maxBin = std::max(maxBin, pl.rec.toBin().size());
        if (o.show) printf("game %d: %s %lld ticks (%.0f s) %s, %zu inputs, record %zu B\n", i, pl.won ? "WON " : "lost", (long long)pl.ticks,
                           pl.ticks / hz, pl.summary.dump().c_str(), pl.rec.inputs.size(), pl.rec.toBin().size());
        // (1) replay to the same state, (2) through JSON and binary
        std::vector<Digest> dg;
        json r = replay(sp, pl.seed, o.params, pl.rec, true, &dg);
        CHECK(r.value("ok", false) && r.value("hash", 0u) == pl.hash, "replay differs: %s", r.dump().c_str());
        Record viaJson, viaBin;
        std::string why;
        CHECK(Record::fromJson(sp, pl.rec.toJson(sp, pl.seed), viaJson, why), "json: %s", why.c_str());
        CHECK(Record::fromBin(pl.rec.toBin(), viaBin, why), "bin: %s", why.c_str());
        CHECK(replay(sp, pl.seed, o.params, viaBin, true, nullptr).value("hash", 0u) == pl.hash, "binary replay differs");
        if (pl.won) {
            json c = checkGame(sp, pl.seed, o.params, o.pow, pl.rec, false, true);
            CHECK(c.value("ok", false), "won game fails its check: %s", c.dump().c_str());
        }
    }
    printf("bot: %d/%d won, avg win %.0f s, largest record %zu B\n", won, o.games, won ? sumTicks / hz / won : 0.0, maxBin);
    CHECK(won >= o.minWins, "the bot won %d (want %d): rules too hard for it?", won, o.minWins);
    if (!last.won) { printf("%d failures\n", fails); return fails ? fails : 1; }

    if (!o.vectorsOut.empty()) {
        // Records for the verifier's native-vs-wasm comparison (seed, params, record as Record::toBin hex).
        json out = json::array();
        for (int i = 0; i < 4; i++) {
            Played pl = play(sp, randomSeed(), o);
            const auto bin = pl.rec.toBin();
            out.push_back({{"seed", pl.seed}, {"params", o.params}, {"record", toHex(bin.data(), bin.size())}, {"won", pl.won}, {"hash", pl.hash}});
        }
        // The leaderboard's rules too, when they are others (an endless mode).
        if (o.scoreParams.is_object() && !o.scoreParams.empty()) {
            Options so = o;
            so.params = o.scoreParams;
            Played pl = play(sp, randomSeed(), so);
            const auto bin = pl.rec.toBin();
            out.push_back({{"seed", pl.seed}, {"params", so.params}, {"record", toHex(bin.data(), bin.size())}, {"won", pl.won}, {"hash", pl.hash}});
        }
        const auto bin = last.rec.toBin();
        out.push_back({{"seed", last.seed}, {"params", o.params}, {"record", toHex(bin.data(), bin.size())}, {"won", true}, {"hash", last.hash}});
        std::ofstream(o.vectorsOut) << out.dump() << "\n";
    }

    // (3) tampering
    {
        // A changed input that changes the game (some don't: steering into a wall), early enough
        // that later proofs are bound to the changed states.
        Record t = last.rec;
        bool tampered = false;
        for (size_t k = 0; k < t.inputs.size() / 2 && !tampered; k++) {
            Record u = last.rec;
            u.inputs[k].second ^= 1;
            json r = replay(sp, last.seed, o.params, u, true, nullptr);
            if (!r.value("ok", false) || r.value("hash", 0u) != last.hash) { t = u; tampered = true; }
        }
        if (tampered) CHECK(!checkGame(sp, last.seed, o.params, o.pow, t, false, true).value("ok", false), "changed input accepted");
        t = last.rec;
        if (!t.digests.empty()) {
            // A changed nonce that is NOT a valid proof (with cheap test proofs, +1 can still be one).
            std::vector<Digest> dg;
            replay(sp, last.seed, o.params, last.rec, true, &dg);
            const size_t k = t.digests.size() / 2;
            unsigned char seed[32];
            hex32(last.seed, seed);
            uint32_t& nonce = std::get<2>(t.digests[k]);
            const Digest& d = dg[k];
            do nonce++; while (digestOk(sp.id, seed, (uint32_t)d.chunk, (uint32_t)d.tick, d.state, nonce, o.pow));
        }
        CHECK(!checkGame(sp, last.seed, o.params, o.pow, t, false, true).value("ok", false), "changed nonce accepted");
        t = last.rec;
        t.digests.pop_back();
        CHECK(!checkGame(sp, last.seed, o.params, o.pow, t, false, true).value("ok", false), "missing proof accepted");
        std::string other = last.seed; other[0] = other[0] == 'a' ? 'b' : 'a';
        CHECK(!checkGame(sp, other, o.params, o.pow, last.rec, false, true).value("ok", false), "other seed accepted");
    }

    // (4) a claim through the gifter's check: a game seeded from a fake beacon + a game key.
    {
        Beacon b; b.id = 4242; b.tsMs = 1000000;
        unsigned char pk[32], sk[64];
        std::string seedHex;
        Played pl;
        for (int tries = 0; tries < 30; tries++) {   // new beacon + key each try (a bot is deterministic)
            randombytes_buf(b.hash, 32);
            crypto_sign_keypair(pk, sk);
            seedHex = gameSeed(sp.id, b, pk);
            pl = play(sp, seedHex, o);
            // A win whose claim fits (a long game's record may not: the claim carries it whole).
            if (pl.won && pl.rec.toBin().size() + 160 <= kMaxClaimBytes) break;
            if (pl.won) printf("claim: a win at %lld ticks is too long to claim (record %zu bytes)\n", (long long)pl.ticks, pl.rec.toBin().size());
        }
        CHECK(pl.won, "no win on the beacon seed");
        Claim c; c.game = sp.id; c.rulesVersion = sp.rulesVersion; c.beaconId = b.id; memcpy(c.pub, pk, 32); c.record = pl.rec.toBin();
        unsigned char action[32]; randombytes_buf(action, 32);
        const auto payload = signClaim(c, sk, "logos-test", action, "");
        printf("claim: %zu bytes (at most %zu)\n", payload.size(), kMaxClaimBytes);
        CHECK(payload.size() <= kMaxClaimBytes, "claim too big for the allocator (4096 B per request)");
        GifterConfig cfg; std::string why;
        Limits lim; sp.make(seedHex, o.params, lim, why);
        const bool allowed = GifterConfig::fromJson({{"games", {{{"game", sp.id}, {"rulesVersion", sp.rulesVersion}, {"params", o.params}, {"pow", o.pow.toJson()},
                                                  {"minChunks", lim.goalChunks}, {"minTicks", lim.minTicks}}}}}, cfg, why);
        CHECK(allowed, "no gifter can allow these rules: %s (a win needs at least one proof: Limits::goalChunks)", why.c_str());
        if (!allowed) return fails;
        auto lookup = [&](uint64_t id, Beacon& out, std::string& w, bool& un) { un = false; if (id != b.id) { w = "unknown"; return false; } out = b; return true; };
        auto vf = [&](const Allowed&) { return nativeVerifier(sp); };
        const int64_t now = b.tsMs + (int64_t)(pl.ticks * 1000 / hz) + 5000;
        json req = {{"auth_type", kAuthType}, {"domain", "logos-test"}, {"action_hex", toHex(action, 32)}, {"payload_hex", toHex(payload.data(), payload.size())}};
        json v = verifyClaim(req, cfg, vf, lookup, now);
        CHECK(v.value("ok", false) && v.value("nullifier", "") == seedHex, "good claim refused: %s", v.dump().c_str());
        json r2 = req; unsigned char a2[32]; randombytes_buf(a2, 32); r2["action_hex"] = toHex(a2, 32);
        CHECK(!verifyClaim(r2, cfg, vf, lookup, now).value("ok", true), "re-aimed claim accepted");
        CHECK(!verifyClaim(req, cfg, vf, lookup, b.tsMs + 1000).value("ok", true), "claim older than its beacon accepted");
        GifterConfig dear = cfg; dear.games[0].pow.bits = 12;
        CHECK(!verifyClaim(req, dear, vf, lookup, now).value("ok", true), "cheaper proofs accepted at a higher price");
        GifterConfig none = cfg; none.games[0].game = "not-" + sp.id;
        CHECK(!verifyClaim(req, none, vf, lookup, now).value("ok", true), "game not on the allowlist accepted");
    }

    // (5) scores: a signed score with its record checks out where it's received; a changed score,
    // name or record doesn't; two leaderboards on one bus (a loopback Delivery) agree.
    if (sp.score) {
        // Scores are played under scoreParams when the game has them (any ending may score).
        const bool sep = o.scoreParams.is_object() && !o.scoreParams.empty();
        Options so_ = o;
        if (sep) so_.params = o.scoreParams;
        const json& sparams = so_.params;
        Beacon b; b.id = 777; b.tsMs = 2000000;
        unsigned char pk[32], sk[64];
        std::string seedHex;
        Played pl;
        for (int tries = 0; tries < 30; tries++) {
            randombytes_buf(b.hash, 32);
            crypto_sign_keypair(pk, sk);
            seedHex = gameSeed(sp.id, b, pk);
            pl = play(sp, seedHex, so_);
            if (pl.won || (sep && scoreOf(sp, seedHex, sparams, pl.rec).value("ok", false))) break;
        }
        json so = scoreOf(sp, seedHex, sparams, pl.rec);
        CHECK(so.value("ok", false), "no score for a %s game: %s", sep ? "finished" : "won", so.dump().c_str());
        auto lookup = [&](uint64_t id, Beacon& out, std::string& w, bool& un) { un = false; if (id != b.id) { w = "unknown"; return false; } out = b; return true; };
        json msg = makeScore(sp, b, pk, sk, pl.rec, so.value("score", (int64_t)0), so.value("ticks", (int64_t)0), 1234, "  Ada\u202e Lovelace  ");
        CHECK(msg["name"] == "Ada Lovelace", "name not cleaned: %s", msg["name"].dump().c_str());
        json v = verifyScore(sp, sparams, o.pow, msg, lookup);
        CHECK(v.value("ok", false) && v["score"] == msg["score"], "good score refused: %s", v.dump().c_str());
        json bad = msg; bad["score"] = msg.value("score", (int64_t)0) + 1;
        CHECK(!verifyScore(sp, sparams, o.pow, bad, lookup).value("ok", true), "changed score accepted");
        bad = msg; bad["name"] = "Mallory";
        CHECK(!verifyScore(sp, sparams, o.pow, bad, lookup).value("ok", true), "changed name accepted");
        bad = msg; bad["game"] = "not-" + sp.id;
        CHECK(!verifyScore(sp, sparams, o.pow, bad, lookup).value("ok", true), "another game's score accepted");
        // A changed input that changes the score: one that doesn't (steering into a wall, a last move
        // nothing depends on) is the same score, rightly taken.
        Record t = pl.rec;
        bool changed = t.inputs.empty();
        for (size_t k = t.inputs.size() / 2; k < t.inputs.size() && !changed; k++) {
            Record u = pl.rec;
            u.inputs[k].second ^= 1;
            const json r = scoreOf(sp, seedHex, sparams, u);
            if (!r.value("ok", false) || r["score"] != so["score"] || r["ticks"] != so["ticks"]) { t = u; changed = true; }
        }
        if (changed) bad = makeScore(sp, b, pk, sk, t, so.value("score", (int64_t)0), so.value("ticks", (int64_t)0), 1234, "x");
        if (changed) CHECK(!verifyScore(sp, sparams, o.pow, bad, lookup).value("ok", true), "a score whose record doesn't end there accepted");
        printf("score: %lld %s, message %zu bytes\n", (long long)so.value("score", (int64_t)0), sp.scoreUnit.c_str(), msg.dump().size());

        auto bus = std::make_shared<LoopbackBus>();
        Board a(sp, sparams, o.pow, lookup, loopback(bus), ""), c(sp, sparams, o.pow, lookup, loopback(bus), "");
        a.post(msg);
        bad = msg; bad["score"] = 1;   // a forged one on the bus
        { const std::string body = bad.dump(); std::string w; loopback(bus)->send(scoreTopic(sp.id), std::vector<unsigned char>(body.begin(), body.end()), w); }
        json lc;
        for (int i = 0; i < 100; i++) {
            lc = c.list(10);
            if (lc.value("checked", 0) >= 1 && lc.value("refused", 0) >= 1) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
        }
        CHECK(lc.value("count", 0) == 1 && lc["entries"][0]["name"] == "Ada Lovelace" && !lc["entries"][0].value("mine", true),
              "the other board didn't list the score: %s", lc.dump().c_str());
        CHECK(lc.value("refused", 0) >= 1, "the forged score wasn't refused: %s", lc.dump().c_str());
        json la = a.list(10);
        CHECK(la.value("count", 0) == 1 && la["myBest"].is_object() && la["myBest"].value("mine", false), "the poster's board: %s", la.dump().c_str());
    }
    printf("%s (%d failures)\n", fails ? "FAILED" : "ok", fails);
    return fails;
}

}
