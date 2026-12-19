#include "mp.h"
#include <sodium.h>
#include <algorithm>
#include <chrono>
#include <climits>
#include <filesystem>
#include <fstream>
#include <set>
#include <tuple>

using nlohmann::json;

namespace gk::mp {

namespace {

std::string hexOf(const unsigned char* p, size_t n) {
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(n * 2);
    for (size_t i = 0; i < n; i++) { s += d[p[i] >> 4]; s += d[p[i] & 15]; }
    return s;
}

bool unhex(const std::string& h, std::vector<unsigned char>& out) {
    if (h.size() % 2) return false;
    out.clear();
    for (size_t i = 0; i < h.size(); i += 2) {
        int v = 0;
        for (int k = 0; k < 2; k++) {
            const char c = h[i + (size_t)k];
            int x = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;   // lower case only: one spelling
            if (x < 0) return false;
            v = v * 16 + x;
        }
        out.push_back((unsigned char)v);
    }
    return true;
}

bool isHex(const json& v, size_t bytes) {
    std::vector<unsigned char> b;
    return v.is_string() && unhex(v.get<std::string>(), b) && b.size() == bytes;
}

std::string sha256Hex(const std::string& s) {
    unsigned char h[32];
    crypto_hash_sha256(h, (const unsigned char*)s.data(), s.size());
    return hexOf(h, 32);
}

void putU64(std::string& m, uint64_t v) { for (int i = 0; i < 8; i++) m += (char)(unsigned char)(v >> (8 * i)); }

bool hasFloat(const json& v) {
    if (v.is_number_float()) return true;
    if (v.is_structured()) for (auto& x : v) if (hasFloat(x)) return true;
    return false;
}

const std::set<std::string> kKinds = {"open", "roster", "join", "act", "skip", "leave", "remove"};
const std::set<std::string> kFields = {"v", "game", "room", "kind", "round", "slot", "seat", "pub", "prev", "state", "when", "body", "sig"};

bool seatKind(const std::string& k) { return k == "act" || k == "skip" || k == "leave" || k == "remove"; }

int targetOf(const json& m) {
    const json& b = m["body"];
    return b.contains("target") && b["target"].is_number_integer() ? b["target"].get<int>() : -1;
}

struct Init { Init() { if (sodium_init() < 0) abort(); } };
void init() { static Init once; }

}

// ---- Key, envelope ----

Key Key::make() {
    init();
    Key k;
    crypto_sign_keypair(k.pk.data(), k.sk.data());
    return k;
}

std::string Key::pub() const { return hexOf(pk.data(), 32); }

std::string canonical(const json& msg) {
    if (!msg.is_object() || hasFloat(msg)) return "";
    json m = msg;
    m.erase("sig");
    try {
        return std::string(kDomain) + "\n" + m.dump();   // keys sorted (nlohmann keeps objects in a std::map), no spaces
    } catch (...) {
        return "";   // invalid UTF-8
    }
}

std::string msgId(const json& msg) { return sha256Hex(canonical(msg)); }

void sign(json& msg, const Key& k) {
    init();
    msg["pub"] = k.pub();
    msg.erase("sig");
    const std::string c = canonical(msg);
    unsigned char sig[64];
    crypto_sign_detached(sig, nullptr, (const unsigned char*)c.data(), c.size(), k.sk.data());
    msg["sig"] = hexOf(sig, 64);
}

std::string checkEnvelope(const json& m) {
    init();
    if (!m.is_object()) return "not an object";
    for (auto& [k, v] : m.items()) if (!kFields.count(k)) return "unknown field " + k;
    for (auto& k : kFields) if (!m.contains(k)) return "missing field " + k;
    if (m["v"] != 1) return "version";
    if (!m["game"].is_string() || m["game"].get<std::string>().empty() || m["game"].get<std::string>().size() > 32) return "game";
    if (!m["kind"].is_string() || !kKinds.count(m["kind"].get<std::string>())) return "kind";
    const bool open = m["kind"] == "open";
    if (open ? m["room"] != "" : !isHex(m["room"], 32)) return "room";
    for (const char* k : {"round", "seat", "when"})
        if (!m[k].is_number_integer() || m[k].get<int64_t>() < 0) return k;
    if (m["seat"].get<int64_t>() > 1000) return "seat";
    if (!m["slot"].is_string() || m["slot"].get<std::string>().size() > 32) return "slot";
    for (const char* k : {"prev", "state"})
        if (!(m[k] == "" || isHex(m[k], 32))) return k;
    if (!isHex(m["pub"], 32)) return "pub";
    if (!isHex(m["sig"], 64)) return "sig";
    if (!m["body"].is_object()) return "body";
    const std::string c = canonical(m);
    if (c.empty()) return "not canonical (a float or invalid UTF-8)";
    std::vector<unsigned char> pub, sig;
    unhex(m["pub"].get<std::string>(), pub);
    unhex(m["sig"].get<std::string>(), sig);
    if (crypto_sign_verify_detached(sig.data(), (const unsigned char*)c.data(), c.size(), pub.data()) != 0) return "bad signature";
    return "";
}

std::string roomTopic(const std::string& game, const std::string& room) { return "/gk-mp-" + game + "/1/" + room + "/json"; }   // 4 parts: Delivery reads a 5th, leading one as the shard generation

json OpenRules::body() const {
    return {{"rules", rules}, {"params", params}, {"minSeats", minSeats}, {"maxSeats", maxSeats}, {"deadlines", deadlines},
            {"unresponsive", unresponsive}, {"nonce", nonce.empty() ? newSalt() : nonce}, {"name", name.substr(0, 128)}};
}

json makeOpen(const Key& creator, const std::string& game, const OpenRules& rules, int64_t whenMs) {
    json m = {{"v", 1}, {"game", game}, {"room", ""}, {"kind", "open"}, {"round", 0}, {"slot", ""}, {"seat", 0},
              {"prev", ""}, {"state", ""}, {"when", whenMs}, {"body", rules.body()}};
    sign(m, creator);
    return m;
}

// ---- Commitments ----

std::string newSalt() {
    init();
    unsigned char s[32];
    randombytes_buf(s, 32);
    return hexOf(s, 32);
}

std::string commit(const std::string& data, const std::string& saltHex, const std::string& room, int64_t round, int seat) {
    std::vector<unsigned char> r, s;
    if (!unhex(room, r) || r.size() != 32 || !unhex(saltHex, s) || s.size() != 32) return "";
    std::string m = std::string(kDomain) + "/commit";
    m.append((const char*)r.data(), 32);
    putU64(m, (uint64_t)round);
    putU64(m, (uint64_t)seat);
    m.append((const char*)s.data(), 32);
    m += data;
    return sha256Hex(m);
}

bool openCommit(const std::string& c, const std::string& data, const std::string& saltHex, const std::string& room, int64_t round, int seat) {
    const std::string x = commit(data, saltHex, room, round, seat);
    return !x.empty() && x == c;
}

// ---- Room ----

Room::Room(Spec spec, std::string room, std::string log) : spec_(std::move(spec)), id_(std::move(room)), log_(std::move(log)) {
    init();
    if (!log_.empty()) {
        std::ifstream in(log_);
        std::string line;
        while (std::getline(in, line)) {
            json m = json::parse(line, nullptr, false);
            if (!m.is_discarded()) keep(m, true);   // all checks again, but the clock: that one was done on arrival
        }
    }
    rebuild();
}

std::string Room::add(const std::string& bytes, int64_t nowMs) {
    if (bytes.size() > kMaxBytes) return "too big";
    json m = json::parse(bytes, nullptr, false);
    if (m.is_discarded()) return "not JSON";
    if (m.is_object() && m.contains("when") && m["when"].is_number_integer() && m["when"].get<int64_t>() > nowMs + kSkewMs)
        return "dated in the future";
    const std::string why = keep(m, false);
    if (why.empty()) rebuild();
    return why;
}

// The checks that don't need the rebuild; then it's stored and logged.
std::string Room::keep(const json& m, bool fromLog) {
    if (std::string why = checkEnvelope(m); !why.empty()) return why;
    if (m["game"] != spec_.id) return "another game";
    const std::string kind = m["kind"];
    const std::string id = msgId(m);
    if (kind == "open" ? id != id_ : m["room"] != id_) return kind == "open" ? "not this room's open" : "another room";
    if (!open_.is_null()) {
        if (kind != "open" && m["when"].get<int64_t>() < open_["when"].get<int64_t>()) return "dated before the open";
        if (kind == "roster" && m["pub"] != open_["pub"]) return "a roster not signed by the creator";
    }
    if (seatKind(kind) && !roster_.empty()) {
        const int64_t s = m["seat"];
        if (s >= (int64_t)roster_.size() || m["pub"] != roster_[(size_t)s]) return "not seated there";
    }
    if (msgs_.count(id)) return "duplicate";
    if (kind == "join") {
        const json& b = m["body"];
        if (m["round"] != 0 || m["seat"] != 0 || m["slot"] != "" || m["state"] != "" || m["prev"] != id_ ||
            b.size() > 1 || (b.size() == 1 && !(b.contains("name") && b["name"].is_string() && b["name"].get<std::string>().size() <= 128)))
            return "a malformed join";
        size_t joins = 0;
        for (auto& [k, x] : msgs_) {
            if (x["kind"] != "join") continue;
            if (x["pub"] == m["pub"]) return "already asked to join";
            joins++;
        }
        if (joins >= kMaxJoins) return "too many joins";
    }
    msgs_[id] = m;
    if (!fromLog && !log_.empty()) {
        std::ofstream out(log_, std::ios::app);
        out << m.dump() << "\n";
    }
    return "";
}

int Room::seatOf(const std::string& pub) const {
    for (size_t i = 0; i < roster_.size(); i++) if (roster_[i] == pub) return (int)i;
    return -1;
}

int64_t Room::newestWhen() const {
    int64_t w = 0;
    for (auto& [id, m] : msgs_) w = std::max(w, m["when"].get<int64_t>());
    return w;
}

json Room::view(int seat) const { return game_ ? game_->view(seat) : json::object(); }

int64_t Room::deadline(const std::string& slot) const {
    if (open_.is_null()) return kDefaultDeadlineMs;
    const json& d = open_["body"]["deadlines"];
    if (d.is_object() && d.contains(slot) && d[slot].is_number_integer()) return d[slot].get<int64_t>();
    if (d.is_object() && d.contains("*") && d["*"].is_number_integer()) return d["*"].get<int64_t>();
    return kDefaultDeadlineMs;
}

// The later of: the end of the previous round, and this seat's own previous message.
int64_t Room::dueSince(int seat) const {
    if (seat < 0 || seat >= (int)lastWhen_.size()) return roundStart_;
    return std::max(roundStart_, lastWhen_[(size_t)seat]);
}

std::string Room::hashState() const {
    std::string m = std::string(kDomain) + "/state" + id_;
    putU64(m, (uint64_t)round_);
    putU64(m, game_ ? game_->stateHash32() : 0);
    for (bool l : live_) m += l ? '1' : '0';
    return sha256Hex(m);
}

void Room::voidRoom(const std::string& why) {
    phase_ = "void";
    why_ = why;
    waiting_.clear();
    winners_.clear();
}

std::vector<Room::Join> Room::joins() const {
    std::vector<Join> out;
    const std::string creator = open_.is_null() ? "" : open_["pub"].get<std::string>();
    for (auto& [id, m] : msgs_) {
        if (m["kind"] != "join" || m["pub"] == creator) continue;
        const json& b = m["body"];
        out.push_back({m["pub"], b.contains("name") ? b["name"].get<std::string>() : "", m["when"]});
    }
    std::sort(out.begin(), out.end(), [](const Join& a, const Join& b) { return std::tie(a.when, a.pub) < std::tie(b.when, b.pub); });
    return out;
}

json Room::composeJoin(const Key& k, const std::string& name, int64_t nowMs, std::string& why) const {
    if (name.size() > 128) { why = "the name is too long"; return nullptr; }
    json body = json::object();
    if (!name.empty()) body["name"] = name;
    json m = {{"v", 1}, {"game", spec_.id}, {"room", id_}, {"kind", "join"}, {"round", 0}, {"slot", ""}, {"seat", 0},
              {"prev", id_}, {"state", ""}, {"when", nowMs}, {"body", body}};
    sign(m, k);
    if (canonical(m).empty()) { why = "the name isn't valid UTF-8"; return nullptr; }
    return m;
}

json Room::composeRoster(const Key& k, const std::vector<std::string>& pubs, int64_t nowMs, std::string& why) const {
    if (open_.is_null()) { why = "no open yet"; return nullptr; }
    if (open_["pub"] != k.pub()) { why = "only the creator signs the roster"; return nullptr; }
    json m = {{"v", 1}, {"game", spec_.id}, {"room", id_}, {"kind", "roster"}, {"round", 0}, {"slot", ""}, {"seat", 0},
              {"prev", id_}, {"state", ""}, {"when", nowMs}, {"body", {{"seats", pubs}}}};
    sign(m, k);
    return m;
}

json Room::compose(const Key& k, const std::string& kind, const std::string& slot, const json& body, int target, int64_t nowMs,
                   std::string& why) const {
    if (phase_ != "playing") { why = "the room is " + phase_; return nullptr; }
    if (!seatKind(kind)) { why = "kind"; return nullptr; }
    const int seat = seatOf(k.pub());
    if (seat < 0) { why = "not seated"; return nullptr; }
    if (!live_[(size_t)seat]) { why = "out of the game"; return nullptr; }
    json b = body.is_object() ? body : json::object();
    if (kind == "skip" || kind == "remove") b["target"] = target;
    json m = {{"v", 1}, {"game", spec_.id}, {"room", id_}, {"kind", kind}, {"round", round_}, {"slot", slot}, {"seat", seat},
              {"prev", head_[(size_t)seat].empty() ? rosterId_ : head_[(size_t)seat]}, {"state", state_}, {"when", nowMs}, {"body", b}};
    sign(m, k);
    if (m.dump().size() > kMaxBytes) { why = "too big"; return nullptr; }
    return m;
}

// The game, from the message set alone. Called after every new message.
void Room::rebuild() {
    game_.reset();
    open_ = nullptr;
    phase_ = "waiting for the open";
    why_.clear(); state_.clear(); rosterId_.clear();
    roster_.clear(); head_.clear(); lastWhen_.clear(); headWhen_.clear(); streak_.clear(); live_.clear();
    round_ = 0; roundStart_ = 0;
    waiting_.clear(); winners_.clear(); equivocations_.clear(); problems_.clear(); missing_.clear();
    auto problem = [&](const json& m, const std::string& why) {
        problems_.push_back(m["kind"].get<std::string>() + " r" + std::to_string(m["round"].get<int64_t>()) + " seat " +
                            std::to_string(m["seat"].get<int64_t>()) + ": " + why);
    };

    auto oi = msgs_.find(id_);
    if (oi == msgs_.end()) return;
    open_ = oi->second;
    const std::string creator = open_["pub"];
    const int64_t openWhen = open_["when"];
    int unresponsive = kDefaultUnresponsive;
    json params;
    try {
        const json& ob = open_["body"];
        if (ob.at("rules").get<int>() != spec_.rulesVersion) return voidRoom("another rules version");
        const int lo = ob.at("minSeats").get<int>(), hi = ob.at("maxSeats").get<int>();
        if (lo < spec_.minSeats || hi > spec_.maxSeats || lo > hi) return voidRoom("seat limits out of the game's range");
        unresponsive = ob.at("unresponsive").get<int>();
        params = ob.at("params");
        if (!ob.at("deadlines").is_object()) return voidRoom("deadlines");
    } catch (...) {
        return voidRoom("a malformed open");
    }

    // The roster: one, from the creator. Two different ones void the room.
    std::vector<const json*> rosters;
    for (auto& [id, m] : msgs_) {
        if (m["kind"] != "roster") continue;
        if (m["pub"] != creator) { problem(m, "a roster not signed by the creator"); continue; }
        if (m["when"].get<int64_t>() < openWhen) { problem(m, "dated before the open"); continue; }
        rosters.push_back(&m);
    }
    // Two rosters. In a two-seat room where the other seat has played on exactly one of them, that one
    // stands and the creator is out (the other seat wins): otherwise a creator about to lose could void
    // the room. With more seats, taking the creator out from round 0 would undo the states everyone else
    // signed, so the room is void, as it is when nobody else has played yet.
    bool creatorOut = false;
    if (rosters.size() > 1) {
        equivocations_.push_back({0, 0, *rosters[0], *rosters[1]});
        std::vector<const json*> played;
        for (const json* r : rosters) {
            const json& seats = r->at("body").contains("seats") ? r->at("body")["seats"] : json();
            if (!seats.is_array() || seats.size() != 2 || !seats[1].is_string()) continue;
            const std::string rid = msgId(*r);
            for (auto& [id, m] : msgs_)
                if (seatKind(m["kind"]) && m["prev"] == rid && m["pub"] == seats[1] && m["seat"] == 1) { played.push_back(r); break; }
        }
        if (played.size() != 1) return voidRoom("the creator signed two rosters");
        rosters = played;
        creatorOut = true;
    }
    if (rosters.empty()) { phase_ = "waiting for the roster"; return; }
    const json& ros = *rosters[0];
    rosterId_ = msgId(ros);
    const json& seats = ros["body"].contains("seats") ? ros["body"]["seats"] : json();
    const int lo = open_["body"]["minSeats"], hi = open_["body"]["maxSeats"];
    if (!seats.is_array() || (int)seats.size() < lo || (int)seats.size() > hi) return voidRoom("a roster outside the seat limits");
    std::set<std::string> distinct;
    for (auto& p : seats) {
        if (!isHex(p, 32)) return voidRoom("a roster with a bad key");
        distinct.insert(p.get<std::string>());
        roster_.push_back(p);
    }
    if (distinct.size() != roster_.size()) return voidRoom("a roster with a seat twice");
    if (roster_[0] != creator) return voidRoom("the creator isn't seat 0");
    const int n = (int)roster_.size();
    std::string whyMake;
    try { game_ = spec_.make(params, n, id_, whyMake); } catch (...) { whyMake = "the game threw"; }
    if (!game_) { roster_.clear(); return voidRoom("params refused: " + whyMake); }
    const int64_t rosterWhen = ros["when"];

    // Seat chains. Each message points at its seat's previous one (the first at the roster).
    // Two messages on one link is a fork: the seat signed two histories.
    std::vector<int64_t> eqRound((size_t)n, INT64_MAX);
    if (creatorOut) eqRound[0] = 0;
    std::set<std::pair<std::string, std::string>> pairs;   // a re-signed act is a fork and a double slot: one proof
    auto equivocate = [&](int seat, const json& a, const json& b) {
        const std::string x = msgId(a), y = msgId(b);
        if (!pairs.insert({std::min(x, y), std::max(x, y)}).second) return;
        const int64_t r = std::min(a["round"].get<int64_t>(), b["round"].get<int64_t>());
        equivocations_.push_back({seat, r, a, b});
        eqRound[(size_t)seat] = std::min(eqRound[(size_t)seat], r);
    };
    std::map<std::pair<int, std::string>, std::vector<const json*>> kids;
    for (auto& [id, m] : msgs_) {
        if (!seatKind(m["kind"])) continue;
        const int64_t s = m["seat"];
        if (s >= n || m["pub"] != roster_[(size_t)s]) { problem(m, "not seated there"); continue; }
        if (m["when"].get<int64_t>() < openWhen) { problem(m, "dated before the open"); continue; }
        if ((m["kind"] == "skip" || m["kind"] == "remove") && (targetOf(m) < 0 || targetOf(m) >= n)) { problem(m, "no target"); continue; }
        kids[{(int)s, m["prev"].get<std::string>()}].push_back(&m);
    }
    std::set<const json*> linked;
    head_.assign((size_t)n, "");
    headWhen_.assign((size_t)n, rosterWhen);
    for (int s = 0; s < n; s++) {
        struct At { std::string id; int64_t when; int depth; };
        std::vector<At> stack{{rosterId_, INT64_MIN, 0}};
        int best = 0;
        while (!stack.empty()) {
            At at = stack.back();
            stack.pop_back();
            auto it = kids.find({s, at.id});
            if (it == kids.end()) continue;
            if (it->second.size() > 1) equivocate(s, *it->second[0], *it->second[1]);
            for (const json* k : it->second) {
                const int64_t w = (*k)["when"];
                if (at.when != INT64_MIN && w + kSkewMs < at.when) { problem(*k, "back-dated in its chain"); continue; }
                linked.insert(k);
                const std::string kid = msgId(*k);
                if (at.depth + 1 > best) { best = at.depth + 1; head_[(size_t)s] = kid; headWhen_[(size_t)s] = w; }
                stack.push_back({kid, w, at.depth + 1});
            }
        }
    }
    std::set<std::string> miss;
    for (auto& [key, ms] : kids)
        for (const json* m : ms)
            if (!linked.count(m)) {
                if (!msgs_.count(key.second) && key.second != rosterId_) miss.insert(key.second);
                else problem(*m, "not linked to its seat's chain");
            }
    missing_.assign(miss.begin(), miss.end());

    // Slots. Two different acts for one slot, made in one state, are equivocation. (Made in
    // different states they can't both count: only the one matching the rebuilt state is used.)
    // Skips, leaves and removes only ever take a seat out, so a second one changes nothing.
    using SlotKey = std::tuple<int64_t, std::string, std::string, int, int, std::string>;   // round, kind, slot, target, seat, state
    std::map<SlotKey, std::vector<const json*>> slots;
    auto I = [](const json& m, const char* k) { return m[k].get<int64_t>(); };
    auto S = [](const json& m, const char* k) { return m[k].get<std::string>(); };
    for (const json* m : linked)
        slots[SlotKey{I(*m, "round"), S(*m, "kind"), S(*m, "slot"), targetOf(*m), (int)I(*m, "seat"), S(*m, "state")}].push_back(m);
    using Rss = std::tuple<int64_t, std::string, int>;
    std::map<Rss, std::vector<const json*>> acts, skips;   // (round, slot, seat) and (round, slot, target)
    std::map<int64_t, std::vector<const json*>> leaves, removes;
    for (auto& [key, ms] : slots) {
        std::sort(ms.begin(), ms.end(), [](const json* a, const json* b) { return msgId(*a) < msgId(*b); });
        if (std::get<1>(key) == "act" && ms.size() > 1) { equivocate(std::get<4>(key), *ms[0], *ms[1]); continue; }
        for (const json* pm : ms) {
            const json& m = *pm;
            const std::string kind = m["kind"];
            if (kind == "act") acts[Rss{I(m, "round"), S(m, "slot"), (int)I(m, "seat")}].push_back(&m);
            else if (kind == "skip") skips[Rss{I(m, "round"), S(m, "slot"), targetOf(m)}].push_back(&m);
            else if (kind == "leave") leaves[I(m, "round")].push_back(&m);
            else removes[I(m, "round")].push_back(&m);
        }
    }

    // The rounds.
    live_.assign((size_t)n, true);
    streak_.assign((size_t)n, 0);
    lastWhen_.assign((size_t)n, rosterWhen);
    roundStart_ = rosterWhen;
    state_ = hashState();
    phase_ = "playing";
    auto liveCount = [&] { return (int)std::count(live_.begin(), live_.end(), true); };
    auto out = [&](int s) { if (live_[(size_t)s]) { live_[(size_t)s] = false; game_->eliminate(s); } };
    bool ended = false;
    for (int guard = 0; guard < 1000000; guard++) {
        const int64_t r = round_;
        // Start of the round: who is out from here on. The round's state was fixed before this.
        for (int s = 0; s < n; s++) if (eqRound[(size_t)s] <= r) out(s);
        for (const json* m : leaves[r]) out((*m)["seat"].get<int>());
        std::map<int, std::set<int>> removers;
        for (const json* m : removes[r]) {
            const int s = (*m)["seat"];
            if (live_[(size_t)s] && s != targetOf(*m)) removers[targetOf(*m)].insert(s);
        }
        for (auto& [t, by] : removers) {
            const int others = std::max(0, liveCount() - (live_[(size_t)t] ? 1 : 0));
            const bool host = by.count(0) && t != 0;
            const bool majority = (int)by.size() * 2 > others;
            if (!live_[(size_t)t]) continue;
            if (streak_[(size_t)t] < unresponsive || (!host && !majority)) {
                for (const json* m : removes[r]) if (targetOf(*m) == t) problem(*m, "remove refused: not unresponsive or not enough signers");
                continue;
            }
            out(t);
        }
        if (game_->over() || liveCount() <= 1) { ended = true; break; }
        std::vector<Due> dues = game_->due();
        if (dues.empty()) { ended = true; break; }
        std::stable_sort(dues.begin(), dues.end(), [](const Due& a, const Due& b) { return a.seat < b.seat; });

        std::vector<json> bodies(dues.size());
        std::vector<bool> skipped(dues.size(), false);
        std::vector<Due> wait;
        std::vector<int64_t> actedWhen(dues.size(), -1);
        int64_t end = roundStart_;
        for (size_t i = 0; i < dues.size(); i++) {
            const Due& d = dues[i];
            if (d.seat < 0 || d.seat >= n) return voidRoom("the game named a seat that doesn't exist");
            if (!live_[(size_t)d.seat]) { skipped[i] = true; continue; }
            const int64_t from = dueSince(d.seat) + deadline(d.slot);
            std::set<int> by;
            int64_t skipEnd = 0;
            for (const json* m : skips[Rss{r, d.slot, d.seat}]) {
                const int s = (*m)["seat"];
                if (s == d.seat || !live_[(size_t)s]) problem(*m, "a skip from a seat that can't skip this");
                else if ((*m)["state"] != state_) problem(*m, "state mismatch");
                else if ((*m)["when"].get<int64_t>() < from) problem(*m, "skip too early");
                else { by.insert(s); skipEnd = std::max(skipEnd, (*m)["when"].get<int64_t>()); }
            }
            if ((int)by.size() * 2 > liveCount() - 1) {   // a skip quorum wins over a late act
                skipped[i] = true;
                end = std::max(end, skipEnd);
                continue;
            }
            bool filled = false;
            for (const json* m : acts[Rss{r, d.slot, d.seat}]) {
                if ((*m)["state"] != state_) { problem(*m, "state mismatch"); continue; }
                std::string why;
                try { why = game_->check(d, (*m)["body"]); } catch (...) { why = "the game threw"; }
                if (!why.empty()) { problem(*m, "refused by the rules: " + why); continue; }
                bodies[i] = (*m)["body"];
                actedWhen[i] = (*m)["when"];
                end = std::max(end, actedWhen[i]);
                filled = true;
                break;
            }
            if (!filled) wait.push_back(d);
        }
        if (!wait.empty()) { waiting_ = wait; break; }

        // Two players: a timeout is an exit, not a pass.
        if (n == 2) {
            bool exit = false;
            for (size_t i = 0; i < dues.size(); i++) if (skipped[i] && live_[(size_t)dues[i].seat]) { out(dues[i].seat); exit = true; }
            if (exit) continue;
        }
        std::string why;
        try { why = game_->resolve(dues, bodies, skipped); } catch (...) { why = "the game threw"; }
        if (!why.empty()) return voidRoom("the game refused a round: " + why);
        for (size_t i = 0; i < dues.size(); i++) {
            const size_t s = (size_t)dues[i].seat;
            if (skipped[i]) { if (live_[s]) streak_[s]++; }
            else { streak_[s] = 0; lastWhen_[s] = actedWhen[i]; }
        }
        roundStart_ = end;
        round_++;
        state_ = hashState();
    }
    if (ended) {
        phase_ = "over";
        if (game_->over()) { for (int w : game_->winners()) if (w >= 0 && w < n && live_[(size_t)w]) winners_.push_back(w); }
        else if (liveCount() == 1) winners_.push_back((int)(std::find(live_.begin(), live_.end(), true) - live_.begin()));
    }
}

// ---- Transport ----

bool Net::history(const std::string& topic, int64_t sinceMs, OnMessage on) { return catchUp(*this, topic, sinceMs, on); }

bool catchUp(Net& net, const std::string& topic, int64_t sinceMs, const Net::OnMessage& on, int* pages) {
    int64_t until = 0;
    for (int page = 1; page <= 200; page++) {
        if (pages) *pages = page;
        int64_t oldest = INT64_MAX;
        bool more = false;
        const int n = net.historyPage(topic, sinceMs, until, [&](const std::string& bytes, int64_t at) {
            oldest = std::min(oldest, at);
            on(bytes);
        }, more);
        if (n < 0) return false;
        if (!more || n == 0 || oldest == INT64_MAX) return true;
        // The next page ends at this page's oldest millisecond, inclusive: messages that share it with the
        // ones already handed over aren't lost. A page all in one millisecond must still move on.
        const int64_t next = until != 0 && oldest >= until ? until - 1 : oldest;
        if (next < sinceMs) return true;
        until = next;
    }
    return true;
}

size_t LoopbackHub::deliver() {
    std::vector<std::pair<std::string, std::string>> q;
    std::vector<int> from;
    q.swap(queue);
    from.swap(queueFrom);
    for (size_t k = 0; k < q.size(); k++) {
        const auto& [topic, bytes] = q[k];
        const int f = k < from.size() ? from[k] : -1;
        for (size_t i = 0; i < subs.size(); i++) {
            if (subs[i].topic != topic) continue;
            if (!echo && f >= 0 && subs[i].net == f) continue;
            if (subscribeLagMs && clock && clock() < subs[i].at + subscribeLagMs) continue;
            if (drop && drop(bytes, subs[i].net)) continue;
            subs[i].on(bytes);
        }
    }
    return q.size();
}

void LoopbackHub::inject(const std::string& topic, const std::string& bytes) {
    queue.emplace_back(topic, bytes);
    queueFrom.resize(queue.size() - 1, -1);
    queueFrom.push_back(-1);
    sent.emplace_back(topic, bytes);
    sentAt.resize(sent.size() - 1, 0);
    sentAt.push_back(clock ? clock() : (int64_t)sent.size() - 1);
}

namespace {
struct Loopback : Net {
    std::shared_ptr<LoopbackHub> hub;
    int id = -1;
    void subscribe(const std::string& topic, OnMessage on) override { hub->subs.push_back({topic, std::move(on), id, hub->clock ? hub->clock() : 0}); }
    bool send(const std::string& topic, const std::string& bytes, std::string&) override {
        hub->inject(topic, bytes);
        hub->queueFrom.back() = id;
        return true;
    }
    int historyPage(const std::string& topic, int64_t sinceMs, int64_t untilMs, const OnStored& on, bool& more) override {
        hub->pages++;
        more = false;
        std::vector<std::pair<std::string, int64_t>> all;   // a copy: on() may send
        for (size_t i = hub->sent.size(); i-- > 0;) {        // newest first
            auto& [t, b] = hub->sent[i];
            const int64_t at = i < hub->sentAt.size() ? hub->sentAt[i] : (int64_t)i;
            if (t != topic || hub->unstored.count(b)) continue;
            if (hub->clock && at < sinceMs) continue;
            if (untilMs != 0 && at > untilMs) continue;
            if (hub->pageCap && all.size() == hub->pageCap) { more = true; break; }
            all.emplace_back(b, at);
        }
        for (auto& [b, at] : all) on(b, at);
        return (int)all.size();
    }
};
}

std::unique_ptr<Net> loopback(std::shared_ptr<LoopbackHub> hub) {
    auto n = std::make_unique<Loopback>();
    n->id = hub->nets++;
    n->hub = std::move(hub);
    return n;
}

// ---- Player ----

Player::Player(Spec spec, Key key, std::unique_ptr<Net> net, std::string dir, Clock clock)
    : spec_(std::move(spec)), key_(key), net_(std::move(net)), dir_(std::move(dir)), clock_(std::move(clock)) {
    from_ = newSalt().substr(0, 16);
}

std::string Player::create(const OpenRules& rules) {
    const json open = makeOpen(key_, spec_.id, rules, clock_());
    const std::string room = msgId(open);
    join(room);
    std::string why;
    post(open, why);
    return room;
}

void Player::join(const std::string& room) {
    std::string log;
    if (!dir_.empty()) {
        std::filesystem::create_directories(dir_ + "/mp");
        log = dir_ + "/mp/" + room + ".log";
    }
    room_ = std::make_unique<Room>(spec_, room, log);
    asked_.clear(); answered_.clear(); pending_.clear(); reposted_.clear(); unsent_.clear();
    const std::string topic = roomTopic(spec_.id, room);
    net_->subscribe(topic, [this](const std::string& bytes) { receive(bytes); });
    joinedAt_ = clock_();
    settled_ = 0;
    const int64_t newest = room_->newestWhen();
    catchUpFrom(newest ? std::max<int64_t>(0, newest - kCatchUpBackMs) : 0);
}

void Player::catchUpFrom(int64_t sinceMs) {
    catchUpAt_ = clock_();
    counters_.catchUps++;
    net_->history(roomTopic(spec_.id, room_->id()), sinceMs, [this](const std::string& bytes) { receive(bytes); });
}

bool Player::isNeed(const json& m) { return m.is_object() && m.contains("kind") && m["kind"] == "need"; }

void Player::sendRaw(const std::string& bytes) {
    std::string why;
    if (!net_->send(roomTopic(spec_.id, room_->id()), bytes, why)) {
        if (std::find(unsent_.begin(), unsent_.end(), bytes) == unsent_.end()) unsent_.push_back(bytes);
        if (!retryAt_) retryAt_ = clock_() + 10000;
    }
}

void Player::receive(const std::string& bytes) {
    if (!room_ || bytes.size() > kMaxBytes) return;
    json m = json::parse(bytes, nullptr, false);
    if (m.is_discarded() || !m.is_object()) return;
    if (!isNeed(m)) {
        const std::string why = room_->add(bytes, clock_());
        if (why.empty() || why == "duplicate") pending_.erase(msgId(m));   // it's on the network: no need to answer with it
        return;
    }
    // A need. Ours (Edge hands a node its own sends) or another room's: nothing to do.
    if (m.value("from", std::string()) == from_ || m.value("room", std::string()) != room_->id() || m.value("game", std::string()) != spec_.id) return;
    counters_.needsHeard++;
    const int64_t now = clock_();
    const int me = seat();
    auto answer = [&](const std::string& id, const json& msg) {
        auto a = answered_.find(id);
        if (a != answered_.end() && now - a->second < kResendEveryMs) return;
        if (pending_.count(id)) return;
        const bool mine = msg.contains("seat") && msg["seat"] == me && msg["pub"] == key_.pub();
        pending_[id] = now + (mine ? 0 : 2000 + 500 * (me >= 0 ? me : 16));
    };
    const auto& held = room_->messages();
    if (m.contains("ids") && m["ids"].is_array())
        for (size_t i = 0; i < m["ids"].size() && i < 32; i++) {
            if (!m["ids"][i].is_string()) continue;
            auto it = held.find(m["ids"][i].get<std::string>());
            if (it != held.end()) answer(it->first, it->second);
        }
    if (m.contains("round") && m["round"].is_number_integer() && m.contains("slot") && m["slot"].is_string() && !m["slot"].get<std::string>().empty())
        for (auto& [id, msg] : held)
            if ((msg["kind"] == "act" || msg["kind"] == "skip") && msg["round"] == m["round"] && msg["slot"] == m["slot"]) answer(id, msg);
}

void Player::ask(const std::vector<std::string>& ids, int64_t round, const std::string& slot) {
    json need = {{"v", 1}, {"kind", "need"}, {"game", spec_.id}, {"room", room_->id()}, {"round", round}, {"slot", slot},
                 {"ids", ids}, {"from", from_}};
    counters_.needsSent++;
    sendRaw(need.dump());
}

void Player::tick() {
    if (!room_) return;
    const int64_t now = clock_();
    const Room& r = *room_;
    const int me = seat();
    bool wantStore = false;

    // What failed to go out.
    if (!unsent_.empty() && now >= retryAt_) {
        std::deque<std::string> again;
        again.swap(unsent_);
        retryAt_ = 0;
        for (auto& b : again) { counters_.retried++; sendRaw(b); }
    }

    // The Store again, shortly after the join: what went out before our subscription listened.
    const size_t settles = sizeof kSettleCatchUpsMs / sizeof kSettleCatchUpsMs[0];
    if (settled_ < settles && now >= joinedAt_ + kSettleCatchUpsMs[settled_]) {
        while (settled_ < settles && now >= joinedAt_ + kSettleCatchUpsMs[settled_]) settled_++;
        counters_.catchUps++;
        net_->history(roomTopic(spec_.id, room_->id()), std::max<int64_t>(0, joinedAt_ - kCatchUpBackMs),
                      [this](const std::string& bytes) { receive(bytes); });
    }

    // Answers that are due, unless a copy came in meanwhile (receive() dropped those).
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (it->second > now) { ++it; continue; }
        auto msg = r.messages().find(it->first);
        if (msg != r.messages().end()) {
            answered_[it->first] = now;
            counters_.answered++;
            sendRaw(msg->second.dump());
        }
        it = pending_.erase(it);
    }

