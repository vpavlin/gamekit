// What a player keeps of the adverts it finds: anybody can advertise anything. A pretend libp2p module, real time.
#include "discovery.h"
#include <cstdio>
#include <fstream>
using namespace gk::rt; using nlohmann::json;
static int fails = 0, checks = 0;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL %s:%d ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static std::string b64(const std::string& s) { static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"; std::string o; for (size_t i = 0; i < s.size(); i += 3) { uint32_t v = 0; int n = 0; for (size_t k = 0; k < 3; k++) { v <<= 8; if (i + k < s.size()) { v |= (uint8_t)s[i + k]; n++; } } for (int k = 0; k < 4; k++) o += k <= n ? t[v >> (18 - 6 * k) & 63] : '='; } return o; }
int main() {
    const Addr real{0x05050505u, 47700}, late{0x06060606u, 47700}; std::mutex m; std::vector<Addr> now{real}; const std::string file = "/tmp/gk_rt_discovery.json"; std::remove(file.c_str());
    auto call = [&](const std::string& f, const json&, int) -> json { if (f != "discoLookup") return {{"success", true}, {"value", true}}; std::lock_guard<std::mutex> l(m); json v = json::array(); for (auto& a : now) v.push_back({{"services", {{{"id", "/gamekit/relay/1"}, {"data", b64(Discovery::encode(a))}}}}}); return {{"success", true}, {"value", v}}; };
    Discovery::Config c; c.bootstrap = {}; c.cacheFile = file; c.everyMs = 20; c.atOnce = 1; auto nap = [](int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); };
    {
        Discovery d(call, c); nap(900); CHECK(d.relays().size() == 1, "found %zu", d.relays().size()); d.answered(real);
        { std::lock_guard<std::mutex> l(m); now.clear(); for (uint32_t i = 0; i < 200; i++) now.push_back(Addr{0x63000000u + i, 53}); for (uint16_t i = 0; i < 40; i++) now.push_back(Addr{0x58585858u, (uint16_t)(i + 1)}); now.push_back(late); } nap(1300);
        auto v = d.relays(); CHECK(!v.empty() && v[0] == real, "the relay that answered isn't first"); int same = 0; for (auto& a : v) same += a.ip == 0x58585858u; CHECK(same <= 4, "%d ports of one address", same); CHECK(d.status().found <= 64, "keeps %d", d.status().found);
        bool seen = false; for (int i = 0; i < 40; i++) for (auto& a : d.relays()) seen |= a == late; CHECK(seen, "a new relay is crowded out by false adverts");
    }
    { std::lock_guard<std::mutex> l(m); now.clear(); } Discovery d(call, c); const auto v = d.relays(); CHECK(v.size() == 1 && v[0] == real, "remembers %zu, not just the one that answered", v.size());
    printf(fails ? "discovery: FAILED (%d of %d checks)\n" : "discovery: ok (%d failures, %d checks)\n", fails, checks); return fails ? 1 : 0;
}
