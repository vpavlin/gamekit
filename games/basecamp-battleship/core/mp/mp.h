#pragma once
// gamekit multiplayer (gk::mp): turn-based games between seated players, over any transport that
// carries bytes on a topic. The design and its reasons: docs/multiplayer.md.
//
// Every player keeps the same set of signed messages and rebuilds the game from it. The rebuild
// is a pure function of that set, so the order messages arrive in doesn't matter. A room is named
// by the hash of its signed `open`. The creator signs the roster once. After that, every message
// fills one slot (round, slot, seat). Two different messages for one slot are equivocation: the
// pair is the proof, and that seat is out from that round on.
//
// Step 3 (this file and mp_delivery.h): Store catch-up paged past the per-query cap, `need`
// messages for missing links and stuck slots, re-sends, and a threaded Player for a module.
// Joining a room: a joiner signs a `join` (its key, an optional name); the creator seats from joins().
// Not here yet (step 4): the tables topic (the lobby).
//
// Message (JSON, at most kMaxBytes):
//   {"v": 1, "game", "room", "kind": open|roster|join|act|skip|leave|remove, "round", "slot", "seat",
//    "pub", "prev", "state", "when", "body", "sig"}
//   sig = Ed25519 over canonical(msg) = "gk-mp/1\n" + the JSON without "sig", keys sorted, no spaces.
//   An open has room "" and seat 0; the room id is sha256(canonical(open)).
#include <algorithm>
#include <array>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>
#include <nlohmann/json.hpp>

namespace gk::mp {

constexpr const char* kDomain = "gk-mp/1";
constexpr size_t kMaxBytes = 4096;         // a message, as sent
constexpr int64_t kSkewMs = 60 * 1000;     // clock tolerance: future dates, back-dating in a chain
constexpr int64_t kDefaultDeadlineMs = 2 * 60 * 1000;
constexpr int kDefaultUnresponsive = 3;    // skipped dues in a row before a seat may be removed
constexpr size_t kMaxJoins = 64;           // join asks a room keeps (one per key)

// An Ed25519 key pair (libsodium).
struct Key {
    std::array<unsigned char, 32> pk{};
    std::array<unsigned char, 64> sk{};
    static Key make();
    std::string pub() const;   // 64 hex
};

// ---- Envelope ----

// The bytes a signature covers, or "" if the message can't be made canonical (floats, bad UTF-8).
std::string canonical(const nlohmann::json& msg);
// sha256(canonical(msg)), 64 hex. The message's id; an open's id is its room id.
std::string msgId(const nlohmann::json& msg);
// Sets pub and sig.
void sign(nlohmann::json& msg, const Key& k);
// The shape (all fields, their types, nothing else) and the signature. "" = fine.
std::string checkEnvelope(const nlohmann::json& msg);
// The topic a room's messages go on.
std::string roomTopic(const std::string& game, const std::string& room);

// What an open says. body() is its JSON.
struct OpenRules {
    int rules = 1;                  // the game's rulesVersion
    nlohmann::json params = nlohmann::json::object();
    int minSeats = 2, maxSeats = 2;
    nlohmann::json deadlines = {{"*", kDefaultDeadlineMs}};   // per slot name, ms; "*" = the rest
    int unresponsive = kDefaultUnresponsive;
    std::string nonce;              // "" = random
    std::string name;               // the creator's display name (plain text, at most 32 chars)
    nlohmann::json body() const;
};
// A signed open. Its room id is msgId() of it.
nlohmann::json makeOpen(const Key& creator, const std::string& game, const OpenRules& rules, int64_t whenMs);

// ---- Commitments ----

std::string newSalt();   // 32 random bytes, 64 hex
// sha256("gk-mp/1/commit" || room || u64 round || u64 seat || salt || data), 64 hex. Bound to the
// room, round and seat, so a commitment can't be replayed in another game, round or seat.
std::string commit(const std::string& data, const std::string& saltHex, const std::string& room, int64_t round, int seat);
bool openCommit(const std::string& commitHex, const std::string& data, const std::string& saltHex,
                const std::string& room, int64_t round, int seat);

// ---- The game ----

struct Due { int seat; std::string slot; };   // who must act, in what slot

// A game's rules. Deterministic: no clocks, files, threads or floats. The layer calls resolve()
// once per round, so a game can count rounds itself (round 0 is the first).
class TurnGame {
public:
    virtual ~TurnGame() = default;
    virtual std::vector<Due> due() const = 0;           // empty = over
    // One input against the current state; "" = acceptable.
    virtual std::string check(const Due& d, const nlohmann::json& body) const = 0;
    // Every due slot filled or skipped: apply them. d is in seat order; skipped[i] = that seat
    // passes (its body is null). "" = fine; anything else voids the room (a bug in the rules).
    virtual std::string resolve(const std::vector<Due>& d, const std::vector<nlohmann::json>& bodies,
                                const std::vector<bool>& skipped) = 0;
    virtual void eliminate(int seat) = 0;               // equivocated, resigned, timed out or removed
    virtual uint32_t stateHash32() const = 0;
    virtual bool over() const = 0;
    virtual std::vector<int> winners() const = 0;
    virtual nlohmann::json view(int seat) const = 0;    // what this seat may see; -1 = a spectator
};

struct Spec {
    std::string id;           // [a-z0-9-], 1..32
    int rulesVersion = 1;
    int minSeats = 2, maxSeats = 2;
    // room: the room id (64 hex), for commitments. nullptr + why if the params are refused.
    std::function<std::unique_ptr<TurnGame>(const nlohmann::json& params, int seats, const std::string& room,
                                            std::string& why)> make;
};

// ---- The room ----

struct Equivocation { int seat; int64_t round; nlohmann::json a, b; };   // the proof: two signed messages

// One room's messages and the game rebuilt from them. Not thread-safe: feed it from one thread.
class Room {
public:
    // log: an append-only file of every message kept ("" = memory only). It is read back here.
    Room(Spec spec, std::string room, std::string log = "");

