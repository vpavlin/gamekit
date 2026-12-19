#include "bb_game.h"
#include <algorithm>
#include <cstdio>
#include <sodium.h>

using nlohmann::json;
using gk::mp::Due;

namespace bb {

namespace {

// JSON integers can be 64-bit: range-check before narrowing to int.
bool toInt64(const json& x, int64_t& v) {
    if (x.is_number_unsigned()) {
        const uint64_t u = x.get<uint64_t>();
        if (u > (uint64_t)INT64_MAX) return false;
        v = (int64_t)u;
        return true;
    }
    if (x.is_number_integer()) {
        v = x.get<int64_t>();
        return true;
    }
    return false;
}

bool isHex(const std::string& s, size_t n) {
    if (s.size() != n) return false;
    for (unsigned char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

std::string sha256Hex(const std::string& s) {
    unsigned char h[crypto_hash_sha256_BYTES];
    crypto_hash_sha256(h, (const unsigned char*)s.data(), s.size());
    static const char* hx = "0123456789abcdef";
    std::string out;
    out.reserve(crypto_hash_sha256_BYTES * 2);
    for (unsigned char c : h) { out.push_back(hx[c >> 4]); out.push_back(hx[c & 15]); }
    return out;
}

std::string leafOf(const std::string& room, int seat, int index, int bit, const std::string& salt) {
    return gk::mp::commit(cellData(index, bit), salt, room, 0, seat);
}

// The 128 leaves of a fleet: the 100 cell commitments and 28 fixed empty leaves.
std::vector<std::string> leavesOf(const std::string& room, int seat, const Bits& bits, const std::string& masterSalt) {
    std::vector<std::string> l(kTreeLeaves);
    const std::string empty = sha256Hex("gk-mp-battleship/empty");
    for (int i = 0; i < kCells; i++) l[(size_t)i] = leafOf(room, seat, i, bits[(size_t)i] ? 1 : 0, saltAt(masterSalt, i));
    for (int i = kCells; i < kTreeLeaves; i++) l[(size_t)i] = empty;
    return l;
}

std::vector<std::vector<std::string>> treeLevels(const std::vector<std::string>& leaves) {
    std::vector<std::vector<std::string>> levels;
    levels.push_back(leaves);
    while (levels.back().size() > 1) {
        const auto& cur = levels.back();
        std::vector<std::string> next(cur.size() / 2);
        for (size_t j = 0; j < next.size(); j++) next[j] = sha256Hex(cur[2 * j] + cur[2 * j + 1]);
        levels.push_back(std::move(next));
    }
    return levels;
}

uint32_t fnv(uint32_t h, int64_t v) {
    for (int i = 0; i < 8; i++) { h ^= (uint32_t)(v >> (8 * i)) & 0xff; h *= 16777619u; }
    return h;
}
uint32_t fnv(uint32_t h, const std::string& s) {
    for (unsigned char c : s) { h ^= c; h *= 16777619u; }
    return fnv(h, (int64_t)s.size());
}

}  // namespace

std::string cellData(int index, int bit) { return "cell:" + std::to_string(index) + ":" + (bit ? "1" : "0"); }

std::string saltAt(const std::string& masterSalt, int index) {
    return sha256Hex("gk-bb/salt\n" + masterSalt + "\n" + std::to_string(index));
}

std::string fleetRoot(const std::string& room, int seat, const Bits& bits, const std::string& masterSalt) {
    const auto levels = treeLevels(leavesOf(room, seat, bits, masterSalt));
    return levels.back().empty() ? std::string() : levels.back()[0];
}

std::vector<std::string> merkleProof(const std::string& room, int seat, const Bits& bits, const std::string& masterSalt, int index) {
    const auto levels = treeLevels(leavesOf(room, seat, bits, masterSalt));
    std::vector<std::string> proof;
    int idx = index;
    for (size_t lvl = 0; lvl + 1 < levels.size(); lvl++) {
        const auto& cur = levels[lvl];
        if ((size_t)(idx ^ 1) < cur.size()) proof.push_back(cur[(size_t)(idx ^ 1)]);
        idx /= 2;
    }
    return proof;
}

bool verifyCell(const std::string& room, int seat, const std::string& root, int index, int bit, const std::string& salt,
                const std::vector<std::string>& proof) {
    if (index < 0 || index >= kCells) return false;
    if ((int)proof.size() != kTreeDepth) return false;
    std::string h = leafOf(room, seat, index, bit, salt);
    if (h.empty()) return false;
    int idx = index;
    for (const std::string& sib : proof) {
        h = (idx % 2 == 0) ? sha256Hex(h + sib) : sha256Hex(sib + h);
        idx /= 2;
    }
    return h == root;
}

json Game::shipsToJson(const std::vector<Ship>& ships) {
    json j = json::array();
    for (const Ship& s : ships) j.push_back({{"type", s.type}, {"row", s.row}, {"col", s.col}, {"rot", s.rot}});
    return j;
}

bool Game::shipsFromJson(const json& j, std::vector<Ship>& out) {
    out.clear();
    if (!j.is_array() || j.size() != (size_t)kShipCount) return false;
    for (const auto& e : j) {
        if (!e.is_object()) return false;
        auto geti = [&](const char* k, int lo, int hi, int& v) -> bool {
            if (!e.contains(k)) return false;
            int64_t v64 = 0;
            if (!toInt64(e[k], v64)) return false;
            if (v64 < lo || v64 > hi) return false;
            v = (int)v64;
            return true;
        };
        int t, r, c, ro;
        if (!geti("type", 0, kShipCount - 1, t)) return false;
        if (!geti("row", 0, kSize - 1, r)) return false;
        if (!geti("col", 0, kSize - 1, c)) return false;
        if (!geti("rot", 0, 3, ro)) return false;
        Ship s;
        s.type = t; s.row = r; s.col = c; s.rot = ro;
        out.push_back(s);
    }
    return true;
}

Game::Game(int seats, std::string room) : n_(seats), room_(std::move(room)) {
    std::fill(&shotBy_[0][0], &shotBy_[0][0] + 2 * kCells, false);
    std::fill(&hitCell_[0][0], &hitCell_[0][0] + 2 * kCells, false);
}

std::string Game::stageName() const {
    if (over_ || stage_ == Done) return "over";
    switch (stage_) {
        case Fleet: return "fleet";
        case Shot: return "shot";
        case Answer: return "answer";
        case Reveal: return "reveal";
        default: return "over";
    }
}

std::vector<Due> Game::due() const {
    std::vector<Due> d;
    if (over_) return d;
    if (stage_ == Fleet) {
        for (int s = 0; s < n_; s++) if (live_[s]) d.push_back({s, "fleet"});
    } else if (stage_ == Shot) {
        if (live_[shooter_]) d.push_back({shooter_, "shot"});
    } else if (stage_ == Answer) {
        const int def = 1 - shooter_;
        if (live_[def]) d.push_back({def, "answer"});
    } else if (stage_ == Reveal) {
        for (int s = 0; s < n_; s++) if (live_[s]) d.push_back({s, "reveal"});
    }
    return d;
}

bool Game::validReveal(int seat, const json& body) const {
    if (seat < 0 || seat >= n_) return false;
    std::vector<Ship> ships;
    if (!shipsFromJson(body.value("ships", json()), ships)) return false;
    std::string why;
    if (!validFleet(ships, why)) return false;
    if (!body.contains("salt") || !body["salt"].is_string()) return false;
    const std::string salt = body["salt"].get<std::string>();
    if (!isHex(salt, 64)) return false;
    const Bits bits = bitsOf(ships);
    if (fleetRoot(room_, seat, bits, salt) != root_[seat]) return false;
    // the destroyed fleet's ship cells must be exactly the proven hit cells
    if (hits_[seat] >= kShipCells) {
        for (int i = 0; i < kCells; i++)
            if (bits[(size_t)i] && !hitCell_[seat][i]) return false;
    }
    return true;
}

std::string Game::check(const Due& d, const json& body) const {
    if (!body.is_object()) return "no body";
    if (d.slot == "fleet") {
        if (stage_ != Fleet) return "not the fleet slot";
        if (root_[d.seat == 0 ? 0 : 1].size()) return "fleet already committed";
        if (!body.contains("root") || !body["root"].is_string() || !isHex(body["root"].get<std::string>(), 64)) return "no fleet root";
        return "";
    }
    if (d.slot == "shot") {
        if (stage_ != Shot) return "not the shot slot";
        if (d.seat != shooter_) return "not the shooter";
        if (!body.contains("cell")) return "no cell";
        int64_t cell64 = 0;
        if (!toInt64(body["cell"], cell64)) return "no cell";
        if (cell64 < 0 || cell64 >= kCells) return "cell out of range";
        const int cell = (int)cell64;
        if (shotBy_[d.seat == 0 ? 0 : 1][cell]) return "that cell was already fired at";
        return "";
    }
    if (d.slot == "answer") {
        if (stage_ != Answer) return "not the answer slot";
        if (d.seat != 1 - shooter_) return "not the defender";
        if (!body.contains("bit")) return "no bit";
        int64_t bit64 = 0;
        if (!toInt64(body["bit"], bit64)) return "no bit";
        if (bit64 != 0 && bit64 != 1) return "bad bit";
        const int bit = (int)bit64;
        if (!body.contains("salt") || !body["salt"].is_string() || !isHex(body["salt"].get<std::string>(), 64)) return "bad salt";
        if (!body.contains("proof") || !body["proof"].is_array() || body["proof"].size() != (size_t)kTreeDepth) return "bad proof";
        std::vector<std::string> proof;
        for (const auto& p : body["proof"]) {
            if (!p.is_string() || !isHex(p.get<std::string>(), 64)) return "bad proof";
            proof.push_back(p.get<std::string>());
        }
        if (pendingCell_ < 0) return "no pending shot";
        if (!verifyCell(room_, d.seat, root_[d.seat == 0 ? 0 : 1], pendingCell_, bit, body["salt"].get<std::string>(), proof))
            return "does not match the cell commitment";
        return "";
    }
    if (d.slot == "reveal") {
        if (stage_ != Reveal) return "not the reveal slot";
        std::vector<Ship> ships;
        if (!shipsFromJson(body.value("ships", json()), ships)) return "bad ships";
        std::string why;
        if (!validFleet(ships, why)) return why;
        if (!body.contains("salt") || !body["salt"].is_string() || !isHex(body["salt"].get<std::string>(), 64)) return "bad salt";
        const Bits bits = bitsOf(ships);
        if (fleetRoot(room_, d.seat, bits, body["salt"].get<std::string>()) != root_[d.seat == 0 ? 0 : 1])
            return "does not match the fleet commitment";
        if (hits_[d.seat == 0 ? 0 : 1] >= kShipCells) {
            for (int i = 0; i < kCells; i++)
                if (bits[(size_t)i] && !hitCell_[d.seat == 0 ? 0 : 1][i]) return "revealed ship cell was not hit";
        }
        return "";
    }
    return "unknown slot";
}

std::string Game::resolve(const std::vector<Due>& d, const std::vector<json>& bodies, const std::vector<bool>& skipped) {
    if (stage_ == Fleet) {
        for (size_t i = 0; i < d.size(); i++) {
            if (skipped[i]) continue;
            root_[d[i].seat == 0 ? 0 : 1] = bodies[i]["root"].get<std::string>();
        }
        stage_ = Shot;
        shooter_ = 0;
        return "";
    }
    if (stage_ == Shot) {
        const int seat = d[0].seat, cell = bodies[0]["cell"].get<int>();
        pendingCell_ = cell;
        pendingShooter_ = seat;
        shotBy_[seat == 0 ? 0 : 1][cell] = true;
        stage_ = Answer;
        return "";
    }
    if (stage_ == Answer) {
        const int seat = d[0].seat, bit = bodies[0]["bit"].get<int>();
        const int cell = pendingCell_;
        shots_.push_back({pendingShooter_, cell, bit});
        if (bit) { hits_[seat == 0 ? 0 : 1]++; hitCell_[seat == 0 ? 0 : 1][cell] = true; }
        pendingCell_ = pendingShooter_ = -1;
        shooter_ = 1 - shooter_;
        stage_ = (hits_[seat == 0 ? 0 : 1] >= kShipCells) ? Reveal : Shot;
        return "";
    }
    if (stage_ == Reveal) {
        for (size_t i = 0; i < d.size(); i++) {
            const int seat = d[i].seat == 0 ? 0 : 1;
            const bool ok = !skipped[i] && validReveal(seat, bodies[i]);
            revealOk_[seat] = ok;
            revealed_[seat].clear();
            if (ok) shipsFromJson(bodies[i]["ships"], revealed_[seat]);
        }
        int destroyed = -1;
        if (hits_[0] >= kShipCells) destroyed = 0;
        else if (hits_[1] >= kShipCells) destroyed = 1;
        winners_.clear();
        const bool v0 = revealOk_[0], v1 = revealOk_[1];
        if (v0 && v1) {
            if (destroyed == 0) winners_ = {1};
            else if (destroyed == 1) winners_ = {0};
        } else if (v0 && !v1) winners_ = {0};
        else if (!v0 && v1) winners_ = {1};
        over_ = true;
        stage_ = Done;
        return "";
    }
    return "resolve in a finished game";
}

void Game::eliminate(int seat) {
    if (seat < 0 || seat >= n_) return;
    if (!live_[seat]) return;
    live_[seat] = false;
    if (!over_) {
        const int alive = (live_[0] ? 1 : 0) + (live_[1] ? 1 : 0);
        if (alive <= 1) {
            over_ = true;
            winners_.clear();
            if (alive == 1) winners_.push_back(live_[0] ? 0 : 1);
        }
    }
}

uint32_t Game::stateHash32() const {
    uint32_t h = 2166136261u;
    h = fnv(h, (int64_t)stage_);
    h = fnv(h, shooter_);
    h = fnv(h, pendingCell_);
    h = fnv(h, pendingShooter_);
    for (int s = 0; s < 2; s++) {
        h = fnv(h, (int64_t)live_[s]);
        h = fnv(h, hits_[s]);
        h = fnv(h, root_[s]);
        h = fnv(h, (int64_t)revealOk_[s]);
        for (int i = 0; i < kCells; i++) {
            h = fnv(h, (int64_t)shotBy_[s][i]);
            h = fnv(h, (int64_t)hitCell_[s][i]);
        }
        for (const Ship& x : revealed_[s]) {
            h = fnv(h, (int64_t)x.type); h = fnv(h, (int64_t)x.row); h = fnv(h, (int64_t)x.col); h = fnv(h, (int64_t)x.rot);
        }
    }
    for (const ShotRec& sh : shots_) { h = fnv(h, (int64_t)sh.by); h = fnv(h, (int64_t)sh.cell); h = fnv(h, (int64_t)sh.bit); }
    h = fnv(h, (int64_t)over_);
    for (int w : winners_) h = fnv(h, (int64_t)w);
    return h;
}

json Game::view(int seat) const {
    json shots = json::array();
    for (const ShotRec& s : shots_) shots.push_back({{"by", s.by}, {"cell", s.cell}, {"hit", s.bit}});
    json revealed = json::array();
    for (int s = 0; s < 2; s++)
        revealed.push_back(revealOk_[s] ? shipsToJson(revealed_[s]) : json(nullptr));
    return {{"stage", stageName()},
            {"over", over_},
            {"winners", winners_},
            {"you", seat},
            {"hits", {hits_[0], hits_[1]}},
            {"live", {live_[0], live_[1]}},
            {"committed", {!root_[0].empty(), !root_[1].empty()}},
            {"shooter", shooter_},
            {"shots", shots},
            {"pending", pendingCell_ >= 0 ? json{{"cell", pendingCell_}, {"by", pendingShooter_}} : json(nullptr)},
            {"revealed", revealed}};
}

gk::mp::Spec bbSpec() {
    gk::mp::Spec s;
    s.id = "battleship";
    s.rulesVersion = 1;
    s.minSeats = 2;
    s.maxSeats = 2;
    s.make = [](const json&, int seats, const std::string& room, std::string& why) -> std::unique_ptr<gk::mp::TurnGame> {
        if (seats != 2) { why = "battleship is a two-player game"; return nullptr; }
        return std::make_unique<Game>(seats, room);
    };
    return s;
}

}  // namespace bb
