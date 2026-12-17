// gk::mp: games played to the end over the loopback, and the attacks the layer must refuse.
#include <atomic>
#include <cstdio>
#include <filesystem>
#include <map>
#include <random>
#include <set>
#include <thread>
#include <unistd.h>
#include "mp.h"
#include "mp_games.h"

using namespace gk::mp;
using nlohmann::json;

static int fails = 0, passes = 0;
#define CHECK(c) do { if (c) passes++; else { fails++; printf("  FAIL %s:%d  %s\n", __FILE__, __LINE__, #c); } } while (0)

static const int64_t kT0 = 1765800000000;

// N players on one loopback, the creator at seat 0, roster signed.
struct Table {
    Spec spec;
    std::shared_ptr<LoopbackHub> hub = std::make_shared<LoopbackHub>();
    int64_t now = kT0;
    std::vector<std::unique_ptr<Player>> ps;
    std::string room;
    Table(Spec s, int n, OpenRules rules = {}, const std::string& dir = "") : spec(s) {
        rules.rules = spec.rulesVersion;
        rules.minSeats = 2;
        rules.maxSeats = std::max(n, 2);
        for (int i = 0; i < n; i++)
            ps.push_back(std::make_unique<Player>(spec, Key::make(), loopback(hub), dir.empty() ? "" : dir + "/p" + std::to_string(i),
                                                  [this] { return now; }));
        room = ps[0]->create(rules);
        for (int i = 1; i < n; i++) ps[(size_t)i]->join(room);
        settle();
        std::vector<std::string> pubs;
        for (auto& p : ps) pubs.push_back(p->key().pub());
        std::string why;
        ps[0]->roster(pubs, why);
        settle();
    }
    void settle() { while (hub->deliver()) {} }
    void tick(int64_t ms = 1000) { now += ms; }
    Room& r(int i) { return ps[(size_t)i]->room(); }
    void send(const json& m) { hub->inject(roomTopic(spec.id, room), m.dump()); }
    bool agree() {   // every player (and a spectator fed everything) rebuilt the same game
        Room spectator(spec, room);
        for (auto& [t, b] : hub->sent) spectator.add(b, now);
        bool ok = true;
        for (auto& p : ps) {
            Room& x = p->room();
            ok = ok && x.stateHash() == spectator.stateHash() && x.phase() == spectator.phase() && x.winners() == spectator.winners() &&
                 x.round() == spectator.round();
        }
        return ok;
    }
    // Each step every player acts in its due slots through bot(i, due); then everything is delivered.
    template <class Bot> int play(Bot bot, int steps = 10000) {
        int i = 0;
        for (; i < steps && !r(0).over(); i++) {
            tick();
            for (size_t k = 0; k < ps.size(); k++)
                for (auto& d : ps[k]->room().due())
                    if (d.seat == ps[k]->seat()) bot((int)k, d);
            settle();
        }
        return i;
    }
};

// ---- Bots ----

struct NimBot {
    explicit NimBot(Table* table) : t(table) {}
    Table* t;
    std::mt19937 rng{7};
    std::set<int> silent;   // seats that never act
    void operator()(int i, const Due& d) {
        if (silent.count(i)) return;
        const int left = static_cast<const mpt::Nim*>(t->r(i).game())->left();
        const int n = 1 + (int)(rng() % (uint32_t)std::min(3, left));
        std::string why;
        if (!t->ps[(size_t)i]->act(d.slot, {{"n", n}}, why)) printf("  nim act refused: %s\n", why.c_str());
    }
};

struct HighbidBot {
    struct Mine { json hand; std::string handSalt, bidSalt; std::vector<int> left; int bid = 0; };
    explicit HighbidBot(Table* table) : t(table) {}
    Table* t;
    std::mt19937 rng{11};
    std::map<int, Mine> mine;
    std::set<int> silent, noShow, badShow;
    std::map<int, json> fixedHand;
    void operator()(int i, const Due& d) {
        if (silent.count(i)) return;
        Player& p = *t->ps[(size_t)i];
        Mine& m = mine[i];
        json body;
        if (d.slot == "hand") {
            if (fixedHand.count(i)) m.hand = fixedHand[i];
            else {
                m.hand = json::array();
                int sum = 0;
                for (int k = 0; k < 3; k++) { int v = 1 + (int)(rng() % 5); sum += v; m.hand.push_back(v); }
            }
            for (auto& v : m.hand) m.left.push_back(v);
            m.handSalt = newSalt();
            body = {{"c", commit(mpt::Highbid::handData(m.hand), m.handSalt, t->room, 0, d.seat)}};
        } else if (d.slot == "seal") {
            const size_t k = rng() % m.left.size();
            m.bid = m.left[k];
            m.left.erase(m.left.begin() + (long)k);
            m.bidSalt = newSalt();
            body = {{"c", commit(std::to_string(m.bid), m.bidSalt, t->room, p.room().round(), d.seat)}};
        } else if (d.slot == "bid") {
            body = {{"bid", m.bid}, {"salt", m.bidSalt}};
        } else {
            if (noShow.count(i)) return;
            body = {{"hand", m.hand}, {"salt", badShow.count(i) ? newSalt() : m.handSalt}};
        }
        std::string why;
        if (!p.act(d.slot, body, why)) printf("  highbid act refused: %s\n", why.c_str());
    }
};

// The message a seat signed in a slot, from the hub (what everyone saw).
static json find(Table& t, const std::string& kind, int64_t round, int seat) {
    for (auto& [tp, b] : t.hub->sent) {
        json m = json::parse(b);
        if (m["kind"] == kind && m["round"] == round && m["seat"] == seat) return m;
    }
    return nullptr;
}

static bool hasProblem(const Room& r, const std::string& what) {
    for (auto& p : r.problems()) if (p.find(what) != std::string::npos) return true;
    return false;
}

// ---- Games to the end ----

static void testNim(int seats) {
    printf("nim, %d seats\n", seats);
    OpenRules rules;
    rules.params = {{"stones", seats * 4}};
    Table t(mpt::nimSpec(), seats, rules);
    NimBot bot{&t};
    t.play(std::ref(bot));
    CHECK(t.r(0).phase() == "over");
    CHECK(t.r(0).winners().size() == 1);
    CHECK(t.agree());
    CHECK(t.r(0).equivocations().empty());
}

static void testHighbid(int seats) {
    printf("highbid, %d seats\n", seats);
    Table t(mpt::highbidSpec(), seats);
    HighbidBot bot{&t};
    t.play(std::ref(bot));
    CHECK(t.r(0).phase() == "over");
    CHECK(!t.r(0).winners().empty());
    CHECK(t.r(0).round() == 8);   // hand, 3 x (seal, bid), show
    CHECK(t.agree());
    const json v = t.r(0).view(-1);   // a spectator: no hand, no salt
    CHECK(v.dump().find("salt") == std::string::npos && !v.contains("hand"));
    for (int s = 0; s < seats; s++) CHECK(!v["cheated"][(size_t)s].get<bool>());
}

// ---- The five Battleship attacks ----

