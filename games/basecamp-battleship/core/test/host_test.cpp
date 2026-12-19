// Basecamp Battleship's host over gk::mp, two in-process hosts on a locked loopback hub:
// create, open table, join ad, auto roster, place, auto answer, a hit and a miss, resign, table
// closes. No Logos SDK, no network.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <unistd.h>
#include <sys/stat.h>
#include <sstream>
#include "bb_host.h"
#include "mp.h"

using nlohmann::json;

static int g_pass = 0, g_fail = 0;

#define CHECK(cond) do { if (cond) { g_pass++; } else { g_fail++; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)
#define CHECK_EQ(a, b) do { auto _a = (a); auto _b = (b); if (_a == _b) { g_pass++; } else { g_fail++; std::ostringstream _x, _y; _x << _a; _y << _b; std::printf("FAIL %s:%d: %s == %s (%s vs %s)\n", __FILE__, __LINE__, #a, #b, _x.str().c_str(), _y.str().c_str()); } } while (0)

namespace {

struct Hub {
    std::shared_ptr<gk::mp::LoopbackHub> h = std::make_shared<gk::mp::LoopbackHub>();
    std::shared_ptr<std::mutex> m = std::make_shared<std::mutex>();
    std::shared_ptr<std::atomic<int>> failTableHistory;
    struct Locked : gk::mp::Net {
        std::unique_ptr<gk::mp::Net> in;
        std::shared_ptr<std::mutex> m;
        std::shared_ptr<std::atomic<int>> failTable;
        void subscribe(const std::string& t, OnMessage on) override {
            std::lock_guard<std::mutex> l(*m);
            in->subscribe(t, std::move(on));
        }
        bool send(const std::string& t, const std::string& b, std::string& why) override {
            std::lock_guard<std::mutex> l(*m);
            return in->send(t, b, why);
        }
        int historyPage(const std::string& t, int64_t s, int64_t u, const OnStored& on, bool& more) override {
            if (failTable && t == bb::kTablesTopic) {
                int left = failTable->load();
                if (left > 0) { failTable->fetch_sub(1); more = false; return -1; }
            }
            std::lock_guard<std::mutex> l(*m);
            return in->historyPage(t, s, u, on, more);
        }
    };
    bb::Host::Factory factory() {
        auto hh = h;
        auto mm = m;
        auto ft = failTableHistory;
        return [hh, mm, ft]() -> std::unique_ptr<gk::mp::Net> {
            auto n = std::make_unique<Locked>();
            n->in = gk::mp::loopback(hh);
            n->m = mm;
            n->failTable = ft;
            return n;
        };
    }
    bb::Host::Factory flakyFactory(int fails) {
        failTableHistory = std::make_shared<std::atomic<int>>(fails);
        return factory();
    }
    void pump() {
        std::lock_guard<std::mutex> l(*m);
        h->deliver();
    }
    template <class F> bool wait(F&& cond, int ms = 8000) {
        for (int i = 0; i < ms / 20; i++) {
            pump();
            if (cond()) return true;
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        pump();
        return cond();
    }
};

std::vector<bb::Ship> aliceFleet() {
    return {{bb::Carrier, 0, 0, 0}, {bb::Battleship, 2, 0, 0}, {bb::Cruiser, 4, 3, 0},
            {bb::Submarine, 6, 5, 0}, {bb::Destroyer, 9, 7, 0}};
}
std::vector<bb::Ship> bobFleet() {
    return {{bb::Carrier, 5, 0, 0}, {bb::Battleship, 0, 7, 0}, {bb::Cruiser, 6, 0, 0},
            {bb::Submarine, 2, 5, 0}, {bb::Destroyer, 4, 8, 0}};
}

}  // namespace


// A whole game through two hosts: 17 hits, both auto-reveal, the loser (destroyed) loses; then a
// host restart resumes the same room and fleet from bb.json.
static void fullGameAndResume(const std::string& base) {
    Hub hub;
    const std::string dirA = base + "/game-alice", dirB = base + "/game-bob";
    bb::Host bob(dirB, hub.factory());
    auto alice = std::make_unique<bb::Host>(dirA, hub.factory());
    alice->setName("alice");
    bob.setName("bob");
    std::string why;
    const std::string room = alice->create(why);
    CHECK(room.size() == 64);
    CHECK(hub.wait([&] { return bob.joinRoom(room, why); }));
    CHECK(hub.wait([&] { return alice->state().value("started", false) && bob.state().value("started", false); }));
    CHECK(alice->place(aliceFleet(), why));
    CHECK(bob.place(bobFleet(), why));
    CHECK(hub.wait([&] { return alice->state().value("phase", std::string()) == "shoot"; }));

    // bb.json is 0600.
    {
        struct stat st {};
        CHECK(stat((dirA + "/bb.json").c_str(), &st) == 0);
        CHECK((st.st_mode & 0777) == 0600);
    }

    // Restart alice's host from disk mid-game: same room, same fleet, same turn.
    alice.reset();
    alice = std::make_unique<bb::Host>(dirA, hub.factory());
    CHECK(hub.wait([&] {
        const json s = alice->state();
        return s.value("open", false) && s.value("started", false) && s.value("you", -1) == 0 &&
               s.value("phase", std::string()) == "shoot" && s["myShips"].size() == 5 &&
               s.value("opponentName", std::string()) == "bob";   // name read from joins(), not memory
    }));

    const bb::Bits bbits = bb::bitsOf(bobFleet());
    const bb::Bits abits = bb::bitsOf(aliceFleet());
    std::vector<int> bShip, aWater;
    for (int i = 0; i < bb::kCells; i++) {
        if (bbits[i]) bShip.push_back(i);
        if (!abits[i]) aWater.push_back(i);
    }
    CHECK_EQ(bShip.size(), (size_t)17);
    size_t miss = 0;
    for (size_t k = 0; k < bShip.size(); k++) {
        CHECK(hub.wait([&] { return alice->state().value("phase", std::string()) == "shoot"; }));
        CHECK(alice->shoot(bShip[k], why));
        if (k + 1 < bShip.size()) {
            // Bob's host answers; then it is bob's turn to shoot, and he fires a miss.
            CHECK(hub.wait([&] { return bob.state().value("phase", std::string()) == "shoot"; }));
            CHECK(bob.shoot(aWater[miss++], why));
            CHECK(hub.wait([&] {
                const json s = bob.state();
                return s.value("phase", std::string()) != "shoot" ||
                       s.value("over", false);
            }));
        }
    }
    CHECK(hub.wait([&] {
        const json a = alice->state(), b = bob.state();
        return a.value("over", false) && b.value("over", false);
    }));
    const json a = alice->state(), b = bob.state();
    CHECK(a.value("winner", -1) == 0);
    CHECK(b.value("winner", -1) == 0);
    CHECK(a["myShips"].size() == 5);
    CHECK(a["enemyShips"].size() == 5);   // bob's destroyed fleet revealed
    CHECK(b["enemyShips"].size() == 5);   // alice (the winner) revealed too
    size_t aliceHits = 0, bobMisses = 0;
    for (const auto& o : a["outgoing"]) if (o.value("hit", -1) == 1) aliceHits++;
    for (const auto& o : b["outgoing"]) if (o.value("hit", -1) == 0) bobMisses++;
    CHECK_EQ(aliceHits, (size_t)17);
    CHECK_EQ(bobMisses, (size_t)16);
    alice->leave();
    bob.leave();
}


// 2-player timeout is an exit: the silent seat's deadline passes, the other host claims the skip
// and wins. (Short deadline here; the open carries it.)
static void timeoutIsExit(const std::string& base) {
    Hub hub;
    bb::Host alice(base + "/t-alice", hub.factory(), nullptr, 600, 600);
    bb::Host bob(base + "/t-bob", hub.factory(), nullptr, 600, 600);
    alice.setName("alice");
    bob.setName("bob");
    std::string why;
    const std::string room = alice.create(why);
    CHECK(room.size() == 64);
    CHECK(hub.wait([&] { return bob.joinRoom(room, why); }));
    CHECK(hub.wait([&] { return alice.state().value("started", false) && bob.state().value("started", false); }));
    CHECK(alice.place(aliceFleet(), why));
    // Bob never places his fleet: after the deadline alice's host claims the skip.
    CHECK(hub.wait([&] {
        const json s = alice.state();
        return s.value("over", false) && s.value("winner", -1) == 0;
    }, 8000));
    CHECK(hub.wait([&] {
        const json s = bob.state();
        return s.value("over", false) && s.value("winner", -1) == 0;
    }, 4000));
    alice.leave();
    bob.leave();
}


// A corrupt bb.json must not make the Host throw on construction.
static void corruptIdentity(const std::string& base) {
    Hub hub;
    const std::string dir = base + "/corrupt";
    std::filesystem::create_directories(dir);
    {
        std::ofstream out(dir + "/bb.json");
        out << "{ this is not json";
    }
    try {
        bb::Host h(dir, hub.factory());
        const json s = h.state();
        CHECK(s.value("ok", false));
        CHECK(s.value("name", std::string()) == "player");
        CHECK(s.value("pub", std::string()).size() == 64);
        CHECK(s.value("pub", std::string()) != std::string(64, '0'));
        CHECK(!s.value("open", true));
    } catch (...) {
        CHECK(false);   // threw
    }
}


// The tables Store history is fetched off the worker thread and retried when Delivery isn't ready.
static void tablesHistoryRetries(const std::string& base) {
    Hub hub;
    bb::Host alice(base + "/hist-alice", hub.factory());
    alice.setName("alice");
    std::string why;
    const std::string room = alice.create(why);
    CHECK(room.size() == 64);
    // The creator's open-table ad reaches the Store.
    CHECK(hub.wait([&] {
        std::lock_guard<std::mutex> l(*hub.m);
        for (const auto& [topic, bytes] : hub.h->sent) {
            if (topic != bb::kTablesTopic) continue;
            const json j = json::parse(bytes, nullptr, false);
            if (j.is_object() && j.value("t", std::string()) == "gk-mp-table" &&
                j.value("status", std::string()) == "open")
                return true;
        }
        return false;
    }));
    // A host started afterwards has to get the ad from the Store; its first history call fails
    // (Delivery not ready yet), so only the 5 s retry can find it.
    bb::Host dave(base + "/hist-dave", hub.flakyFactory(1));
    dave.setName("dave");
    CHECK(hub.wait([&] {
        const json s = dave.state();
        if (!s.contains("tables") || !s["tables"].is_array()) return false;
        for (const auto& t : s["tables"])
            if (t.value("room", std::string()) == room) return true;
        return false;
    }, 9000));
    alice.leave();
    dave.leave();
}

int main() {
    char tmpl[] = "/tmp/bbhostXXXXXX";
    const char* base = mkdtemp(tmpl);
    if (!base) { std::printf("FAIL mkdtemp\n"); return 1; }
    const std::string dirA = std::string(base) + "/alice", dirB = std::string(base) + "/bob",
                      dirC = std::string(base) + "/carol";
    Hub hub;
    bb::Host alice(dirA, hub.factory()), bob(dirB, hub.factory());
    alice.setName("alice");
    bob.setName("bob");

    json sa = alice.state();
    CHECK(sa.value("ok", false));
    CHECK(!sa.value("open", true));
    CHECK(sa.value("name", std::string()) == "alice");

    std::string why;
    const std::string room = alice.create(why);
    CHECK(room.size() == 64);
    CHECK(why.empty());
    CHECK_EQ(alice.state().value("topic", std::string()), std::string("/gk-mp-battleship/1/") + room + "/json");
    CHECK_EQ(bb::kTablesTopic, std::string("/gk-mp-battleship/1/tables/json"));

    CHECK(hub.wait([&] {
        const json s = bob.state();
        if (!s.contains("tables") || !s["tables"].is_array()) return false;
        for (const auto& t : s["tables"])
            if (t.value("room", std::string()) == room) return true;
        return false;
    }));
    CHECK(bob.joinRoom(room, why));
    CHECK(!bob.joinRoom(room, why));  // already in a room

    CHECK(hub.wait([&] { return alice.state().value("started", false) && bob.state().value("started", false); }));
    {
        // Joining is a layer `join` message (one), not a 5 s table-topic ad loop.
        const std::string bobPub = bob.state().value("pub", std::string());
        int joinAds = 0, roomJoins = 0;
        {
            std::lock_guard<std::mutex> l(*hub.m);
            for (const auto& [topic, bytes] : hub.h->sent) {
                const json j = json::parse(bytes, nullptr, false);
                if (!j.is_object()) continue;
                if (topic == bb::kTablesTopic && j.value("t", std::string()) == "gk-mp-join") joinAds++;
                if (topic != bb::kTablesTopic && j.value("kind", std::string()) == "join" &&
                    j.value("pub", std::string()) == bobPub)
                    roomJoins++;
            }
        }
        CHECK_EQ(joinAds, 0);
        CHECK_EQ(roomJoins, 1);
    }

    sa = alice.state();
    json sb = bob.state();
    CHECK_EQ(sa.value("you", -1), 0);
    CHECK_EQ(sb.value("you", -1), 1);
    CHECK_EQ(sb.value("creatorName", std::string()), std::string("alice"));
    CHECK_EQ(sa.value("phase", std::string()), std::string("place"));
    CHECK_EQ(sb.value("phase", std::string()), std::string("place"));
    CHECK_EQ(sa.value("turnTimeoutMs", 0), 600000);   // fleet has its own 10 min deadline
    CHECK(sb.contains("players") && sb["players"].size() == 2);
    CHECK_EQ(sb["players"][0].value("name", std::string()), std::string("alice"));
    CHECK_EQ(sb["players"][1].value("name", std::string()), std::string("bob"));

    // A failed identity save refuses the fleet and does not send it.
    {
        const std::string blocked = dirA + "/bb.json.tmp";
        CHECK(std::filesystem::create_directory(blocked));
        CHECK(!alice.place(aliceFleet(), why));
        CHECK_EQ(why, std::string("could not save the fleet"));
        CHECK(!alice.state()["fleetCommitted"][0].get<bool>());
        CHECK(!bob.state()["fleetCommitted"][0].get<bool>());
        std::filesystem::remove(blocked);
    }
    CHECK(alice.place(aliceFleet(), why));
    CHECK(hub.wait([&] { return bob.state()["fleetCommitted"][0].get<bool>(); }));
    CHECK(bob.place(bobFleet(), why));
    CHECK(hub.wait([&] { return alice.state().value("phase", std::string()) == "shoot" &&
                                 bob.state().value("phase", std::string()) == "wait"; }));
    CHECK_EQ(alice.state().value("turnTimeoutMs", 0), 120000);   // shot/answer stay at 2 min
    // A second fleet cannot be placed.
    CHECK(!alice.place(aliceFleet(), why));

    // A legal fleet is required.
    std::string bad = "oh no";
    CHECK(!alice.place({{bb::Carrier, 0, 0, 0}}, why));

    // Alice (seat 0) fires at a bob ship cell; bob's host answers by itself.
    const bb::Bits bbits = bb::bitsOf(bobFleet());
    const bb::Bits abits = bb::bitsOf(aliceFleet());
    int hitCell = -1, missCell = -1;
    for (int i = 0; i < bb::kCells; i++) if (bbits[i]) { hitCell = i; break; }
    for (int i = 0; i < bb::kCells; i++) if (!abits[i]) { missCell = i; break; }
    CHECK(hitCell >= 0 && missCell >= 0);
    CHECK(alice.shoot(hitCell, why));
    CHECK(hub.wait([&] {
        const json s = alice.state();
        return s.value("phase", std::string()) == "wait" && s["outgoing"].size() == 1 &&
               s["outgoing"][0].value("hit", -1) == 1;
    }));
    sa = alice.state();
    CHECK_EQ(sa["outgoing"][0].value("cell", -1), hitCell);
    CHECK_EQ(sa.value("myTurn", false), false);

    // Bob is the shooter now; he fires a miss and alice's host answers.
    CHECK(hub.wait([&] { return bob.state().value("phase", std::string()) == "shoot"; }));
    CHECK(bob.shoot(missCell, why));
    CHECK(hub.wait([&] {
        const json s = bob.state();
        return s.value("phase", std::string()) == "wait" && s["outgoing"].size() == 1 &&
               s["outgoing"][0].value("hit", -1) == 0;
    }));
    sb = bob.state();
    CHECK_EQ(sb["incoming"][0].value("hit", -1), 1);
    CHECK_EQ(sb["incoming"][0].value("cell", -1), hitCell);

    // Alice's turn again; an occupied cell cannot be fired at again.
    CHECK(hub.wait([&] { return alice.state().value("phase", std::string()) == "shoot"; }));
    CHECK(!alice.shoot(hitCell, why));

    // leave() = resign: the other seat wins.
    bob.leave();
    CHECK(!bob.state().value("open", true));
    CHECK(hub.wait([&] {
        const json s = alice.state();
        return s.value("over", false) && s.value("winner", -1) == 0;
    }));

    // The creator's over-ad closes the table: a newcomer does not see it.
    bb::Host carol(dirC, hub.factory());
    carol.setName("carol");
    CHECK(hub.wait([&] {
        const json s = carol.state();
        if (!s.contains("tables")) return false;
        for (const auto& t : s["tables"])
            if (t.value("room", std::string()) == room) return false;
        return true;
    }));

    // No job left behind: a fresh host resuming an identity with no room is in the lobby.
    alice.leave();
    CHECK(!alice.state().value("open", true));

    fullGameAndResume(base);
    timeoutIsExit(base);
    corruptIdentity(base);
    tablesHistoryRetries(base);

    std::error_code ec;
    std::filesystem::remove_all(base, ec);
    std::printf("%s — %d passed, %d failed\n", g_fail ? "FAIL" : "PASS", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
