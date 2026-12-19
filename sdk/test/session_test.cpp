// Session input: every change of input a view sends gets a tick of its own, in order, even when
// a press and its release arrive between two ticks. Build/run: sdk/test/session_test.sh
#include <cstdio>
#include <thread>
#include "session.h"

using namespace gk;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// A game that only remembers the input of each tick.
struct Toy : Game {
    int64_t t = 0;
    std::vector<int> seen;
    std::vector<Queued> q;
    std::string step(int in, const std::vector<int64_t>&) override { seen.push_back(in); t++; return ""; }
    int64_t tick() const override { return t; }
    bool over() const override { return false; }
    bool won() const override { return false; }
    std::string why() const override { return ""; }
    int64_t chunks() const override { return 0; }
    const std::vector<Queued>& queue() const override { return q; }
    uint32_t stateHash32() const override { return (uint32_t)t; }
    nlohmann::json summary() const override { return nlohmann::json::object(); }
};

static std::vector<int> changes(Session& s) {
    std::vector<int> v;
    s.read([&](const Game& g) { for (int x : static_cast<const Toy&>(g).seen) if (v.empty() || v.back() != x) v.push_back(x); });
    return v;
}

static void keepAlive(Session& s, int ms) {
    for (int i = 0; i < ms / 20; i++) { s.touch(-1); std::this_thread::sleep_for(std::chrono::milliseconds(20)); }
}

int main() {
    SessionOptions o;
    o.spec.id = "toy";
    o.spec.make = [](const std::string&, const nlohmann::json&, Limits& l, std::string&) { l.maxTicks = 1 << 30; return std::unique_ptr<Game>(new Toy()); };
    std::string why;
    auto s = Session::start(o, why);
    CHECK(s, "no session: %s", why.c_str());
    if (!s) return 1;

    // A tap: press and release inside one tick, then another, all at once.
    s->touch(0);
    keepAlive(*s, 100);
    s->touch(1); s->touch(0); s->touch(2); s->touch(0);
    keepAlive(*s, 200);
    auto v = changes(*s);
    CHECK((v == std::vector<int>{-1, 0, 1, 0, 2, 0} || v == std::vector<int>{0, 1, 0, 2, 0}), "taps lost or reordered (%zu changes)", v.size());

    // Repeating the same level queues nothing: a held key stays one change.
    for (int i = 0; i < 50; i++) s->touch(3);
    keepAlive(*s, 150);
    s->touch(0);
    keepAlive(*s, 150);
    v = changes(*s);
    CHECK(v.size() >= 2 && v[v.size() - 2] == 3 && v.back() == 0, "a held key is not one change");

    // A flood of changes is capped and still ends on the newest level.
    for (int i = 0; i < 40; i++) s->touch(10 + i);
    keepAlive(*s, 600);
    auto before = v.size();
    v = changes(*s);
    CHECK(v.back() == 49, "the newest input was not kept (got %d)", v.back());
    CHECK(v.size() - before <= 9, "the flood was not capped (%zu changes)", v.size() - before);
    s->stop();
    printf(fails ? "FAILED (%d failures)\n" : "ok (0 failures)\n", fails);
    return fails ? 1 : 0;
}