    // A received message. "" = kept; "duplicate"; else why it was dropped. nowMs: the local clock,
    // for the future-date check (a message more than kSkewMs ahead is dropped).
    std::string add(const std::string& bytes, int64_t nowMs);

    // This seat's next message for the current round, signed (not added, not sent).
    // kind act: slot + body. skip: slot is filled in from target's due slot. leave. remove: target.
    nlohmann::json compose(const Key& k, const std::string& kind, const std::string& slot, const nlohmann::json& body,
                           int target, int64_t nowMs, std::string& why) const;
    // A signed ask for a seat: round 0, seat 0, prev = the room id, body {"name"} (plain text, at most
    // 32 chars; "" leaves it out). Needs no open: a joiner may ask before the open reaches it.
    nlohmann::json composeJoin(const Key& k, const std::string& name, int64_t nowMs, std::string& why) const;
    // A signed roster (the creator only): the seated public keys, the creator first.
    nlohmann::json composeRoster(const Key& k, const std::vector<std::string>& pubs, int64_t nowMs, std::string& why) const;

    const std::string& id() const { return id_; }
    // "waiting for the open" | "waiting for the roster" | "playing" | "over" | "void"
    const std::string& phase() const { return phase_; }
    const std::string& why() const { return why_; }   // why it's void
    bool over() const { return phase_ == "over" || phase_ == "void"; }
    bool isVoid() const { return phase_ == "void"; }
    int64_t round() const { return round_; }
    std::vector<Due> due() const { return waiting_; }   // due slots not filled yet
    std::vector<int> winners() const { return winners_; }
    const std::vector<bool>& live() const { return live_; }
    const std::vector<std::string>& roster() const { return roster_; }
    // Who asked for a seat, oldest first (by their own `when`, then key), the creator left out. Only the
    // creator acts on these (by signing the roster), so their order needs no agreement.
    struct Join { std::string pub, name; int64_t when; };
    std::vector<Join> joins() const;
    int seatOf(const std::string& pub) const;
    std::string stateHash() const { return state_; }   // at the start of the current round
    nlohmann::json view(int seat) const;
    const nlohmann::json& open() const { return open_; }
    const TurnGame* game() const { return game_.get(); }

