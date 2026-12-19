#pragma once
// The Arcade's engine: a signed directory of gamekit games and a leaderboard for each of them.
//
// The directory (arcade/index): which games exist, where to install them from (their repos),
// their icons and blurbs, and for each rules version the game's WASM verifier (by sha256). It is
// signed with the Arcade's key; the newest verified copy wins: this module's cache, the network
// (indexUrls), or the copy built in. A new game is a new directory, not a new Arcade.
//
// The leaderboards: every listed game's scores arrive on its score topic (score.h); each is
// checked by replaying its record in that game's WASM verifier (wasm3) with every proof of work,
// so the Arcade lists scores from games whose code it doesn't have, and trusts no one.
//
// Plain C++ (no Logos SDK): the module forwards to it, and the tests drive it on a loopback.
#include <atomic>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>
#include "beacon.h"
#include "board.h"
#include "lobby.h"
#include "verifier_store.h"

namespace arcade {

struct Config {
    std::function<std::string()> dataDir;                                   // cache, verifiers, boards
    std::function<std::unique_ptr<gk::ScoreTransport>()> transport;         // how scores arrive
    std::vector<std::string> indexUrls;                                     // where newer directories are
    std::string indexKeyHex;                                                // the directory's signer (pinned)
    std::string builtinIndex;                                               // the signed directory built in
    std::string beacon = gk::kDefaultBeacon;
    gk::BeaconLookup lookup;                                                // tests: a fake beacon
    int64_t refreshEveryMs = 30 * 60 * 1000;
};

// Checks a signed directory document {"index", "key", "sig"}: the key must be keyHex and the
// signature good. "" or why it isn't.
std::string verifyIndex(const nlohmann::json& doc, const std::string& keyHex);

class Arcade {
public:
    explicit Arcade(Config cfg);
    ~Arcade();
    // {"ok", "seq", "source", "fetched", "games": [{id, name, app, core, tagline, blurb, controls,
    //  icon, repos, score, membership, "board": {status, count, top: [{rank, score, ticks, name}]}}], "proposeLink": WhisperBox form link or "", "proposeForm": its file or ""}
    nlohmann::json games();
    // One game's board: Board::list(n) + "game".
    nlohmann::json leaderboard(const std::string& id, int n);
    // A game's picture: {"ok", "shot": a data URL or ""}. Apart from games(), which the view polls.
    nlohmann::json shot(const std::string& id);
    // The lobby, started on first use.
    Lobby& lobby();
    // Look for a newer directory now. {"ok", "seq", "source"}
    nlohmann::json refresh();

private:
    void run();
    bool adopt(const nlohmann::json& doc, const std::string& source, bool persist);
    void startBoards();
    std::string dir() const;

    Config cfg_;
    std::mutex m_;
    std::condition_variable cv_;
    nlohmann::json index_;          // the verified directory in use
    std::string source_;
    int64_t fetchedMs_ = 0;
    std::map<std::string, std::unique_ptr<gk::Board>> boards_;
    std::map<std::string, std::string> boardKeys_;   // game id -> the rules and score its board was made with
    std::unique_ptr<gk::VerifierStore> store_;
    std::unique_ptr<Lobby> lobby_;
    std::mutex lobbyMu_;
    std::atomic<bool> stop_{false}, refreshNow_{false};
    std::thread worker_;
};

}
