#include "game/economy.hpp"

#include <algorithm>
#include <cmath>

#include "game/elements.hpp"
#include "game/sfx.hpp"
#include "game/state.hpp"
#include "game/util.hpp"

namespace hc {

const std::vector<ElixirDef>& elixirs() {
  static const std::vector<ElixirDef> E = {
      {"elixir_might", "Elixir of Might", "+10% Attack and Magic Attack for 10 min.", {{"atkPct", 0.10}, {"matkPct", 0.10}}, {},
       {{"gold", 250}, {"essence", 12}}},
      {"elixir_iron", "Elixir of Iron", "+15% Defense and Resistance for 10 min.", {}, {{"def", 0.15}, {"res", 0.15}},
       {{"gold", 250}, {"essence", 12}}},
      {"elixir_fortune", "Elixir of Fortune", "+30% Gold Find and +20% Find for 10 min.", {{"gemBoost", 0.30}, {"dropBoost", 0.20}},
       {}, {{"gold", 400}, {"essence", 20}}},
  };
  return E;
}
const ElixirDef* elixir(const std::string& id) {
  for (auto& e : elixirs())
    if (e.id == id) return &e;
  return nullptr;
}

namespace econ {
namespace {
// by rarity: Common, Uncommon, Rare, Epic, Legendary, Mythic, Primordial
constexpr int SALVAGE[] = {2, 4, 8, 16, 32, 60, 120};
constexpr int SELL[] = {1, 2, 4, 8, 16, 30, 60};
constexpr double ENH_MULT[] = {1, 1.2, 1.5, 2, 3, 4, 5};
int rar(const ItemInst& it) { return std::clamp(it.rarity, 0, 6); }
std::string elementOf(const std::string& stat) {
  for (const char* e : {"physical", "fire", "water", "wind", "lightning", "earth", "light", "dark"}) {
    std::string el = e;
    if (stat == el + "Dmg" || stat == el + "Res") return el;
  }
  return "";
}
}  // namespace

std::string shardKey(const std::string& element) { return "shard_" + element; }
std::string runeKey(const std::string& element) { return "rune_" + element; }

int salvageEssence(const ItemInst& it) {
  double e = SALVAGE[rar(it)] * (1 + it.ilvl / 30.0);
  e += it.enhance * (1 + rar(it));  // part of what Enhance cost comes back
  return std::max(1, (int)std::lround(e));
}

std::map<std::string, int> salvageShards(const ItemInst& it) {
  std::map<std::string, int> out;
  int n = 1 + rar(it) / 2;
  for (auto& [k, v] : it.affixes) {
    std::string el = elementOf(k);
    if (!el.empty() && el != "physical") out[el] += n;
  }
  if (const SetDef* s = itemData().set(it.set); s && !s->element.empty()) out[s->element] += n;
  return out;
}

int sellPrice(const ItemInst& it) {
  return (int)std::lround((3 + it.ilvl) * SELL[rar(it)] * (1 + 0.1 * it.enhance));
}

Cost enhanceCost(const ItemInst& it) {
  int lvl = it.enhance;
  Cost c{{"gold", (int)std::lround((20 + 3 * it.ilvl) * ENH_MULT[rar(it)] * std::pow(1.3, lvl))}};
  if (lvl >= 5) c.push_back({"essence", (lvl - 4) * (2 + 2 * rar(it))});  // past +5 needs Essence
  return c;
}

double enhanceChance(int fromLevel) {
  static const double C[] = {1, 1, 1, 1, 1, 0.85, 0.70, 0.55, 0.40, 0.30};
  return fromLevel < 0 || fromLevel >= ENHANCE_MAX ? 0 : C[fromLevel];
}

Cost reforgeCost(const ItemInst& it) {
  return {{"gold", 10 * it.ilvl + 20}, {"essence", (5 + 3 * rar(it)) * (1 << std::min(it.reforges, 6))}};
}

int maxSockets(const ItemInst& it) {
  const std::string& slot = it.def().slot;
  if (slot == "relic") return 0;
  int n = slot == "mainhand" || slot == "body" ? 2 : 1;
  if (rar(it) >= 3) n++;
  return std::min(3, n);
}

Cost socketCost(const ItemInst& it) {
  int n = (int)it.runes.size();
  return {{"gold", 60 * (n + 1) + 5 * it.ilvl}, {"anyShard", 6 * (n + 1)}};
}

Cost runeCost(const std::string& element) { return {{shardKey(element), RUNE_SHARDS}, {"essence", 12}}; }

Cost craftCost(int rarity, int level) {
  // Essence always costs more than salvaging the result gives back.
  switch (std::clamp(rarity, 0, 6)) {
    case 0: return {{"gold", 10 * level + 50}, {"essence", 5 + level / 10}};
    case 1: return {{"gold", 20 * level + 100}, {"essence", 10 + level / 5}};
    case 2: return {{"gold", 40 * level + 200}, {"essence", 15 + level / 2}};
    case 3: return {{"gold", 120 * level + 800}, {"essence", 60 + 2 * level}, {"seals", 1}};
    case 4: return {{"gold", 300 * level + 2500}, {"essence", 150 + 4 * level}, {"seals", 3}};
    case 5: return {{"gold", 700 * level + 6000}, {"essence", 400 + 8 * level}, {"seals", 6}};
    default: return {{"gold", 1500 * level + 15000}, {"essence", 1000 + 15 * level}, {"seals", 12}};
  }
}

Cost transmuteCost(int rarity, int ilvl) { return {{"gold", (20 + 5 * ilvl) * (1 + rarity)}}; }

Cost respecCost(int level, int timesPaid) { return {{"gold", (int)std::lround(40.0 * level * (1 + 0.5 * timesPaid))}}; }

Cost stashTabCost(int tabsOwned) {
  static const int C[] = {0, 1500, 4000, 10000};
  return {{"gold", C[std::clamp(tabsOwned, 0, 3)]}};
}

Cost flaskCost(int maxNow) { return {{"gold", maxNow <= FLASK_BASE ? 600 : 1500}}; }
}  // namespace econ

// ------------------------------------------------------------------ actions

namespace A {
namespace {
int have(const std::string& key) {
  auto& s = S();
  if (key == "anyShard") {  // any Element Shards
    int n = 0;
    for (auto& [k, v] : s.mats)
      if (k.rfind("shard_", 0) == 0) n += v;
    return n;
  }
  if (s.wallet.count(key)) return s.wallet[key];
  return s.mats[key];
}

void take(const std::string& key, int n) {
  auto& s = S();
  if (key == "anyShard") {  // from the kinds you hold most of
    while (n > 0) {
      std::string best;
      for (auto& [k, v] : s.mats)
        if (k.rfind("shard_", 0) == 0 && v > 0 && (best.empty() || v > s.mats[best])) best = k;
      if (best.empty()) return;
      s.mats[best]--, n--;
    }
    return;
  }
  if (key == "gold") s.counters.goldSpent += n;
  if (s.wallet.count(key)) s.wallet[key] -= n;
  else s.mats[key] -= n;
}

/** Finds an item the hero holds: worn, bag or stash. */
ItemInst* find(int64_t uid, bool* worn = nullptr, std::vector<ItemInst>** list = nullptr) {
  auto& s = S();
  for (auto& [slot, it] : s.worn)
    if (it.uid == uid) {
      if (worn) *worn = true;
      return &it;
    }
  for (auto* l : {&s.pack, &s.stash})
    for (auto& it : *l)
      if (it.uid == uid) {
        if (worn) *worn = false;
        if (list) *list = l;
        return &it;
      }
  return nullptr;
}

void removeFrom(std::vector<ItemInst>& list, int64_t uid) {
  list.erase(std::remove_if(list.begin(), list.end(), [&](const ItemInst& it) { return it.uid == uid; }), list.end());
}

/** Legendary and above always carry a unique effect. */
void rollUnique(ItemInst& it) {
  const auto& U = itemData().uniques;
  if (it.rar().unique && !U.empty()) it.unique = U[(size_t)between(0, (int)U.size() - 1)].id;
}

void changedWorn(bool worn) {
  if (worn) clampHeroVitals();
  saveSoon();
}
}  // namespace

bool canPay(const Cost& c) {
  for (auto& [k, n] : c)
    if (have(k) < n) return false;
  return true;
}
int holding(const std::string& key) { return have(key); }

bool pay(const Cost& c) {
  if (!canPay(c)) {
    sfx::error();
    return false;
  }
  for (auto& [k, n] : c) take(k, n);
  return true;
}

void addMat(const std::string& key, int n) {
  if (n <= 0) return;
  S().mats[key] += n;
  saveSoon();
}

void gainSalvage(const ItemInst& it) {
  auto& s = S();
  int e = econ::salvageEssence(it);
  s.wallet["essence"] += e;
  for (auto& [el, n] : econ::salvageShards(it)) s.mats[econ::shardKey(el)] += n;
  for (auto& r : it.runes)
    if (!r.empty()) s.mats[econ::runeKey(r)]++;  // socketed Runes come back
  s.counters.salvaged++;
}

bool salvageItem(int64_t uid) {
  bool worn = false;
  std::vector<ItemInst>* list = nullptr;
  ItemInst* it = find(uid, &worn, &list);
  if (!it || worn || !list) return false;
  ItemInst copy = *it;
  gainSalvage(copy);
  removeFrom(*list, uid);
  sfx::coin();
  saveSoon();
  return true;
}

int salvageItems(const std::vector<int64_t>& uids) {
  auto& pack = S().pack;
  int n = 0;
  for (int64_t uid : uids) {
    auto it = std::find_if(pack.begin(), pack.end(), [&](const ItemInst& i) { return i.uid == uid; });
    if (it == pack.end()) continue;
    gainSalvage(*it);
    pack.erase(it);
    n++;
  }
  if (n) sfx::coin(), saveSoon();
  return n;
}

bool sellItem(int64_t uid) {
  bool worn = false;
  std::vector<ItemInst>* list = nullptr;
  ItemInst* it = find(uid, &worn, &list);
  if (!it || worn || !list) return false;
  int g = econ::sellPrice(*it);
  removeFrom(*list, uid);
  addCurrency("gold", g);
  S().counters.goldFromSales += g;
  sfx::coin();
  return true;
}

namespace {
bool bulkSalvages(const ItemInst& it) { return autoSalvages(it) && it.enhance == 0; }
}  // namespace

int bagSalvageCount() {
  const auto& pack = S().pack;
  return (int)std::count_if(pack.begin(), pack.end(), bulkSalvages);
}

int salvageBag() {
  auto& s = S();
  int n = 0;
  for (size_t i = 0; i < s.pack.size();) {
    const ItemInst& it = s.pack[i];
    if (bulkSalvages(it)) {
      gainSalvage(it);
      s.pack.erase(s.pack.begin() + (long)i);
      n++;
    } else {
      i++;
    }
  }
  if (n) sfx::coin(), saveSoon();
  return n;
}

bool autoSalvages(const ItemInst& it) {
  // Uniques are not exempt: every Legendary and Mythic that isn't a set piece has one.
  return it.rarity >= 0 && it.rarity <= AUTO_SALVAGE_MAX && (S().autoSalvage >> it.rarity & 1) && it.set.empty() && it.relic.empty();
}

int enhanceItem(int64_t uid) {
  bool worn = false;
  ItemInst* it = find(uid, &worn);
  if (!it || it->enhance >= econ::ENHANCE_MAX) return -1;
  if (!pay(econ::enhanceCost(*it))) return -1;
  bool ok = rnd() < econ::enhanceChance(it->enhance);
  if (ok) it->enhance++;
  S().counters.enhances++;
  ok ? sfx::levelUp() : sfx::error();
  changedWorn(worn);
  return ok ? 1 : 0;
}

bool reforgeItem(int64_t uid, size_t affix) {
  bool worn = false;
  ItemInst* it = find(uid, &worn);
  if (!it || affix >= it->affixes.size()) return false;
  std::vector<std::string> keep;
  for (size_t i = 0; i < it->affixes.size(); i++)
    if (i != affix) keep.push_back(it->affixes[i].first);
  keep.push_back(it->affixes[affix].first);  // never the same stat again
  auto roll = rollAffix(*it, keep);
  if (roll.first.empty()) return false;
  if (!pay(econ::reforgeCost(*it))) return false;
  it->affixes[affix] = roll;
  it->reforges++;
  sfx::coin();
  changedWorn(worn);
  return true;
}

bool addSocket(int64_t uid) {
  bool worn = false;
  ItemInst* it = find(uid, &worn);
  if (!it || (int)it->runes.size() >= econ::maxSockets(*it)) return false;
  if (!pay(econ::socketCost(*it))) return false;
  it->runes.push_back("");
  sfx::coin();
  changedWorn(worn);
  return true;
}

bool socketRune(int64_t uid, size_t socket, const std::string& element) {
  bool worn = false;
  ItemInst* it = find(uid, &worn);
  if (!it || socket >= it->runes.size() || have(econ::runeKey(element)) <= 0) return false;
  S().mats[econ::runeKey(element)]--;
  it->runes[socket] = element;  // a Rune already there shatters
  sfx::coin();
  changedWorn(worn);
  return true;
}

bool craftRune(const std::string& element) {
  if (!pay(econ::runeCost(element))) return false;
  S().mats[econ::runeKey(element)]++;
  sfx::coin();
  saveSoon();
  return true;
}

bool craftItem(const std::string& baseId, int rarity) {
  auto& s = S();
  const ItemBase* b = itemData().base(baseId);
  if (!b || !b->drops || !itemFindable(*b, s.discovered) || b->slot == "relic" || (int)s.pack.size() >= PACK_SIZE) return false;
  const auto& R = itemData().rarities;
  if (rarity < 0 || rarity >= (int)R.size() || s.hero.level < R[(size_t)rarity].minLevel) return false;
  if (!pay(econ::craftCost(rarity, s.hero.level))) return false;
  ItemInst it = makeItem(baseId, rarity, s.hero.level);
  rollUnique(it);
  s.pack.push_back(it);
  s.counters.crafted++;
  toast("Crafted " + itemName(it), "item", "assets/items/icons/" + b->icon + ".png", it.rar().name + " " + slotName(b->slot));
  sfx::chest();
  saveSoon();
  return true;
}

bool transmute(const std::vector<int64_t>& uids) {
  auto& s = S();
  if (uids.size() != 3) return false;
  std::vector<ItemInst> in;
  for (auto uid : uids) {
    auto p = std::find_if(s.pack.begin(), s.pack.end(), [&](const ItemInst& it) { return it.uid == uid; });
    if (p == s.pack.end()) return false;
    in.push_back(*p);
  }
  int r = in[0].rarity, ilvl = 1;
  for (auto& it : in) {
    if (it.rarity != r || !it.relic.empty()) return false;
    ilvl = std::max(ilvl, it.ilvl);
  }
  const auto& R = itemData().rarities;
  int to = r + 1;
  if (to >= (int)R.size() || ilvl < R[(size_t)to].minLevel) return false;
  if (!pay(econ::transmuteCost(r, ilvl))) return false;
  for (auto uid : uids) removeFrom(s.pack, uid);
  std::vector<const ItemBase*> bases;
  for (auto& b : itemData().bases)
    if (b.drops && b.slot != "relic" && itemFindable(b, s.discovered)) bases.push_back(&b);
  ItemInst out = makeItem(bases[(size_t)between(0, (int)bases.size() - 1)]->id, to, ilvl);
  rollUnique(out);
  s.pack.push_back(out);
  toast("Transmuted into " + itemName(out), "item", "assets/items/icons/" + out.def().icon + ".png", out.rar().name);
  sfx::chest();
  saveSoon();
  return true;
}

bool craftElixir(const std::string& id) {
  const ElixirDef* e = elixir(id);
  if (!e || !pay(e->cost)) return false;
  S().bag[id]++;
  sfx::coin();
  saveSoon();
  return true;
}

bool drinkElixir(const std::string& id) {
  auto& s = S();
  if (!elixir(id) || s.bag[id] <= 0) return false;
  s.bag[id]--;
  s.elixir = id;  // one at a time: a new one replaces the old
  s.elixirUntil = now() + econ::ELIXIR_MS;
  clampHeroVitals();
  sfx::drink();
  saveSoon();
  return true;
}

int stashSize() { return econ::STASH_TAB * std::clamp(S().stashTabs, 1, econ::STASH_TABS); }

void refillFlasks() {
  auto& s = S();
  s.bag["potion"] = s.flaskMax;
  s.bag["ether"] = econ::TONIC_MAX;
}

void tickFlask(double dt) {
  auto& s = S();
  if (s.flaskHealLeft <= 0) return;
  double amt = std::min(s.flaskHealLeft, s.flaskHealRate * dt);
  s.flaskHealLeft -= amt;
  heal(amt);
}

void killRewards(const std::string& element, bool boss) {
  auto& s = S();
  if (++s.flaskKills >= econ::FLASK_KILLS) {
    s.flaskKills = 0;
    if (s.bag["potion"] < s.flaskMax) s.bag["potion"]++;
  }
  if (!element.empty() && element != "physical") {
    int n = boss ? between(3, 5) : rnd() < 0.2 ? 1 : 0;
    if (n) addMat(econ::shardKey(element), n);
  }
}

}  // namespace A
}  // namespace hc
