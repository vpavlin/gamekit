#pragma once
// Basecamp Battleship's host on gk::mp: identity, the one live room (a LivePlayer), auto-roster,
// auto-answer/reveal, timeouts, resign and the minimal open-tables board. Plain C++: the module
// passes a Delivery Net factory and a health function; the view harness passes loopback nets.

#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>
#include "mp.h"
#include "bb.h"
#include "bb_game.h"

namespace bb {

// The open-tables topic: 4-part content topic, not a room id (rooms are 64 hex).
constexpr const char* kTablesTopic = "/gk-mp-battleship/1/tables/json";

// Identity + the room/fleet persisted in <dir>/bb.json (0600): the key, the display name, the
// room left open, and the local fleet (ships + master salt) for that room.
class Identity {
public:
    explicit Identity(std::string dir);
    const gk::mp::Key& key() const { return key_; }
    std::string pub() const { return key_.pub(); }
    std::string name() const { return name_; }
    std::string setName(const std::string& raw);   // plain text, cleaned, at most 32 bytes
    std::string room() const { return room_; }
    void setRoom(const std::string& room);         // clears the fleet when the room changes
    void clearRoom();
    bool fleet(const std::string& room, std::vector<Ship>& ships, std::string& masterSalt) const;
    bool saveFleet(const std::string& room, const std::vector<Ship>& ships, const std::string& masterSalt);

private:
    void load();
    bool save() const;
    std::string dir_, name_, room_;
    gk::mp::Key key_;
    std::string fleetRoom_, fleetSalt_;
    std::vector<Ship> fleetShips_;
};

// The host behind the module's methods and the view's state JSON.
class Host {
public:
    using Factory = std::function<std::unique_ptr<gk::mp::Net>()>;
    using HealthFn = std::function<nlohmann::json()>;

    Host(std::string dir, Factory netFactory, HealthFn health = nullptr, int64_t turnDeadlineMs = 120000,
         int64_t fleetDeadlineMs = 10 * 60 * 1000);
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    std::string setName(const std::string& raw);
    nlohmann::json state();
    std::string create(std::string& why);
    bool joinRoom(const std::string& code, std::string& why);
    bool place(const std::vector<Ship>& ships, std::string& why);
    bool shoot(int cell, std::string& why);
    void leave();

private:
    struct TableAd {
        std::string room, pub, name, status;
        int64_t when = 0;
    };
    void workerLoop();
    void tick();
    void drainTables();
    nlohmann::json tablesJsonLocked(int64_t now) const;

    std::string dir_;
    Identity id_;
    Factory netFactory_;
    HealthFn health_;
    std::unique_ptr<gk::mp::LivePlayer> player_;
    std::unique_ptr<gk::mp::Net> tablesNet_;

    mutable std::mutex m_;
    std::thread worker_;
    std::thread tablesHistoryThread_;
    bool stop_ = false;
    std::condition_variable cv_;

    std::string room_;
    bool hasFleet_ = false;
    std::vector<Ship> localShips_;
    std::string masterSalt_;
    int64_t turnDeadlineMs_ = 120000;
    int64_t fleetDeadlineMs_ = 10 * 60 * 1000;
    std::string lastAdStatus_;
    int64_t lastAdAt_ = 0;
    int64_t lastAdTryAt_ = 0;
    int64_t openAdSince_ = 0;
    std::string note_;

    std::vector<std::string> tablesInbox_;
    std::map<std::string, TableAd> tables_;
};

}  // namespace bb