    // Deadlines: a skip of d is valid from dueSince(d) + deadline(d.slot).
    int64_t deadline(const std::string& slot) const;
    int64_t dueSince(int seat) const;
    int skipStreak(int seat) const { return seat >= 0 && seat < (int)streak_.size() ? streak_[(size_t)seat] : 0; }

    const std::vector<Equivocation>& equivocations() const { return equivocations_; }
    const std::vector<std::string>& problems() const { return problems_; }   // messages the rebuild set aside, and why
    // prev ids some message points at that aren't here: what a `need` asks for (step 3).
    const std::vector<std::string>& missing() const { return missing_; }
    // Every message kept (by id): what to re-send, or to feed another room.
    const std::map<std::string, nlohmann::json>& messages() const { return msgs_; }
    // The id of seat's latest message in its chain ("" = none yet).
    std::string head(int seat) const { return seat >= 0 && seat < (int)head_.size() ? head_[(size_t)seat] : ""; }
    // The newest `when` of any message kept (0 = none): where a Store catch-up starts from.
    int64_t newestWhen() const;

private:
    std::string keep(const nlohmann::json& m, bool fromLog);
    void rebuild();
    void voidRoom(const std::string& why);
    std::string hashState() const;

    Spec spec_;
    std::string id_, log_;
    std::map<std::string, nlohmann::json> msgs_;
    // rebuilt
    nlohmann::json open_;
    std::unique_ptr<TurnGame> game_;
    std::string phase_ = "waiting for the open", why_, state_, rosterId_;
    std::vector<std::string> roster_, head_;
    std::vector<int64_t> lastWhen_, headWhen_;
    std::vector<int> streak_;
    std::vector<bool> live_;
    int64_t round_ = 0, roundStart_ = 0;
    std::vector<Due> waiting_;
    std::vector<int> winners_;
    std::vector<Equivocation> equivocations_;
    std::vector<std::string> problems_, missing_;
};

// ---- Transport ----

constexpr int64_t kCatchUpBackMs = 10 * 60 * 1000;   // a Store catch-up starts this long before the newest message held
constexpr int64_t kResendEveryMs = 60 * 1000;        // a need, a re-send of one message: at most once a minute
// A subscription can start listening a while after subscribe() returns: Delivery in Edge mode asks its filter
// node for a new topic after a 1 s debounce (measured on logos.test: sends up to ~1.1 s after subscribe() never
// arrive live). What goes out meanwhile, typically the roster and the first act right after a join, is only in
// the Store, and the join's own catch-up ran before it existed. So the player asks the Store again this long
// after every join (Store queries cost no messages, so no RLN).
constexpr int64_t kSettleCatchUpsMs[] = {2500, 8000, 30000};
// While the player waits for someone else (a seat that is due, a roster, a seat for its join), it looks in
// the Store on its own: when a message doesn't arrive live (seen between Basecamps on different networks),
// the Store is the only way it comes. Asking costs no messages, so it doesn't wait for the once-a-minute
// needs and re-posts. From kStoreFirstMs into the wait it looks every waited/8 (at least kStoreSoonMs, at
// most kStoreMaxMs): an answer within a minute shows within ~8 s, one after an hour within ~8 min. Looks per
// wait: ~11 in its first minute, ~36 in 30 min, ~92 in a day (a flat 15 s would be 5760). (Before: 60 s per missed message, so a Battleship start of two fleet commits took minutes.)
constexpr int64_t kStoreFirstMs = 3000;
constexpr int64_t kStoreSoonMs = 5000;
constexpr int64_t kStoreMaxMs = 30 * 60 * 1000;
// Is a Store look due, waitedMs into a wait, the last look lastMs ago?
inline bool storeLookDue(int64_t waitedMs, int64_t lastMs) {
    if (waitedMs < kStoreFirstMs) return false;
    return lastMs >= std::min(kStoreMaxMs, std::max(kStoreSoonMs, waitedMs / 8));
}

// What the layer needs from a network. Delivery: deliveryNet() in mp_delivery.h.
struct Net {
    using OnMessage = std::function<void(const std::string& bytes)>;
    using OnStored = std::function<void(const std::string& bytes, int64_t atMs)>;   // atMs: the network's timestamp
    virtual ~Net() = default;
    virtual void subscribe(const std::string& topic, OnMessage on) = 0;
    virtual bool send(const std::string& topic, const std::string& bytes, std::string& why) = 0;
    // Messages already on the topic since sinceMs (the Store), handed to on. False if no Store answered.
    // The default pages historyPage() back from now (catchUp()).
    virtual bool history(const std::string& topic, int64_t sinceMs, OnMessage on);
    // One Store query: sinceMs <= at <= untilMs (unix ms; untilMs 0 = now), newest first. Returns how many
    // came, -1 if no Store answered; more = the Store holds older ones in that range it didn't hand over
    // (a cap per query). The default has no Store.
    virtual int historyPage(const std::string& topic, int64_t sinceMs, int64_t untilMs, const OnStored& on, bool& more) {
        (void)topic; (void)sinceMs; (void)untilMs; (void)on; more = false; return -1;
    }
};
// Everything on topic since sinceMs, page by page, newest first: each page ends where the previous one's
// oldest message was (that millisecond again, so nothing between pages is lost; the room drops the
// copies). False if a page got no answer. pages: how many queries it took.
bool catchUp(Net& net, const std::string& topic, int64_t sinceMs, const Net::OnMessage& on, int* pages = nullptr);

// A loopback network for tests. Sends wait in a queue until deliver(), so a test decides when
// and in what order they arrive. history() hands out everything sent on the topic (by default).
struct LoopbackHub {
    struct Sub { std::string topic; Net::OnMessage on; int net = -1; int64_t at = 0; };   // at: the clock when it subscribed
    std::vector<Sub> subs;
    std::vector<std::pair<std::string, std::string>> queue, sent;   // (topic, bytes)
    std::vector<int> queueFrom;       // the net each queued message came from (-1 = injected)
    std::vector<int64_t> sentAt;      // each sent message's network timestamp
    int nets = 0;
    // Step 3's tests: the network's clock (null: a message's timestamp is its index and history ignores
    // sinceMs), a Store that caps a query, live deliveries and Store copies that get lost, and whether a
    // sender hears its own messages (Edge does, Core doesn't).
    std::function<int64_t()> clock;
    size_t pageCap = 0;               // 0 = no cap
    std::function<bool(const std::string& bytes, int toNet)> drop;   // true = this subscriber misses it live
    std::set<std::string> unstored;   // bytes the Store never got
    bool echo = true;
    // A subscription hears nothing for this long after subscribe() (needs clock): Delivery in Edge mode
    // asks a filter node for the topic only after a 1 s debounce, so what is sent meanwhile is only in the Store.
    int64_t subscribeLagMs = 0;
    int pages = 0;                    // history queries served
    size_t deliver();   // hands every queued message to every subscriber; returns how many it handed
    void inject(const std::string& topic, const std::string& bytes);   // sent by somebody off the table
};
std::unique_ptr<Net> loopback(std::shared_ptr<LoopbackHub> hub);

// One player in one room: a Room, a key, a network, a clock. Everything it signs it keeps
// first and sends second, so its own state never waits for the network.
class Player {
public:
    using Clock = std::function<int64_t()>;
    // dir: where room logs go (dir/mp/<room>.log); "" = memory only.
    Player(Spec spec, Key key, std::unique_ptr<Net> net, std::string dir, Clock clock);
    std::string create(const OpenRules& rules);   // signs and sends an open, joins the room; returns its id
    // Reads the log, subscribes, and asks the Store since the newest message in the log minus 10 min.
    void join(const std::string& room);
    bool roster(const std::vector<std::string>& pubs, std::string& why);
    // Ask the creator for a seat. tick() sends the ask again once a minute until a roster comes.
    bool requestSeat(const std::string& name, std::string& why);
    bool act(const std::string& slot, const nlohmann::json& body, std::string& why);
    bool skip(int target, std::string& why);      // target's due slot this round, if its deadline passed
    bool leave(std::string& why);
    bool remove(int target, std::string& why);
    bool post(const nlohmann::json& msg, std::string& why);   // keep, then send (any signed message)
    Room& room() { return *room_; }
    const Key& key() const { return key_; }
    int seat() const { return room_ ? room_->seatOf(key_.pub()) : -1; }

