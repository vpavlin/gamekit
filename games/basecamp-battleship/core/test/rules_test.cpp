// Basecamp Battleship rules tests: the fleet and bits, no network, no keys.
#include "../src/bb.h"
#include <cstdio>
#include <string>

using namespace bb;
using namespace std;

static int fails = 0;
static void check(const char* what, bool ok) {
    if (!ok) { printf("  FAIL %s\n", what); fails++; }
    else printf("  ok   %s\n", what);
}

int main() {
    check("board is 10x10 with 100 cells", kSize == 10 && kCells == 100);
    check("five ship types with lengths 5,4,3,3,2",
          kShipCount == 5 && kLen[0] == 5 && kLen[1] == 4 && kLen[2] == 3 && kLen[3] == 3 && kLen[4] == 2);
    check("the fleet has 17 ship cells", kShipCells == 17);

    // shapes and rotations
    check("Carrier is the 5-cell L shape", baseShape(Carrier).size() == 5);
    check("Battleship is the 4-cell T shape", baseShape(Battleship).size() == 4);
    check("the other ships are 3,3,2 cells", baseShape(Cruiser).size() == 3 && baseShape(Submarine).size() == 3 && baseShape(Destroyer).size() == 2);
    bool allRot = true;
    for (int t = 0; t < kShipCount; t++) {
        for (int r = 0; r < 4; r++) {
            auto sh = shapeAt(t, r);
            if ((int)sh.size() != kLen[t]) allRot = false;
            int minR = 9, minC = 9;
            for (auto& c : sh) { minR = std::min(minR, c.first); minC = std::min(minC, c.second); }
            if (minR != 0 || minC != 0) allRot = false;
            for (int j = 0; j < (int)sh.size() && allRot; j++)
                for (int k = j + 1; k < (int)sh.size(); k++)
                    if (sh[j] == sh[k]) allRot = false;
        }
    }
    check("every ship type keeps its cell count in all four rotations, normalised, distinct", allRot);
    check("rotating the T changes its cells", shapeAt(Battleship, 0) != shapeAt(Battleship, 1));
    check("rot 4 and -1 are invalid", shipCells({Carrier, 0, 0, 4}).empty() && shipCells({Carrier, 0, 0, -1}).empty());
    Ship c0{Carrier, 0, 0, 0};
    auto cc = shipCells(c0);
    check("Carrier rot 0 on (0,0) has cells (0,0),(0,3),(1,3)", cc.size() == 5 && cc[0] == cellIndex(0,0) && cc[3] == cellIndex(0,3) && cc[4] == cellIndex(1,3));
    check("a ship off the board has no cells", shipCells({Carrier, 0, 8, 0}).empty());
    check("a rotated Carrier off the bottom has no cells", shipCells({Carrier, 9, 0, 3}).empty());

    // legal fleet (all rot 0: shapes fit)
    vector<Ship> fleet = {
        {Carrier, 0, 0, 0},     // rows 0-1
        {Battleship, 2, 0, 0},  // rows 2-3
        {Cruiser, 4, 3, 0},     // row 4, cols 3..5
        {Submarine, 6, 5, 0},   // rows 6-7, cols 5-6
        {Destroyer, 9, 7, 0},   // row 9, cols 7-8
    };
    string why;
    check("a legal fleet validates", validFleet(fleet, why));
    Bits bits = bitsOf(fleet);
    int n = 0; for (int i = 0; i < kCells; i++) n += bits[i] ? 1 : 0;
    check("the legal fleet bits have 17 ship cells", n == 17);

    // invalid fleets
    {
        auto f = fleet; f[0].col = 7;   // runs off the right
        check("a ship running off the board is refused", !validFleet(f, why));
        auto g = fleet; g[1].row = 0;   // overlaps the Carrier at (0,0)
        check("overlapping ships are refused", !validFleet(g, why));
        auto d = fleet; d[1].type = 0;  // duplicate type
        check("a duplicate ship type is refused", !validFleet(d, why));
        auto m = fleet; m.pop_back();
        check("a fleet with four ships is refused", !validFleet(m, why));
        auto l = fleet; l[4].type = 9;
        check("an unknown ship type is refused", !validFleet(l, why));
        auto r = fleet; r[0].rot = 4;
        check("a bad rotation is refused", !validFleet(r, why));
    }

    // cell helpers round-trip
    bool roundTrip = true;
    for (int i = 0; i < kCells; i++)
        if (cellIndex(cellRow(i), cellCol(i)) != i) roundTrip = false;
    check("cellIndex round-trips with row/col", roundTrip);

    printf(fails == 0 ? "  PASS — all battleship rules checks\n" : "  %d FAILED\n", fails);
    return fails == 0 ? 0 : 1;
}
