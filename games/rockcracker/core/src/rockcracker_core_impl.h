#pragma once

#include <string>
#include <cstdint>
#include "logos_module_context.h"

struct RockcrackerCorePrivate;

/**
 * RockcrackerCoreImpl - the game behind the Rockcracker Basecamp view, on gamekit (the game SDK).
 *
 * The view only draws and steers. This module runs the rules on its own loop, records the game,
 * proves every digested chunk with proof of work in background threads, checks a finished game the way the
 * gifter will, and signs the claim (produce_auth). verify_auth is the gifter's side.
 *
 * Module glue rules: every public method returns a JSON string, no default arguments, at most
 * 4 arguments, no trailing comments on declarations.
 */
class RockcrackerCoreImpl : public LogosModuleContext
{
public:
    RockcrackerCoreImpl();
    ~RockcrackerCoreImpl() override;

    // The current game id, the rules, the proof-of-work settings and the thread count.
    std::string snapshot();

    // A new game (the previous one stops). optionsJson: {"scored"?: true (endless, for the
    // leaderboard), "practice"?: true, "beacon"?: source}.
    // -> {"ok", "gameId", "params", "pow", "scored", "claimable", "practice", "beacon"}. It runs while frame() is called.
    std::string newGame(const std::string& optionsJson);

    // Steer and get the picture. inputJson: {"rot": -1|0|1, "thrust": bool, "fire": bool,
    // "giveUp"?: bool (endless)}.
    // -> {"ok", "tick", "seconds", "over", "won", "why", "ship", "bullets", "rocks", "points", "wave",
    // "waves", "goal", "chunk", "chunks", "chunksNeeded", "pending", "lives", "proofs", "check",
    // "claimBytes", "endless"}.
    // Without a frame for 400 ms the game pauses.
    std::string frame(const std::string& gameId, const std::string& inputJson);

    // Stop the game and its digestion.
    std::string abandon(const std::string& gameId);

    // The game's record so far: {"ok", "game", "seed", "params", "pow", "record", "claimable", "beacon", "gameKey"}.
    std::string record(const std::string& gameId);

    // Check any record against this module's rules: {"ok", "reason", ...}.
    std::string checkRecord(const std::string& seedHex, const std::string& recordJson);

    // The allocator's auth vector "gk-play", the player's side: the won game's claim, signed for this action.
    // requestJson: {"auth_type", "domain", "action_hex", "args"?: {"gameId"?, "audience"?}} -> {"payload_hex"} or {"error"}.
    std::string produce_auth(const std::string& requestJson);

    // The gifter's side: check a claim. requestJson: {"auth_type", "payload_hex", "domain", "action_hex",
    // "config": {"games": [allowlist entries], "lezUrl"?, "audience"?, "maxBeaconAgeS"?}}
    // -> {"ok", "reason"?, "nullifier"?, "identity"?, "scheme"?} or {"error"}.
    std::string verify_auth(const std::string& requestJson);

    // Post this finished, checked game's score on Logos Delivery (signed, with its record, so every
    // receiver can replay it). -> {"ok", "score", "ticks", "name"} or {"ok": false, "error"}
    std::string postScore(const std::string& gameId);

    // The leaderboard: every received score that checked out. -> {"ok", "status", "entries": [{"rank",
    // "score", "ticks", "name", "when", "mine"}] (top 10), "count", "myBest", "checked", "refused",
    // "lowerIsBetter", "unit", "nickname"}
    std::string leaderboard();

    // The name this player posts scores under (kept in this module's data). -> {"ok", "name"}
    std::string nickname();

    // Sets it (cleaned: up to 24 characters, no control characters). -> {"ok", "name"}
    std::string setNickname(const std::string& name);

    // Claim an RLN membership with this checked win: this Basecamp's rln_module registers one
    // delegated to the gamekit gifter, which checks the game (auth vector gk-play) and pays.
    // -> {"ok", "state": "asking" | "pending" | "active" | "failed", "message"?} at once; claimStatus follows it.
    std::string claim(const std::string& gameId);

    // Where this game's claim stands. -> {"ok", "available", "state", "message"?, "membership"?}
    std::string claimStatus(const std::string& gameId);

private:
    RockcrackerCorePrivate* d;
};