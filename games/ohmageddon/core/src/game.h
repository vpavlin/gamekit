#pragma once
// Ohmageddon in Basecamp: the network, the match and this player's view of it, on one thread of their own.
#include "online.h"
#include "play.h"
#include "pointer.h"
#include <atomic>
#include <mutex>
#include <thread>

namespace arena {
class Game {
public:
    Game(std::string dir, gk::rt::Discovery::Call libp2p);
    ~Game();
    // Everything the menu shows: Online::lobby() and where we are: {"state": "menu"|"joining"|"playing", "error", "match": {...}}.
    std::string lobby();
    // {"do": "host", "title"?, "private"?, "bots"?, "goal"?, "minutes"?} | {"do": "practice", "bots"?} | {"do": "join", "id"} |
    // {"do": "code", "code"} | {"do": "leave"} | {"do": "chat", "text"} | Online::command()'s. -> {"ok"} or {"ok": false, "error"}
    std::string command(const std::string& json);
    // Once per drawn frame: {"b": buttons, "w": weapon, "y": yaw, "p": pitch, "rv": roster seen, "grab": hold the mouse?}
    // -> {"state", "error"?} and, playing, ClientSide::frame() with "net" and "mouse": [dx, dy] or null.
    std::string frame(const std::string& json);
private:
    void run(); void tick(int64_t now); void startHost(const nlohmann::json& c, bool practice); void stopAll(const std::string& why); std::string info() const;
    std::string dir_; gk::rt::Discovery::Call p2p_; std::unique_ptr<gk::rt::Online> net_;
    std::unique_ptr<HostSide> host_; std::unique_ptr<ClientSide> me_; std::string state_ = "menu", error_; gk::rt::RoomAd ad_; bool practice_ = false;
    Input in_; bool pilot_ = false; std::string log_; int64_t logAt_ = 0, pilotAt_ = 0; std::string tape_; double tapeAt_ = 0; int tapeRv_ = -1; int fps_ = 0, scale_ = 0, frames_ = 0; int64_t framed_ = 0, asked_ = 0; Pointer ptr_; std::mutex pm_;
    std::mutex m_; std::atomic<bool> stop_{false}; std::thread t_;
};
}
