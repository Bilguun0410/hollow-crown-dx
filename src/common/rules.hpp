#pragma once
// Constants shared by the game and the server: tile size, world size and the
// hidden co-op world bosses (port of src/game/data/world-bosses.js).
//
// The server owns world-boss HP, position and attacks so every player fights
// the same boss; clients draw them and resolve attacks against their own hero.
// Both bosses have a Bond Shield: hits bounce off until two different players
// land a hit within bondWindowMs, which drops the shield for shieldDownMs.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>

namespace hc {

constexpr int ART_PX = 16;
constexpr int ART_SCALE = 3;
constexpr int TILE_SIZE = ART_PX * ART_SCALE;  // 48px on screen
constexpr int MAP_W = 104;
constexpr int MAP_H = 88;
constexpr int DEFAULT_PORT = 3000;
constexpr double kPI = 3.14159265358979323846;

struct WorldBossDef {
  const char* id;
  const char* name;
  const char* title;
  const char* texture;
  const char* condition;
  int hp, atk, def, speed, exp, gems, shards;
  uint32_t shotTint;
  // Where it appears (tiles) and how far (px) it may roam from there.
  double siteX, siteY, leash;
};

// hp and def are on the phase 3 scale (enemyStats at level 18); atk stays old-scale and the client converts it.
inline const WorldBossDef WORLD_BOSSES[] = {
    {"eclipse", "Eclipse Titan", "Herald of the Blood Moon", "titan",
     "During a Blood Moon, while two or more heroes roam the land", 38400, 42, 121, 72, 6000, 450, 20, 0xff3b4a, 80, 27, 420},
    {"bound", "The Bound Colossus", "Chained Beneath the Altar", "colossus",
     "When two heroes stand together on the Altar of Binding", 49000, 46, 139, 58, 8000, 550, 25, 0x6ff5ff, 84, 64, 380},
};
constexpr int WORLD_BOSS_COUNT = 2;

/** Altar of Binding, inclusive tile rect [x0, y0, x1, y1]. */
constexpr int ALTAR[4] = {83, 67, 85, 69};

inline const WorldBossDef* worldBossDef(const std::string& id) {
  for (const auto& b : WORLD_BOSSES)
    if (id == b.id) return &b;
  return nullptr;
}

namespace wb_rules {
constexpr int64_t bondWindowMs = 2500;   // two different heroes must hit within this window...
constexpr int64_t shieldDownMs = 7000;   // ...to drop the shield for this long
constexpr double hpPerExtraHero = 0.45;  // max HP grows 45% for each hero past the second
constexpr int64_t bloodMoonEveryMs = 20 * 60 * 1000;
constexpr int64_t bloodMoonRetryMs = 60 * 1000;  // not enough heroes online: try again soon
constexpr int bloodMoonMinHeroes = 2;
constexpr int64_t altarHoldMs = 3000;  // two heroes on the altar this long wakes the Colossus
constexpr int altarMinHeroes = 2;
constexpr int64_t cooldownMs = 10 * 60 * 1000;  // after a defeat before it can appear again
constexpr int64_t idleDespawnMs = 90 * 1000;    // nobody nearby for this long: it leaves
constexpr int maxHitDamage = 6000;              // sanity cap on a single reported hit
constexpr int64_t minHitIntervalMs = 90;        // per hero, per boss
constexpr int64_t tickMs = 100;
}  // namespace wb_rules

/** Max HP for a fight with `heroes` players nearby when it spawned. */
inline int worldBossHp(const WorldBossDef& d, int heroes) {
  return (int)std::lround(d.hp * (1 + wb_rules::hpPerExtraHero * std::max(0, heroes - 2)));
}

}  // namespace hc
