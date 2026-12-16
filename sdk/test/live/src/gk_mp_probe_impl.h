#pragma once

#include <string>
#include "logos_module_context.h"

struct GkMpProbePrivate;

/**
 * GkMpProbeImpl - test only (gamekit docs/multiplayer.md, step 3): one seat in one gk::mp room of a
 * reference game (nim or highbid, sdk/test/mp_games.h) over this Basecamp's Logos Delivery, with a bot
 * that plays whenever this seat is due, and the latency of every message from the other seats.
 *
 * Module glue rules: every public method returns a JSON string, no default arguments, at most
 * 4 arguments, no trailing comments on declarations.
 */
class GkMpProbeImpl : public LogosModuleContext
{
public:
    GkMpProbeImpl();
    ~GkMpProbeImpl() override;

    // This install's key and data directory. -> {"pub", "dir"}
    std::string info();

    // A new room of game ("nim" | "highbid"), this seat its creator. paramsJson: the game's params;
    // deadlineMs: every slot's deadline. -> {"room"}
    std::string create(const std::string& game, const std::string& paramsJson, const std::string& deadlineMs);

    // Join (or, after a restart, resume) a room: its log, then the Store. -> {"ok"}
    std::string join(const std::string& game, const std::string& room);

    // The creator seats these keys (a JSON array, the creator first). -> {"ok", "why"}
    std::string roster(const std::string& pubsJson);

    // "1": the bot acts whenever this seat is due; "0": it doesn't. -> {"ok"}
    std::string autoplay(const std::string& on);

    // -> {"phase", "round", "seat", "due", "state", "winners", "messages", "missing", "counters", "view", "moves": [...], "delivery": the node's health}
    std::string state();

    // Debug: every subscribe, send (with Delivery's outcome), and arrival (live or from a Store page) under the player, with unix ms times, and the room's problems(). -> {"room", "upAt", "events", "problems"}
    std::string trace();

    // Debug: count unsigned "ping" messages, everyMs apart, on the room topic (the layer drops them; the other side's trace shows when they arrive). -> {"ok"}
    std::string ping(const std::string& count, const std::string& everyMs);

private:
    GkMpProbePrivate* d;
};