    // Links missing in a seat's chain, and prevs we can't place while the roster is missing.
    std::vector<std::string> ids;
    std::set<std::string> want(r.missing().begin(), r.missing().end());
    if (r.phase() == "waiting for the open") want.insert(r.id());
    if (r.phase() == "waiting for the roster")
        for (auto& [id, m] : r.messages())
            if (m["kind"] != "open" && m["kind"] != "roster" && m["kind"] != "join" && !r.messages().count(m["prev"].get<std::string>()))
                want.insert(m["prev"].get<std::string>());
    if (r.phase() == "waiting for the open" || r.phase() == "waiting for the roster") {
        // Not seated yet: a join or a roster sent before our subscription listened is only in the Store.
        if (storeLookDue(now - joinedAt_, now - lobbyStoreAt_)) {
            lobbyStoreAt_ = now;
            const int64_t start = r.open().is_null() ? 0 : r.open()["when"].get<int64_t>();
            catchUpFrom(std::max<int64_t>(0, start - kCatchUpBackMs));
        }
        // Our ask, again, for a creator that missed it.
        if (!joinMsg_.empty() && now - joinSentAt_ >= kResendEveryMs) {
            joinSentAt_ = now;
            counters_.reposted++;
            sendRaw(joinMsg_);
        }
    } else {
        joinMsg_.clear();
    }
    for (auto& id : want) {
        if (ids.size() == 32) break;
        auto a = asked_.find(id);
        if (a != asked_.end() && now - a->second < kResendEveryMs) continue;
        asked_[id] = now;
        ids.push_back(id);
    }
    if (!ids.empty()) { ask(ids, r.round(), ""); wantStore = true; }