// 1: a third party's back-dated open can't take the room over.
static void attackBackdatedOpen() {
    printf("attack 1: a back-dated open from a third party\n");
    Table t(mpt::nimSpec(), 2);
    const std::string creator = t.r(1).open()["pub"];
    Key mallory = Key::make();
    OpenRules rules;
    rules.maxSeats = 2;
    json open2 = makeOpen(mallory, "nim", rules, kT0 - 3600 * 1000);
    CHECK(msgId(open2) != t.room);
    CHECK(t.r(1).add(open2.dump(), t.now) == "not this room's open");
    json fake = open2;   // the same open, aimed at this room
    fake["room"] = t.room;
    sign(fake, mallory);
    CHECK(!t.r(1).add(fake.dump(), t.now).empty());
    json ros = {{"v", 1}, {"game", "nim"}, {"room", t.room}, {"kind", "roster"}, {"round", 0}, {"slot", ""}, {"seat", 0},
                {"prev", t.room}, {"state", ""}, {"when", t.now}, {"body", {{"seats", {mallory.pub(), t.ps[1]->key().pub()}}}}};
    sign(ros, mallory);
    CHECK(t.r(1).add(ros.dump(), t.now) == "a roster not signed by the creator");
    json act = {{"v", 1}, {"game", "nim"}, {"room", t.room}, {"kind", "act"}, {"round", 0}, {"slot", "take"}, {"seat", 0},
                {"prev", ""}, {"state", t.r(1).stateHash()}, {"when", t.now}, {"body", {{"n", 3}}}};
    sign(act, mallory);
    CHECK(t.r(1).add(act.dump(), t.now) == "not seated there");
    CHECK(t.r(1).open()["pub"] == creator && t.r(1).roster()[0] == creator && t.r(1).phase() == "playing");
    NimBot bot{&t};
    t.play(std::ref(bot));
    CHECK(t.r(1).phase() == "over" && t.agree());
}

// 2: re-posting a different act for a filled slot is equivocation: that seat is out, the move isn't swapped.
static void attackReshoot() {
    printf("attack 2: a second, different act for a filled slot\n");
    Table t(mpt::nimSpec(), 2);
    std::string why;
    t.tick(); t.ps[0]->act("take", {{"n", 1}}, why); t.settle();
    t.tick(); t.ps[1]->act("take", {{"n", 1}}, why); t.settle();
    CHECK(t.r(1).round() == 2);
    json first = find(t, "act", 0, 0);
    json again = first;   // same round, slot and state: a better move, signed again
    again["body"]["n"] = 3;
    again["when"] = t.now;
    sign(again, t.ps[0]->key());
    t.send(again);
    t.settle();
    for (int i = 0; i < 2; i++) {
        CHECK(t.r(i).phase() == "over");
        CHECK(t.r(i).winners() == std::vector<int>{1});
        CHECK(static_cast<const mpt::Nim*>(t.r(i).game())->left() == 21);   // seat 0 out from round 0: no move of it counts
        CHECK(t.r(i).equivocations().size() == 1 && t.r(i).equivocations()[0].seat == 0);
    }
    CHECK(t.agree());

    printf("attack 2b: three seats, the cheat is out and the others play on\n");
    Table u(mpt::nimSpec(), 3);
    u.tick(); u.ps[0]->act("take", {{"n", 1}}, why); u.settle();
    u.tick(); u.ps[1]->act("take", {{"n", 2}}, why); u.settle();
    json f = find(u, "act", 1, 1);
    f["body"]["n"] = 1;
    sign(f, u.ps[1]->key());
    u.send(f);
    u.settle();
    CHECK(!u.r(0).live()[1] && u.r(0).round() == 1);   // round 1 replayed without seat 1
    NimBot bot{&u};
    u.play(std::ref(bot));
    CHECK(u.r(2).phase() == "over" && u.r(2).winners().size() == 1 && u.r(2).winners()[0] != 1);
    CHECK(u.agree());
}

// 3: re-sending a different setup commitment (a moved fleet) is equivocation too.
static void attackMovedFleet() {
    printf("attack 3: a second, different setup commitment\n");
    for (int seats : {2, 3}) {
        Table t(mpt::highbidSpec(), seats);
        HighbidBot bot{&t};
        t.tick();
        for (int i = 0; i < seats; i++) bot(i, {i, "hand"});
        t.settle();
        CHECK(t.r(0).round() == 1);
        json h = find(t, "act", 0, 1);
        h["body"]["c"] = commit("[9,9,9]", newSalt(), t.room, 0, 1);
        sign(h, t.ps[1]->key());
        t.send(h);
        t.settle();
        CHECK(!t.r(0).live()[1]);
        CHECK(!t.r(0).equivocations().empty());
        t.play(std::ref(bot));
        CHECK(t.r(0).phase() == "over");
        for (int w : t.r(0).winners()) CHECK(w != 1);
        if (seats == 2) CHECK(t.r(0).winners() == std::vector<int>{0});
        CHECK(t.agree());
    }
}

// 4: every seat reveals at the end, the winner too; a missing or wrong reveal loses.
static void attackNoReveal() {
    printf("attack 4: the end-of-game reveal\n");
    auto rig = [](Table& t, HighbidBot& b) {   // seat 0 holds the big numbers and wins every round
        b.fixedHand[0] = {5, 5, 5};
        for (size_t i = 1; i < t.ps.size(); i++) b.fixedHand[(int)i] = {1, 2, 3};
    };
    {   // a wrong reveal from the would-be winner
        Table t(mpt::highbidSpec(), 2);
        HighbidBot bot{&t};
        rig(t, bot);
        bot.badShow = {0};
        t.play(std::ref(bot));
        CHECK(t.r(1).phase() == "over");
        CHECK(t.r(1).view(-1)["points"][0] == 3);
        CHECK(t.r(1).view(-1)["cheated"][0] == true);
        CHECK(t.r(1).winners() == std::vector<int>{1});
        CHECK(t.agree());
    }
    {   // no reveal: the honest seat shows, the game waits for the winner, then times it out
        Table t(mpt::highbidSpec(), 2);
        HighbidBot bot{&t};
        rig(t, bot);
        bot.noShow = {0};
        t.play(std::ref(bot), 50);
        CHECK(t.r(1).phase() == "playing");
        CHECK(t.r(1).due().size() == 1 && t.r(1).due()[0].seat == 0 && t.r(1).due()[0].slot == "show");
        std::string why;
        CHECK(!t.ps[1]->skip(0, why));   // too early
        t.tick(kDefaultDeadlineMs);
        CHECK(t.ps[1]->skip(0, why));
        t.settle();
        CHECK(t.r(0).phase() == "over" && t.r(0).winners() == std::vector<int>{1});
        CHECK(t.agree());
    }
    {   // a cheat's hand: bids it never committed to
        Table t(mpt::highbidSpec(), 3);
        HighbidBot bot{&t};
        rig(t, bot);
        t.tick();
        for (int i = 0; i < 3; i++) bot(i, {i, "hand"});
        t.settle();
        bot.mine[0].left = {9, 9, 9};   // seat 0 bids 9s against a hand of 5s
        t.play(std::ref(bot));
        CHECK(t.r(2).view(-1)["cheated"][0] == true);
        for (int w : t.r(2).winners()) CHECK(w != 0);
        CHECK(t.agree());
    }
    {   // three seats: the leader withholds its reveal; the others skip it, and it loses
        Table t(mpt::highbidSpec(), 3);
        HighbidBot bot{&t};
        rig(t, bot);
        bot.noShow = {0};
        t.play(std::ref(bot), 50);
        t.tick(kDefaultDeadlineMs);
        std::string why;
        CHECK(t.ps[1]->skip(0, why));
        t.settle();
        CHECK(t.r(1).phase() == "playing");   // one of two others isn't a majority
        CHECK(t.ps[2]->skip(0, why));
        t.settle();
        CHECK(t.r(1).phase() == "over");
        CHECK(t.r(1).view(-1)["cheated"][0] == true);
        for (int w : t.r(1).winners()) CHECK(w != 0);
        CHECK(t.agree());
    }
}

