#pragma once
// Two tiny games for gk::mp's tests.
//  - Nim (sequential): 2..12 seats take 1..take stones in turn; whoever takes the last one wins.
//  - Highbid (simultaneous, hidden information): every seat commits to a hand of `rounds` numbers
//    (1..max, sum at most budget). Each round every seat seals a bid, then reveals it; the single
//    highest bid scores a point. At the end every seat reveals its hand, winner included: a bid
//    that wasn't in the hand, or a missing or wrong reveal, loses.
#include <algorithm>
#include <map>
#include "mp.h"

namespace mpt {
using gk::mp::Due;
using nlohmann::json;

inline uint32_t fnv(uint32_t h, int64_t v) {
    for (int i = 0; i < 8; i++) { h ^= (uint32_t)(v >> (8 * i)) & 0xff; h *= 16777619u; }
    return h;
}
inline uint32_t fnv(uint32_t h, const std::string& s) {
    for (unsigned char c : s) { h ^= c; h *= 16777619u; }
    return fnv(h, (int64_t)s.size());
}

class Nim : public gk::mp::TurnGame {
public:
    Nim(int seats, int stones, int take) : live_((size_t)seats, true), left_(stones), take_(take) {}
    std::vector<Due> due() const override { if (over()) return {}; return {{turn_, "take"}}; }
    std::string check(const Due& d, const json& b) const override {
        if (d.slot != "take") return "slot";
        if (!b.contains("n") || !b["n"].is_number_integer()) return "no n";
        const int n = b["n"];
        return n >= 1 && n <= std::min(take_, left_) ? "" : "n out of range";
    }
    std::string resolve(const std::vector<Due>& d, const std::vector<json>& bodies, const std::vector<bool>& skipped) override {
        if (d.size() != 1) return "one seat at a time";
        if (!skipped[0]) { left_ -= bodies[0]["n"].get<int>(); last_ = d[0].seat; }
        next();
        return "";
    }
    void eliminate(int seat) override { live_[(size_t)seat] = false; if (seat == turn_) next(); }
    uint32_t stateHash32() const override {
        uint32_t h = fnv(fnv(fnv(2166136261u, left_), turn_), last_);
        for (bool l : live_) h = fnv(h, l);
        return h;
    }
    bool over() const override { return left_ == 0 || liveCount() <= 1; }
    std::vector<int> winners() const override {
        if (left_ == 0) return {last_};
        for (size_t i = 0; i < live_.size(); i++) if (live_[i]) return {(int)i};
        return {};
    }
    json view(int) const override { return {{"left", left_}, {"turn", turn_}, {"last", last_}}; }
    int left() const { return left_; }

private:
    int liveCount() const { return (int)std::count(live_.begin(), live_.end(), true); }
    void next() {
        if (liveCount() == 0) return;
        do turn_ = (turn_ + 1) % (int)live_.size(); while (!live_[(size_t)turn_]);
    }
    std::vector<bool> live_;
    int left_, take_, turn_ = 0, last_ = -1;
};

inline gk::mp::Spec nimSpec() {
    gk::mp::Spec s;
    s.id = "nim";
    s.minSeats = 2;
    s.maxSeats = 12;
    s.make = [](const json& p, int seats, const std::string&, std::string& why) -> std::unique_ptr<gk::mp::TurnGame> {
        const int stones = p.value("stones", 21), take = p.value("take", 3);
        if (stones < 1 || take < 1) { why = "params"; return nullptr; }
        return std::make_unique<Nim>(seats, stones, take);
    };
    return s;
}

class Highbid : public gk::mp::TurnGame {
public:
    Highbid(int seats, std::string room, int rounds, int max, int budget)
        : n_(seats), room_(std::move(room)), rounds_(rounds), max_(max), budget_(budget), live_((size_t)seats, true),
          cheat_((size_t)seats, false), points_((size_t)seats, 0), hand_((size_t)seats), seal_((size_t)seats), used_((size_t)seats) {}

