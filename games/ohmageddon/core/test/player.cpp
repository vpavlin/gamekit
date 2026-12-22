// A player without a picture: the module's own Game (network, match, prediction), driven like the view does
// 60 times a second. For soak tests over real sockets.  player NAME host|join|CODE [seconds] [dir]
#include "../src/game.h"
#include <cstdio>
using nlohmann::json;
int main(int c, char** v) {
    if (c < 3) return 2;
    const int secs = c > 3 ? atoi(v[3]) : 60; setenv("OHMAGEDDON_PILOT", "1", 1); gk::rt::Room g(arena::room(c > 4 ? v[4] : "", nullptr)); g.command(json{{"do", "name"}, {"name", v[1]}}.dump()); const bool host = std::string(v[2]) == "host"; if (host) g.command(R"({"do":"host","bots":0,"goal":100,"minutes":30})");
    const int64_t t0 = gk::rt::steadyNow(); int64_t asked = -10000; std::string last; bool in = false; int64_t joined = 0, clicked = 0;
    while (gk::rt::steadyNow() - t0 < secs * 1000) {
        const int64_t now = gk::rt::steadyNow(); const json f = json::parse(g.frame(R"({"b":0,"w":1,"y":0,"p":0,"rv":0,"grab":false,"fps":60,"scale":100})"));
        const std::string s = f["state"]; if (s != last) { printf("%s %.2f s: %s %s\n", v[1], (double)(now - t0) / 1000, s.c_str(), f.value("error", "").c_str()); fflush(stdout); last = s; }
        if (s == "playing" && !in) { in = true; joined = now; if (!host) printf("%s: %lld ms from Join to playing\n", v[1], (long long)(joined - clicked)); }
        const bool code = std::string(v[2]).size() > 20; if (code && s == "menu" && now - asked > 5000) { asked = clicked = now; printf("%s\n", g.command(json{{"do", "code"}, {"code", v[2]}}.dump()).c_str()); }
        if (!host && !code && s == "menu" && now - asked > 1000) { asked = now; const json l = json::parse(g.lobby()); if (!l["rooms"].empty()) { clicked = now; g.command(json{{"do", "join"}, {"id", l["rooms"][0]["id"]}}.dump()); } }
        std::this_thread::sleep_for(std::chrono::milliseconds(16));
    }
    const json l = json::parse(g.lobby()); (void)l; return in ? 0 : 1;
}