// 5: a second roster from the creator voids the room; it can't eject a seat.
static void attackSecondRoster() {
    printf("attack 5: a second roster\n");
    Table t(mpt::nimSpec(), 3);
    std::string why;
    t.tick(); t.ps[0]->act("take", {{"n", 1}}, why); t.settle();
    json ros = t.r(0).composeRoster(t.ps[0]->key(), {t.ps[0]->key().pub(), t.ps[1]->key().pub()}, t.now, why);
    t.send(ros);
    t.settle();
    for (int i = 0; i < 3; i++) {
        CHECK(t.r(i).phase() == "void");
        CHECK(t.r(i).winners().empty());
        CHECK(t.r(i).equivocations().size() == 1);
    }
    CHECK(!t.ps[1]->act("take", {{"n", 1}}, why));
    CHECK(t.agree());
}

// Two players: a creator about to lose signs a second roster. The joiner played on the first one, so
// that one stands and the creator is out; the joiner wins.
static void attackSecondRoster2p() {
    printf("attack 5b: a second roster to escape a loss (two players)\n");
    Table t(mpt::nimSpec(), 2);
    std::string why;
    for (int i = 0; i < 2; i++) {
        t.tick(); t.ps[0]->act("take", {{"n", 1}}, why); t.settle();
        t.tick(); t.ps[1]->act("take", {{"n", 1}}, why); t.settle();
    }
    Key sock = Key::make();
    json ros = t.r(0).composeRoster(t.ps[0]->key(), {t.ps[0]->key().pub(), sock.pub()}, t.now, why);
    t.send(ros);
    t.settle();
    for (int i = 0; i < 2; i++) {
        CHECK(t.r(i).phase() == "over");
        CHECK(t.r(i).winners() == std::vector<int>{1});
        CHECK(t.r(i).equivocations().size() == 1);
        CHECK(t.r(i).roster()[1] == t.ps[1]->key().pub());
    }
    CHECK(t.agree());
    // Before the joiner has played, a second roster still voids the room.
    Table u(mpt::nimSpec(), 2);
    u.tick(); u.ps[0]->act("take", {{"n", 1}}, why); u.settle();
    u.send(u.r(0).composeRoster(u.ps[0]->key(), {u.ps[0]->key().pub(), sock.pub()}, u.now, why));
    u.settle();
    CHECK(u.r(1).phase() == "void" && u.r(1).winners().empty());
}

// ---- Rules of the layer ----

static void testStateMismatch() {
    printf("a message made in another state\n");
    Table t(mpt::nimSpec(), 2);
    std::string why;
    json m = t.r(0).compose(t.ps[0]->key(), "act", "take", {{"n", 2}}, -1, t.now, why);
    m["state"] = std::string(64, 'a');
    sign(m, t.ps[0]->key());
    t.send(m);
    t.settle();
    CHECK(hasProblem(t.r(1), "state mismatch"));
    CHECK(t.r(1).round() == 0 && t.r(1).due().size() == 1);
    CHECK(t.ps[0]->act("take", {{"n", 2}}, why));   // the right state: accepted, and not equivocation
    t.settle();
    CHECK(t.r(1).round() == 1 && t.r(1).equivocations().empty());
}

static void testEarlySkip() {
    printf("a skip before the deadline\n");
    Table t(mpt::nimSpec(), 2);
    t.tick(30 * 1000);
    std::string why;
    CHECK(!t.ps[1]->skip(0, why));
    json m = t.r(1).compose(t.ps[1]->key(), "skip", "take", json::object(), 0, t.now, why);
    t.send(m);
    t.settle();
    CHECK(hasProblem(t.r(0), "skip too early"));
    CHECK(t.r(0).phase() == "playing");
    t.tick(kDefaultDeadlineMs);   // once the deadline has passed, a skip counts (the early one did no harm)
    CHECK(t.ps[1]->skip(0, why));
    t.settle();
    CHECK(t.r(0).phase() == "over" && t.r(0).winners() == std::vector<int>{1} && t.r(0).equivocations().empty());
}

static void testFutureDated() {
    printf("a message from the future\n");
    Table t(mpt::nimSpec(), 2);
    std::string why;
    json m = t.r(0).compose(t.ps[0]->key(), "act", "take", {{"n", 1}}, -1, t.now + 2 * kSkewMs, why);
    CHECK(t.r(1).add(m.dump(), t.now) == "dated in the future");
    CHECK(t.r(1).round() == 0);
    json skip = t.r(1).compose(t.ps[1]->key(), "skip", "take", json::object(), 0, t.now + kDefaultDeadlineMs, why);
    CHECK(t.r(0).add(skip.dump(), t.now) == "dated in the future");
    CHECK(t.r(0).phase() == "playing");
}

static void testBackdated() {
    printf("a back-dated message in a seat's chain\n");
    Table t(mpt::nimSpec(), 2);
    std::string why;
    t.tick(10 * 60 * 1000);
    t.ps[0]->act("take", {{"n", 1}}, why); t.settle();
    t.tick(); t.ps[1]->act("take", {{"n", 1}}, why); t.settle();
    json m = t.r(0).compose(t.ps[0]->key(), "act", "take", {{"n", 1}}, -1, t.now - 2 * kSkewMs, why);
    t.send(m);
    t.settle();
    CHECK(hasProblem(t.r(1), "back-dated"));
    CHECK(t.r(1).round() == 2);
    json bad = t.r(0).compose(t.ps[0]->key(), "act", "take", {{"n", 1}}, -1, kT0 - 1000, why);   // before the open
    CHECK(t.r(1).add(bad.dump(), t.now) == "dated before the open");
}

static void testTimeout2p() {
    printf("two seats: a timeout ends the game for the claimant\n");
    Table t(mpt::nimSpec(), 2);
    std::string why;
    t.tick(); t.ps[0]->act("take", {{"n", 2}}, why); t.settle();
    t.tick(kDefaultDeadlineMs - 2000);
    CHECK(!t.ps[0]->skip(1, why));
    t.tick(2000);
    CHECK(t.ps[0]->skip(1, why));
    t.settle();
    for (int i = 0; i < 2; i++) CHECK(t.r(i).phase() == "over" && t.r(i).winners() == std::vector<int>{0});
    CHECK(t.agree());
}

