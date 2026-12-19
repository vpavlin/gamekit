#include "bb_host.h"
#include <sodium.h>
#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <unistd.h>

using nlohmann::json;

namespace bb {

namespace {

int64_t wallMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count();
}

std::string hexOf(const unsigned char* p, size_t n) {
    static const char* digits = "0123456789abcdef";
    std::string o;
    o.reserve(n * 2);
    for (size_t i = 0; i < n; i++) { o += digits[p[i] >> 4]; o += digits[p[i] & 15]; }
    return o;
}

bool isHex(const std::string& s, size_t n) {
    if (s.size() != n) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

bool unhex(const std::string& s, std::vector<unsigned char>& out) {
    if (s.size() % 2) return false;
    out.resize(s.size() / 2);
    for (size_t i = 0; i < out.size(); i++) {
        int hi = -1, lo = -1;
        const char a = s[2 * i], b = s[2 * i + 1];
        if (a >= '0' && a <= '9') hi = a - '0';
        else if (a >= 'a' && a <= 'f') hi = a - 'a' + 10;
        if (b >= '0' && b <= '9') lo = b - '0';
        else if (b >= 'a' && b <= 'f') lo = b - 'a' + 10;
        if (hi < 0 || lo < 0) return false;
        out[i] = (unsigned char)((hi << 4) | lo);
    }
    return true;
}

// A peer's name is plain text: no control characters, single spaces, at most 32 UTF-8 bytes.
std::string cleanName(const std::string& raw) {
    std::string o;
    bool space = false;
    for (unsigned char c : raw) {
        if (c < 0x20 || c == 0x7f) continue;
        if (c == ' ' || c == '\t') {
            if (!o.empty() && !space) { o += ' '; space = true; }
            continue;
        }
        o += (char)c;
        space = false;
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    if (o.size() > 32) {
        size_t n = 32;
        while (n > 0 && (o[n] & 0xC0) == 0x80) n--;
        o.resize(n);
    }
    while (!o.empty() && o.back() == ' ') o.pop_back();
    return o;
}

bool verifySigned(const json& j) {
    if (!j.is_object() || !j.contains("pub") || !j["pub"].is_string() || !j.contains("sig") || !j["sig"].is_string())
        return false;
    const std::string pub = j["pub"].get<std::string>(), sig = j["sig"].get<std::string>();
    if (!isHex(pub, 64) || !isHex(sig, 128)) return false;
    const std::string canon = gk::mp::canonical(j);
    if (canon.empty()) return false;
    std::vector<unsigned char> pkb, sigb;
    if (!unhex(pub, pkb) || !unhex(sig, sigb)) return false;
    return crypto_sign_verify_detached(sigb.data(), (const unsigned char*)canon.data(), canon.size(), pkb.data()) == 0;
}

bool parseTableAd(const json& j, std::string& room, std::string& pub, std::string& name, std::string& status, int64_t& when) {
    if (!j.is_object()) return false;
    if (j.value("t", std::string()) != "gk-mp-table" || j.value("v", 0) != 1 ||
        j.value("game", std::string()) != "battleship")
        return false;
    if (!j.contains("open") || !j["open"].is_object()) return false;
    const json& open = j["open"];
    if (gk::mp::checkEnvelope(open) != "") return false;
    if (open.value("kind", std::string()) != "open" || open.value("game", std::string()) != "battleship") return false;
    if (!j.contains("status") || !j["status"].is_string()) return false;
    status = j["status"].get<std::string>();
    if (status != "open" && status != "full" && status != "playing" && status != "over") return false;
    if (!j.contains("when") || !j["when"].is_number_integer()) return false;
    when = j["when"].get<int64_t>();
    if (!verifySigned(j)) return false;
    if (!j.contains("pub") || !j["pub"].is_string()) return false;
    pub = j["pub"].get<std::string>();
    if (!open.contains("pub") || !open["pub"].is_string() || open["pub"].get<std::string>() != pub) return false;
    room = gk::mp::msgId(open);
    if (!isHex(room, 64)) return false;
    if (!open.contains("body") || !open["body"].is_object()) return false;
    const json& body = open["body"];
    if (!body.contains("name") || !body["name"].is_string()) return false;
    name = cleanName(body["name"].get<std::string>());
    if (name.empty()) name = "player";
    return true;
}


}  // namespace

// ---- Identity ----

Identity::Identity(std::string dir) : dir_(std::move(dir)) {
    if (sodium_init() < 0) return;
    load();
}

void Identity::load() {
    if (!dir_.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(dir_, ec);
    }
    bool changed = false;
    const std::string path = dir_.empty() ? std::string() : dir_ + "/bb.json";
    json j = json::object();
    if (!path.empty()) {
        std::ifstream in(path);
        if (in) {
            j = json::parse(in, nullptr, false);
            if (j.is_discarded() || !j.is_object()) j = json::object();
        }
    }
    key_ = gk::mp::Key{};
    bool haveKey = false;
    if (j.is_object() && j.contains("sk") && j["sk"].is_string() && isHex(j["sk"].get<std::string>(), 128)) {
        std::vector<unsigned char> raw;
        if (unhex(j["sk"].get<std::string>(), raw) && raw.size() == 64) {
            std::copy(raw.begin(), raw.end(), key_.sk.begin());
            crypto_sign_ed25519_sk_to_pk(key_.pk.data(), key_.sk.data());
            haveKey = true;
        }
    }
    if (!haveKey) { key_ = gk::mp::Key::make(); changed = true; }
    if (j.is_object() && j.contains("name") && j["name"].is_string())
        name_ = cleanName(j["name"].get<std::string>());
    if (name_.empty()) { name_ = "player"; changed = true; }
    if (j.is_object() && j.contains("room") && j["room"].is_string() && isHex(j["room"].get<std::string>(), 64)) {
        room_ = j["room"].get<std::string>();
        if (j.contains("fleet") && j["fleet"].is_object()) {
            const json& f = j["fleet"];
            if (f.contains("room") && f["room"].is_string() && f["room"].get<std::string>() == room_ &&
                f.contains("salt") && f["salt"].is_string() && isHex(f["salt"].get<std::string>(), 64) &&
                f.contains("ships")) {
                std::vector<Ship> ships;
                std::string fw;
                if (Game::shipsFromJson(f["ships"], ships) && validFleet(ships, fw)) {
                    fleetRoom_ = room_;
                    fleetSalt_ = f["salt"].get<std::string>();
                    fleetShips_ = ships;
                }
            }
        }
    }
    if (changed) save();
}

bool Identity::save() const {
    if (dir_.empty()) return true;
    json j;
    j["sk"] = hexOf(key_.sk.data(), 64);
    j["name"] = name_;
    j["room"] = room_;
    if (!fleetRoom_.empty() && fleetRoom_ == room_) {
        j["fleet"] = {{"room", fleetRoom_}, {"salt", fleetSalt_}, {"ships", Game::shipsToJson(fleetShips_)}};
    }
    const std::string path = dir_ + "/bb.json";
    const std::string tmp = path + ".tmp";
    const std::string data = j.dump() + "\n";
    const int fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
    if (fd < 0) return false;
    if (::fchmod(fd, 0600) != 0) { ::close(fd); ::unlink(tmp.c_str()); return false; }
    size_t off = 0;
    while (off < data.size()) {
        const ssize_t w = ::write(fd, data.data() + off, data.size() - off);
        if (w < 0) {
            if (errno == EINTR) continue;
            ::close(fd);
            ::unlink(tmp.c_str());
            return false;
        }
        off += (size_t)w;
    }
    if (::fsync(fd) != 0) { ::close(fd); ::unlink(tmp.c_str()); return false; }
    if (::close(fd) != 0) { ::unlink(tmp.c_str()); return false; }
    if (::rename(tmp.c_str(), path.c_str()) != 0) { ::unlink(tmp.c_str()); return false; }
    const int dfd = ::open(dir_.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (dfd >= 0) { ::fsync(dfd); ::close(dfd); }
    return true;
}

std::string Identity::setName(const std::string& raw) {
    const std::string cleaned = cleanName(raw);
    if (!cleaned.empty()) name_ = cleaned;
    save();
    return name_;
}

void Identity::setRoom(const std::string& room) {
    if (room_ != room) {
        fleetRoom_.clear();
        fleetSalt_.clear();
        fleetShips_.clear();
    }
    room_ = room;
    save();
}

void Identity::clearRoom() {
    room_.clear();
    fleetRoom_.clear();
    fleetSalt_.clear();
    fleetShips_.clear();
    save();
}

bool Identity::fleet(const std::string& room, std::vector<Ship>& ships, std::string& masterSalt) const {
    if (fleetRoom_ != room || room.empty() || fleetShips_.empty()) return false;
    ships = fleetShips_;
    masterSalt = fleetSalt_;
    return true;
}

bool Identity::saveFleet(const std::string& room, const std::vector<Ship>& ships, const std::string& masterSalt) {
    fleetRoom_ = room;
    fleetShips_ = ships;
    fleetSalt_ = masterSalt;
    if (room_ != room) room_ = room;
    return save();
}

// ---- Host ----

Host::Host(std::string dir, Factory netFactory, HealthFn health, int64_t turnDeadlineMs, int64_t fleetDeadlineMs)
    : dir_(std::move(dir)), id_(dir_), netFactory_(std::move(netFactory)), health_(std::move(health)),
      turnDeadlineMs_(turnDeadlineMs > 0 ? turnDeadlineMs : 120000),
      fleetDeadlineMs_(fleetDeadlineMs > 0 ? fleetDeadlineMs : 10 * 60 * 1000) {
    if (sodium_init() < 0) return;
    const std::string r = id_.room();
    room_ = r;
    if (!r.empty()) {
        std::vector<Ship> ships;
        std::string salt;
        if (id_.fleet(r, ships, salt)) {
            localShips_ = ships;
            masterSalt_ = salt;
            hasFleet_ = true;
        }
        openAdSince_ = wallMs();
    }
    player_ = std::make_unique<gk::mp::LivePlayer>(bbSpec(), id_.key(), netFactory_(), dir_);
    if (!r.empty()) {
        const std::string myName = id_.name(), myPub = id_.pub();
        player_->with([&](gk::mp::Player& p) {
            p.join(r);
            const json& o = p.room().open();
            const std::string creatorPub = o.is_object() && o.contains("pub") ? o.value("pub", std::string()) : "";
            // A joiner re-asks on resume; only once the open names someone else (never ask as creator).
            if (o.is_object() && creatorPub != myPub) {
                std::string why;
                p.requestSeat(myName, why);
            }
        });
    }
    tablesNet_ = netFactory_();
    tablesNet_->subscribe(kTablesTopic, [this](const std::string& bytes) {
        std::lock_guard<std::mutex> l(m_);
        tablesInbox_.push_back(bytes);
    });
    // The Store's tables history runs on its own thread (a slow or not-yet-ready Delivery must not
    // hold up answers/reveals in tick), and retries until Delivery answers.
    tablesHistoryThread_ = std::thread([this] {
        while (true) {
            {
                std::lock_guard<std::mutex> l(m_);
                if (stop_) return;
            }
            const bool ok = tablesNet_->history(kTablesTopic, wallMs() - 10 * 60 * 1000, [this](const std::string& bytes) {
                std::lock_guard<std::mutex> l(m_);
                tablesInbox_.push_back(bytes);
            });
            if (ok) return;
            std::unique_lock<std::mutex> l(m_);
            if (cv_.wait_for(l, std::chrono::seconds(5), [this] { return stop_; })) return;
        }
    });
    worker_ = std::thread([this] { workerLoop(); });
}

Host::~Host() {
    {
        std::lock_guard<std::mutex> l(m_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) worker_.join();
    if (tablesHistoryThread_.joinable()) tablesHistoryThread_.join();
    player_.reset();
    tablesNet_.reset();
}

void Host::drainTables() {
    std::vector<std::string> inbox;
    {
        std::lock_guard<std::mutex> l(m_);
        inbox.swap(tablesInbox_);
    }
    const int64_t now = wallMs();
    std::lock_guard<std::mutex> l(m_);
    for (const std::string& b : inbox) {
        const json j = json::parse(b, nullptr, false);
        if (j.is_discarded() || !j.is_object()) continue;
        if (j.value("t", std::string()) != "gk-mp-table") continue;
        std::string room, pub, name, status;
        int64_t when = 0;
        if (!parseTableAd(j, room, pub, name, status, when)) continue;
        if (when > now + 120000 || when < now - 10 * 60 * 1000) continue;
        auto it = tables_.find(room);
        if (it == tables_.end() || it->second.when <= when)
            tables_[room] = TableAd{room, pub, name, status, when};
    }
    for (auto it = tables_.begin(); it != tables_.end();) {
        if (now - it->second.when > 10 * 60 * 1000) it = tables_.erase(it);
        else ++it;
    }
}

void Host::workerLoop() {
    while (true) {
        {
            std::lock_guard<std::mutex> l(m_);
            if (stop_) break;
        }
        tick();
        std::unique_lock<std::mutex> l(m_);
        if (stop_) break;
        cv_.wait_for(l, std::chrono::milliseconds(120), [this] { return stop_; });
    }
}

void Host::tick() {
    drainTables();
    std::string room, pub;
    bool hasF;
    std::vector<Ship> ships;
    std::string master;
    {
        std::lock_guard<std::mutex> l(m_);
        room = room_;
        pub = id_.pub();
        hasF = hasFleet_;
        ships = localShips_;
        master = masterSalt_;
    }
    if (room.empty()) return;

    struct OutAd {
        std::string status;
        json open;
    };
    std::vector<OutAd> outs;
    bool lostRace = false;

    player_->with([&](gk::mp::Player& p) {
        gk::mp::Room& r = p.room();
        if (r.id() != room) return;
        const std::string phase = r.phase();
        const json& open = r.open();
        const bool hasOpen = open.is_object() && open.contains("pub");
        const std::string creatorPub = hasOpen ? open.value("pub", std::string()) : "";
        const int seat = p.seat();
        const int64_t tnow = wallMs();

        // Creator: seat the oldest join ask (the layer repeats it once a minute until seated;
        // with no roster yet both sides also ask the Store every 20 s, at no message cost).
        if (phase == "waiting for the roster" && creatorPub == pub) {
            const auto js = r.joins();
            if (!js.empty()) {
                std::string why;
                p.roster({pub, js[0].pub}, why);
            }
        }

        if (phase == "playing") {
            const gk::mp::TurnGame* g = r.game();
            const auto dues = r.due();
            for (const gk::mp::Due& d : dues) {
                if (d.seat == seat && seat >= 0) {
                    if (d.slot == "answer" && hasF && g) {
                        const json v = g->view(seat);
                        if (v.contains("pending") && v["pending"].is_object()) {
                            const int cell = v["pending"].value("cell", -1);
                            if (cell >= 0 && cell < kCells) {
                                const Bits bits = bitsOf(ships);
                                const json body = {{"bit", (int)bits[cell]},
                                                   {"salt", saltAt(master, cell)},
                                                   {"proof", merkleProof(room, seat, bits, master, cell)}};
                                std::string why;
                                p.act("answer", body, why);
                            }
                        }
                    } else if (d.slot == "reveal" && hasF) {
                        const json body = {{"ships", Game::shipsToJson(ships)}, {"salt", master}};
                        std::string why;
                        p.act("reveal", body, why);
                    }
                } else if (seat >= 0 && d.seat != seat) {
                    // Two-player: the other seat's silence is an exit; a valid skip wins the game.
                    if (tnow >= r.dueSince(d.seat) + r.deadline(d.slot)) {
                        std::string why;
                        p.skip(d.seat, why);
                    }
                }
            }
        }

        const int64_t t = wallMs();
        if (creatorPub == pub && hasOpen) {
            std::string desired;
            if (phase == "waiting for the roster") desired = "open";
            else if (phase == "playing") desired = "playing";
            else if (phase == "over" || phase == "void") desired = "over";
            if (!desired.empty()) {
                std::string last;
                int64_t lastAt = 0, lastTry = 0, openSince = 0;
                {
                    std::lock_guard<std::mutex> l(m_);
                    last = lastAdStatus_;
                    lastAt = lastAdAt_;
                    lastTry = lastAdTryAt_;
                    openSince = openAdSince_;
                }
                const bool refresh = desired == "open" && last == "open" && t - lastAt >= 60000 &&
                                     openSince > 0 && t - openSince < 10 * 60 * 1000;
                const bool due = desired != last || refresh;
                if (due && t - lastTry >= 2000) {
                    OutAd o;
                    o.status = desired;
                    o.open = open;
                    outs.push_back(o);
                }
            }
        } else if ((phase == "playing" || phase == "over" || phase == "void") && seat < 0) {
            lostRace = true;
        }
    });

    for (const OutAd& o : outs) {
        const int64_t t = wallMs();
        json ad = {{"t", "gk-mp-table"}, {"v", 1}, {"game", "battleship"}, {"open", o.open},
                   {"status", o.status}, {"when", t}};
        gk::mp::sign(ad, id_.key());
        std::string why;
        const bool sent = tablesNet_->send(kTablesTopic, ad.dump(), why);
        std::lock_guard<std::mutex> l(m_);
        lastAdTryAt_ = t;
        if (sent) {
            lastAdStatus_ = o.status;
            lastAdAt_ = t;
        }
    }

    if (lostRace) {
        std::lock_guard<std::mutex> l(m_);
        if (room_ == room) {
            note_ = "That table was filled by someone else.";
            room_.clear();
            hasFleet_ = false;
            localShips_.clear();
            masterSalt_.clear();
            lastAdStatus_.clear();
            lastAdAt_ = 0;
            lastAdTryAt_ = 0;
            openAdSince_ = 0;
            id_.clearRoom();
        }
    }
}

json Host::tablesJsonLocked(int64_t now) const {
    json arr = json::array();
    const std::string pub = id_.pub();
    for (const auto& [room, e] : tables_) {
        if (e.pub == pub) continue;
        if (e.status != "open") continue;
        if (now - e.when > 180000 || e.when > now + 60000) continue;
        arr.push_back({{"room", e.room}, {"name", e.name}, {"when", e.when}, {"pub", e.pub}});
    }
    return arr;
}

std::string Host::setName(const std::string& raw) {
    std::lock_guard<std::mutex> l(m_);
    return id_.setName(raw);
}

std::string Host::create(std::string& why) {
    {
        std::lock_guard<std::mutex> l(m_);
        if (!room_.empty()) { why = "leave the current room first"; return ""; }
    }
    std::string name;
    {
        std::lock_guard<std::mutex> l(m_);
        name = id_.name();
    }
    std::string room;
    player_->with([&](gk::mp::Player& p) {
        gk::mp::OpenRules rules;
        rules.rules = kRulesVersion;
        rules.minSeats = 2;
        rules.maxSeats = 2;
        rules.deadlines = {{"fleet", fleetDeadlineMs_}, {"*", turnDeadlineMs_}};
        rules.unresponsive = gk::mp::kDefaultUnresponsive;
        rules.name = name;
        room = p.create(rules);
    });
    if (room.empty()) { why = "could not create a room"; return ""; }
    {
        std::lock_guard<std::mutex> l(m_);
        room_ = room;
        hasFleet_ = false;
        localShips_.clear();
        masterSalt_.clear();
        lastAdStatus_.clear();
        lastAdAt_ = 0;
        lastAdTryAt_ = 0;
        openAdSince_ = wallMs();
        id_.setRoom(room);
    }
    return room;
}

bool Host::joinRoom(const std::string& code, std::string& why) {
    std::string c;
    for (char ch : code)
        if (!std::isspace((unsigned char)ch)) c += (char)std::tolower((unsigned char)ch);
    if (!isHex(c, 64)) { why = "the room id is 64 hex characters"; return false; }
    {
        std::lock_guard<std::mutex> l(m_);
        if (!room_.empty()) { why = "leave the current room first"; return false; }
    }
    std::string name;
    {
        std::lock_guard<std::mutex> l(m_);
        name = id_.name();
    }
    player_->with([&](gk::mp::Player& p) {
        p.join(c);
        // One signed join ask; the layer repeats it at most once a minute and asks the Store every
        // 20 s until a roster comes. A refused send is kept by the player and retried.
        std::string why;
        p.requestSeat(name, why);
    });
    {
        std::lock_guard<std::mutex> l(m_);
        room_ = c;
        hasFleet_ = false;
        localShips_.clear();
        masterSalt_.clear();
        lastAdStatus_.clear();
        lastAdAt_ = 0;
        lastAdTryAt_ = 0;
        openAdSince_ = 0;
        id_.setRoom(c);
    }
    return true;
}

bool Host::place(const std::vector<Ship>& ships, std::string& why) {
    std::string fw;
    if (!validFleet(ships, fw)) { why = fw; return false; }
    std::string room;
    {
        std::lock_guard<std::mutex> l(m_);
        room = room_;
    }
    if (room.empty()) { why = "no room"; return false; }
    bool ok = false;
    std::string localWhy, ms;
    player_->with([&](gk::mp::Player& p) {
        gk::mp::Room& r = p.room();
        if (r.id() != room) { localWhy = "no room"; return; }
        const int seat = p.seat();
        if (seat < 0) { localWhy = "the match has not started"; return; }
        bool dueFleet = false;
        for (const auto& d : r.due())
            if (d.seat == seat && d.slot == "fleet") dueFleet = true;
        if (!dueFleet) { localWhy = "the fleet is not due"; return; }
        const Bits bits = bitsOf(ships);
        ms = gk::mp::newSalt();
        const std::string root = fleetRoot(room, seat, bits, ms);
        // The salt must survive a crash before the root goes out: save first, refuse to send if
        // the save failed (an unsaved salt would make the fleet unrevealable).
        {
            std::lock_guard<std::mutex> l(m_);
            localShips_ = ships;
            masterSalt_ = ms;
            hasFleet_ = true;
            if (!id_.saveFleet(room, ships, ms)) {
                localShips_.clear();
                masterSalt_.clear();
                hasFleet_ = false;
                localWhy = "could not save the fleet";
                return;
            }
        }
        std::string w;
        p.act("fleet", {{"root", root}}, w);
        bool still = false;
        for (const auto& d : r.due())
            if (d.seat == seat && d.slot == "fleet") still = true;
        if (still) { localWhy = w.empty() ? "could not deploy the fleet" : w; return; }
        ok = true;
    });
    if (!ok) { why = localWhy.empty() ? "could not deploy the fleet" : localWhy; return false; }
    return true;
}

bool Host::shoot(int cell, std::string& why) {
    if (cell < 0 || cell >= kCells) { why = "illegal cell"; return false; }
    std::string room;
    {
        std::lock_guard<std::mutex> l(m_);
        room = room_;
    }
    if (room.empty()) { why = "no room"; return false; }
    bool ok = false;
    std::string localWhy;
    player_->with([&](gk::mp::Player& p) {
        gk::mp::Room& r = p.room();
        if (r.id() != room) { localWhy = "no room"; return; }
        const int seat = p.seat();
        if (seat < 0) { localWhy = "the match has not started"; return; }
        bool dueShot = false;
        for (const auto& d : r.due())
            if (d.seat == seat && d.slot == "shot") dueShot = true;
        if (!dueShot) { localWhy = "it is not your turn to shoot"; return; }
        std::string w;
        p.act("shot", {{"cell", cell}}, w);
        bool still = false;
        for (const auto& d : r.due())
            if (d.seat == seat && d.slot == "shot") still = true;
        if (still) { localWhy = w.empty() ? "could not fire" : w; return; }
        ok = true;
    });
    if (!ok) { why = localWhy.empty() ? "could not fire" : localWhy; return false; }
    return true;
}

void Host::leave() {
    std::string room, pub;
    {
        std::lock_guard<std::mutex> l(m_);
        room = room_;
        pub = id_.pub();
    }
    if (!room.empty()) {
        bool creator = false;
        json open;
        player_->with([&](gk::mp::Player& p) {
            gk::mp::Room& r = p.room();
            if (r.id() != room) return;
            const json& o = r.open();
            if (o.is_object()) {
                open = o;
                creator = o.value("pub", std::string()) == pub;
            }
            if (r.phase() == "playing") {
                std::string why;
                p.leave(why);
            }
        });
        if (creator && open.is_object()) {
            json ad = {{"t", "gk-mp-table"}, {"v", 1}, {"game", "battleship"}, {"open", open},
                       {"status", "over"}, {"when", wallMs()}};
            gk::mp::sign(ad, id_.key());
            std::string why;
            tablesNet_->send(kTablesTopic, ad.dump(), why);
        }
    }
    std::lock_guard<std::mutex> l(m_);
    room_.clear();
    hasFleet_ = false;
    localShips_.clear();
    masterSalt_.clear();
    lastAdStatus_.clear();
    lastAdAt_ = 0;
    lastAdTryAt_ = 0;
    openAdSince_ = 0;
    note_.clear();
    id_.clearRoom();
}

json Host::state() {
    std::string room, name, pub;
    bool hasF;
    std::vector<Ship> ships;
    std::string master;
    json net = json::object();
    json tables = json::array();
    const int64_t now = wallMs();
    {
        std::lock_guard<std::mutex> l(m_);
        room = room_;
        name = id_.name();
        pub = id_.pub();
        hasF = hasFleet_;
        ships = localShips_;
        master = masterSalt_;
        tables = tablesJsonLocked(now);
    }
    if (health_) {
        try { net = health_(); } catch (...) { net = json::object(); }
    }
    std::string status = "online";
    if (health_) {
        const std::string light = net.value("light", std::string());
        status = light == "green" ? "online" : (light == "red" ? "offline" : "connecting");
    } else {
        net = json{{"light", "green"}, {"text", "loopback"}};
    }
    json out = {{"ok", true}, {"name", name}, {"pub", pub}, {"net", net}, {"status", status}};
    if (room.empty()) {
        out["open"] = false;
        out["room"] = "";
        out["tables"] = tables;
        out["note"] = note_;
        return out;
    }
    out["open"] = true;
    out["room"] = room;
    out["topic"] = gk::mp::roomTopic("battleship", room);
    out["tables"] = json::array();
    out["note"] = note_;
    try {
        player_->with([&](gk::mp::Player& p) {
            gk::mp::Room& r = p.room();
            if (r.id() != room) return;
            const json& open = r.open();
            const std::string phase = r.phase();
            out["roomPhase"] = phase;
            if (phase == "void") out["why"] = r.why();
            const bool hasOpen = open.is_object() && open.contains("pub");
            const std::string creatorPub = hasOpen ? open.value("pub", std::string()) : "";
            std::string creatorName = "the creator";
            if (hasOpen) {
                const json body = open.value("body", json::object());
                const std::string cn = cleanName(body.value("name", std::string()));
                if (!cn.empty()) creatorName = cn;
            }
            out["creator"] = creatorPub;
            out["creatorName"] = creatorName;
            const auto& roster = r.roster();
            const bool started = roster.size() == 2 && (phase == "playing" || phase == "over" || phase == "void");
            const int seat = p.seat();
            int you = seat;
            if (you < 0 && creatorPub == pub) you = 0;
            out["you"] = you;
            out["started"] = started;
            std::string oppName = "the opponent", oppPub;
            if (started && you >= 0) {
                if (you == 1) {
                    oppName = creatorName;
                    oppPub = creatorPub;
                } else {
                    oppPub = roster[1];
                    // The joiner's name lives in its signed join message, so a restarted host
                    // still knows it (no memory-only map).
                    for (const auto& jr : r.joins()) {
                        if (jr.pub == roster[1]) {
                            const std::string jn = cleanName(jr.name);
                            if (!jn.empty()) oppName = jn;
                            break;
                        }
                    }
                }
            }
            out["opponent"] = oppPub;
            out["opponentName"] = oppName;
            json players = json::array();
            if (you == 0) {
                players.push_back({{"pub", pub}, {"name", name}, {"you", true}});
                if (started) players.push_back({{"pub", roster[1]}, {"name", oppName}, {"you", false}});
            } else if (you == 1) {
                players.push_back({{"pub", creatorPub}, {"name", creatorName}, {"you", false}});
                players.push_back({{"pub", pub}, {"name", name}, {"you", true}});
            }
            out["players"] = players;
            if (!started) {
                out["phase"] = "waiting";
                out["over"] = false;
                out["winner"] = -1;
                out["fleetCommitted"] = json::array({false, false});
                out["myShips"] = json::array();
                out["incoming"] = json::array();
                out["outgoing"] = json::array();
                out["enemyShips"] = json::array();
                out["turnStartMs"] = 0;
                out["turnTimeoutMs"] = turnDeadlineMs_;
                out["myTurn"] = false;
                return;
            }
            const gk::mp::TurnGame* g = r.game();
            json view = g ? g->view(you) : json::object();
            const bool over = phase == "over" || phase == "void" || view.value("over", false);
            out["over"] = over;
            const std::vector<int> winners = r.winners();
            out["winner"] = winners.empty() ? -1 : winners[0];
            json fc = json::array({false, false});
            const std::string gstage = view.value("stage", std::string());
            if (gstage == "fleet") {
                bool owed[2] = {false, false};
                for (const auto& d : r.due())
                    if (d.slot == "fleet" && d.seat >= 0 && d.seat < 2) owed[d.seat] = true;
                fc[0] = !owed[0];
                fc[1] = !owed[1];
            } else {
                fc = view.value("committed", json::array({false, false}));
            }
            out["fleetCommitted"] = fc;
            out["myShips"] = hasF ? Game::shipsToJson(ships) : json::array();
            json incoming = json::array(), outgoing = json::array();
            if (view.contains("shots") && view["shots"].is_array()) {
                for (const auto& s : view["shots"]) {
                    if (!s.is_object()) continue;
                    const int by = s.value("by", -1);
                    const int cell = s.value("cell", -1);
                    const int bit = s.value("hit", 0);
                    const json e = {{"cell", cell}, {"hit", bit}};
                    if (by == you) outgoing.push_back(e);
                    else incoming.push_back(e);
                }
            }
            if (view.contains("pending") && view["pending"].is_object()) {
                const int by = view["pending"].value("by", -1);
                const int cell = view["pending"].value("cell", -1);
                if (by == you && cell >= 0) outgoing.push_back({{"cell", cell}});
            }
            out["incoming"] = incoming;
            out["outgoing"] = outgoing;
            json enemy = json::array();
            if (view.contains("revealed") && view["revealed"].is_array() && you >= 0 &&
                (size_t)(1 - you) < view["revealed"].size()) {
                const json& rev = view["revealed"][(size_t)(1 - you)];
                if (rev.is_array()) enemy = rev;
            }
            out["enemyShips"] = enemy;

            std::string uiphase = "wait";
            int64_t turnStart = 0, turnTimeout = turnDeadlineMs_;
            if (over) {
                uiphase = "over";
            } else {
                bool myShot = false, myAnswer = false, myReveal = false, myFleet = false;
                bool haveTurn = false;
                gk::mp::Due td{-1, ""};
                for (const auto& d : r.due()) {
                    if (d.seat == you) {
                        if (d.slot == "fleet") myFleet = true;
                        else if (d.slot == "shot") { myShot = true; td = d; haveTurn = true; }
                        else if (d.slot == "answer") myAnswer = true;
                        else if (d.slot == "reveal") myReveal = true;
                    } else if (!haveTurn) {
                        td = d;
                        haveTurn = true;
                    }
                }
                if (myFleet) uiphase = "place";
                else if (gstage == "fleet") uiphase = "waiting_fleet";
                else if (myShot) uiphase = "shoot";
                else if (myAnswer || myReveal || gstage == "reveal") uiphase = "answer";
                else uiphase = "wait";
                if (haveTurn && (uiphase == "shoot" || uiphase == "wait" || uiphase == "waiting_fleet" ||
                                 uiphase == "place")) {
                    const int64_t since = r.dueSince(td.seat);
                    turnTimeout = r.deadline(td.slot);
                    turnStart = since > 0 ? since : now;
                }
            }
            out["phase"] = uiphase;
            out["myTurn"] = (uiphase == "shoot");
            out["turnStartMs"] = turnStart;
            out["turnTimeoutMs"] = turnTimeout;
        });
    } catch (...) {
    }
    return out;
}

}  // namespace bb
