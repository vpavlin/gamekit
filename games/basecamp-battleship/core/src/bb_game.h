#pragma once
// Basecamp Battleship on gk::mp (the gamekit multiplayer layer).
//
// The rules are in bb.{h,cpp}; this file is the TurnGame: how a match maps onto the layer's slots.
//
//   round 0       slot "fleet"   both seats: {"root": <Merkle root of the 100 cell commitments>}
//   then          slot "shot"    the shooter: {"cell": 0..99}
//                 slot "answer"  the defender: {"bit": 0|1, "salt": <64 hex>, "proof": [7 x 64 hex]}
//   at 17 hits    slot "reveal"  both seats: {"ships": [...5], "salt": <master salt 64 hex>}
//
// Commitments. A message may be at most 4 KiB (gk::mp::kMaxBytes), so the 100 per-cell commitments
// do not fit in one message as a list (100 x 64 hex + the envelope is about 6.7 KiB). They are
// committed as a Merkle root instead:
//   salt_i    = sha256("gk-bb/salt\n" + masterSalt + "\n" + i)                   (64 hex)
//   leaf_i    = gk::mp::commit("cell:<i>:<bit>", salt_i, room, 0, seat)          (round 0, that seat)
//   root      = Merkle root of the 128-leaf tree (100 real leaves + 28 fixed empty leaves)
// An answer opens one leaf with its salt and a 7-sibling proof; the final reveal hands over the one
// master salt, so every leaf can be recomputed and the whole 100-cell bit board checked against the
// root. The winner reveals too: a fleet committed as all water fails that check and loses.

#include <cstdint>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>
#include "mp.h"
#include "bb.h"

namespace bb {

constexpr int kTreeLeaves = 128;
constexpr int kTreeDepth = 7;   // 2^7 = 128

// "cell:<i>:<bit>"
std::string cellData(int index, int bit);
// The salt of a cell, derived from the fleet's master salt.
std::string saltAt(const std::string& masterSalt, int index);
// The Merkle root of a fleet's 100 cell commitments (round 0, seat).
std::string fleetRoot(const std::string& room, int seat, const Bits& bits, const std::string& masterSalt);
// The 7-sibling Merkle proof for one leaf.
std::vector<std::string> merkleProof(const std::string& room, int seat, const Bits& bits, const std::string& masterSalt, int index);
// Does (index, bit, salt, proof) open leaf `index` of this root?
bool verifyCell(const std::string& room, int seat, const std::string& root, int index, int bit, const std::string& salt,
                const std::vector<std::string>& proof);

class Game : public gk::mp::TurnGame {
public:
    Game(int seats, std::string room);

    std::vector<gk::mp::Due> due() const override;
    std::string check(const gk::mp::Due& d, const nlohmann::json& body) const override;
    std::string resolve(const std::vector<gk::mp::Due>& d, const std::vector<nlohmann::json>& bodies,
                        const std::vector<bool>& skipped) override;
    void eliminate(int seat) override;
    uint32_t stateHash32() const override;
    bool over() const override { return over_; }
    std::vector<int> winners() const override { return winners_; }
    nlohmann::json view(int seat) const override;

    // Ship JSON helpers (used by the host and the tests).
    static nlohmann::json shipsToJson(const std::vector<Ship>& ships);
    static bool shipsFromJson(const nlohmann::json& j, std::vector<Ship>& out);

    enum Stage { Fleet = 0, Shot = 1, Answer = 2, Reveal = 3, Done = 4 };
    Stage stage() const { return stage_; }
    int hits(int seat) const { return seat == 0 ? hits_[0] : hits_[1]; }
    int pendingCell() const { return pendingCell_; }
    const std::string& root(int seat) const { return root_[seat == 0 ? 0 : 1]; }

private:
    std::string stageName() const;
    bool validReveal(int seat, const nlohmann::json& body) const;

    int n_ = 2;
    std::string room_;
    Stage stage_ = Fleet;
    bool live_[2] = {true, true};
    std::string root_[2];
    int shooter_ = 0;
    int pendingCell_ = -1, pendingShooter_ = -1;
    bool shotBy_[2][kCells] = {};
    bool hitCell_[2][kCells] = {};
    int hits_[2] = {0, 0};
    struct ShotRec {
        int by = 0, cell = 0, bit = 0;
    };
    std::vector<ShotRec> shots_;
    bool revealOk_[2] = {false, false};
    std::vector<Ship> revealed_[2];
    bool over_ = false;
    std::vector<int> winners_;
};

gk::mp::Spec bbSpec();

}  // namespace bb