// Every time seat `who` is due, the deadline passes and `by` skip it.
static void skipWhenDue(Table& t, int who, std::vector<int> by, int times) {
    for (int k = 0; k < times; k++) {
        NimBot bot{&t};
        for (int g = 0; g < 20 && !(t.r(0).due().size() && t.r(0).due()[0].seat == who); g++) {
            t.tick();
            for (size_t i = 0; i < t.ps.size(); i++)
                for (auto& d : t.r((int)i).due()) if (d.seat == (int)i && (int)i != who) bot((int)i, d);
            t.settle();
        }
        t.tick(kDefaultDeadlineMs);
        std::string why;
        for (int s : by) if (!t.ps[(size_t)s]->skip(who, why)) printf("  skip refused: %s\n", why.c_str());
        t.settle();
    }
}

static void testSkipRemove() {
    printf("three seats: a skip is a pass; the host removes after 3 skips\n");
    OpenRules rules;
    rules.params = {{"stones", 60}};
    Table t(mpt::nimSpec(), 3, rules);
    skipWhenDue(t, 2, {0, 1}, 1);
    CHECK(t.r(0).live()[2] && t.r(0).skipStreak(2) == 1 && t.r(0).phase() == "playing");
    std::string why;
    CHECK(!t.ps[0]->remove(2, why));
    json early = t.r(0).compose(t.ps[0]->key(), "remove", "", json::object(), 2, t.now, why);
    t.send(early);
    t.settle();
    CHECK(t.r(1).live()[2] && hasProblem(t.r(1), "remove refused"));
    skipWhenDue(t, 2, {0, 1}, 2);
    CHECK(t.r(0).skipStreak(2) == 3);
    CHECK(!t.ps[1]->remove(2, why) || t.r(0).live()[2]);   // seat 1 alone: not the host, not a majority
    t.settle();
    CHECK(t.r(2).live()[2]);
    CHECK(t.ps[0]->remove(2, why));
    t.settle();
    for (int i = 0; i < 3; i++) CHECK(!t.r(i).live()[2]);
    NimBot bot{&t};
    bot.silent = {2};
    t.play(std::ref(bot));
    CHECK(t.r(0).phase() == "over" && t.r(0).winners().size() == 1 && t.r(0).winners()[0] != 2);
    CHECK(t.agree());

    printf("four seats: the host is gone; a majority skips and removes it\n");
    Table u(mpt::nimSpec(), 4, rules);
    skipWhenDue(u, 0, {1, 2}, 3);
    CHECK(u.r(1).skipStreak(0) == 3 && u.r(1).live()[0]);
    CHECK(u.ps[1]->remove(0, why));
    u.settle();
    CHECK(u.r(1).live()[0]);   // one of three: not yet
    CHECK(u.ps[2]->remove(0, why));
    u.settle();
    CHECK(!u.r(1).live()[0] && !u.r(3).live()[0]);
    CHECK(u.agree());
}

static void testLateAct() {
    printf("a late act after a skip quorum\n");
    Table t(mpt::nimSpec(), 3);
    std::string why;
    t.tick(); t.ps[0]->act("take", {{"n", 1}}, why); t.settle();
    t.tick(); t.ps[1]->act("take", {{"n", 1}}, why); t.settle();
    t.tick(kDefaultDeadlineMs);
    json late = t.r(2).compose(t.ps[2]->key(), "act", "take", {{"n", 3}}, -1, t.now, why);
    CHECK(t.ps[0]->skip(2, why) && t.ps[1]->skip(2, why));
    t.settle();
    const std::string before = t.r(0).stateHash();
    CHECK(t.r(0).round() == 3 && static_cast<const mpt::Nim*>(t.r(0).game())->left() == 19);
    t.send(late);
    t.settle();
    for (int i = 0; i < 3; i++) CHECK(t.r(i).stateHash() == before && static_cast<const mpt::Nim*>(t.r(i).game())->left() == 19);
    CHECK(t.agree());
}

static void testLog() {
    printf("rebuild from the local log\n");
    const std::string dir = (std::filesystem::temp_directory_path() / ("gk-mp-test-" + std::to_string(::getpid()))).string();
    std::filesystem::remove_all(dir);
    {
        Table t(mpt::highbidSpec(), 3, {}, dir);
        HighbidBot bot{&t};
        t.play(std::ref(bot), 4);   // half way
        for (int i = 0; i < 3; i++) {
            Room again(mpt::highbidSpec(), t.room, dir + "/p" + std::to_string(i) + "/mp/" + t.room + ".log");
            CHECK(again.stateHash() == t.r(i).stateHash() && again.round() == t.r(i).round() && again.phase() == "playing");
        }
        t.play(std::ref(bot));
        Room again(mpt::highbidSpec(), t.room, dir + "/p1/mp/" + t.room + ".log");
        CHECK(again.stateHash() == t.r(1).stateHash() && again.winners() == t.r(1).winners() && again.phase() == "over");
        // A player that restarts joins from its log and plays on.
        Player p(mpt::highbidSpec(), t.ps[2]->key(), loopback(std::make_shared<LoopbackHub>()), dir + "/p2", [] { return kT0; });
        p.join(t.room);
        CHECK(p.room().stateHash() == t.r(2).stateHash() && p.seat() == 2);
    }
    std::filesystem::remove_all(dir);
}

static void shuffled(const char* what, Table& t, int perms) {
    printf("arrival order: %s\n", what);
    std::vector<std::string> all;
    for (auto& [tp, b] : t.hub->sent) all.push_back(b);
    std::mt19937 rng(5);
    for (int k = 0; k < perms; k++) {
        std::vector<std::string> v = all;
        std::shuffle(v.begin(), v.end(), rng);
        if (k % 2) v.insert(v.end(), all.begin(), all.begin() + (long)(all.size() / 3));   // with repeats
        Room x(t.spec, t.room);
        for (auto& b : v) x.add(b, t.now);
        CHECK(x.stateHash() == t.r(0).stateHash() && x.winners() == t.r(0).winners() && x.phase() == t.r(0).phase() &&
              x.round() == t.r(0).round() && x.equivocations().size() == t.r(0).equivocations().size());
    }
}

static void testShuffle() {
    Table a(mpt::highbidSpec(), 4);
    HighbidBot ba{&a};
    ba.noShow = {3};
    a.play(std::ref(ba), 60);
    a.tick(kDefaultDeadlineMs);
    std::string why;
    for (int i = 0; i < 3; i++) a.ps[(size_t)i]->skip(3, why);
    a.settle();
    CHECK(a.r(0).phase() == "over");
    shuffled("highbid, 4 seats, a skip", a, 30);

    Table b(mpt::nimSpec(), 3);
    NimBot bb{&b};
    b.play(std::ref(bb), 3);
    json f = find(b, "act", 1, 1);
    f["body"]["n"] = f["body"]["n"] == 1 ? 2 : 1;
    sign(f, b.ps[1]->key());
    b.send(f);
    b.settle();
    b.play(std::ref(bb));
    CHECK(b.r(0).phase() == "over" && b.r(0).equivocations().size() == 1);
    shuffled("nim, 3 seats, an equivocation", b, 30);
}