    // stage 0: hand; 1 + 2k: seal; 2 + 2k: bid; 2*rounds + 1: show; then done.
    std::string slotNow() const {
        if (stage_ == 0) return "hand";
        if (stage_ == 2 * rounds_ + 1) return "show";
        if (stage_ > 2 * rounds_ + 1) return "";
        return stage_ % 2 ? "seal" : "bid";
    }
    std::vector<Due> due() const override {
        std::vector<Due> d;
        const std::string slot = slotNow();
        if (slot.empty()) return d;
        for (int s = 0; s < n_; s++)
            if (live_[(size_t)s] && (slot != "bid" || !seal_[(size_t)s].empty())) d.push_back({s, slot});
        return d;
    }
    std::string check(const Due& d, const json& b) const override {
        if (d.slot != slotNow()) return "not this slot";
        if (d.slot == "hand" || d.slot == "seal") return b.contains("c") && b["c"].is_string() && b["c"].get<std::string>().size() == 64 ? "" : "no commitment";
        if (!b.contains("salt") || !b["salt"].is_string()) return "no salt";
        if (d.slot == "show") return b.contains("hand") && b["hand"].is_array() ? "" : "no hand";   // checked in full at resolve
        if (!b.contains("bid") || !b["bid"].is_number_integer()) return "no bid";
        const int bid = b["bid"];
        if (bid < 1 || bid > max_) return "bid out of range";
        if (!gk::mp::openCommit(seal_[(size_t)d.seat], std::to_string(bid), b["salt"], room_, sealRound_, d.seat)) return "doesn't match the seal";
        return "";
    }
    std::string resolve(const std::vector<Due>& d, const std::vector<json>& bodies, const std::vector<bool>& skipped) override {
        const std::string slot = slotNow();
        if (slot == "hand") {
            for (size_t i = 0; i < d.size(); i++) hand_[(size_t)d[i].seat] = skipped[i] ? "" : bodies[i]["c"].get<std::string>();
        } else if (slot == "seal") {
            for (auto& s : seal_) s.clear();
            for (size_t i = 0; i < d.size(); i++) seal_[(size_t)d[i].seat] = skipped[i] ? "" : bodies[i]["c"].get<std::string>();
            sealRound_ = round_;
            if (std::all_of(seal_.begin(), seal_.end(), [](const std::string& s) { return s.empty(); })) stage_++;   // nobody bids
        } else if (slot == "bid") {
            int best = 0, who = -1;
            bool tie = false;
            for (size_t i = 0; i < d.size(); i++) {
                if (skipped[i]) continue;
                const int bid = bodies[i]["bid"];
                used_[(size_t)d[i].seat].push_back(bid);
                if (bid > best) { best = bid; who = d[i].seat; tie = false; }
                else if (bid == best) tie = true;
            }
            if (who >= 0 && !tie) points_[(size_t)who]++;
            for (auto& s : seal_) s.clear();
        } else if (slot == "show") {
            for (size_t i = 0; i < d.size(); i++) if (skipped[i] || !honest(d[i].seat, bodies[i])) cheat_[(size_t)d[i].seat] = true;
        }
        stage_++;
        round_++;
        return "";
    }
    void eliminate(int seat) override { live_[(size_t)seat] = false; }
    uint32_t stateHash32() const override {
        uint32_t h = fnv(fnv(2166136261u, stage_), round_);
        for (int s = 0; s < n_; s++) {
            h = fnv(fnv(fnv(h, points_[(size_t)s]), hand_[(size_t)s]), seal_[(size_t)s]);
            h = fnv(fnv(h, (int64_t)live_[(size_t)s]), (int64_t)cheat_[(size_t)s]);
            for (int b : used_[(size_t)s]) h = fnv(h, b);
        }
        return h;
    }
    bool over() const override { return slotNow().empty(); }
    std::vector<int> winners() const override {
        int best = -1;
        std::vector<int> w;
        for (int s = 0; s < n_; s++) {
            if (!live_[(size_t)s] || cheat_[(size_t)s]) continue;
            if (points_[(size_t)s] > best) { best = points_[(size_t)s]; w = {s}; }
            else if (points_[(size_t)s] == best) w.push_back(s);
        }
        return w;
    }
    // Public only: commitments are hidden by their salts, hands stay with the players until shown.
    json view(int) const override {
        return {{"stage", slotNow()}, {"points", points_}, {"bids", used_}, {"cheated", cheat_}};
    }
    static std::string handData(const json& hand) { return hand.dump(); }

private:
    bool honest(int s, const json& b) const {
        const json& hand = b["hand"];
        if ((int)hand.size() != rounds_) return false;
        std::map<int, int> left;
        int sum = 0;
        for (auto& v : hand) {
            if (!v.is_number_integer() || v.get<int>() < 1 || v.get<int>() > max_) return false;
            left[v.get<int>()]++;
            sum += v.get<int>();
        }
        if (sum > budget_) return false;
        if (!gk::mp::openCommit(hand_[(size_t)s], handData(hand), b["salt"], room_, 0, s)) return false;
        for (int u : used_[(size_t)s]) if (left[u]-- <= 0) return false;
        return true;
    }
    int n_;
    std::string room_;
    int rounds_, max_, budget_;
    int stage_ = 0, round_ = 0, sealRound_ = 0;
    std::vector<bool> live_, cheat_;
    std::vector<int> points_;
    std::vector<std::string> hand_, seal_;
    std::vector<std::vector<int>> used_;
};

inline gk::mp::Spec highbidSpec() {
    gk::mp::Spec s;
    s.id = "highbid";
    s.minSeats = 2;
    s.maxSeats = 12;
    s.make = [](const json& p, int seats, const std::string& room, std::string& why) -> std::unique_ptr<gk::mp::TurnGame> {
        const int rounds = p.value("rounds", 3), max = p.value("max", 9), budget = p.value("budget", 15);
        if (rounds < 1 || rounds > 20 || max < 1) { why = "params"; return nullptr; }
        return std::make_unique<Highbid>(seats, room, rounds, max, budget);
    };
    return s;
}

}