    if (r.phase() == "playing") {
        // Others got past this round, or made a message in another state: we lack something of this round.
        bool behind = false;
        for (auto& [id, m] : r.messages()) {
            if (m["kind"] != "act" && m["kind"] != "skip") continue;
            const int64_t mr = m["round"];
            if (mr > r.round() || (mr == r.round() && m["state"] != r.stateHash())) { behind = true; break; }
        }
        bool waitingOnOthers = false;
        int64_t waited = behind ? kStoreFirstMs : -1;   // behind: something is surely out there, look every kStoreSoonMs
        for (auto& d : r.due()) {
            if (d.seat == me) continue;
            const int64_t dl = r.deadline(d.slot), since = r.dueSince(d.seat);
            waited = std::max(waited, now - since);
            const bool silent = now >= since + dl / 2;
            if (silent) waitingOnOthers = true;
            if (!behind && !silent) continue;
            const std::string key = std::to_string(r.round()) + "/" + d.slot;
            auto a = asked_.find(key);
            if (a != asked_.end() && now - a->second < std::max(kResendEveryMs, dl / 4)) continue;
            asked_[key] = now;
            ask({}, r.round(), d.slot);
            wantStore = true;
        }
        // Our latest message, again, for a seat that may have missed it.
        const std::string head = me >= 0 && me < (int)r.live().size() && r.live()[(size_t)me] ? r.head(me) : "";
        if (waitingOnOthers && !head.empty()) {
            int64_t every = kResendEveryMs;
            for (auto& d : r.due()) if (d.seat != me) every = std::max(every, r.deadline(d.slot) / 2);
            auto p = reposted_.find(head);
            if (p == reposted_.end() || now - p->second >= every) {
                reposted_[head] = now;
                counters_.reposted++;
                sendRaw(r.messages().at(head).dump());
            }
        }
        // Waiting on someone: what they sent may have missed us live and be only in the Store.
        if (waited >= 0 && storeLookDue(waited, now - catchUpAt_)) wantStore = true;
    }

