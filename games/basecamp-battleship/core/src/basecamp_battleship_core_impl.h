#pragma once

#include <string>
#include "logos_module_context.h"

struct BasecampBattleshipCorePrivate;

/**
 * BasecampBattleshipCoreImpl — Basecamp Battleship, turn-based two-player battleship over Logos Delivery, on
 * the gamekit multiplayer layer (gk::mp).
 *
 * Five shapes hide on a 10x10 grid (L of 5, T of 4, straight 3, corner 3, domino 2). The fleet is committed as
 * one Merkle root of 100 per-cell commitments; a shot is answered with one cell's bit, salt and Merkle proof; at
 * 17 proven hits both seats reveal their fleet and the loser is the destroyed one. Missing or invalid reveal loses.
 *
 * Module glue rules: every public method returns a JSON string, no default arguments, at most
 * 4 arguments, no trailing comments on declarations.
 */
class BasecampBattleshipCoreImpl : public LogosModuleContext
{
public:
    BasecampBattleshipCoreImpl();
    ~BasecampBattleshipCoreImpl() override;

    // The current state (same as state()).
    std::string snapshot();

    // The view's state snapshot: open/room/topic/status/pub/name/you/creator/opponent/started/
    // over/winner/phase/myTurn/fleetCommitted/myShips/shots/incoming/outgoing/enemyShips/
    // players/net; when no room is open also tables + net.
    std::string state();

    // Change this player's nickname. -> {"ok", "name"} or {"ok": false, "error"}
    std::string setName(const std::string& name);

    // Create a room with a fresh id and post open. -> state or error
    std::string create();

    // Join an existing room by its 64-hex id. -> state or error
    std::string join(const std::string& code);

    // Kept for old callers: the match starts automatically when the second player joins.
    std::string start(const std::string& opponentPub);

    // Place my fleet. shipsJson: [{"type":0..4,"row":0..9,"col":0..9,"rot":0..3}, ...five ships].
    // -> state or error
    std::string place(const std::string& shipsJson);

    // Fire at a cell (0..99) of the opponent's grid. -> state or error
    std::string shoot(const std::string& cell);

    // Resign (in a running match) and forget the room. -> state
    std::string leave();

    // Restart Logos Delivery's node. -> {"ok": true}
    std::string deliveryReconnect();

private:
    BasecampBattleshipCorePrivate* d;
};