    // ---- Catch-up (docs/multiplayer.md, "Catch-up and resume") ----
    // A message off the network, live or from the Store: a room message, or a `need`. A copy of one
    // already held (an Edge node hears its own sends; others re-send) changes nothing.
    void receive(const std::string& bytes);
    // Call every second or so, on the thread that calls receive(). It
    //  - asks (`need`) for links missing in a seat's chain, and for a due slot that is stuck: a message
    //    from a later round or another state shows others got past it, or it's silent past half its
    //    deadline. At most once a minute per link, max(1 min, deadline/4) per slot. Each ask also starts a
    //    Store catch-up from the open (at most once a minute);
    //  - answers others' needs with the messages it holds: the author at once, the others after a pause
    //    (2 s + 0.5 s per seat) unless a copy shows up first; each message at most once a minute;
    //  - re-posts this seat's latest message when a seat it waits on is due and silent past half the
    //    deadline (it may have missed it): at most once per max(1 min, deadline/2);
    //  - sends again what the network refused (every 10 s);
    //  - asks the Store again kSettleCatchUpsMs after the join (what a late-starting subscription missed);
    //  - with no roster yet: asks the Store every 20 s (a join or a roster sent before we listened), and
    //    sends this player's join again once a minute.
    void tick();
    struct Counters { int needsSent = 0, needsHeard = 0, answered = 0, reposted = 0, retried = 0, catchUps = 0; };
    const Counters& counters() const { return counters_; }
    // A `need`: {"v":1, "kind":"need", "game", "room", "round", "slot", "ids":[msg ids], "from": nonce}.
    // Not signed: it only asks for signed messages, and answers are rate-limited.
    static bool isNeed(const nlohmann::json& m);

private:
    void ask(const std::vector<std::string>& ids, int64_t round, const std::string& slot);
    void catchUpFrom(int64_t sinceMs);
    void sendRaw(const std::string& bytes);