    // The Store too: it costs no messages. Asked for by a need (at most once a minute), or by a wait above
    // (storeLookDue() paced it already).
    if (wantStore && now - catchUpAt_ >= kStoreSoonMs) {
        const int64_t start = r.open().is_null() ? 0 : r.open()["when"].get<int64_t>();
        catchUpFrom(std::max<int64_t>(0, start - kCatchUpBackMs));
    }
}

bool Player::post(const json& msg, std::string& why) {
    if (msg.is_null()) return false;
    const std::string bytes = msg.dump();
    why = room_->add(bytes, clock_());
    if (!why.empty() && why != "duplicate") return false;
    if (!net_->send(roomTopic(spec_.id, room_->id()), bytes, why)) {
        // Kept: it counts here, and goes out again from tick().
        if (std::find(unsent_.begin(), unsent_.end(), bytes) == unsent_.end()) unsent_.push_back(bytes);
        if (!retryAt_) retryAt_ = clock_() + 10000;
        return false;
    }
    return true;
}

bool Player::roster(const std::vector<std::string>& pubs, std::string& why) {
    return post(room_->composeRoster(key_, pubs, clock_(), why), why);
}

bool Player::requestSeat(const std::string& name, std::string& why) {
    if (!room_) { why = "no room"; return false; }
    if (room_->phase() != "waiting for the open" && room_->phase() != "waiting for the roster") { why = "the room is " + room_->phase(); return false; }
    for (auto& [id, m] : room_->messages())
        if (m["kind"] == "join" && m["pub"] == key_.pub()) { why = "already asked"; return false; }
    const json m = room_->composeJoin(key_, name, clock_(), why);
    if (m.is_null()) return false;
    joinMsg_ = m.dump();
    joinSentAt_ = clock_();
    return post(m, why);
}

