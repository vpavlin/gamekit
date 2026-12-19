#include "bubble_host.h"
#include "bubble.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <mutex>

using nlohmann::json;

namespace bubble {

namespace {

int64_t monoMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// What steering and the picture share: the last picture's scale and the player's radius on
// screen (the pointer is read against them), the eased zoom, and the last input sent.
struct View {
    std::mutex m;
    double rMe = 20, scale = 0;
    int64_t scaleMs = 0;
    int input = -1;
    int64_t inputMs = 0;
    int64_t tick = -1;   // the last picture's tick: a smaller one is a new game
};

// Two headings this close (of 64) are the same for the record: keeps a claim's record small
// (the gifter takes at most kMaxClaimBytes) without the steering feeling coarse.
int dirDistance(int a, int b) {
    if (a == kStop || b == kStop) return a == b ? 0 : kDirs;
    const int d = std::abs(a - b) % kDirs;
    return std::min(d, kDirs - d);
}

}

std::unique_ptr<gk::Host> makeHost(std::function<std::string()> dataDir, std::function<std::unique_ptr<gk::ScoreTransport>()> transport,
                                   std::function<std::unique_ptr<gk::Claimer>()> claimer) {
    gk::HostConfig c;
    c.claimer = std::move(claimer);
    c.dataDir = std::move(dataDir);
    c.scoreTransport = std::move(transport);
    c.spec = spec();
    c.envPrefix = "BUBBLE";
    c.defaultParams = Params().toJson();
    c.scoreParams = Params::endlessDefaults().toJson();
    auto v = std::make_shared<View>();
    // {"dx", "dy": the pointer from the view's centre, px; "boost": bool; "giveUp": bool (endless)}.
    // Near the middle of the bubble = stand still; the further the pointer, the faster (four steps
    // over max(2 radii, 160 px)). {} keeps the last input.
    c.input = [v](const json& in) {
        if (!in.is_object() || in.empty()) return -1;
        if (in.value("giveUp", false)) return kGiveUp;
        if (!in.contains("dx") || !in.contains("dy") || !in["dx"].is_number() || !in["dy"].is_number()) return -1;
        const double dx = in["dx"].get<double>(), dy = in["dy"].get<double>();
        const bool boost = in.contains("boost") && in["boost"].is_boolean() && in["boost"].get<bool>();
        std::lock_guard<std::mutex> l(v->m);
        const double dist = std::sqrt(dx * dx + dy * dy);
        int next;
        if (dist < v->rMe * 0.5) next = makeInput(kStop, 0, false);
        else {
            const double frac = (dist - v->rMe * 0.5) / std::max(2.0 * v->rMe, 160.0);
            const int slower = 3 - std::min(3, (int)(frac * 4.0));
            next = makeInput(dirOf((int64_t)std::lround(dx * 1000), (int64_t)std::lround(dy * 1000)), slower, boost);
        }
        const int64_t now = monoMs();
        if (v->input >= 0 && next != v->input) {
            const int d0 = v->input % kDirs1, d1 = next % kDirs1;
            const bool sameRest = v->input / kDirs1 == next / kDirs1;   // throttle and boost unchanged
            // A small change of heading waits until 200 ms after the last one; a turn of 45 degrees or
            // more, or a change of speed or boost, is taken at once.
            const int turn = dirDistance(d0, d1);
            if (sameRest && (turn < 2 || (turn < 8 && now - v->inputMs < 200))) return -1;
        }
        if (next != v->input) { v->input = next; v->inputMs = now; }
        return next;
    };
    // The picture, projected to the view ({"w", "h"} in the input; default 800x600): the zoom follows
    // the size, eased over ~0.4 s, so eating a bubble doesn't jolt it.
    c.pictureView = [v](const gk::Game& gg, const json& in, json& out) {
        const Game& gm = static_cast<const Game&>(gg);
        double w = 800, h = 600;
        if (in.is_object()) {
            if (in.contains("w") && in["w"].is_number()) w = std::clamp(in["w"].get<double>(), 100.0, 8000.0);
            if (in.contains("h") && in["h"].is_number()) h = std::clamp(in["h"].get<double>(), 100.0, 8000.0);
        }
        const int64_t mm = gm.mass();
        const double target = std::min(1.4, h / (700.0 + 7.0 * (double)radius(mm) / kU));
        const int64_t now = monoMs();
        std::lock_guard<std::mutex> l(v->m);
        // A new game starts standing still: forget the last game's heading, or the turn filter
        // above would hold back the first small steer of this one.
        if (gm.tick() < v->tick) { v->input = -1; v->inputMs = 0; }
        v->tick = gm.tick();
        if (v->scale <= 0 || now - v->scaleMs > 2000) v->scale = target;
        else v->scale += (target - v->scale) * (1.0 - std::exp(-(double)(now - v->scaleMs) / 400.0));
        v->scaleMs = now;
        const double scale = v->scale;
        const double s = scale / kU, cx = w / 2 - gm.me.x * s, cy = h / 2 - gm.me.y * s;
        const double rMe = radius(mm) * s;
        v->rMe = rMe;
        json bots = json::array(), pellets = json::array();
        for (size_t j = 0; j < gm.bots.size(); j++) {
            const Bot& b = gm.bots[j];
            const double r = radius(b.mass) * s, x = cx + b.x * s, y = cy + b.y * s;
            if (x < -r || y < -r || x > w + r || y > h + r) continue;
            bots.push_back({std::lround(x), std::lround(y), std::lround(std::max(1.0, r)), (int)j, b.hunt > 0 ? 2 : (b.mass * 10 >= mm * 11 ? 1 : 0)});   // 2: hunting you
        }
        for (size_t j = 0; j < gm.pellets.size(); j++) {
            const double x = cx + gm.pellets[j].x * s, y = cy + gm.pellets[j].y * s;
            if (x < -5 || y < -5 || x > w + 5 || y > h + 5) continue;
            pellets.push_back(std::lround(x)); pellets.push_back(std::lround(y)); pellets.push_back((int)(j % 6));
        }
        const int in0 = gm.me.input;
        json me = {{"r", std::lround(rMe)}, {"body", gm.me.body}, {"stomach", gm.me.stomach},
                   {"stomachR", std::lround(mm ? rMe * std::sqrt((double)gm.me.stomach / (double)mm) : 0)},
                   {"shield", gm.me.shield > 0}, {"deaths", gm.deaths}, {"start", gm.p.start}, {"goal", gm.p.goal},
                   {"dotFeeds", dotQuarters(mm) * 25},
                   {"boost", gm.me.boost > 0 ? "on" : gm.me.boost < 0 ? "rest" : (gm.me.stomach >= kBoostMin ? "ready" : "empty")},
                   {"slowedBy", std::min(kFullSlowMax, mm ? gm.me.stomach * kFullSlow / mm : 0)},
                   {"speed", 4 - (in0 % kBoostBit) / kDirs1}};   // % slowed by a full stomach; speed in quarters
        if (gm.p.endless) { me["score"] = gm.me.body; me["endless"] = true; }
        out["me"] = me;
        out["mode"] = gm.p.endless ? "endless" : "claim";
        out["seconds"] = gm.tick() / kTickHz;
        out["scale"] = scale;
        out["world"] = {std::lround(cx), std::lround(cy), std::lround(kWorld * s), std::lround(100 * kU * s)};
        out["bots"] = bots;
        out["pellets"] = pellets;
    };
    return std::make_unique<gk::Host>(std::move(c));
}

}
