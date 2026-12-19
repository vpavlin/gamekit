#pragma once
// Basecamp Battleship — turn-based two-player battleship over Logos Delivery.
//
// A fleet is five ships of different SHAPES on a 10x10 grid: an L of 5 cells, a T of 4, a
// straight 3, a corner 3 and a domino 2. Each ship can be rotated in four quarter-turns
// (rot 0..3, clockwise) and ships may not overlap. The fleet bit board has 17 cells.
//
// The rules here are pure integers and deterministic: placement validity, ship cells, bits.
// Hidden information is handled by the protocol (commit-reveal), not by the rules.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace bb {

constexpr int kSize = 10;
constexpr int kCells = kSize * kSize;
constexpr int kShipCount = 5;
constexpr int kRulesVersion = 1;

// The five ships, in type order. Cell counts in the same order.
enum ShipType { Carrier = 0, Battleship = 1, Cruiser = 2, Submarine = 3, Destroyer = 4 };
constexpr int kLen[kShipCount] = {5, 4, 3, 3, 2};

inline int cellIndex(int row, int col) { return row * kSize + col; }
inline int cellRow(int idx) { return idx / kSize; }
inline int cellCol(int idx) { return idx % kSize; }

struct Ship {
    int type = 0;          // 0..4
    int row = 0;           // 0..9: top-left of the rotated shape
    int col = 0;           // 0..9
    int rot = 0;           // 0..3 clockwise quarter-turns
};

using Bits = std::array<uint8_t, kCells>;   // 1 = a ship cell

// The base shape (rot 0) of a ship type: (row, col) offsets, normalised to start at (0,0).
std::vector<std::pair<int, int>> baseShape(int type);
// The shape of a ship type after `rot` clockwise quarter-turns (normalised to (0,0)).
std::vector<std::pair<int, int>> shapeAt(int type, int rot);
// Cells a ship occupies; empty when it runs off the board or the type/rot is invalid.
std::vector<int> shipCells(const Ship& s);

// Total ship cells in a legal fleet (5+4+3+3+2 = 17).
constexpr int kShipCells = 17;

// Is this a legal fleet? Exactly one of each type, in bounds, straight, no overlapping cells.
bool validFleet(const std::vector<Ship>& ships, std::string& why);

// The bit board of a fleet (1 where a ship sits). Invalid ships are ignored.
Bits bitsOf(const std::vector<Ship>& ships);

}  // namespace bb
