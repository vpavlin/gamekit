#include "tetris_host.h"
#include "tetris.h"
#include <algorithm>
#include <mutex>
#include <string>

using nlohmann::json;

namespace tetris {

namespace {

// The view sends the button it is holding (or pressed) by name; the host turns it into the game's
// one-integer input. Anything unknown is "no input", so a view bug cannot move a piece.
int actionCode(const std::string& a) {
    if (a == "left") return kLeft;
    if (a == "right") return kRight;
    if (a == "rotcw") return kRotCw;
    if (a == "rotccw") return kRotCcw;
    if (a == "soft") return kSoft;
    if (a == "hard") return kHard;
    if (a == "hold") return kHold;
    if (a == "giveup") return kGiveUp;
    return kNone;
}

bool oneShot(int code) { return code == kRotCw || code == kRotCcw || code == kHard || code == kHold || code == kGiveUp; }

// A piece as four cells in its own smallest box, so a view can draw it centred and needs to know nothing
// about shapes or rotations. The view used to draw a fixed 2x2 placeholder for HOLD and NEXT — Václav saw
// four grey squares — so the shapes come from the rules, where they are defined, not from QML.
json shapeCells(int type, int rot) {
    const Shape* c = cells(type, rot & 3);
    int minX = 9, minY = 9;
    for (int i = 0; i < 4; i++) { minX = std::min(minX, (int)c[i].x); minY = std::min(minY, (int)c[i].y); }
    json out = json::array();
    for (int i = 0; i < 4; i++) out.push_back({c[i].x - minX, c[i].y - minY});
    return out;
}

// THE SDK APPLIES AN INPUT AS A LEVEL, and for a held key that is right. For a one-shot it is wrong:
// Václav played 0.1.0 and reported presses that registered twice, not at all, or skipped — and this is
// the mechanism. Session::touch() stores the input, and the rules thread applies it on EVERY tick until
// the next frame() replaces it. A rotate sent in one frame therefore acts on every tick inside that
// frame's round trip (two ticks at 30 Hz is easy), and a press that is followed by a frame before any
// tick happened acts on nothing at all.
//
// The fix is here, not in the rules and not in the vendored SDK: hold a one-shot until the tick counter
// has actually moved, then let go. Seen from the rules it is exactly one tick per press; held directions
// keep the level behaviour they need, and the SDK stays as every other game expects it.
struct View {
    std::mutex m;
    int pending = kNone;      // a one-shot the rules have not consumed yet
    int64_t pendingTick = -1; // the tick count when it arrived
    int64_t seenTick = -1;    // the tick count of the last picture
    int64_t press = 0;        // how many one-shots have been sent: the rules' press number
};

}  // namespace

std::unique_ptr<gk::Host> makeHost(std::function<std::string()> dataDir,
                                   std::function<std::unique_ptr<gk::ScoreTransport>()> transport,
                                   std::function<std::unique_ptr<gk::Claimer>()> claimer) {
    gk::HostConfig c;
    c.claimer = std::move(claimer);
    c.dataDir = std::move(dataDir);
    c.scoreTransport = std::move(transport);
    c.spec = spec();
    c.envPrefix = "TETRIS";
    c.defaultParams = Params().toJson();
    // newGame({"scored": true}) is endless: no goal, no chunks, no claim — play until the well fills.
    c.scoreParams = Params::endlessDefaults().toJson();
    auto v = std::make_shared<View>();
    // {"act": "left"|"right"|"rotcw"|"rotccw"|"soft"|"hard"|"hold"|"giveup"|"none"}. {} keeps the last input.
    c.input = [v](const json& in) {
        if (!in.is_object() || in.empty()) return -1;
        if (!in.contains("act") || !in["act"].is_string()) return -1;
        const int code = actionCode(in["act"].get<std::string>());
        std::lock_guard<std::mutex> l(v->m);
        if (oneShot(code)) {
            // A NEW press: give it a press number the rules have not seen, so the ticks that follow —
            // which still see this level — cannot apply it a second time. Then hold it until the tick
            // counter moves, so a press followed by frames that carry nothing is not lost.
            if (v->pending != code || v->seenTick > v->pendingTick) {
                v->press++;
                v->pending = code;
                v->pendingTick = v->seenTick;
            }
            return makeInput(v->pending, v->press);
        }
        if (v->pending != kNone) {              // an unfinished press outranks a held direction
            const bool consumed = v->seenTick > v->pendingTick;
            const int held = makeInput(v->pending, v->press);
            if (consumed) v->pending = kNone;
            else return held;
        }
        return makeInput(code, v->press);        // none/left/right/soft: a level, as the SDK wants
    };
    // The picture: the well as 200 characters ("0" empty, "1".."7" the piece that settled there), the
    // falling piece's four cells in board coordinates, the next three, the hold, and the numbers the
    // view shows. Coordinates are the game's own; the view scales them, so nothing here is in pixels.
    c.picture = [v](const gk::Game& gg, json& out) {
        const Game& g = static_cast<const Game&>(gg);
        {
            std::lock_guard<std::mutex> l(v->m);
            v->seenTick = g.tick();             // the edge above is measured against this
        }
        std::string well;
        well.reserve((size_t)(kCols * kRows));
        for (int row = 0; row < kRows; row++)
            for (int col = 0; col < kCols; col++) well.push_back((char)('0' + g.at(row, col)));
        json piece = json::array();
        const Shape* cellsNow = cells(g.pieceType(), g.pieceRot());
        for (int i = 0; i < 4; i++) {
            const int col = g.pieceX() + cellsNow[i].x, row = g.pieceY() + cellsNow[i].y;
            if (row >= 0) piece.push_back({col, row});   // above the well is not drawn
        }
        out["well"] = well;
        out["piece"] = {{"type", g.pieceType()}, {"cells", piece}};
        out["next"] = json::array({g.nextType(0), g.nextType(1), g.nextType(2)});
        out["nextCells"] = json::array({shapeCells(g.nextType(0), 0), shapeCells(g.nextType(1), 0),
                                        shapeCells(g.nextType(2), 0)});
        out["hold"] = g.holdType();
        out["holdCells"] = g.holdType() >= 0 ? shapeCells(g.holdType(), 0) : json::array();
        out["canHold"] = g.canHold();
        out["lines"] = g.lines();
        out["goal"] = g.goalLines();
        out["chunk"] = g.chunkLines();
        out["chunks"] = g.chunks();
        out["pending"] = g.pending();
        out["level"] = g.level();
        out["score"] = g.score();
        out["cols"] = kCols;
        out["rows"] = kRows;
        out["seconds"] = g.tick() / kTickHz;
        out["tick"] = g.tick();
        out["endless"] = g.isEndless();
    };
    return std::make_unique<gk::Host>(std::move(c));
}

}
