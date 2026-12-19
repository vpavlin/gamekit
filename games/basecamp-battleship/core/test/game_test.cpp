// Basecamp Battleship TurnGame tests: the rules on gk::mp's slot model (no network, no Delivery).
#include "../src/bb_game.h"
#include <cstdio>
#include <string>

using namespace bb;
using gk::mp::Due;
using nlohmann::json;
using namespace std;

static int fails = 0;
static void check(const char* what, bool ok, const string& detail = "") {
    if (!ok) { printf("  FAIL %s%s%s\n", what, detail.empty() ? "" : " — ", detail.c_str()); fails++; }
    else printf("  ok   %s\n", what);
}

static const vector<Ship> fleetA = {
    {Carrier, 0, 0, 0}, {Battleship, 2, 0, 0}, {Cruiser, 4, 3, 0}, {Submarine, 6, 5, 0}, {Destroyer, 9, 7, 0}};
static const vector<Ship> fleetB = {
    {Carrier, 5, 0, 0}, {Battleship, 0, 7, 0}, {Cruiser, 6, 0, 0}, {Submarine, 2, 5, 0}, {Destroyer, 4, 8, 0}};

static json revealBody(const vector<Ship>& ships, const string& masterSalt) {
    json shipsJson = json::array();
    for (const Ship& s : ships) shipsJson.push_back({{"type", s.type}, {"row", s.row}, {"col", s.col}, {"rot", s.rot}});
    return {{"ships", shipsJson}, {"salt", masterSalt}};
}

static json answerBody(const string& room, int seat, const Bits& bits, const string& masterSalt, int cell) {
    const int bit = bits[cell] ? 1 : 0;
    const string salt = saltAt(masterSalt, cell);
    json proof = json::array();
    for (const string& p : merkleProof(room, seat, bits, masterSalt, cell)) proof.push_back(p);
    return {{"bit", bit}, {"salt", salt}, {"proof", proof}};
}

