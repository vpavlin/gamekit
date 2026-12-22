#pragma once
// Everything around a real-time match, so a game is only its rules and its picture: a thread, hosting,
// practising alone, joining by click or code, leaving, and a view that comes and goes. A core module passes
// three calls through to it: lobby(), command() and frame() (docs/realtime.md; games/ohmageddon/core).
//
// A game brings two classes. HostGame runs the match and speaks to every player; PlayerGame shows one player
// their game. The host's own player is a PlayerGame too, connected without a network: to the game there is no
// difference. Both are only ever called from one thread at a time.
#include "online.h"
#include "pointer.h"
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace gk::rt {

struct HostGame {
    virtual ~HostGame() = default;
    virtual void message(int peer, const uint8_t* p, size_t n, bool reliable, int64_t now) = 0;     // peer 0: this machine's own player. Anything may be in it
    virtual void gone(int peer) = 0;
    virtual void poll(int64_t now) = 0;             // hundreds of times a second: feel.h's Beat makes steps of it
    virtual int players() const = 0;                // people, for the list of matches
    virtual std::string info() const { return ""; }          // a line for that list, up to 40 letters
    virtual void ping(int peer, int ms) { (void)peer; (void)ms; }
    virtual nlohmann::json log() const { return nlohmann::json::object(); }       // more for the <GAME>_LOG lines
};

struct PlayerGame {
    virtual ~PlayerGame() = default;
    virtual void hello() = 0;                       // connected: say who you are (a player who says nothing is let go)
    virtual void message(const uint8_t* p, size_t n, bool reliable, int64_t now) = 0;
    virtual void poll(int64_t now) = 0;
    virtual bool in() const = 0;                    // the host has let us in
    virtual std::string refused() const { return ""; }       // or why not
    virtual void hands(const nlohmann::json& q) = 0;         // what the view sent with this frame
    virtual void letGo() = 0;                       // the view is hidden: hands off the keys
    virtual nlohmann::json frame(int64_t now, const nlohmann::json& q) = 0;      // the picture
    virtual void chat(const std::string& text) { (void)text; }
    virtual void pilot(int64_t now) { (void)now; }           // <GAME>_PILOT=1, about every 16 ms instead of hands(): plays by itself, for tests
    virtual nlohmann::json log() const { return nlohmann::json::object(); }
};

struct RoomOptions {
    using HostSend = std::function<void(int peer, const Bytes&, bool reliable)>;
    using PlayerSend = std::function<void(const Bytes&, bool reliable)>;
    std::string game;                               // the id: 3 to 24 of a-z 0-9 _
    std::string envPrefix;                          // "MYGAME": MYGAME_RELAYS, _NO_DISCOVERY, _LOG, _PILOT… (docs/realtime.md)
    std::string dir;                                // where settings are kept
    Discovery::Call libp2p;                         // libp2pNode(false); null: no discovery
    int max = 8;                                    // players in a match
    std::string word = "match";                     // what one is called: "Ada's race"
    // options: the "host" or "practice" command as the view sent it. Check what's in it (Room::num).
    std::function<std::unique_ptr<HostGame>(const nlohmann::json& options, bool practice, HostSend)> host;
    std::function<std::unique_ptr<PlayerGame>(const std::string& name, PlayerSend)> play;
};

class Room {
public:
    explicit Room(RoomOptions o);
    ~Room();
    // Everything a menu shows: Online::lobby() and {"state": "menu"|"joining"|"playing", "error", "match"?: {title, private,
    // players, code, homeCode, listed}}. A view asks at least every ten seconds, also when hidden: twenty
    // seconds without a word, and its match is over (a closed tab says nothing).
    std::string lobby();
    // {"do": "host", "title"?, "private"?, …} | {"do": "practice", …} | {"do": "join", "id"} | {"do": "code", "code"} |
    // {"do": "leave"} | {"do": "chat", "text"} | Online::command()'s. -> {"ok"} or {"ok": false, "error"}
    std::string command(const std::string& json);
    // Once per drawn frame: the game's own keys and "grab": hold the mouse? "fps", "scale": for the log
    // -> {"state", "error"?, "mouse": [dx, dy] or null} and, playing, PlayerGame::frame() with "net": {path, rtt, loss}
    std::string frame(const std::string& json);
    static int num(const nlohmann::json& j, const char* key, int otherwise, int lo, int hi);
private:
    void run(); void tick(int64_t now); void start(const nlohmann::json& c, bool practice); void stop(const std::string& why); std::string me() const;
    void line(const std::string& file, const nlohmann::json& j) const;
    RoomOptions o_; std::unique_ptr<Online> net_; std::unique_ptr<HostGame> host_; std::unique_ptr<PlayerGame> me_;
    std::string state_ = "menu", error_; RoomAd ad_; bool practice_ = false;
    bool pilot_ = false; std::string log_, tape_; double tapeAt_ = 0; int64_t logAt_ = 0, pilotAt_ = 0, framed_ = 0, asked_ = 0; nlohmann::json lastQ_; int fps_ = 0, scale_ = 0, frames_ = 0;
    Pointer mouse_; std::mutex pm_;                 // the pointer has its own lock: X11 may be slow
    std::mutex m_; std::atomic<bool> stop_{false}; std::thread t_;
};

}