static void testEnvelope() {
    printf("the envelope\n");
    Key k = Key::make();
    json m = makeOpen(k, "nim", {}, kT0);
    CHECK(checkEnvelope(m).empty());
    json t = m; t["body"]["name"] = "x"; CHECK(checkEnvelope(t) == "bad signature");
    t = m; t["extra"] = 1; CHECK(!checkEnvelope(t).empty());
    t = m; t["body"]["f"] = 1.5; sign(t, k); CHECK(!checkEnvelope(t).empty());
    // Whitespace and key order don't change the id.
    json re = json::parse(m.dump(2));
    CHECK(msgId(re) == msgId(m));
    Room r(mpt::nimSpec(), msgId(m));
    std::string big(kMaxBytes + 1, 'x');
    CHECK(r.add(big, kT0) == "too big");
    CHECK(r.add(m.dump(), kT0).empty() && r.phase() == "waiting for the roster");
    CHECK(r.add(m.dump(4), kT0) == "duplicate");
    const std::string salt = newSalt(), room = msgId(m);
    const std::string c = commit("7", salt, room, 3, 1);
    CHECK(openCommit(c, "7", salt, room, 3, 1));
    CHECK(!openCommit(c, "8", salt, room, 3, 1) && !openCommit(c, "7", salt, room, 4, 1) && !openCommit(c, "7", salt, room, 3, 2));
}


// ---- Step 3: catch-up, needs, re-sends (over a lossy loopback) ----

// Like Table::play, but every player ticks each simulated second, so needs and re-sends run.
template <class Bot> static int playTicking(Table& t, Bot bot, int seconds) {
    int i = 0;
    for (; i < seconds; i++) {
        bool done = true;
        for (auto& p : t.ps) done = done && p->room().over();
        if (done) break;
        t.tick();
        for (auto& p : t.ps) p->tick();
        for (size_t k = 0; k < t.ps.size(); k++)
            for (auto& d : t.ps[k]->room().due())
                if (d.seat == t.ps[k]->seat()) bot((int)k, d);
        t.settle();
    }
    return i;
}

static bool allAgree(Table& t) {
    bool ok = t.agree();
    for (auto& p : t.ps) ok = ok && p->room().phase() == "over";
    return ok;
}

static void testPaging() {
    printf("Store catch-up, paged past the cap\n");
    Table t(mpt::highbidSpec(), 4);
    int64_t seq = 0;   // Delivery stamps in nanoseconds: sends rarely share a millisecond
    t.hub->clock = [&t, &seq] { return t.now + (seq++ % 1000); };
    HighbidBot bot{&t};
    t.play(std::ref(bot));
    CHECK(t.r(0).phase() == "over");
    // Timestamps for what Table sent before the clock was set: a millisecond each, from the start.
    for (size_t i = 0; i < t.hub->sent.size() && i < t.hub->sentAt.size(); i++) if (t.hub->sentAt[i] < kT0) t.hub->sentAt[i] = kT0 + (int64_t)i;
    t.hub->sentAt.resize(t.hub->sent.size(), t.now);
    const size_t total = t.hub->sent.size();
    for (size_t cap : {1, 3, 7, 1000}) {
        t.hub->pageCap = cap;
        t.hub->pages = 0;
        Player late(t.spec, Key::make(), loopback(t.hub), "", [&t] { return t.now; });   // a spectator, from nothing
        late.join(t.room);
        CHECK(late.room().phase() == "over" && late.room().stateHash() == t.r(0).stateHash() && late.room().messages().size() == t.r(0).messages().size());
        CHECK(t.hub->pages >= (int)(total / cap));
    }
    // Many messages in one millisecond: the pages still move on and end.
    auto hub = std::make_shared<LoopbackHub>();
    int64_t at = 1000;
    hub->clock = [&at] { return at; };
    hub->pageCap = 3;
    for (int i = 0; i < 20; i++) { if (i % 10 == 0) at++; hub->inject("/t", "m" + std::to_string(i)); }
    auto net = loopback(hub);
    std::set<std::string> got;
    int pages = 0;
    CHECK(catchUp(*net, "/t", 0, [&](const std::string& b) { got.insert(b); }, &pages));
    CHECK(pages < 20 && got.size() >= 6);   // the newest page of each millisecond, at least
    hub->pageCap = 0;
    got.clear();
    CHECK(catchUp(*net, "/t", 0, [&](const std::string& b) { got.insert(b); }) && got.size() == 20);
    // sinceMs counts: nothing older.
    got.clear();
    CHECK(catchUp(*net, "/t", 1002, [&](const std::string& b) { got.insert(b); }) && got.size() == 10);
    struct Dead : Net {
        void subscribe(const std::string&, OnMessage) override {}
        bool send(const std::string&, const std::string&, std::string&) override { return false; }
    } dead;
    CHECK(!catchUp(dead, "/t", 0, [](const std::string&) {}));
}

// A seat misses messages live and the Store lost them: a missing link in a chain, asked for by id.
static void testNeedLink() {
    printf("need: a missing link\n");
    OpenRules rules;
    rules.params = {{"stones", 40}};
    Table t(mpt::nimSpec(), 3, rules);
    t.hub->clock = [&t] { return t.now; };
    NimBot bot{&t};
    t.play(std::ref(bot), 3);   // everyone has rounds 0..2
    // Seat 0's next two takes never reach seat 2, live or from the Store.
    int lost = 0;
    t.hub->drop = [&](const std::string& b, int to) {
        json m = json::parse(b, nullptr, false);
        if (to == 2 && m.is_object() && m["kind"] == "act" && m["seat"] == 0 && lost < 2 && !t.hub->unstored.count(b)) {
            t.hub->unstored.insert(b);
            lost++;
            return true;
        }
        return false;
    };
    playTicking(t, std::ref(bot), 600);
    CHECK(lost == 2);
    CHECK(allAgree(t));
    CHECK(t.ps[2]->counters().needsSent >= 1);
    CHECK(t.ps[0]->counters().answered >= 1);
}

// Live loss, Store loss, both echo modes: the game still ends the same everywhere.
static void testLossy(bool echo, int lossPct, bool highbid, int seats) {
    printf("lossy: %d%% lost live and in the Store, %s, %s, %d seats\n", lossPct, echo ? "Edge (own sends echo)" : "Core (no echo)",
           highbid ? "highbid" : "nim", seats);
    OpenRules rules;
    rules.params = highbid ? json::object() : json{{"stones", seats * 4}};
    Table t(highbid ? mpt::highbidSpec() : mpt::nimSpec(), seats, rules);
    t.hub->clock = [&t] { return t.now; };
    t.hub->echo = echo;
    std::mt19937 rng(lossPct * 31 + seats);
    std::set<std::string> decided;
    t.hub->drop = [&](const std::string& b, int) {
        if (decided.insert(b).second && (int)(rng() % 100) < lossPct) t.hub->unstored.insert(b);   // the Store lost this one
        return (int)(rng() % 100) < lossPct;
    };
    int secs;
    if (highbid) { HighbidBot bot{&t}; secs = playTicking(t, std::ref(bot), 4 * 3600); }
    else { NimBot bot{&t}; secs = playTicking(t, std::ref(bot), 4 * 3600); }
    CHECK(allAgree(t));
    // No double processing: each player holds each distinct message once, and nobody answered its own need.
    std::set<std::string> distinct;
    for (auto& [tp, b] : t.hub->sent) { json m = json::parse(b); if (!Player::isNeed(m)) distinct.insert(msgId(m)); }
    int needs = 0, answered = 0, reposted = 0;
    for (auto& p : t.ps) {
        CHECK(p->room().messages().size() == distinct.size());
        CHECK(p->room().equivocations().empty());
        needs += p->counters().needsSent; answered += p->counters().answered; reposted += p->counters().reposted;
    }
    printf("  over after %d s: %zu messages, %d needs, %d answers, %d re-posts\n", secs, distinct.size(), needs, answered, reposted);
}