int main() {
    const string room = string(64, 'a');
    check("a room id is 64 hex", room.size() == 64);

    // ---- commitments
    const string msA = gk::mp::newSalt(), msB = gk::mp::newSalt();
    const Bits bitsA = bitsOf(fleetA), bitsB = bitsOf(fleetB);
    const string rootA = fleetRoot(room, 0, bitsA, msA);
    const string rootB = fleetRoot(room, 1, bitsB, msB);
    check("a fleet root is 64 hex", rootA.size() == 64);
    check("roots differ per seat/room/fleet",
          rootA != rootB && fleetRoot(room, 1, bitsB, msB) == rootB && fleetRoot(room, 0, bitsA, gk::mp::newSalt()) != rootA);
    {
        json j = json::array();
        for (const string& p : merkleProof(room, 0, bitsA, msA, 37)) j.push_back(p);
        check("a cell proof has 7 siblings", j.size() == 7);
        const int bit = bitsA[37] ? 1 : 0;
        check("a valid cell proof verifies", verifyCell(room, 0, rootA, 37, bit, saltAt(msA, 37), merkleProof(room, 0, bitsA, msA, 37)));
        check("the wrong bit is refused", !verifyCell(room, 0, rootA, 37, 1 - bit, saltAt(msA, 37), merkleProof(room, 0, bitsA, msA, 37)));
        check("the wrong salt is refused", !verifyCell(room, 0, rootA, 37, bit, saltAt(msB, 37), merkleProof(room, 0, bitsA, msA, 37)));
        check("the wrong index is refused", !verifyCell(room, 0, rootA, 38, bit, saltAt(msA, 37), merkleProof(room, 0, bitsA, msA, 37)));
        check("the wrong seat is refused", !verifyCell(room, 1, rootA, 37, bit, saltAt(msA, 37), merkleProof(room, 0, bitsA, msA, 37)));
    }

    // ---- a full game through the slot API
    {
        Game g(2, room);
        auto dues0 = g.due();
        check("round 0 is fleet for both seats", dues0.size() == 2 && dues0[0].slot == "fleet" && dues0[1].slot == "fleet");
        check("a bad fleet root is refused", !g.check({0, "fleet"}, {{"root", "xyz"}}).empty());
        check("no shot before fleets", !g.check({0, "shot"}, {{"cell", 5}}).empty());
        check("both fleet roots pass", g.check({0, "fleet"}, {{"root", rootA}}).empty() && g.check({1, "fleet"}, {{"root", rootB}}).empty());
        check("fleet resolve", g.resolve(dues0, json::array({json{{"root", rootA}}, json{{"root", rootB}}}), {false, false}).empty());
        check("stage is shot, seat 0 due", g.stage() == Game::Shot && g.due().size() == 1 && g.due()[0].seat == 0 && g.due()[0].slot == "shot");
        check("shot out of range refused", !g.check({0, "shot"}, {{"cell", 100}}).empty());
        check("a 64-bit cell is not truncated to a valid one", !g.check({0, "shot"}, {{"cell", (int64_t)1 << 32}}).empty() &&
              !g.check({0, "shot"}, {{"cell", (uint64_t)1 << 63}}).empty());
        check("shot at valid cell accepted", g.check({0, "shot"}, {{"cell", 50}}).empty());
        g.resolve({{0, "shot"}}, json::array({json{{"cell", 50}}}), {false});
        check("stage is answer, seat 1 due", g.stage() == Game::Answer && g.due()[0].seat == 1 && g.due()[0].slot == "answer");
        check("wrong answer salt refused", !g.check({1, "answer"}, answerBody(room, 1, bitsB, msA, 50)).empty());
        {
            json bigBit = answerBody(room, 1, bitsB, msB, 50);
            bigBit["bit"] = (int64_t)1 << 32;
            check("a 64-bit bit is not truncated to 0", !g.check({1, "answer"}, bigBit).empty());
        }
        check("the view's shooter during answer is the shooter", g.view(0).value("shooter", -1) == 0 &&
              g.view(1).value("shooter", -1) == 0);
        check("correct answer accepted", g.check({1, "answer"}, answerBody(room, 1, bitsB, msB, 50)).empty());
        g.resolve({{1, "answer"}}, json::array({answerBody(room, 1, bitsB, msB, 50)}), {false});
        check("after the hit it is seat 1's turn to shoot", g.stage() == Game::Shot && g.due()[0].seat == 1 && g.hits(1) == 1);
        check("a cell already fired at is refused (seat 0)", !g.check({0, "shot"}, {{"cell", 50}}).empty());
    }

    // ---- play to the end: seat 0 hits all 17 of seat 1's ship cells
    vector<int> bShip, aMiss;
    for (int i = 0; i < kCells; i++) { if (bitsB[i]) bShip.push_back(i); if (!bitsA[i]) aMiss.push_back(i); }
    check("seat 1 has 17 ship cells", bShip.size() == 17);
    {
        json sj = Game::shipsToJson(fleetA);
        sj[0]["type"] = (int64_t)1 << 32;
        vector<Ship> out;
        check("a 64-bit ship field is not truncated", !Game::shipsFromJson(sj, out));
        sj = Game::shipsToJson(fleetA);
        sj[1]["row"] = (uint64_t)1 << 63;
        check("an unsigned 64-bit ship field is refused", !Game::shipsFromJson(sj, out));
        check("valid ships parse", Game::shipsFromJson(Game::shipsToJson(fleetA), out) && out.size() == 5);
    }
    // a small legal driver: seat 0 shoots bShip[hitB], seat 1 shoots aMiss[missA]; each answers with its own bits
    auto driveToReveal = [&](Game& g, size_t& hitB, size_t& missA) {
        string why;
        g.resolve(g.due(), json::array({json{{"root", rootA}}, json{{"root", rootB}}}), {false, false});
        int guard = 0;
        while (g.stage() != Game::Reveal && g.stage() != Game::Done && guard++ < 200) {
            const Due d = g.due()[0];
            if (d.slot == "shot") {
                const int cell = d.seat == 0 ? bShip[hitB++] : aMiss[missA++];
                why = g.check(d, {{"cell", cell}});
                if (!why.empty()) { check("driver shot check", false, why); return; }
                g.resolve({d}, json::array({json{{"cell", cell}}}), {false});
            } else if (d.slot == "answer") {
                const int cell = g.pendingCell(), seat = d.seat;
                const json body = seat == 1 ? answerBody(room, 1, bitsB, msB, cell) : answerBody(room, 0, bitsA, msA, cell);
                why = g.check(d, body);
                if (!why.empty()) { check("driver answer check", false, why); return; }
                g.resolve({d}, json::array({body}), {false});
            } else break;
        }
    };
    {
        Game g(2, room);
        size_t hitB = 0, missA = 0;
        driveToReveal(g, hitB, missA);
        check("at 17 hits the game is at the reveal stage", g.stage() == Game::Reveal && !g.over() &&
              g.due().size() == 2 && g.due()[0].slot == "reveal" && g.due()[1].slot == "reveal");
        check("the loser's hits are 17", g.hits(1) == 17 && g.hits(0) < 17);
        const auto rd = g.due();
        const size_t h0 = g.hits(0);
        (void)h0;
        check("wrong reveal salt refused", !g.check({1, "reveal"}, revealBody(fleetB, msA)).empty());
        check("both reveals pass check", g.check({0, "reveal"}, revealBody(fleetA, msA)).empty() &&
              g.check({1, "reveal"}, revealBody(fleetB, msB)).empty());
        g.resolve(rd, json::array({revealBody(fleetA, msA), revealBody(fleetB, msB)}), {false, false});
        check("both valid reveals: seat 0 wins", g.over() && g.winners() == vector<int>{0});
        check("view shows the revealed fleets", g.view(-1)["revealed"][0].size() == 5 && g.view(-1)["revealed"][1].size() == 5);
        check("no dues when over", g.due().empty());
    }

    // ---- the winner's invalid reveal loses (blocker 4): commit all water, all shots miss
    {
        Game g(2, room);
        const Bits water{};
        const string waterRoot = fleetRoot(room, 0, water, msA);   // seat 0 commits all water
        g.resolve(g.due(), json::array({json{{"root", waterRoot}}, json{{"root", rootB}}}), {false, false});
        size_t hitB = 0, missA = 0;
        int guard = 0;
        while (g.stage() != Game::Reveal && guard++ < 200) {
            const Due d = g.due()[0];
            if (d.slot == "shot") {
                const int cell = d.seat == 0 ? bShip[hitB++] : aMiss[missA++];
                // seat 1's fleet is real; seat 0's is water, so seat 1's shots at seat 0 are all misses
                g.resolve({d}, json::array({json{{"cell", cell}}}), {false});
            } else {
                const int seat = d.seat, cell = g.pendingCell();
                const json body = seat == 1 ? answerBody(room, 1, bitsB, msB, cell)
                                            : answerBody(room, 0, Bits{}, msA, cell);
                g.resolve({d}, json::array({body}), {false});
            }
        }
        check("all-water cheat: reached reveal with 17 hits", g.stage() == Game::Reveal && g.hits(1) == 17 && g.hits(0) == 0);
        check("the water committer cannot pass a legal fleet reveal", !g.check({0, "reveal"}, revealBody(fleetA, msA)).empty());
        // its valid-looking reveal is refused, so seat 0 (destroyer of seat 1) loses and seat 1 wins
        g.resolve(g.due(), json::array({revealBody(fleetA, msA), revealBody(fleetB, msB)}), {false, false});
        check("the cheater loses, the honest seat wins", g.over() && g.winners() == vector<int>{1});
    }

    // ---- reveal outcomes
    {
        {   // the winner's (seat 0) reveal is invalid -> seat 1 wins
            Game g(2, room); size_t hb = 0, ma = 0; driveToReveal(g, hb, ma);
            g.resolve(g.due(), json::array({revealBody(fleetA, msB), revealBody(fleetB, msB)}), {false, false});
            check("invalid reveal by the winner: the winner loses (seat 1 wins)", g.over() && g.winners() == vector<int>{1});
        }
        {   // the loser's reveal is missing (skipped) -> seat 0 still wins
            Game g(2, room); size_t hb = 0, ma = 0; driveToReveal(g, hb, ma);
            g.resolve(g.due(), json::array({revealBody(fleetA, msA), json::object()}), {false, true});
            check("a missing reveal by the loser: the other wins", g.over() && g.winners() == vector<int>{0});
        }
        {   // both invalid -> no winner
            Game g(2, room); size_t hb = 0, ma = 0; driveToReveal(g, hb, ma);
            g.resolve(g.due(), json::array({revealBody(fleetA, msB), revealBody(fleetB, msA)}), {false, false});
            check("both reveals invalid: no winner", g.over() && g.winners().empty());
        }
    }

    // ---- eliminate (leave/timeout/equivocation): the other seat wins
    {
        Game g(2, room);
        g.resolve(g.due(), json::array({json{{"root", rootA}}, json{{"root", rootB}}}), {false, false});
        g.eliminate(1);
        check("eliminating a seat ends the 2-player game: the other wins", g.over() && g.winners() == vector<int>{0} && g.due().empty());
    }

    // ---- state hash tracks state
    {
        Game g1(2, room), g2(2, room);
        check("two fresh games hash the same", g1.stateHash32() == g2.stateHash32());
        g1.resolve(g1.due(), json::array({json{{"root", rootA}}, json{{"root", rootB}}}), {false, false});
        check("after the fleets the hash differs between games with different roots", g1.stateHash32() != g2.stateHash32());
    }

    // ---- spec
    {
        gk::mp::Spec s = bbSpec();
        string why;
        check("spec is a 2-seat game", s.id == "battleship" && s.minSeats == 2 && s.maxSeats == 2);
        check("spec refuses 3 seats", s.make(json::object(), 3, room, why) == nullptr && !why.empty());
        check("spec makes a game for 2 seats", s.make(json::object(), 2, room, why) != nullptr);
    }

    printf(fails == 0 ? "  PASS — all battleship TurnGame checks\n" : "  %d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
