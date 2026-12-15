// gamekit's mode probe (run by sdk/check-game.sh): every mode a game can be played in must cost
// proof of work, because the check of a finished game (gk::checkGame) demands only the proofs the
// game earned. A mode that never queues a chunk is checked by replay alone, and a replay is free to
// fabricate: a bot plays it offline in a second.
//
// It asks the game's own module surface (makeHost().snapshot()) for the rules a claim game and a
// scored game are played under (params, scoreParams), then for each:
//  - claim rules: a win must hold goalChunks > 0 proofs;
//  - scored rules (games with Spec::score): the game's bot must earn and digest at least one chunk
//    within a few games (each capped at kCapTicks).
// Built with the game's sources like the harness: GK_HOST_INCLUDE, GK_GAME_INCLUDE, GK_NS name them.
#include GK_GAME_INCLUDE
#include GK_HOST_INCLUDE
#include "bot.h"
#include <cstdio>
#include <sodium.h>

using nlohmann::json;

static const int64_t kCapTicks = 30 * 60 * 15;   // 15 minutes of game time at 30 Hz

static std::string seed() { unsigned char s[32]; randombytes_buf(s, 32); return gk::toHex(s, 32); }

// One game under these params, the bot deciding every GK_NS::kBotEvery ticks; digestions arrive 45
// ticks apart, in queue order, as the session's workers deliver them (the rules don't see nonces:
// the session and checkGame check those). Returns the most chunks digested, or -1 + why.
static int64_t digested(const gk::Spec& sp, const json& params, int64_t& ticks, std::string& why) {
    gk::Limits lim;
    const std::string sh = seed();
    auto g = sp.make(sh, params, lim, why);
    if (!g) return -1;
    int64_t readyAt = 0, most = 0;
    while (!g->over() && g->tick() < kCapTicks && (lim.maxTicks <= 0 || g->tick() < lim.maxTicks)) {
        std::vector<int64_t> ds;
        if (!g->queue().empty() && g->tick() >= readyAt) {
            ds.push_back(g->chunks());
            readyAt = g->tick() + 45;
        }
        const int every = GK_NS::kBotEvery;
        const int in = (every <= 1 || g->tick() % every == 0) ? GK_NS::bot(*g) : -1;
        why = g->step(in, ds);
        if (!why.empty()) return -1;
        most = std::max(most, g->chunks());
        if (most > 0) break;   // that's all this probe needs
    }
    ticks = g->tick();
    return most;
}

int main() {
    if (sodium_init() < 0) return 2;
    const gk::Spec sp = GK_NS::spec();
    auto host = GK_NS::makeHost();
    const json snap = json::parse(host->snapshot());
    const json params = snap.value("params", json::object()), scoreParams = snap.value("scoreParams", json::object());
    int fails = 0;

    gk::Limits lim;
    std::string why;
    if (!sp.make(seed(), params, lim, why)) { printf("FAIL claim rules: no game (%s)\n", why.c_str()); return 1; }
    if (lim.goalChunks <= 0) { printf("FAIL claim rules: a win holds no proofs (goalChunks %lld): a claim would be checked by replay alone\n", (long long)lim.goalChunks); fails++; }
    else printf("claim rules: a win holds %lld proofs\n", (long long)lim.goalChunks);

    if (!sp.score) {
        printf("scored rules: the game keeps no scores\n");
    } else {
        const bool own = scoreParams != params;
        int64_t best = 0, ticks = 0;
        for (int i = 0; i < 4 && best == 0; i++) {
            const int64_t d = digested(sp, scoreParams, ticks, why);
            if (d < 0) { printf("FAIL scored rules: %s\n", why.c_str()); return 1; }
            best = std::max(best, d);
        }
        if (best == 0) {
            printf("FAIL scored rules%s: the bot earned no chunk in 4 games (up to %lld s each): a score would be checked by replay "
                   "alone. Keep queueing chunks in every scored mode (uncapped in an endless one, as Bubble does).\n",
                   own ? " (scoreParams)" : "", (long long)(kCapTicks / 30));
            fails++;
        } else {
            printf("scored rules%s: a chunk digested by tick %lld\n", own ? " (scoreParams)" : "", (long long)ticks);
        }
    }
    host.reset();
    printf("%s\n", fails ? "modes: FAILED" : "modes: ok");
    return fails ? 1 : 0;
}
