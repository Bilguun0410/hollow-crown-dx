#pragma once
// Tile ids, identical to src/game/world/tiles.js so the generated tileset
// (assets/generated/tiles.png, 8 columns of 48px tiles) lines up.
#include "common/rules.hpp"

namespace hc {

constexpr int TILESET_COLUMNS = 8;

namespace T {
enum : int {
  grass, grass2, flowers, tallgrass, bush, tree, deadtree, rock,
  darkgrass, darkgrass2, darktall, wall, floor, darkfloor, rune, pillar,
  shrine, gate, gateopen, bridge,
  // Ashen Wastes
  sand, sand2, ash, cactus, lava, obsidian,
  // Frostmere
  snow, snow2, pine, ice,
  // Starfall Crater
  altar,
  COUNT_BASE,
};
}  // namespace T

// Autotiled terrain: 16 variants each, indexed by a NESW bitmask of
// "neighbour is a different terrain" (N=1, E=2, S=4, W=8).
constexpr int WATER_BASE = T::COUNT_BASE;
constexpr int PATH_BASE = WATER_BASE + 16;
constexpr int TILE_COUNT = PATH_BASE + 16;
// Hollow Crown DX additions (tools/gen_dx_assets.py): a wooden fence and the
// sealed gate of the EXP Rush arena.
constexpr int FENCE = TILE_COUNT;          // 63
constexpr int RUSH_GATE = TILE_COUNT + 1;  // 64
namespace EDGE { enum : int { N = 1, E = 2, S = 4, W = 8 }; }

inline bool isWaterId(int id) { return id >= WATER_BASE && id < WATER_BASE + 16; }

inline bool isSolidTile(int id) {
  switch (id) {
    case T::bush: case T::tree: case T::deadtree: case T::rock: case T::wall: case T::pillar:
    case T::gate: case T::cactus: case T::lava: case T::obsidian: case T::pine:
    case FENCE: case RUSH_GATE:
      return true;
    default:
      return isWaterId(id);
  }
}

/** Tiles the sword can cut -> what they leave behind (-1: not cuttable). */
inline int cutResult(int id) {
  switch (id) {
    case T::tallgrass: return T::grass2;
    case T::bush: return T::grass2;
    case T::darktall: return T::darkgrass2;
    case T::cactus: return T::sand2;
    default: return -1;
  }
}

}  // namespace hc