bool Player::act(const std::string& slot, const json& body, std::string& why) {
    const int s = seat();
    bool due = false;
    for (auto& d : room_->due()) if (d.seat == s && d.slot == slot) due = true;
    if (!due) { why = "not due"; return false; }
    if (room_->game()) { why = room_->game()->check({s, slot}, body); if (!why.empty()) return false; }
    return post(room_->compose(key_, "act", slot, body, -1, clock_(), why), why);
}

bool Player::skip(int target, std::string& why) {
    for (auto& d : room_->due()) {
        if (d.seat != target) continue;
        if (clock_() < room_->dueSince(target) + room_->deadline(d.slot)) { why = "its deadline hasn't passed"; return false; }
        return post(room_->compose(key_, "skip", d.slot, json::object(), target, clock_(), why), why);
    }
    why = "that seat isn't due";
    return false;
}

bool Player::leave(std::string& why) { return post(room_->compose(key_, "leave", "", json::object(), -1, clock_(), why), why); }

bool Player::remove(int target, std::string& why) {
    if (room_->skipStreak(target) < (room_->open().is_null() ? kDefaultUnresponsive : room_->open()["body"]["unresponsive"].get<int>())) {
        why = "that seat isn't unresponsive yet";
        return false;
    }
    return post(room_->compose(key_, "remove", "", json::object(), target, clock_(), why), why);
}

