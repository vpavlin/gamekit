#include "bb.h"
#include <algorithm>

namespace bb {

std::vector<std::pair<int, int>> baseShape(int type) {
    switch (type) {
        case Carrier:    return {{0, 0}, {0, 1}, {0, 2}, {0, 3}, {1, 3}};   // 5: a long L
        case Battleship: return {{0, 0}, {0, 1}, {0, 2}, {1, 1}};           // 4: a T
        case Cruiser:    return {{0, 0}, {0, 1}, {0, 2}};                   // 3: a straight line
        case Submarine:  return {{0, 0}, {1, 0}, {1, 1}};                   // 3: a corner
        case Destroyer:  return {{0, 0}, {0, 1}};                           // 2: a domino
        default:         return {};
    }
}

std::vector<std::pair<int, int>> shapeAt(int type, int rot) {
    auto cells = baseShape(type);
    if (cells.empty()) return {};
    const int turns = ((rot % 4) + 4) % 4;
    for (int t = 0; t < turns; t++) {
        int height = 0;
        for (const auto& c : cells) height = std::max(height, c.first + 1);
        for (auto& c : cells) {
            const int r = c.first, col = c.second;
            c.first = col;
            c.second = height - 1 - r;
        }
        int minR = 99, minC = 99;
        for (const auto& c : cells) { minR = std::min(minR, c.first); minC = std::min(minC, c.second); }
        for (auto& c : cells) { c.first -= minR; c.second -= minC; }
    }
    return cells;
}

std::vector<int> shipCells(const Ship& s) {
    std::vector<int> out;
    if (s.type < 0 || s.type >= kShipCount) return out;
    if (s.rot < 0 || s.rot > 3) return out;
    if (s.row < 0 || s.row >= kSize || s.col < 0 || s.col >= kSize) return out;
    for (const auto& c : shapeAt(s.type, s.rot)) {
        const int r = s.row + c.first, col = s.col + c.second;
        if (r < 0 || r >= kSize || col < 0 || col >= kSize) return {};
        out.push_back(cellIndex(r, col));
    }
    return out;
}

bool validFleet(const std::vector<Ship>& ships, std::string& why) {
    why.clear();
    if ((int)ships.size() != kShipCount) { why = "a fleet has exactly five ships"; return false; }
    bool seen[kShipCount] = {false, false, false, false, false};
    bool used[kCells] = {false};
    for (const Ship& s : ships) {
        if (s.type < 0 || s.type >= kShipCount) { why = "unknown ship type"; return false; }
        if (seen[s.type]) { why = "two ships of the same type"; return false; }
        seen[s.type] = true;
        if (s.rot < 0 || s.rot > 3) { why = "bad rotation"; return false; }
        const std::vector<int> cells = shipCells(s);
        if (cells.empty()) { why = "a ship runs off the board"; return false; }
        if ((int)cells.size() != kLen[s.type]) { why = "a ship has the wrong length"; return false; }
        for (int c : cells) {
            if (used[c]) { why = "two ships overlap"; return false; }
            used[c] = true;
        }
    }
    for (int t = 0; t < kShipCount; t++)
        if (!seen[t]) { why = "a ship type is missing"; return false; }
    return true;
}

Bits bitsOf(const std::vector<Ship>& ships) {
    Bits b{};
    for (const Ship& s : ships)
        for (int c : shipCells(s)) b[c] = 1;
    return b;
}

}  // namespace bb