// Nothing arrives live (two Basecamps whose relays miss each other): every message comes from the Store,
// and a waiting player looks there on its own instead of waiting half a deadline to ask (a live
// Battleship start of two fleet commits once took minutes). Seated over the Store too.
static void testStoreOnly() {
    printf("Store only: no message arrives live\n");
    auto spec = mpt::nimSpec();
    auto hub = std::make_shared<LoopbackHub>();
    int64_t now = kT0;
    hub->clock = [&now] { return now; };
    hub->drop = [](const std::string&, int) { return true; };
    Player a(spec, Key::make(), loopback(hub), "", [&now] { return now; });
    Player b(spec, Key::make(), loopback(hub), "", [&now] { return now; });
    OpenRules rules;
    rules.rules = spec.rulesVersion; rules.minSeats = 2; rules.maxSeats = 2; rules.params = json{{"stones", 9}};
    const std::string room = a.create(rules);
    now += 5000;
    b.join(room);
    const int64_t joined = now;
    bool asked = false, rostered = false;
    int64_t seatedAt = 0, roundAt = 0, worstRound = 0, lastRound = -1;
    std::string why;
    for (int s = 0; s < 2 * 3600 && !(a.room().over() && b.room().over()); s++) {
        now += 500;
        a.tick(); b.tick();
        while (hub->deliver()) {}
        if (!asked) asked = b.requestSeat("b", why);
        if (!rostered)
            for (auto& j : a.room().joins())
                if (j.pub == b.key().pub()) { rostered = a.roster({a.key().pub(), j.pub}, why); break; }
        if (!seatedAt && b.room().phase() == "playing") seatedAt = roundAt = now;
        for (Player* p : {&a, &b})
            for (auto& d : p->room().due())
                if (d.seat == p->seat()) p->act(d.slot, json{{"n", 1}}, why);
        while (hub->deliver()) {}
        if (seatedAt && a.room().round() != lastRound) {
            if (lastRound >= 0) worstRound = std::max(worstRound, now - roundAt);
            lastRound = a.room().round();
            roundAt = now;
        }
    }
    printf("  seated %.1f s after the join, over %.1f s after it, slowest round %.1f s\n", (seatedAt - joined) / 1e3,
           (now - joined) / 1e3, worstRound / 1e3);
    CHECK(a.room().over() && b.room().over() && a.room().stateHash() == b.room().stateHash());
    CHECK(seatedAt && seatedAt - joined <= 15000);
    CHECK(worstRound <= 2 * kStoreSoonMs);       // was 60 s: a need waited for half the 2-minute deadline
    CHECK(now - joined <= 60000);
}

// A seat that is gone: the others ask and re-post a few times, not every second.
static void testRateLimits() {
    printf("rate limits with a silent seat\n");
    Table t(mpt::nimSpec(), 2);
    NimBot bot{&t};
    bot.silent = {1};
    playTicking(t, std::ref(bot), 30 * 60);   // 30 minutes; the deadline is 2 min, nobody skips
    const Player& p = *t.ps[0];
    // Asks per (round, slot): every max(1 min, deadline/4) = 1 min from half the deadline. Re-posts:
    // every max(1 min, deadline/2) = 1 min. Both ~29 in 29 minutes, not 1800.
    printf("  30 min: %d needs, %d re-posts, %d Store catch-ups\n", p.counters().needsSent, p.counters().reposted, p.counters().catchUps);
    // Store catch-ups: the join's, the 3 settling ones after it (kSettleCatchUpsMs), and the waiting player's
    // own looks (storeLookDue(): every waited/8, ~36 in 30 min), and the ones a need brings (once a minute,
    // when no look was due anyway): 54 measured, against 1800 for one every second.
    CHECK(p.counters().needsSent <= 31 && p.counters().reposted <= 31 && p.counters().catchUps <= 60);
    CHECK(t.ps[1]->counters().needsSent == 0 && t.ps[1]->counters().reposted == 0);   // seat 1 is due itself: it has nothing to wait for
    // Answers: seat 1 holds seat 0's take and is asked for it many times; it sends it at most once a minute.
    CHECK(t.ps[1]->counters().answered <= 31);
    // An Undergrowth-like day (deadline 24 h): nothing for the first 12 hours.
    OpenRules day;
    day.deadlines = {{"*", 24 * 3600 * 1000LL}};
    Table u(mpt::nimSpec(), 2, day);
    NimBot ub{&u};
    ub.silent = {1};
    playTicking(u, std::ref(ub), 3600);
    CHECK(u.ps[0]->counters().needsSent == 0 && u.ps[0]->counters().reposted == 0);
    CHECK(u.ps[0]->counters().catchUps <= 50);   // ~41 own Store looks in the hour, not one every few seconds
}

// A restart: the player comes back from its log, and the Store fills in what it missed meanwhile.
static void testResume() {
    printf("resume from the log and the Store\n");
    const std::string dir = (std::filesystem::temp_directory_path() / ("gk-mp-resume-" + std::to_string(::getpid()))).string();
    std::filesystem::remove_all(dir);
    {
        OpenRules rules;
        rules.params = {{"stones", 30}};
        Table t(mpt::nimSpec(), 3, rules, dir);
        t.hub->clock = [&t] { return t.now; };
        t.hub->pageCap = 2;
        NimBot bot{&t};
        t.play(std::ref(bot), 4);
        while (t.r(0).due()[0].seat != 2) t.play(std::ref(bot), 1);   // seat 2, then seat 0 play while seat 1 is away
        const Key k1 = t.ps[1]->key();
        const int64_t round = t.r(1).round();
        // Seat 1 goes away (its subscription is gone) while the others can still play the next round.
        for (auto& s : t.hub->subs) if (s.net == 1) s.topic = "/gone";
        for (int step = 0; step < 3 && t.r(0).due()[0].seat != 1; step++) {
            t.tick();
            for (int k : {0, 2}) for (auto& d : t.r(k).due()) if (d.seat == t.ps[(size_t)k]->seat()) bot(k, d);
            t.settle();
        }
        CHECK(t.r(1).round() == round && t.r(0).round() > round);
        // It comes back: the same key, the same data directory, a new network handle.
        t.ps[1] = std::make_unique<Player>(t.spec, k1, loopback(t.hub), dir + "/p1", [&t] { return t.now; });
        t.ps[1]->join(t.room);
        CHECK(t.r(1).stateHash() == t.r(0).stateHash() && t.r(1).round() == t.r(0).round());
        playTicking(t, std::ref(bot), 600);
        CHECK(allAgree(t));
    }
    std::filesystem::remove_all(dir);
}

