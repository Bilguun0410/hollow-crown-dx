#include "game/map.hpp"

#include <algorithm>
#include <cmath>
#include <set>

namespace hc {

const std::vector<Region> REGIONS = {
    {"Cinder Forge", {86, 3, 100, 16}},
    {"Ashen Wastes", {64, 0, 103, 43}},
    {"Rime Hollow", {4, 66, 19, 80}},
    {"Frostmere", {0, 56, 63, 87}},
    {"Altar of Binding", {76, 58, 92, 74}},
    {"Starfall Crater", {64, 44, 103, 87}},
    {"Sanctum of the Hollow King", {23, 2, 42, 15}},
    {"Mossback Ruins", {43, 2, 61, 27}},
    {"Whispering Woods", {2, 2, 20, 27}},
    {"Haunted Grove", {21, 2, 44, 26}},
    {"Mirror Lake", {2, 28, 20, 44}},
    {"Proving Grounds", {46, 46, 61, 53}},
    {"Eastern Wilds", {45, 28, 61, 53}},
    {"Southern Hedges", {2, 45, 44, 53}},
    {"Shrine Meadow", {21, 27, 44, 44}},
};

const std::vector<SpawnZone> SPAWN_ZONES = {
    // level bands per zone: enemies.cpp zoneBand()
    {"meadow", {21, 27, 44, 44}, {{"slime", 6}}},
    {"woods", {2, 2, 20, 27}, {{"bat", 5}, {"slime", 2}, {"cutthroat", 1}}},
    {"lake", {2, 28, 20, 44}, {{"slime", 3}, {"acolyte", 1}}},
    {"grove", {21, 16, 44, 26}, {{"skeleton", 3}, {"bat", 2}, {"brute", 1}, {"mender", 1}}},
    {"ruins", {43, 17, 61, 27}, {{"skeleton", 3}, {"brute", 1}, {"lantern", 1}, {"acolyte", 1}}},
    {"east", {45, 28, 61, 53}, {{"redslime", 4}, {"slime", 2}, {"cutthroat", 1}}},
    {"south", {2, 45, 44, 53}, {{"slime", 4}, {"redslime", 2}}},
    {"wastes", {66, 2, 102, 41}, {{"scorpion", 4}, {"imp", 3}, {"brute", 1}, {"plague", 1}, {"mender", 1}}},
    {"frost", {2, 58, 61, 86}, {{"wolf", 4}, {"wisp", 3}, {"acolyte", 1}, {"cutthroat", 1}, {"lantern", 1}}},
    {"crater", {66, 46, 102, 86}, {{"skeleton", 2}, {"imp", 2}, {"wisp", 1}, {"brute", 1}, {"plague", 1}, {"lantern", 1}, {"mender", 1}}},
};

static Loot loot(std::string gear, int gems = 0, int shards = 0, int potion = 0, int ether = 0) {
  Loot l;
  l.gear = std::move(gear);
  l.gems = gems, l.shards = shards, l.potion = potion, l.ether = ether;
  return l;
}

const std::vector<ChestDef> CHESTS = {
    {"woods", 8, 9, loot("boots")},
    {"island", 10, 36, loot("ring")},
    {"hedges", 32, 50, loot("belt")},
    {"ruins", 58, 21, loot("armor")},
    {"wilds", 56, 45, loot("hands", 30, 0, 2, 2)},
    {"grove", 24, 19, loot("head", 15, 3)},
    {"wastes", 70, 8, loot("", 80, 4, 2)},
    {"frost", 52, 82, loot("", 80, 4, 0, 2)},
    {"crater", 99, 84, loot("", 120, 6)},
};

const std::vector<BossSite> BOSS_SITES = {
    {"golem", 52.5, 9, {46, 4, 59, 15}, {{51, 16}, {52, 16}}, "", T::floor},
    {"wraith", 32.5, 7, {24, 3, 41, 14}, {{32, 15}, {33, 15}}, "golem", T::gateopen},
    {"pyre", 93, 9.5, {87, 4, 99, 15}, {{92, 16}, {93, 16}}, "", T::gateopen},
    {"rime", 12, 75, {5, 67, 18, 79}, {{11, 66}, {12, 66}}, "", T::gateopen},
};

// ------------------------------------------------------------------ randomness

namespace {

/** mulberry32, bit-for-bit the same as the JS version. */
struct Mulberry32 {
  uint32_t a;
  double operator()() {
    a += 0x6d2b79f5u;
    uint32_t t = a;
    t = (t ^ (t >> 15)) * (1u | t);
    t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
    return double(t ^ (t >> 14)) / 4294967296.0;
  }
};

struct ValueNoise {
  double cell;
  int gw, gh;
  std::vector<double> g;
  ValueNoise(Mulberry32& rng, double cell_) : cell(cell_) {
    gw = (int)std::ceil(MAP_W / cell) + 2;
    gh = (int)std::ceil(MAP_H / cell) + 2;
    g.resize((size_t)gw * gh);
    for (auto& v : g) v = rng();  // row-major, like Array.from(...)
  }
  double operator()(double x, double y) const {
    auto s = [](double t) { return t * t * (3 - 2 * t); };
    double fx = x / cell, fy = y / cell;
    int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
    double u = s(fx - x0), v = s(fy - y0);
    double a = g[y0 * gw + x0], b = g[y0 * gw + x0 + 1];
    double c = g[(y0 + 1) * gw + x0], d = g[(y0 + 1) * gw + x0 + 1];
    return a + (b - a) * u + (c - a) * v + (a - b - c + d) * u * v;
  }
};

// Terrain kinds that only exist before autotiling.
constexpr int WATER = 1000;
constexpr int PATH = 1001;
constexpr int FENCE_TILE = FENCE;

}  // namespace

void randomTileIn(const Rect4& r, const std::function<double()>& rand, int& x, int& y) {
  x = r.x0 + (int)std::floor(rand() * (r.x1 - r.x0 + 1));
  y = r.y0 + (int)std::floor(rand() * (r.y1 - r.y0 + 1));
}

const char* regionAt(int tx, int ty) {
  for (const auto& r : REGIONS)
    if (r.rect.contains(tx, ty)) return r.name;
  return "Wilderness";
}

World buildWorld(uint32_t seed) {
  Mulberry32 rng{seed};
  ValueNoise noise(rng, 5);
  ValueNoise fine(rng, 2.5);
  std::vector<std::vector<int>> grid(MAP_H, std::vector<int>(MAP_W, T::grass));
  auto inMap = [](int x, int y) { return x >= 0 && y >= 0 && x < MAP_W && y < MAP_H; };
  auto set = [&](int x, int y, int t) {
    if (inMap(x, y)) grid[y][x] = t;
  };
  auto get = [&](int x, int y) { return inMap(x, y) ? grid[y][x] : (int)T::tree; };
  auto each = [](Rect4 r, const std::function<void(int, int)>& fn) {
    for (int y = r.y0; y <= r.y1; y++)
      for (int x = r.x0; x <= r.x1; x++) fn(x, y);
  };
  auto fill = [&](Rect4 r, int t) { each(r, [&](int x, int y) { set(x, y, t); }); };
  auto inEllipse = [](int x, int y, double cx, double cy, double rx, double ry) {
    double a = (x + 0.5 - cx) / rx, b = (y + 0.5 - cy) / ry;
    return a * a + b * b <= 1;
  };

  // 1. Ground cover.
  each({0, 0, MAP_W - 1, MAP_H - 1}, [&](int x, int y) { set(x, y, rng() < 0.3 ? T::grass2 : T::grass); });

  // 2. Haunted grove + the darkened land around the sanctum.
  each({21, 2, 44, 27}, [&](int x, int y) {
    if (y >= 25 && rng() < (y - 24) / 4.0) return;  // dithered southern edge
    set(x, y, rng() < 0.3 ? T::darkgrass2 : T::darkgrass);
    double n = fine(x, y);
    if (n > 0.72) set(x, y, T::deadtree);
    else if (n > 0.62) set(x, y, T::darktall);
  });

  // 3. Whispering Woods (north-west) and the south-west thicket.
  auto forest = [&](Rect4 r, double density) {
    each(r, [&](int x, int y) {
      double n = noise(x, y) * 0.7 + fine(x, y) * 0.3;
      if (n > density) set(x, y, T::tree);
      else if (n > density - 0.1) set(x, y, T::tallgrass);
    });
  };
  forest({2, 2, 20, 27}, 0.46);
  forest({2, 45, 14, 53}, 0.5);

  // 4. Mirror Lake with its island.
  each({2, 28, 21, 45}, [&](int x, int y) {
    double wobble = (fine(x, y) - 0.5) * 1.6;
    if (inEllipse(x, y, 12, 36, 8.5 + wobble, 6.5 + wobble)) set(x, y, WATER);
  });
  each({7, 33, 13, 39}, [&](int x, int y) {
    if (inEllipse(x, y, 10, 36.5, 2.7, 2.3)) set(x, y, T::grass);
  });

  // 5. Meadow scatter.
  each({21, 28, 44, 44}, [&](int x, int y) {
    double r = rng();
    if (r < 0.05) set(x, y, T::flowers);
    else if (r < 0.07) set(x, y, T::bush);
    else if (r < 0.08) set(x, y, T::rock);
    else if (noise(x, y) > 0.72) set(x, y, T::tallgrass);
  });

  // 6. Eastern Wilds: heavy tall grass and boulders.
  each({45, 28, 61, 53}, [&](int x, int y) {
    double r = rng();
    if (noise(x, y) < 0.42) set(x, y, T::tallgrass);
    if (r < 0.035) set(x, y, T::rock);
    else if (r < 0.06) set(x, y, T::flowers);
  });

  // 7. Southern Hedges: bush rows with gaps, flowers everywhere.
  each({15, 45, 44, 53}, [&](int x, int y) {
    if (rng() < 0.08) set(x, y, T::flowers);
    if ((y == 46 || y == 53) && x % 7 != 3) set(x, y, T::bush);
  });

  // 8. Mossback Ruins + Golem arena.
  each({43, 17, 61, 27}, [&](int x, int y) {
    if (rng() < 0.18) set(x, y, T::floor);
  });
  for (int i = 0; i < 9; i++) {
    int x = 44 + (int)std::floor(rng() * 16);
    int y = 18 + (int)std::floor(rng() * 9);
    bool horizontal = rng() < 0.5;
    int len = 2 + (int)std::floor(rng() * 3);
    for (int k = 0; k < len; k++) set(horizontal ? x + k : x, horizontal ? y : y + k, T::wall);
  }
  fill({45, 3, 60, 16}, T::wall);
  fill({46, 4, 59, 15}, T::floor);
  for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{48, 6}, {57, 6}, {48, 13}, {57, 13}}) set(x, y, T::pillar);
  set(51, 16, T::floor);
  set(52, 16, T::floor);

  // 9. Sanctum of the Hollow King.
  fill({23, 2, 42, 15}, T::wall);
  fill({24, 3, 41, 14}, T::darkfloor);
  each({24, 3, 41, 14}, [&](int x, int y) {
    double d = std::hypot(x + 0.5 - 33, y + 0.5 - 8.5);
    if (d > 4.3 && d < 5.3) set(x, y, T::rune);
  });
  for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{26, 5}, {39, 5}, {26, 12}, {39, 12}}) set(x, y, T::pillar);
  set(32, 15, T::gate);
  set(33, 15, T::gate);

  // 10. Roads (2 tiles wide) and the shrine plaza.
  fill({32, 16, 33, 32}, PATH);  // north to the sanctum gate
  fill({21, 35, 29, 36}, PATH);  // west to the bridge
  fill({36, 35, 50, 36}, PATH);  // east
  fill({51, 17, 52, 36}, PATH);  // north-east to the golem arena
  fill({32, 39, 33, 47}, PATH);  // south
  fill({30, 33, 35, 38}, T::floor);
  set(32, 35, T::shrine);
  for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{30, 33}, {35, 33}, {30, 38}, {35, 38}}) set(x, y, T::pillar);
  for (int x = 13; x <= 22; x++)
    for (int y : {35, 36}) set(x, y, get(x, y) == WATER ? T::bridge : PATH);
  // Trail into the woods to the hidden chest clearing.
  fill({14, 23, 21, 24}, PATH);
  fill({14, 12, 15, 24}, PATH);
  fill({8, 11, 15, 12}, PATH);
  each({5, 6, 11, 11}, [&](int x, int y) {
    if (get(x, y) == T::tree) set(x, y, T::grass);
  });

  // 11. Chest nooks.
  each({30, 48, 35, 52}, [&](int x, int y) { set(x, y, T::grass); });
  for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{30, 49}, {30, 50}, {30, 51}, {31, 48}, {34, 48}, {35, 49}, {35, 50}, {35, 51}, {31, 52},
                      {32, 52}, {33, 52}, {34, 52}})
    set(x, y, T::bush);
  for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{55, 44}, {57, 44}, {55, 46}, {56, 46}, {57, 46}, {55, 45}}) set(x, y, T::bush);
  set(57, 45, T::grass);

  // 12. Expansion: ridges between regions, with passes.
  auto ridge = [&](Rect4 r, std::vector<int> tiles, std::vector<Rect4> passes) {
    each(r, [&](int x, int y) {
      for (const auto& p : passes)
        if (p.contains(x, y)) return;
      set(x, y, tiles[(x + y) % tiles.size()]);
    });
  };
  // east: heartland | Ashen Wastes and Starfall Crater
  ridge({62, 0, 65, 55}, {T::tree, T::obsidian}, {{62, 18, 65, 19}, {62, 35, 65, 36}});
  // south: heartland | Frostmere
  ridge({0, 54, 63, 57}, {T::tree, T::pine}, {{10, 54, 11, 57}, {44, 54, 45, 57}});
  // Ashen Wastes | Starfall Crater
  ridge({66, 42, 103, 45}, {T::obsidian, T::obsidian, T::cactus}, {{80, 42, 81, 45}, {96, 42, 97, 45}});
  // Frostmere | Starfall Crater
  ridge({62, 56, 65, 87}, {T::pine, T::obsidian}, {{62, 72, 65, 73}});

  // 13. Ashen Wastes: dunes of sand and ash, cacti, lava pools.
  each({66, 0, 103, 41}, [&](int x, int y) {
    double n = noise(x, y);
    double f = fine(x, y);
    set(x, y, n > 0.58 ? T::ash : rng() < 0.3 ? T::sand2 : T::sand);
    if (n > 0.74 && f > 0.45) set(x, y, T::lava);
    else if (n > 0.7) set(x, y, T::obsidian);
    else if (rng() < 0.035) set(x, y, T::cactus);
  });
  // Cinder Forge (Pyre Colossus arena)
  fill({86, 3, 100, 16}, T::wall);
  fill({87, 4, 99, 15}, T::darkfloor);
  for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{89, 6}, {97, 6}, {89, 13}, {97, 13}}) set(x, y, T::lava);
  set(92, 16, T::darkfloor);
  set(93, 16, T::darkfloor);
  // Eclipse field: open ground where the blood-moon Titan descends.
  each({72, 20, 88, 34}, [&](int x, int y) {
    if (inEllipse(x, y, 80.5, 27.5, 8, 7)) set(x, y, T::sand);
  });

  // 14. Frostmere: snowfields, pine woods and a frozen lake.
  each({0, 58, 61, 87}, [&](int x, int y) {
    double n = noise(x, y) * 0.7 + fine(x, y) * 0.3;
    set(x, y, rng() < 0.3 ? T::snow2 : T::snow);
    if (n > 0.6) set(x, y, T::pine);
  });
  each({20, 64, 42, 80}, [&](int x, int y) {
    double wobble = (fine(x, y) - 0.5) * 1.4;
    if (inEllipse(x, y, 31, 72, 10 + wobble, 6 + wobble)) set(x, y, T::ice);
  });
  // Rime Hollow (Rime Witch arena)
  fill({4, 66, 19, 80}, T::wall);
  fill({5, 67, 18, 79}, T::ice);
  for (auto [x, y] : std::initializer_list<std::pair<int, int>>{{7, 69}, {16, 69}, {7, 77}, {16, 77}}) set(x, y, T::pillar);
  set(11, 66, T::ice);
  set(12, 66, T::ice);

  // 15. Starfall Crater: scorched ground, an obsidian rim, the Altar of Binding.
  each({66, 46, 103, 87}, [&](int x, int y) {
    set(x, y, rng() < 0.3 ? T::darkgrass2 : noise(x, y) > 0.55 ? T::ash : T::darkgrass);
    if (fine(x, y) > 0.78) set(x, y, T::deadtree);
    else if (rng() < 0.02) set(x, y, T::obsidian);
  });
  each({70, 52, 98, 80}, [&](int x, int y) {
    double d = std::hypot(x + 0.5 - 84.5, y + 0.5 - 66.5);
    if (d < 11.5) set(x, y, T::darkfloor);
    if (d >= 11.5 && d < 13 && std::abs(y + 0.5 - 66.5) > 2 && std::abs(x + 0.5 - 84.5) > 2) set(x, y, T::obsidian);
    if (d > 7.3 && d < 8.3) set(x, y, T::rune);
  });
  fill({ALTAR[0], ALTAR[1], ALTAR[2], ALTAR[3]}, T::altar);

  // 16. Expansion roads.
  fill({53, 35, 93, 36}, PATH);  // east through the pass into the wastes
  fill({92, 17, 93, 36}, PATH);  // north to the Cinder Forge
  fill({80, 37, 81, 52}, PATH);  // south through the rim to the crater
  fill({44, 37, 45, 64}, PATH);  // south through the pass into Frostmere
  fill({11, 63, 45, 64}, PATH);  // west to Rime Hollow
  fill({11, 63, 12, 65}, PATH);
  fill({46, 72, 71, 73}, PATH);  // east through the pass to the crater
  fill({44, 64, 45, 73}, PATH);

  // 17. Tree border, a little ragged.
  each({0, 0, MAP_W - 1, MAP_H - 1}, [&](int x, int y) {
    int d = std::min({x, y, MAP_W - 1 - x, MAP_H - 1 - y});
    bool frozen = y >= 56 && x < 64;
    if (d < 2 || (d < 3 && fine(x, y) > 0.55))
      set(x, y, get(x, y) == WATER ? WATER : x >= 64 ? T::obsidian : frozen ? T::pine : T::tree);
  });

  // 18. DX: the Proving Grounds, a fenced arena for the EXP Rush.
  {
    namespace RA = rush_arena;
    const Rect4& f = RA::FENCE;
    each(f, [&](int x, int y) {
      bool edge = x == f.x0 || x == f.x1 || y == f.y0 || y == f.y1;
      set(x, y, edge ? FENCE_TILE : (x * 7 + y * 3) % 5 == 0 ? T::grass2 : T::grass);
    });
    for (int x = RA::GATE_X0; x <= RA::GATE_X1; x++) {
      set(x, RA::GATE_Y, T::grass);       // the way in
      set(x, RA::GATE_Y - 1, T::grass2);  // and a clear step in front of it
    }
  }

  // 19. Keep landmarks walkable.
  for (const auto& c : CHESTS) {
    int t = get(c.x, c.y);
    bool solid = t != WATER && t != PATH && isSolidTile(t);
    if (solid || t == WATER) set(c.x, c.y, c.x >= 64 ? T::ash : c.y >= 56 ? T::snow : T::grass);
  }
  each({29, 37, 36, 41}, [&](int x, int y) {
    int t = get(x, y);
    if (t == T::bush || t == T::rock || t == T::tallgrass) set(x, y, T::grass);
  });

  // ---- Autotile into ids.
  auto mask = [&](int x, int y, const std::function<bool(int, int)>& differs) {
    return (differs(x, y - 1) ? EDGE::N : 0) | (differs(x + 1, y) ? EDGE::E : 0) | (differs(x, y + 1) ? EDGE::S : 0) |
           (differs(x - 1, y) ? EDGE::W : 0);
  };
  auto pathlike = [](int t) {
    return t == PATH || t == T::floor || t == T::shrine || t == T::bridge || t == T::gate || t == T::gateopen;
  };
  World w;
  w.ids.assign(MAP_H, std::vector<int>(MAP_W, 0));
  for (int y = 0; y < MAP_H; y++) {
    for (int x = 0; x < MAP_W; x++) {
      int t = grid[y][x];
      if (t == WATER) {
        w.ids[y][x] = WATER_BASE + mask(x, y, [&](int nx, int ny) {
                        int n = get(nx, ny);
                        return n != WATER && n != T::bridge;
                      });
      } else if (t == PATH) {
        w.ids[y][x] = PATH_BASE + mask(x, y, [&](int nx, int ny) { return !pathlike(get(nx, ny)); });
      } else {
        w.ids[y][x] = t;
      }
    }
  }

  // Initial monster placements (the game re-rolls respawns from the same zones).
  std::function<double()> r = [&] { return rng(); };
  for (const auto& zone : SPAWN_ZONES) {
    for (const auto& [type, count] : zone.monsters) {
      for (int i = 0, tries = 0; i < count && tries < 500; tries++) {
        int px, py;
        randomTileIn(zone.rect, r, px, py);
        if (!w.walkable(px, py) || std::hypot(px - w.startX, py - w.startY) < 7) continue;
        if (rush_arena::FENCE.contains(px, py)) continue;  // the arena belongs to the shadows
        w.spawns.push_back({type, zone.id, px, py});
        i++;
      }
    }
  }
  return w;
}

}  // namespace hc
