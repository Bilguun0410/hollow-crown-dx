#pragma once
// Economy (phase 6, core systems doc): Gold, Essence, Element Shards, Job Seals;
// salvage and selling, Enhance, Reforge, sockets and Runes, crafting, Transmute,
// the potion flask, elixirs and the Gold sinks. Costs live here so the dev
// economy simulation (--econ-sim) prices things exactly as the game does.
#include <map>
#include <string>
#include <vector>

#include "game/items.hpp"

namespace hc {

using Cost = std::vector<std::pair<std::string, int>>;  // wallet or pouch key -> amount

struct ElixirDef {
  std::string id, name, desc;
  std::map<std::string, double> stats;  // flat adds (percent stats as fractions)
  std::map<std::string, double> pct;    // multipliers on base stats
  Cost cost;
};
const std::vector<ElixirDef>& elixirs();
const ElixirDef* elixir(const std::string& id);

namespace econ {
constexpr int ENHANCE_MAX = 10;
constexpr int FLASK_BASE = 3, FLASK_MAX = 5, TONIC_MAX = 2;
constexpr double FLASK_HEAL = 0.35, TONIC_MP = 0.40;  // of max, the flask over 2 s
constexpr int FLASK_KILLS = 10;                        // kills that refill one flask charge
constexpr int STASH_TAB = 50, STASH_TABS = 4;          // 50 slots a tab, 4 tabs = 200
constexpr int ELIXIR_MS = 10 * 60 * 1000;
constexpr int RUNE_SHARDS = 10;

/** "shard_fire", "rune_fire" */
std::string shardKey(const std::string& element);
std::string runeKey(const std::string& element);

// Salvage and selling
int salvageEssence(const ItemInst& it);
/** Element -> shards from its elemental affixes, set and Runes. */
std::map<std::string, int> salvageShards(const ItemInst& it);
int sellPrice(const ItemInst& it);
// Enhance (+3% main stats a level; a failure keeps the level and the item)
Cost enhanceCost(const ItemInst& it);
double enhanceChance(int fromLevel);
// Reforge one affix
Cost reforgeCost(const ItemInst& it);
// Sockets and Runes
int maxSockets(const ItemInst& it);
Cost socketCost(const ItemInst& it);  // "anyShard": Element Shards of any kind
Cost runeCost(const std::string& element);
// Crafting and Transmute
Cost craftCost(int rarity, int level);  // any rarity; Epic and above also cost Job Seals
Cost transmuteCost(int rarity, int ilvl);
// Gold sinks
Cost respecCost(int level, int timesPaid);
Cost stashTabCost(int tabsOwned);
Cost flaskCost(int maxNow);
}  // namespace econ

}  // namespace hc