// LivePlayer: messages from other threads, ticks, Store catch-ups on their own thread.
// The live run's stall at the start: B subscribes, and the roster and the first act go out before B's node
// listens (Delivery Edge: ~1 s after subscribe()). Its join catch-up ran before they existed, so only another
// Store catch-up shortly after the join brings them; without it, B waited for A's re-post at half the deadline.
static void testLateSubscription() {
    printf("a subscription that starts listening late (Edge's filter)\n");
    auto hub = std::make_shared<LoopbackHub>();
    int64_t now = kT0;
    hub->clock = [&now] { return now; };
    hub->subscribeLagMs = 1000;
    Player a(mpt::nimSpec(), Key::make(), loopback(hub), "", [&now] { return now; });
    Player b(mpt::nimSpec(), Key::make(), loopback(hub), "", [&now] { return now; });
    auto settle = [&] { while (hub->deliver()) {} };
    OpenRules rules;
    rules.params = {{"stones", 21}};
    const std::string room = a.create(rules);
    now += 5000;
    settle();
    b.join(room);                                  // its Store catch-up: the open only
    CHECK(b.room().phase() == "waiting for the roster");
    now += 300;
    std::string why;
    CHECK(a.roster({a.key().pub(), b.key().pub()}, why));
    now += 300;
    CHECK(a.act("take", {{"n", 1}}, why));
    settle();
    CHECK(b.room().phase() == "waiting for the roster");   // neither reached B live
    int secs = 0;
    for (; secs < 120 && b.room().round() < 1; secs++) { now += 1000; a.tick(); b.tick(); settle(); }
    printf("  B had the first act %d s after its join\n", secs);
    CHECK(b.room().round() == 1 && secs <= 3);
    CHECK(b.counters().needsSent == 0 && a.counters().reposted == 0 && a.counters().answered == 0);   // no message spent on it
    // Later moves come live.
    now += 1000;
    CHECK(b.act("take", {{"n", 2}}, why));
    settle();
    CHECK(a.room().round() == 2);
}

// Joining: a joiner signs a join, the creator seats it from joins(). A lost join is sent again; one that only
// reached the Store is found by the creator's 20 s Store catch-up; a key asks once; the room keeps at most 64.
static void testJoin() {
    printf("joining a room\n");
    auto hub = std::make_shared<LoopbackHub>();
    int64_t now = kT0;
    hub->clock = [&now] { return now; };
    Player a(mpt::nimSpec(), Key::make(), loopback(hub), "", [&now] { return now; });
    Player b(mpt::nimSpec(), Key::make(), loopback(hub), "", [&now] { return now; });
    Player c(mpt::nimSpec(), Key::make(), loopback(hub), "", [&now] { return now; });
    auto settle = [&] { while (hub->deliver()) {} };
    OpenRules rules;
    rules.params = {{"stones", 9}};
    const std::string room = a.create(rules);
    settle();
    b.join(room);
    std::string why;
    CHECK(b.requestSeat("bob", why));
    CHECK(!b.requestSeat("bob", why) && why == "already asked");
    settle();
    auto js = a.room().joins();
    CHECK(js.size() == 1 && js[0].pub == b.key().pub() && js[0].name == "bob");
    // Another join by the same key, or a malformed one, is refused.
    json j2 = b.room().composeJoin(b.key(), "eve", now + 1, why);
    CHECK(a.room().add(j2.dump(), now) == "already asked to join");
    c.join(room);
    json bad = c.room().composeJoin(c.key(), "", now, why);
    bad["seat"] = 1;
    sign(bad, c.key());
    bad["room"] = room;
    bad["prev"] = room;
    sign(bad, c.key());
    CHECK(a.room().add(bad.dump(), now) == "a malformed join");
    // C's join never reaches A live, and isn't in the Store either: C sends it again a minute later.
    hub->drop = [&](const std::string& bytes, int) { return bytes.find("\"join\"") != std::string::npos; };
    hub->unstored.clear();
    CHECK(c.requestSeat("", why));
    for (auto& [t, bytes] : hub->sent) if (bytes.find("\"join\"") != std::string::npos && bytes.find(c.key().pub()) != std::string::npos) hub->unstored.insert(bytes);
    settle();
    CHECK(a.room().joins().size() == 1);
    hub->drop = nullptr;
    int secs = 0;
    for (; secs < 120 && a.room().joins().size() < 2; secs++) { now += 1000; a.tick(); c.tick(); settle(); }
    printf("  a lost join arrived %d s later\n", secs);
    CHECK(a.room().joins().size() == 2 && secs <= 61);
    for (auto& j : a.room().joins()) CHECK(j.name == (j.pub == b.key().pub() ? "bob" : ""));
    // Seated: the joiners stop asking.
    CHECK(a.roster({a.key().pub(), b.key().pub()}, why));
    settle();
    CHECK(b.room().phase() == "playing" && b.seat() == 1 && c.room().phase() == "playing" && c.seat() == -1);
    const int sent = (int)hub->sent.size();
    for (int i = 0; i < 180; i++) { now += 1000; a.tick(); b.tick(); c.tick(); settle(); }
    int joinsAfter = 0;
    for (size_t i = (size_t)sent; i < hub->sent.size(); i++) if (hub->sent[i].second.find("\"join\"") != std::string::npos) joinsAfter++;
    CHECK(joinsAfter == 0);
    // A join that reached only the Store: the creator finds it within 20 s, at no message cost.
    {
        auto h2 = std::make_shared<LoopbackHub>();
        h2->clock = [&now] { return now; };
        Player x(mpt::nimSpec(), Key::make(), loopback(h2), "", [&now] { return now; });
        Player y(mpt::nimSpec(), Key::make(), loopback(h2), "", [&now] { return now; });
        const std::string r2 = x.create(rules);
        while (h2->deliver()) {}
        y.join(r2);
        h2->drop = [&](const std::string&, int toNet) { return toNet == 0; };   // x hears nothing live
        CHECK(y.requestSeat("yo", why));
        while (h2->deliver()) {}
        CHECK(x.room().joins().empty());
        int s2 = 0;
        for (; s2 < 60 && x.room().joins().empty(); s2++) { now += 1000; x.tick(); while (h2->deliver()) {} }
        printf("  a join only in the Store found after %d s\n", s2);
        CHECK(x.room().joins().size() == 1 && s2 <= 21);
    }
    // At most kMaxJoins kept.
    Room r(mpt::nimSpec(), room);
    for (auto& [t, bytes] : hub->sent) r.add(bytes, now);
    int refused = 0;
    for (int i = 0; i < 70; i++) {
        Key k = Key::make();
        json m = r.composeJoin(k, "n" + std::to_string(i), now, why);
        if (r.add(m.dump(), now) == "too many joins") refused++;
    }
    CHECK(r.joins().size() == kMaxJoins && refused == 70 - (int)(kMaxJoins - 2));
    CHECK(r.phase() == "playing" && r.stateHash() == a.room().stateHash());   // joins don't touch the game
}

