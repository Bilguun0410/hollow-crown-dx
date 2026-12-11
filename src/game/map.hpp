#pragma once
// The overworld, painted deterministically from a seed (port of
// src/game/world/map.js; the same seed draws the same map as the web game).
//
// Layout (tiles): the heartland is x 0-63, y 0-55. The Ashen Wastes lie east
// (x 64-103, y 0-43), Starfall Crater south-east (x 64-103, y 44-87) and
// Frostmere south (x 0-63, y 56-87), each behind a ridge with passes.
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "game/tiles.hpp"

namespace hc {

struct Rect4 {
  int x0, y0, x1, y1;  // inclusive tile rect
  bool contains(int x, int y) const { return x >= x0 && x <= x1 && y >= y0 && y <= y1; }
};

struct Region { const char* name; Rect4 rect; };
struct SpawnZone { const char* id; Rect4 rect; std::vector<std::pair<std::string, int>> monsters; };

/** Chest loot: `gear` is an equipment slot; the hero gets their own set's piece. */
struct Loot {
  std::string item, gear;
  int gems = 0, shards = 0, potion = 0, ether = 0;
};
struct ChestDef { std::string id; int x, y; Loot loot; };

/** openTile: what the doorway turns into once the fight is over. */
struct BossSite {
  std::string id;
  double x, y;
  Rect4 arena;
  std::vector<std::pair<int, int>> doors;
  std::string sealedUntil;
  int openTile = T::gateopen;
};

extern const std::vector<Region> REGIONS;
extern const std::vector<SpawnZone> SPAWN_ZONES;
extern const std::vector<ChestDef> CHESTS;
extern const std::vector<BossSite> BOSS_SITES;

/** The EXP Rush arena in the Eastern Wilds: fence line, inner floor, gate and totem (tiles). */
namespace rush_arena {
constexpr Rect4 FENCE{46, 46, 61, 53};
constexpr Rect4 INSIDE{47, 47, 60, 52};
constexpr int GATE_Y = 46, GATE_X0 = 50, GATE_X1 = 51;
constexpr int TOTEM_X = 53, TOTEM_Y = 48;
}  // namespace rush_arena

struct Spawn { std::string type, zone; int x, y; };

struct World {
  int width = MAP_W, height = MAP_H;
  std::vector<std::vector<int>> ids;  // [y][x] tile ids
  double startX = 32.5, startY = 40;
  int shrineX = 32, shrineY = 35;
  std::vector<Spawn> spawns;
  bool inMap(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
  bool walkable(int x, int y) const { return inMap(x, y) && !isSolidTile(ids[y][x]); }
};

World buildWorld(uint32_t seed = 1337);

/** Random tile in an inclusive rect, using `rand` (returns 0..1). */
void randomTileIn(const Rect4& r, const std::function<double()>& rand, int& x, int& y);

const char* regionAt(int tx, int ty);

}  // namespace hc
