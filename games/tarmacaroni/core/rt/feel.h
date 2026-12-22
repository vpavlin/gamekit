#pragma once
// What makes a real-time game feel fast over a network, for any game: a car, a person, a ball.
//
//   Own       your own body: it moves at once, and the host's word corrects it later (prediction)
//   Glide     hides that correction: what you see slides over instead of jumping
//   Timeline  which moment of the host's time to show now, so that others move evenly
//   Track     where somebody was at that moment, between two known positions; also for a host that judges
//             a shot by what the shooter saw
//   Hands     the host's side of a player's inputs: in order, once each, and nobody runs faster than time
//   Beat      fixed steps out of uneven calls
//
// Plain arithmetic: no network, no clock (time comes in, milliseconds), nothing but the standard library.
// games/ohmageddon uses all of it; docs/realtime.md shows how they fit together.
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>

namespace gk::rt {

// 60 steps a second (16, 17, 17 ms), whenever run() is called. After a sleep the lost time is dropped.
class Beat {
public:
    template <class F> void run(int64_t now, int64_t most, F step) {      // step(int64_t when)
        if (!at_) at_ = now;
        if (now - at_ > most) at_ = now - most;
        while (at_ <= now) { step(at_); n_++; at_ += n_ % 3 ? 17 : 16; }
    }
    uint64_t steps() const { return n_; }
private:
    int64_t at_ = 0; uint64_t n_ = 0;
};

// The host's time, as this player should see it. Feed it every snapshot's host time; positions are then drawn
// for shown(): a little in the past, as much as the line is uneven, so there is always a next position to go to.
class Timeline {
public:
    bool fresh(uint32_t t) const { return !on_ || (int32_t)(t - last_) > 0; }      // false: older than one we had
    // false: the host's clock jumped (or it's the first): forget old positions.
    bool arrived(uint32_t t, int64_t now) {
        const double o = (double)t - (double)now; const bool steady = on_ && std::fabs(o - off_) <= 1000;
        if (!steady) { off_ = o; on_ = true; }
        else {      // the packets that came quickest tell the time; how late the others are, how uneven the line is
            const double d = o - off_; off_ += d > 0 ? d * 0.25 : d * 0.01; uneven_ += ((d < 0 ? -d : 0) - uneven_) * 0.05;
            gap_ += ((double)std::min<uint32_t>(200, t - last_) - gap_) * 0.05;
        }
        const double want = std::clamp(gap_ * 1.25 + uneven_ * 2.5 + 6, 25.0, 200.0); behind_ += std::clamp(want - behind_, -0.5, 3.0);
        last_ = t; at_ = now; return steady;
    }
    double host(int64_t now) const { return (double)now + off_; }                  // the host's time now, about
    double shown(int64_t now) const { return (double)now + off_ - behind_; }       // the time to draw others at
    double behind() const { return behind_; }
    int64_t silence(int64_t now) const { return now - at_; }                       // since the last snapshot
private:
    bool on_ = false; double off_ = 0, behind_ = 60, uneven_ = 8, gap_ = 33; uint32_t last_ = 0; int64_t at_ = 0;
};

// Known positions, oldest first. S needs a time: S::t.
template <class S> class Track {
public:
    explicit Track(size_t most = 40) : most_(most) {}
    void add(const S& s) { v_.push_back(s); while (v_.size() > most_) v_.pop_front(); }
    void clear() { v_.clear(); }
    bool empty() const { return v_.empty(); }
    const S& last() const { return v_.back(); }
    // The two positions around time t: draw a + (b - a) * k. Past the last one k grows beyond 1, for at most
    // `ahead` ms: a lost packet or two doesn't stop anybody. Before the first, and with only one, a is b.
    struct Two { const S* a = nullptr; const S* b = nullptr; float k = 1; explicit operator bool() const { return b; } };
    Two at(double t, double ahead = 0) const {
        if (v_.empty()) return {};
        const S& z = v_.back();
        if (t >= (double)z.t) { if (v_.size() < 2) return {&z, &z, 1}; const S& y = v_[v_.size() - 2]; const double d = (double)z.t - (double)y.t; return {&y, &z, d > 0 ? (float)(1 + std::min(t - (double)z.t, ahead) / d) : 1.f}; }
        for (size_t i = v_.size() - 1; i > 0; i--) if ((double)v_[i - 1].t <= t) return {&v_[i - 1], &v_[i], (float)((t - (double)v_[i - 1].t) / std::max(1.0, (double)v_[i].t - (double)v_[i - 1].t))};
        return {&v_.front(), &v_.front(), 1};
    }
private:
    std::deque<S> v_; size_t most_;
};

// Your own body, a step ahead of the host. Cmd is one step's input and needs `uint32_t seq`; `step(Body&, const
// Cmd&)` is the same function the host runs, and must give the same result.
template <class Body, class Cmd> class Own {
public:
    Body body, before;                   // now, and one step ago: draw in between
    template <class F> void go(Cmd c, F step) { c.seq = ++seq_; before = body; step(body, c); mine_.push_back(c); while (mine_.size() > 90) mine_.pop_front(); }
    // The host's word, after our input number `ack`: take it, and redo what it hasn't had yet.
    template <class F> void settle(const Body& host, uint32_t ack, F step) {
        while (!mine_.empty() && (int32_t)(mine_.front().seq - ack) <= 0) mine_.pop_front();
        body = before = host; for (const Cmd& c : mine_) { before = body; step(body, c); }
    }
    void place(const Body& b) { body = before = b; }      // a new life: nothing to hide
    uint32_t seq() const { return seq_; }
    const Cmd* last() const { return mine_.empty() ? nullptr : &mine_.back(); }
    // The newest inputs, oldest first, for every packet: a lost one then costs nothing. put(const Cmd&)
    template <class F> int recent(int most, F put) const { const size_t k = std::min((size_t)most, mine_.size()); for (size_t i = mine_.size() - k; i < mine_.size(); i++) put(mine_[i]); return (int)k; }
    int unsettled() const { return (int)mine_.size(); }
private:
    std::deque<Cmd> mine_; uint32_t seq_ = 0;
};

// V: your vector, with + and * and len(). Draw the body at its place + off().
template <class V> class Glide {
public:
    void moved(const V& d) { worst_ = std::max(worst_ * 0.98f, d.len()); off_ = off_ + d; if (off_.len() > 3) off_ = V{}; }      // shown minus true, after settle()
    void step() { off_ = off_ * 0.86f; }                 // once a step
    void clear() { off_ = V{}; }
    const V& off() const { return off_; }
    float worst() const { return worst_; }               // the biggest lately: for tests and logs
private:
    V off_{}; float worst_ = 0;
};

// One player's inputs at the host.
template <class Cmd> class Hands {
public:
    void add(const Cmd& c) { const uint32_t top = q_.empty() ? last_.seq : q_.back().seq; if ((int32_t)(c.seq - top) <= 0) return; q_.push_back(c); while (q_.size() > 30) q_.pop_front(); }
    // Once a step. As the inputs come: usually one, more after a hiccup, never more than time allows. step(const
    // Cmd&) says whether to go on (false: they died). False when a quarter second passed without any: let the
    // body fall and roll on with empty hands (idle()).
    template <class F> bool run(int64_t now, F step) {
        credit_ = std::min(credit_ + 1.0, 12.0); int n = 0; bool on = true;
        while (on && !q_.empty() && credit_ >= 0.5 && n < 4) { const Cmd c = q_.front(); q_.pop_front(); on = step(c); last_ = c; credit_ -= 1; n++; if (q_.size() < 3) break; }
        if (n) heard_ = now;
        return n || now - heard_ <= 250;
    }
    void skip() { credit_ = 0; if (!q_.empty()) last_ = q_.back(); q_.clear(); }      // nobody to move: they count as done
    void rest() { credit_ = 0; }
    void clear() { q_.clear(); }
    void did(const Cmd& c) { last_ = c; }          // a bot's, straight from its head
    const Cmd& last() const { return last_; }      // its seq is what Own::settle wants back
    size_t waiting() const { return q_.size(); }
private:
    std::deque<Cmd> q_; Cmd last_{}; double credit_ = 0; int64_t heard_ = 0;
};

}