static void testLivePlayer() {
    printf("LivePlayer: two threaded players\n");
    auto hub = std::make_shared<LoopbackHub>();
    auto lock = std::make_shared<std::mutex>();
    struct Locked : Net {   // the loopback, made safe to use from several threads
        std::unique_ptr<Net> in;
        std::shared_ptr<std::mutex> m;
        void subscribe(const std::string& t, OnMessage on) override { std::lock_guard<std::mutex> l(*m); in->subscribe(t, on); }
        bool send(const std::string& t, const std::string& b, std::string& why) override { std::lock_guard<std::mutex> l(*m); return in->send(t, b, why); }
        int historyPage(const std::string& t, int64_t s, int64_t u, const OnStored& on, bool& more) override {
            std::lock_guard<std::mutex> l(*m);
            return in->historyPage(t, s, u, on, more);
        }
    };
    auto net = [&] { auto n = std::make_unique<Locked>(); n->in = loopback(hub); n->m = lock; return n; };
    OpenRules rules;
    rules.params = {{"stones", 12}};
    LivePlayer a(mpt::nimSpec(), Key::make(), net(), ""), b(mpt::nimSpec(), Key::make(), net(), "");
    const std::string room = a.with([&](Player& p) { return p.create(rules); });
    b.with([&](Player& p) { p.join(room); });
    auto pump = [&] { std::lock_guard<std::mutex> l(*lock); hub->deliver(); };
    auto wait = [&](auto cond) {
        for (int i = 0; i < 500; i++) { pump(); if (cond()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        return false;
    };
    CHECK(wait([&] { return b.with([](Player& p) { return p.room().phase() == "waiting for the roster"; }); }));
    const std::string pb = b.with([](Player& p) { return p.key().pub(); });
    a.with([&](Player& p) { std::string why; return p.roster({p.key().pub(), pb}, why); });
    std::mt19937 rng(3);
    bool over = wait([&] {
        for (LivePlayer* lp : {&a, &b})
            lp->with([&](Player& p) {
                for (auto& d : p.room().due())
                    if (d.seat == p.seat()) {
                        const int left = static_cast<const mpt::Nim*>(p.room().game())->left();
                        std::string why;
                        p.act(d.slot, {{"n", 1 + (int)(rng() % (uint32_t)std::min(3, left))}}, why);
                    }
                return 0;
            });
        return a.with([](Player& p) { return p.room().over(); }) && b.with([](Player& p) { return p.room().over(); });
    });
    CHECK(over);
    CHECK(a.with([](Player& p) { return p.room().stateHash(); }) == b.with([](Player& p) { return p.room().stateHash(); }));
    // A third joins late: everything comes from the Store, on the fetch thread.
    LivePlayer c(mpt::nimSpec(), Key::make(), net(), "");
    c.with([&](Player& p) { p.join(room); });
    CHECK(wait([&] { return c.with([](Player& p) { return p.room().over(); }); }));
    CHECK(c.with([](Player& p) { return p.room().winners(); }) == a.with([](Player& p) { return p.room().winners(); }));
}

// A LivePlayer must never hold its lock while the network sends. In Basecamp a send is a blocking IPC
// call; seen live (2026-12-17, two Basecamps): the pump thread sent under the lock, the module's main
// thread waited for the lock to answer the view, and the core never moved again ("no room", only a
// restart helped). So every send is checked here: while it is in flight, another thread must get
// through with() at once.
static void testNoSendUnderLock() {
    printf("LivePlayer: no send while the player is locked\n");
    auto hub = std::make_shared<LoopbackHub>();
    auto lock = std::make_shared<std::mutex>();
    struct Watch {
        std::atomic<LivePlayer*> lp{nullptr};
        std::atomic<int> sends{0}, held{0};
    };
    struct Checked : Net {
        std::unique_ptr<Net> in;
        std::shared_ptr<std::mutex> m;
        std::shared_ptr<Watch> w;
        void subscribe(const std::string& t, OnMessage on) override { std::lock_guard<std::mutex> l(*m); in->subscribe(t, on); }
        bool send(const std::string& t, const std::string& b, std::string& why) override {
            w->sends++;
            if (LivePlayer* lp = w->lp.load(); lp && w->held < 3) {   // three are proof enough; each costs 2 s
                auto probe = std::make_shared<std::atomic<bool>>(false);
                std::thread([lp, probe] { lp->with([](Player&) { return 0; }); *probe = true; }).detach();
                const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                while (!*probe && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(std::chrono::milliseconds(2));
                if (!*probe) w->held++;   // the probe thread finishes once the lock is let go
            }
            std::lock_guard<std::mutex> l(*m);
            return in->send(t, b, why);
        }
        int historyPage(const std::string& t, int64_t s, int64_t u, const OnStored& on, bool& more) override {
            std::lock_guard<std::mutex> l(*m);
            return in->historyPage(t, s, u, on, more);
        }
    };
    auto wa = std::make_shared<Watch>(), wb = std::make_shared<Watch>();
    auto net = [&](std::shared_ptr<Watch> w) { auto n = std::make_unique<Checked>(); n->in = loopback(hub); n->m = lock; n->w = w; return n; };
    OpenRules rules;
    rules.params = {{"stones", 9}};
    LivePlayer a(mpt::nimSpec(), Key::make(), net(wa), ""), b(mpt::nimSpec(), Key::make(), net(wb), "");
    wa->lp = &a;
    wb->lp = &b;
    const std::string room = a.with([&](Player& p) { return p.create(rules); });
    b.with([&](Player& p) { p.join(room); });
    auto pump = [&] { std::lock_guard<std::mutex> l(*lock); hub->deliver(); };
    auto wait = [&](auto cond) {
        for (int i = 0; i < 1500; i++) { pump(); if (cond()) return true; std::this_thread::sleep_for(std::chrono::milliseconds(10)); }
        return false;
    };
    CHECK(wait([&] { return b.with([](Player& p) { return p.room().phase() == "waiting for the roster"; }); }));
    const std::string pb = b.with([](Player& p) { return p.key().pub(); });
    a.with([&](Player& p) { std::string why; return p.roster({p.key().pub(), pb}, why); });
    bool over = wait([&] {
        for (LivePlayer* lp : {&a, &b})
            lp->with([&](Player& p) {
                for (auto& d : p.room().due())
                    if (d.seat == p.seat()) { std::string why; p.act(d.slot, {{"n", 1}}, why); }
                return 0;
            });
        return a.with([](Player& p) { return p.room().over(); }) && b.with([](Player& p) { return p.room().over(); });
    });
    CHECK(over);
    CHECK(wa->sends + wb->sends > 4);
    CHECK(wa->held == 0 && wb->held == 0);
    if (wa->held || wb->held) printf("  sends made while the player was locked: %d + %d\n", wa->held.load(), wb->held.load());
    wa->lp = nullptr;
    wb->lp = nullptr;
}

int main() {
    testEnvelope();
    for (int n : {2, 3, 12}) testNim(n);
    for (int n : {2, 3, 12}) testHighbid(n);
    attackBackdatedOpen();
    attackReshoot();
    attackMovedFleet();
    attackNoReveal();
    attackSecondRoster();
    attackSecondRoster2p();
    testStateMismatch();
    testEarlySkip();
    testFutureDated();
    testBackdated();
    testTimeout2p();
    testSkipRemove();
    testLateAct();
    testLog();
    testShuffle();
    testPaging();
    testNeedLink();
    for (bool echo : {true, false}) {
        testLossy(echo, 30, false, 2);
        testLossy(echo, 30, false, 4);
        testLossy(echo, 30, true, 3);
    }
    testLossy(true, 60, true, 5);
    testRateLimits();
    testResume();
    testLateSubscription();
    testJoin();
    testLivePlayer();
    testNoSendUnderLock();
    testStoreOnly();
    printf("\n%d checks passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
