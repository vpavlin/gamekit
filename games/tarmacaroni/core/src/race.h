#pragma once
// Tarmacaroni's rules: toy cars on a kitchen table, between two rows of macaroni. The host runs a Race; every
// player runs drive() on their own car too, so steering is instant. No clocks, no network: time comes in.
#include "feel.h"
#include <string>
#include <vector>

namespace race {
struct V2 {
    float x = 0, y = 0;
    V2 operator+(V2 o) const { return {x + o.x, y + o.y}; }
    V2 operator-(V2 o) const { return {x - o.x, y - o.y}; }
    V2 operator*(float k) const { return {x * k, y * k}; }
    float dot(V2 o) const { return x * o.x + y * o.y; }
    float len() const { return std::sqrt(dot(*this)); }
};
constexpr int kCars = 8, kLaps = 3, kTracks = 2, kPieces = 400;
constexpr float kDt = 1.f / 60, kHalf = 4.6f, kCar = 0.95f, kTableW = 150, kTableH = 96;      // half the road's width; a car's radius

struct Track {                                   // kPieces equal pieces around; at 0 is the line
    std::vector<V2> at, out; float piece = 0;    // the middle of the road, and which way is outwards (left of the way)
    std::vector<V2> oil, chilli;                 // slippery, and quick: radius kSpill
};
constexpr float kSpill = 2.2f;
const Track& track(int n);

enum Btn : uint8_t { kGas = 1, kBrake = 2, kLeft = 4, kRight = 8 };
struct Cmd { uint32_t seq = 0; uint8_t buttons = 0; };
struct Car { V2 p, v; float a = 0; uint16_t piece = 0; uint8_t hot = 0; };      // a: where it points; hot: steps of chilli left
void drive(Car& c, const Cmd& k, const Track& t, bool go);                       // one step
V2 nose(float a);

struct Driver {
    bool used = false, bot = false; std::string name; Car c; gk::rt::Hands<Cmd> hands;
    int way = 0;                                 // pieces driven since the line, backwards too: laps and places come from it
    int points = 0, wins = 0, place = 0, ping = 0; int64_t done = 0; float skill = 0, lane = 0; int64_t stuck = 0;
};
enum Phase : uint8_t { kReady = 0, kGo = 1, kOver = 2 };

class Race {
public:
    Race(uint32_t seed, int bots) : bots_(bots), s_(seed | 1) { line(); }
    int join(const std::string& name, bool bot = false);          // -1: full
    void leave(int id);
    void step(int64_t now);
    Driver& at(int id) { return d_[std::clamp(id, 0, kCars - 1)]; }
    const Driver& at(int id) const { return d_[std::clamp(id, 0, kCars - 1)]; }
    Phase phase() const { return phase_; }
    int64_t left(int64_t now) const { return ends_ - now; }       // of this phase
    int round() const { return round_; }
    const Track& on() const { return track(round_ % kTracks); }
    int people() const; int cars() const;
    int lap(int id) const { return std::clamp(d_[id].way / kPieces + 1, 1, kLaps); }
private:
    void line(); void place(int id, int slot); void rank(); void fill(); Cmd think(Driver& d); float rnd() { s_ ^= s_ << 13; s_ ^= s_ >> 17; s_ ^= s_ << 5; return (float)(s_ % 10000) / 10000.f; }
    Driver d_[kCars]; int bots_; uint32_t s_; Phase phase_ = kReady; int64_t ends_ = 0, now_ = 0; int round_ = 0; bool last_ = false;
};
}
