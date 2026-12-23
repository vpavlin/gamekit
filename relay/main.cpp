// gk-relay: a gamekit gaming relay, headless. It needs one UDP port the internet can reach.
#include "../sdk/rt/discovery.h"
#include "../sdk/rt/libp2p_node.h"
#include "../sdk/rt/online.h"
#include "../sdk/rt/relay.h"
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>

using namespace gk::rt;
static volatile std::sig_atomic_t quit = 0;
static const char* kUsage =
    "gk-relay: carries real-time gamekit games between players who can't connect directly.\n"
    "\n"
    "  --port N            UDP port (47700); open it in your firewall\n"
    "  --name TEXT         what players see\n"
    "  --public HOST[:N]   the address players reach it at (default: asked of other relays)\n"
    "  --no-advertise      don't announce it through Logos service discovery\n"
    "  --max-rooms N       (200)   --max-links N (500)\n"
    "  --mbit N            total bandwidth, megabits a second (100)\n"
    "  --link-kbit N       per player, each way (384)\n"
    "  --allow-host KEY    only rooms hosted by these keys (repeat); --allow-game ID likewise\n"
    "  --find              look for relays, print them, and leave\n"
    "  --service ID        another service id than /gamekit/relay/1 (tests)\n"
    "  --bootstrap ADDR    discovery through this node (repeat; default: the Logos Delivery fleet)\n";

int main(int argc, char** argv) {
    RelayConfig c; c.name = "gamekit relay"; int port = kRelayPort, mbit = 100; std::string pub; bool ad = true, find = false; Discovery::Config dc; std::vector<std::string> boot;
    for (int i = 1; i < argc; i++) {
        const std::string a = argv[i]; auto val = [&]() -> std::string { if (i + 1 >= argc) { std::fprintf(stderr, "%s needs a value\n", a.c_str()); std::exit(2); } return argv[++i]; };
        auto num = [&](int lo, int hi) { const std::string v = val(); char* e; const long n = std::strtol(v.c_str(), &e, 10); if (*e || n < lo || n > hi) { std::fprintf(stderr, "%s: %d to %d\n", a.c_str(), lo, hi); std::exit(2); } return (int)n; };
        if (a == "--port") port = num(1, 65535); else if (a == "--name") c.name = cleanText(val(), kNameMax); else if (a == "--public") pub = val(); else if (a == "--no-advertise") ad = false;
        else if (a == "--max-rooms") c.maxRooms = num(1, 100000); else if (a == "--max-links") c.maxLinks = num(1, 100000); else if (a == "--mbit") mbit = num(1, 100000); else if (a == "--link-kbit") c.linkBytesPerSec = num(64, 100000) * 125;
        else if (a == "--allow-host") { c.hosts.insert(val()); c.open = false; } else if (a == "--allow-game") { c.games.insert(val()); if (c.hosts.empty()) c.open = false; }
        else if (a == "--find") find = true; else if (a == "--service") dc.service = val(); else if (a == "--bootstrap") boot.push_back(val()); else { std::fputs(kUsage, a == "--help" || a == "-h" ? stdout : stderr); return a == "--help" || a == "-h" ? 0 : 2; }
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 0); std::signal(SIGINT, [](int) { quit = 1; }); std::signal(SIGTERM, [](int) { quit = 1; });
    c.totalBytesPerSec = (int64_t)mbit * 125000; if (!boot.empty()) dc.bootstrap = boot; std::string why; RelayRunner relay;
    if (!find) { if (!relay.start((uint16_t)port, c, why)) { std::fprintf(stderr, "gk-relay: %s\n", why.c_str()); return 1; } std::printf("gk-relay \"%s\" on UDP %d\n", c.name.c_str(), port); }
    if (!find) { dc.atOnce = 1; dc.everyMs = pub.empty() ? 120000 : 600000; if (!pub.empty()) dc.hurry = 2; }      // looking costs work, and a relay that knows its address is in no hurry to meet others
    std::unique_ptr<Discovery> d; if (ad || find) d = std::make_unique<Discovery>(libp2pNode(!find), dc);
    // A node of our own, to hear from other relays what our address is and whether our port is open.
    auto w = udpWire(0, why); uint8_t seed[32] = {1}; Node n(*w, seed, {}); n.browse("-"); Addr said; if (!pub.empty() && !Addr::parse(pub, said, (uint16_t)port)) { std::fprintf(stderr, "gk-relay: no such address: %s\n", pub.c_str()); return 1; }
    Addr told; uint64_t probe = 0; int64_t asked = 0, good = 0, shown = 0; std::string last; const int64_t t0 = steadyNow();
    if (said.ok() && d) { d->advertise(said); told = said; std::printf("advertising %s\n", said.str().c_str()); }
    while (!quit) {
        w->wait(100); const int64_t now = steadyNow(); n.poll(now); relay.others(n.publicRelays()); relay.self(told); if (d) { for (auto& r : n.relays()) if (r.up) d->answered(r.at); for (auto& a : d->relays()) n.hintRelay(a); }
        if (!said.ok() && !find && d) {
            if (probe && relay.probed() == probe) { good = now; probe = 0; const Addr at{n.outside().ip, (uint16_t)port}; if (at.ok() && at != told) { told = at; d->advertise(at); std::printf("reachable from outside: advertising %s\n", at.str().c_str()); } }
            if (now - asked > (good ? 60000 : 5000)) { asked = now; probe = (uint64_t)now << 20 | (uint64_t)(uintptr_t)&probe % 1000; if (!n.check((uint16_t)port, probe)) probe = 0; }
            if (good && now - good > 300000 && told.ok()) { good = 0; told = {}; d->advertise({}); std::printf("not reachable any more: no longer advertised\n"); }
        }
        if (now - shown > (find ? 2000 : 30000)) {
            shown = now; const RelayStats s = relay.stats(); const DiscoveryStatus q = d ? d->status() : DiscoveryStatus(); char b[480];
            if (find) { std::snprintf(b, sizeof b, "discovery %s, %lld lookups, %d found%s%s", q.state.c_str(), (long long)q.lookups, q.found, q.error.empty() ? "" : ", ", q.error.c_str()); if (b != last) { std::printf("[%3lld s] %s\n", (long long)(now - t0) / 1000, b); last = b; } int up = 0; for (auto& r : n.relays()) up += r.up; if (up && q.found && now - t0 > 4000) { for (auto& r : n.relays()) std::printf("  %-22s %-28s %s %d ms, %d rooms, %d links\n", r.at.str().c_str(), r.name.c_str(), r.up ? "up" : "no answer", r.rtt, r.rooms, r.links); break; } }
            else { std::snprintf(b, sizeof b, "%d rooms, %d players through us, %.1f MB carried, %llu packets dropped; player-minutes: %llu through us, %llu straight; discovery %s, advertised %s%s%s", s.rooms, s.links, (double)s.bytes / 1e6, (unsigned long long)s.dropped, (unsigned long long)s.carried, (unsigned long long)s.direct, q.state.c_str(), q.advertised ? "yes" : "no", q.error.empty() ? "" : ": ", q.error.c_str()); if (b != last) { std::printf("%s\n", b); last = b; } }
        }
    }
    if (!find) std::printf("stopping\n");
    d.reset(); relay.stop(); return 0;
}