    Spec spec_;
    Key key_;
    std::unique_ptr<Net> net_;
    std::string dir_;
    Clock clock_;
    std::unique_ptr<Room> room_;
    std::string from_;                                   // this player's need nonce: its own needs come back on Edge
    std::map<std::string, int64_t> asked_, answered_;   // id or "round/slot" -> when; message id -> when
    std::map<std::string, int64_t> pending_;            // message id -> when to answer
    std::map<std::string, int64_t> reposted_;           // own head id -> when
    std::deque<std::string> unsent_;
    std::string joinMsg_;                                // our own join, while no roster has come
    int64_t joinSentAt_ = 0, lobbyStoreAt_ = 0;
    int64_t catchUpAt_ = INT64_MIN / 2, retryAt_ = 0;
    int64_t joinedAt_ = 0;
    size_t settled_ = 0;                                 // kSettleCatchUpsMs done since the join
    Counters counters_;
};

// A Player for a module: network messages arrive on any thread and wait in a queue; one thread hands
// them to the player and ticks it every second; Store catch-ups run on another, so a slow Store never
// holds up a move (one that got no answer is tried again every 10 s, up to 30 times). Sends go out in
// order on a third thread, never with the player locked: in a Basecamp module a send is a blocking IPC
// call, and a module whose main thread waits for the lock while the lock waits for that call never moves
// again. A send that fails is tried again (2 s, then up to every 10 s, 30 times); the destructor gives
// what is still queued one last try. Use the player only through with(); the Net's callbacks must not
// block.
class LivePlayer {
public:
    LivePlayer(Spec spec, Key key, std::unique_ptr<Net> net, std::string dir, Player::Clock clock = nullptr);
    ~LivePlayer();
    template <class F> auto with(F&& f) { std::lock_guard<std::mutex> l(m_); return f(*player_); }
    struct Shared;   // the queues, shared with the network's callbacks (they may outlive this)

private:
    void pump();
    void fetch();
    void sendOut();
    std::shared_ptr<Shared> q_;
    std::mutex m_;
    std::unique_ptr<Player> player_;
    std::thread pump_, fetch_, send_;
};

}
