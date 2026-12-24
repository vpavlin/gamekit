#include "chimney_host.h"
#include "chimney.h"

using nlohmann::json;

namespace chimney {

std::unique_ptr<gk::Host> makeHost(std::function<std::string()> dataDir, std::function<std::unique_ptr<gk::ScoreTransport>()> transport,
                                   std::function<std::unique_ptr<gk::Claimer>()> claimer) {
    gk::HostConfig c;
    c.claimer = std::move(claimer);
    c.dataDir = std::move(dataDir);
    c.scoreTransport = std::move(transport);
    c.spec = spec();
    c.envPrefix = "CHIMNEY";
    c.defaultParams = Params().toJson();
    c.scoreParams = Params::endlessDefaults().toJson();
    // {"dir": 1 up, -1 down, 0; "drops": how often Space went down since the game began; "giveUp"}.
    // The view counts the presses, so one between two frames isn't lost. {} keeps the last input.
    c.input = [](const json& in) {
        if (!in.is_object() || in.empty()) return -1;
        if (in.contains("giveUp") && in["giveUp"].is_boolean() && in["giveUp"].get<bool>()) return kGiveUp;
        const auto num = [&](const char* k) { return in.contains(k) && in[k].is_number_integer() ? in[k].get<int64_t>() : 0; };
        const int64_t dir = num("dir");
        return makeInput(dir > 0 ? kUp : dir < 0 ? kDown : kLevel, num("drops"));
    };
    // Everything in units (16 = 1 px); x counts from the sleigh, so numbers stay small.
    c.picture = [](const gk::Game& gg, json& out) {
        const Game& g = static_cast<const Game&>(gg);
        out["sleigh"] = {{"x", g.x}, {"y", g.y}, {"vy", g.vy}, {"v", g.speed()}, {"shield", g.shield}};
        const int64_t need = g.p.endless ? 0 : g.p.goal;
        out["stats"] = {{"endless", g.p.endless}, {"goal", need}, {"delivered", g.delivered}, {"missed", g.missed}, {"points", g.points},
                        {"streak", g.streak}, {"bestStreak", g.bestStreak}, {"mult", g.mult()}, {"sack", g.sack}, {"sackMax", kSackMax},
                        {"lives", g.lives}, {"livesMax", kLives}, {"bullseyes", g.bullseyes}, {"waiting", g.p.endless && g.q_.size() >= kOwedMax},
                        {"perProof", g.p.chunk}, {"minSeconds", g.p.minTicks / kTickHz}};
        json hs = json::array(), gs = json::array(), bs = json::array(), es = json::array();
        for (const auto& h : g.houses)
            hs.push_back({h.id, h.x, h.w, h.kind, h.wall, h.ridge, h.cx - h.x, h.top, h.smoke ? 1 : 0, h.look, h.served ? 1 : 0});
        for (const auto& o : g.gifts) gs.push_back({o.id, o.x16 / 16 - g.x, o.y, o.vx16 / 16, o.vy});
        for (const auto& b : g.birds) bs.push_back({b.id, b.x - g.x, b.y, b.v});
        for (const auto& e : g.events) es.push_back({e.id, e.what, e.x, e.y, e.points, e.bullseye ? 1 : 0});
        out["houses"] = hs;
        out["gifts"] = gs;
        out["birds"] = bs;
        out["events"] = es;
    };
    return std::make_unique<gk::Host>(std::move(c));
}

}
