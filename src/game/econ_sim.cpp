// Dev economy check (phase 6): `hollow-crown --econ-sim [kills/min] [minutes]`.
// Plays a model player for two hours using the game's own monster tables, loot
// rolls and economy prices, and prints Gold income against Gold sinks.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "game/data.hpp"
#include "game/economy.hpp"
#include "game/items.hpp"
#include "game/state.hpp"
#include "game/util.hpp"

namespace hc {

int runEconSim(double killsPerMin, int minutes) {
  struct Ledger { double kills = 0, bosses = 0, sales = 0; } in;
  std::map<std::string, double> out;  // sink -> gold
  int level = 1;
  double exp = 0, gold = 0, essence = 0, essenceIn = 0, essenceOut = 0;
  int seals = 0, flaskMax = econ::FLASK_BASE, stashTabs = 1, deaths = 0;
  std::map<std::string, int> shards;
  std::map<std::string, ItemInst> worn;
  for (auto& b : {"sword", "coat"}) {
    ItemInst it = makeItem(b, 0, 1);
    worn[it.def().slot] = it;
  }
  std::vector<std::string> beaten;
  std::vector<const MonsterDef*> pool;
  int bossIdx = 0;
  double drops = 0, salvaged = 0, sold = 0, enhances = 0, crafted = 0, reforges = 0;
  auto spend = [&](const Cost& c, const char* what) {
    for (auto& [k, n] : c) {
      if (k == "gold" && gold < n) return false;
      if (k == "essence" && essence < n) return false;
      if (k == "seals" && seals < n) return false;
    }
    for (auto& [k, n] : c) {
      if (k == "gold") gold -= n, out[what] += n;
      if (k == "essence") essence -= n, essenceOut += n;
      if (k == "seals") seals -= n;
    }
    return true;
  };
  auto score = [](const ItemInst& it) { return it.rarity * 10 + it.ilvl / 5.0 + it.enhance * 1.5; };
  std::printf("min  lvl | gold in: kills  bosses  sales | gold out: total  (enh, craft, reforge, socket, flask, stash, respec, death, shop) | gold  essence  seals\n");
  for (int t = 1; t <= minutes; t++) {
    // area: the three strongest monster kinds at or below level + 2
    pool.clear();
    for (auto& [id, m] : MONSTERS)
      if (id != "dummy" && m.level <= level + 2) pool.push_back(&m);
    std::sort(pool.begin(), pool.end(), [](auto* a, auto* b) { return a->level > b->level; });
    if (pool.size() > 3) pool.resize(3);
    double kills = killsPerMin;
    for (int k = 0; k < (int)std::lround(kills); k++) {
      const MonsterDef& m = *pool[(size_t)between(0, (int)pool.size() - 1)];
      double g = between(m.drops.gemsMin, m.drops.gemsMax);
      gold += g, in.kills += g;
      exp += m.exp;
      if (!m.element.empty() && m.element != "physical" && rnd() < 0.2) shards[m.element]++;
      if (rnd() < 0.06) {
        DropCtx ctx;
        ctx.level = m.level, ctx.element = m.element;
        ItemInst it = rollItem(ctx);
        drops++;
        const std::string& slot = it.def().slot;
        bool usable = it.def().lock == "universal";
        if (usable && (!worn.count(slot) || score(it) > score(worn[slot]))) {
          if (worn.count(slot)) {
            essence += econ::salvageEssence(worn[slot]), essenceIn += econ::salvageEssence(worn[slot]);
            salvaged++;
          }
          worn[slot] = it;
        } else if (it.rarity <= 1) {
          essence += econ::salvageEssence(it), essenceIn += econ::salvageEssence(it), salvaged++;
        } else {
          gold += econ::sellPrice(it), in.sales += econ::sellPrice(it), sold++;
        }
      }
    }
    while (level < 100 && exp >= A::expToNext(level)) exp -= A::expToNext(level), level++;
    // a boss every 20 minutes (first clears give a Job Seal)
    if (t % 20 == 0 && !BOSS_ORDER.empty()) {
      const std::string& id = BOSS_ORDER[(size_t)std::min(bossIdx, (int)BOSS_ORDER.size() - 1)];
      int tier = (int)std::count(beaten.begin(), beaten.end(), id);
      MonsterDef b = bossForTier(id, tier);
      double g = (b.drops.gemsMin + b.drops.gemsMax) / 2.0;
      gold += g, in.bosses += g, exp += b.exp;
      if (!tier) seals++;
      beaten.push_back(id);
      bossIdx++;
      for (int k = 0; k < 2; k++) {
        DropCtx ctx;
        ctx.level = b.level, ctx.source = "boss", ctx.minRarity = k ? 1 : 3;
        ItemInst it = rollItem(ctx);
        const std::string& slot = it.def().slot;
        if (it.def().lock == "universal" && (!worn.count(slot) || score(it) > score(worn[slot]))) worn[slot] = it;
        else gold += econ::sellPrice(it), in.sales += econ::sellPrice(it), sold++;
      }
    }
    // a death every 30 minutes costs 10% of carried Gold
    if (t % 30 == 15) {
      double lost = std::floor(gold * 0.1);
      gold -= lost, out["death"] += lost, deaths++;
    }
    // a Stamina Draught every 15 minutes
    if (t % 15 == 0) spend({{"gold", 40}}, "shop");
    // ---- spending, in the order a player would care about. Bigger buys are saved for:
    // Enhance only uses Gold above what the next flask or craft needs.
    double reserve = 0;
    if (level >= 5 && flaskMax < econ::FLASK_MAX) {
      if (spend(econ::flaskCost(flaskMax), "flask")) flaskMax++;
      else reserve = econ::flaskCost(flaskMax)[0].second;
    }
    // Rare crafts for slots still empty or Common, once level 8+
    if (level >= 8 && !reserve)
      for (const char* slot : {"mainhand", "body", "head", "feet", "hands"}) {
        if (worn.count(slot) && worn[slot].rarity >= 2) continue;
        std::string base = slot == std::string("mainhand") ? "sword" : slot == std::string("body") ? "coat" : "";
        if (base.empty())
          for (auto& b : itemData().bases)
            if (b.slot == slot && b.lock == "universal" && b.drops) base = b.id;
        if (base.empty()) continue;
        Cost c = econ::craftCost(2, level);
        if (!spend(c, "craft")) {
          reserve = c[0].second;
          break;
        }
        worn[slot] = makeItem(base, 2, level);
        crafted++;
      }
    // Enhance the lowest worn piece, up to +7 (Essence past +5), with Gold above the reserve
    for (int pass = 0; pass < 3; pass++) {
      ItemInst* low = nullptr;
      for (auto& [slot, it] : worn)
        if (it.enhance < 7 && (!low || it.enhance < low->enhance)) low = &it;
      if (!low || gold - econ::enhanceCost(*low)[0].second < reserve || !spend(econ::enhanceCost(*low), "enhance")) break;
      enhances++;
      if (rnd() < econ::enhanceChance(low->enhance)) low->enhance++;
    }
    // a Reforge every 10 minutes on the weapon, a socket every 30
    if (t % 10 == 0 && worn.count("mainhand") && !worn["mainhand"].affixes.empty() &&
        spend(econ::reforgeCost(worn["mainhand"]), "reforge"))
      worn["mainhand"].reforges++, reforges++;
    if (t % 30 == 0 && worn.count("mainhand") && (int)worn["mainhand"].runes.size() < econ::maxSockets(worn["mainhand"])) {
      int any = 0;
      for (auto& [e, n] : shards) any += n;
      Cost c = econ::socketCost(worn["mainhand"]);
      if (any >= c[1].second && spend({c[0]}, "socket")) worn["mainhand"].runes.push_back("");
    }
    if (t >= 60 && stashTabs < 2 && spend(econ::stashTabCost(stashTabs), "stash")) stashTabs++;
    if (level > 30 && t == minutes / 2) spend(econ::respecCost(level, 0), "respec");
    if (t % 15 == 0) {
      double o = 0;
      for (auto& [k, v] : out) o += v;
      std::printf("%3d  %3d | %14.0f %7.0f %6.0f | %15.0f  (%.0f, %.0f, %.0f, %.0f, %.0f, %.0f, %.0f, %.0f, %.0f) | %5.0f  %6.0f  %d\n", t,
                  level, in.kills, in.bosses, in.sales, o, out["enhance"], out["craft"], out["reforge"], out["socket"], out["flask"],
                  out["stash"], out["respec"], out["death"], out["shop"], gold, essence, seals);
    }
  }
  double income = in.kills + in.bosses + in.sales, o = 0;
  for (auto& [k, v] : out) o += v;
  int avgEnh = 0;
  for (auto& [slot, it] : worn) avgEnh += it.enhance;
  std::printf("\nGold: earned %.0f, spent %.0f (%.0f%%), left %.0f\n", income, o, 100 * o / std::max(1.0, income), gold);
  std::printf("Essence: earned %.0f, spent %.0f, left %.0f\n", essenceIn, essenceOut, essence);
  std::printf("Gear drops %.0f (salvaged %.0f, sold %.0f), crafted %.0f, enhance tries %.0f, reforges %.0f, deaths %d\n", drops, salvaged, sold,
              crafted, enhances, reforges, deaths);
  std::printf("Worn: %zu pieces, average +%.1f; level %d\n", worn.size(), worn.empty() ? 0.0 : (double)avgEnh / worn.size(), level);
  return 0;
}

}  // namespace hc