// ---- LivePlayer ----

struct LivePlayer::Shared {
    std::mutex m;
    std::condition_variable cv;
    bool stop = false;
    std::vector<Net::OnMessage> handlers;                   // index = a subscription
    std::deque<std::pair<size_t, std::string>> inbox;       // (handler, bytes)
    struct Fetch { std::string topic; int64_t since; size_t handler; int tries; int64_t at; };
    std::deque<Fetch> fetches;
    struct Out { std::string topic, bytes; int tries; int64_t at; };
    std::deque<Out> outbox;                                 // in order; the head is tried until it goes or gives up
    std::unique_ptr<Net> inner;
    void push(size_t h, std::string bytes) {
        std::lock_guard<std::mutex> l(m);
        if (inbox.size() < 5000) inbox.emplace_back(h, std::move(bytes));
        cv.notify_all();
    }
};

namespace {
int64_t systemMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch()).count(); }

// What the Player sees: receipts go to the queue, history to the fetch thread.
struct Queued : Net {
    std::shared_ptr<LivePlayer::Shared> q;
    std::map<std::string, size_t> historyHandler;
    void subscribe(const std::string& topic, OnMessage on) override {
        size_t h;
        { std::lock_guard<std::mutex> l(q->m); h = q->handlers.size(); q->handlers.push_back(std::move(on)); }
        std::weak_ptr<LivePlayer::Shared> w = q;
        q->inner->subscribe(topic, [w, h](const std::string& bytes) { if (auto s = w.lock()) s->push(h, bytes); });
    }
    // Queued, never sent here: the player is locked while it calls this (see sendOut()).
    bool send(const std::string& topic, const std::string& bytes, std::string& why) override {
        std::lock_guard<std::mutex> l(q->m);
        if (q->outbox.size() >= 1000) { why = "too many sends waiting"; return false; }
        q->outbox.push_back({topic, bytes, 0, 0});
        q->cv.notify_all();
        return true;
    }
    bool history(const std::string& topic, int64_t sinceMs, OnMessage on) override {
        std::lock_guard<std::mutex> l(q->m);
        auto h = historyHandler.find(topic);   // the player hands the same receive() every time: keep one
        if (h == historyHandler.end()) {
            q->handlers.push_back(std::move(on));
            h = historyHandler.emplace(topic, q->handlers.size() - 1).first;
        }
        for (auto& f : q->fetches) if (f.topic == topic) { f.since = std::min(f.since, sinceMs); return true; }   // one waiting is enough
        q->fetches.push_back({topic, sinceMs, h->second, 0, 0});
        q->cv.notify_all();
        return true;   // asked; the answers come later
    }
};
}

