#include "rockcracker_host.h"
#include "rockcracker.h"
#include <string>

using nlohmann::json;

namespace rockcracker {

std::unique_ptr<gk::Host> makeHost(std::function<std::string()> dataDir,
                                   std::function<std::unique_ptr<gk::ScoreTransport>()> transport,
                                   std::function<std::unique_ptr<gk::Claimer>()> claimer) {
    gk::HostConfig c;
    c.claimer = std::move(claimer);
    c.dataDir = std::move(dataDir);
    c.scoreTransport = std::move(transport);
    c.spec = spec();
    c.envPrefix = "ROCKCRACKER";
    c.defaultParams = Params().toJson();
    // newGame({"scored": true}) is endless: no goal, no chunks, no claim — play until the last ship
    // is gone, and the points go on the board.
    c.scoreParams = Params::endlessDefaults().toJson();
    // The view sends the held keys: {"rot": -1|0|1, "thrust": bool, "fire": bool, "giveUp"?: bool}.
    // Anything unknown or empty keeps the last input, so a view bug cannot move the ship.
    c.input = [](const json& in) {
        if (!in.is_object() || in.empty()) return -1;
        if (in.contains("giveUp") && in["giveUp"].is_boolean() && in["giveUp"].get<bool>()) return kGiveUp;
        int keys = 0;
        if (in.contains("rot") && in["rot"].is_number_integer()) {
            const int r = in["rot"].get<int>();
            if (r < 0) keys |= kRotL;
            else if (r > 0) keys |= kRotR;
        }
        if (in.contains("thrust") && in["thrust"].is_boolean() && in["thrust"].get<bool>()) keys |= kThrust;
        if (in.contains("fire") && in["fire"].is_boolean() && in["fire"].get<bool>()) keys |= kFire;
        return keys;
    };
    // The picture: everything the view draws, in the game's own coordinates (the view scales them),
    // and the numbers the side panel shows. A rock carries its outline (ten points from its seed),
    // so the view needs no shape knowledge.
    c.picture = [](const gk::Game& gg, json& out) {
        const Game& g = static_cast<const Game&>(gg);
        out["w"] = kWorldW;
        out["h"] = kWorldH;
        json ship = {{"x", g.shipX()}, {"y", g.shipY()}, {"a", g.shipAngle()},
                     {"alive", g.shipAlive()}, {"invuln", g.shipInvuln()}};
        out["ship"] = ship;
        json bullets = json::array();
        // Bullets carry their velocity so the view can draw them as streaks along the travel
        // direction: a bare dot is invisible against the star field, and the player must see
        // every shot leave the nose.
        for (const Bullet& b : g.bullets())
            bullets.push_back({{"x", toUnit(b.x)}, {"y", toUnit(b.y)}, {"v", json::array({b.vx, b.vy})}});
        out["bullets"] = bullets;
        json rocks = json::array();
        for (const Rock& r : g.rocks()) {
            int verts[20];
            rockOutline(r.seed, kRockR[r.size], verts);
            json v = json::array();
            for (int k = 0; k < 10; k++) v.push_back({verts[2 * k], verts[2 * k + 1]});
            rocks.push_back({{"x", toUnit(r.x)}, {"y", toUnit(r.y)}, {"r", kRockR[r.size]}, {"v", v}});
        }
        out["rocks"] = rocks;
        out["points"] = g.points();
        out["wave"] = g.wave();
        out["waves"] = g.waves();
        out["goal"] = g.goalWaves();
        out["chunk"] = g.chunkWaves();
        out["chunks"] = g.chunks();
        out["chunksNeeded"] = g.chunksNeeded();
        out["pending"] = g.pending();
        out["lives"] = g.lives();
        out["shots"] = g.shotsFired();
        out["seconds"] = g.tick() / kTickHz;
        out["tick"] = g.tick();
        out["endless"] = g.isEndless();
    };
    return std::make_unique<gk::Host>(std::move(c));
}

}