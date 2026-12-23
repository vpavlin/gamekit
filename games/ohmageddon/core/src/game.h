#pragma once
// Ohmageddon as a gk::rt::Room: what the host and the players run (play.h), and what the view may ask.
//   host, practice: "bots" 0-8, "goal" 1-100, "minutes" 1-60
//   frame: {"b": buttons, "w": weapon, "y": yaw, "p": pitch, "rv": roster seen} -> ClientSide::frame()
#include "play.h"
#include "room.h"

namespace arena {
gk::rt::RoomOptions room(const std::string& dir, gk::rt::Discovery::Call libp2p);
}