LivePlayer::LivePlayer(Spec spec, Key key, std::unique_ptr<Net> net, std::string dir, Player::Clock clock) : q_(std::make_shared<Shared>()) {
    q_->inner = std::move(net);
    auto queued = std::make_unique<Queued>();
    queued->q = q_;
    player_ = std::make_unique<Player>(std::move(spec), key, std::move(queued), std::move(dir), clock ? std::move(clock) : Player::Clock(systemMs));
    pump_ = std::thread([this] { pump(); });
    fetch_ = std::thread([this] { fetch(); });
    send_ = std::thread([this] { sendOut(); });
}

LivePlayer::~LivePlayer() {
    { std::lock_guard<std::mutex> l(q_->m); q_->stop = true; q_->cv.notify_all(); }
    pump_.join();
    fetch_.join();
    send_.join();
    std::lock_guard<std::mutex> l(m_);
    player_.reset();   // the inner net (its subscriptions) goes with it
}

void LivePlayer::pump() {
    auto lastTick = std::chrono::steady_clock::now();
    for (;;) {
        std::deque<std::pair<size_t, std::string>> got;
        std::vector<Net::OnMessage> handlers;
        {
            std::unique_lock<std::mutex> l(q_->m);
            q_->cv.wait_for(l, std::chrono::milliseconds(1000), [&] { return q_->stop || !q_->inbox.empty(); });
            if (q_->stop) return;
            got.swap(q_->inbox);
            handlers = q_->handlers;
        }
        {
            std::lock_guard<std::mutex> l(m_);
            for (auto& [h, bytes] : got) if (h < handlers.size()) handlers[h](bytes);
            if (std::chrono::steady_clock::now() - lastTick >= std::chrono::milliseconds(1000)) {
                player_->tick();
                lastTick = std::chrono::steady_clock::now();
            }
        }
    }
}

// The sends, in order, with no lock held while the network has them (a Basecamp send blocks on IPC).
// A failed head is tried again before anything behind it, so the room's chain goes out as it was made.
// On stop, whatever is still queued gets one last try (a leave() just before the player goes, say).
void LivePlayer::sendOut() {
    for (;;) {
        Shared::Out o;
        bool last = false;
        {
            std::unique_lock<std::mutex> l(q_->m);
            q_->cv.wait_for(l, std::chrono::milliseconds(1000), [&] { return q_->stop || (!q_->outbox.empty() && q_->outbox.front().at <= systemMs()); });
            if (q_->outbox.empty()) { if (q_->stop) return; continue; }
            if (!q_->stop && q_->outbox.front().at > systemMs()) continue;
            o = std::move(q_->outbox.front());
            q_->outbox.pop_front();
            last = q_->stop;
        }
        std::string why;
        if (q_->inner->send(o.topic, o.bytes, why) || last || o.tries >= 30) continue;
        o.tries++;
        o.at = systemMs() + std::min<int64_t>(10000, 2000LL * o.tries);
        std::lock_guard<std::mutex> l(q_->m);
        q_->outbox.push_front(std::move(o));
    }
}

void LivePlayer::fetch() {
    for (;;) {
        Shared::Fetch f;
        {
            std::unique_lock<std::mutex> l(q_->m);
            q_->cv.wait_for(l, std::chrono::milliseconds(1000), [&] { return q_->stop || !q_->fetches.empty(); });
            if (q_->stop) return;
            if (q_->fetches.empty()) continue;
            const int64_t now = systemMs();
            auto it = std::find_if(q_->fetches.begin(), q_->fetches.end(), [&](const Shared::Fetch& x) { return x.at <= now; });
            if (it == q_->fetches.end()) continue;
            f = *it;
            q_->fetches.erase(it);
        }
        std::weak_ptr<Shared> w = q_;
        const size_t h = f.handler;
        const bool ok = q_->inner->history(f.topic, f.since, [w, h](const std::string& bytes) { if (auto s = w.lock()) s->push(h, bytes); });
        if (!ok && f.tries < 30) {   // the node isn't up yet, or no Store answered
            std::lock_guard<std::mutex> l(q_->m);
            q_->fetches.push_back({f.topic, f.since, f.handler, f.tries + 1, systemMs() + 10000});
        }
    }
}

}
