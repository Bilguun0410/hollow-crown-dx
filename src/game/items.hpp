#pragma once
// Equipment (phase 5, core systems doc): 9 slots, weapon and armor types, 7 rarities,
// affixes, the 4 lock levels, Relics (Job Cores) and set bonuses. Data: assets/data/items.json.
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

namespace hc {

struct Build;

struct ItemBase {
  std::string id, name, slot, attribute, basic, weight, lock, icon;
  int hands = 1;
  bool drops = true;
  double atkSpeed = 0;
  std::map<std::string, double> main;
  bool weapon() const { return slot == "mainhand"; }
  bool ranged() const { return basic == "bolt" || basic == "arrow" || basic == "wave" || basic == "shell"; }
};
struct RarityDef {
  std::string id, name, from;
  uint32_t color = 0xffffff;
  int affixes = 0, minLevel = 0;
  double base = 1, weight = 1;
  bool unique = false, topRoll = false;
};
struct AffixDef { std::string stat; double min, max; bool avg = false; std::vector<std::string> slots; };
struct SetDef {
  std::string id, name, family, element, archetype, two, four;
  std::map<std::string, double> twoStats;
};
struct RelicDef { std::string id, job, name, text; };
struct UniqueDef { std::string id, text, flag; std::map<std::string, double> stats; };

struct ItemData {
  std::vector<std::pair<std::string, std::string>> slots;  // id, label
  std::vector<ItemBase> bases;
  std::vector<RarityDef> rarities;
  std::vector<AffixDef> affixes;
  std::vector<std::string> ringStats, avgStats;
  std::map<std::string, std::pair<std::vector<std::string>, std::string>> proficiency;  // class -> weapons, armor
  std::vector<UniqueDef> uniques;
  std::vector<SetDef> sets;
  std::vector<RelicDef> relics;
  std::map<std::string, std::vector<std::string>> starter;
  const ItemBase* base(const std::string& id) const;
  const SetDef* set(const std::string& id) const;
  const RelicDef* relic(const std::string& id) const;
  const UniqueDef* unique(const std::string& id) const;
};
const ItemData& itemData();
const char* slotName(const std::string& slot);

/** One piece of gear. Stats are rolled once, as final numbers. */
struct ItemInst {
  int64_t uid = 0;
  std::string base;
  int rarity = 0, ilvl = 1;
  std::map<std::string, double> main;
  std::vector<std::pair<std::string, double>> affixes;  // elemental ones carry the element: fireDmg, waterRes
  std::string set, unique, relic;
  // phase 6 (economy): Enhance level (+3% main stats each), Reforge count (cost doubles),
  // socket count and the Rune element in each socket ("" = empty)
  int enhance = 0, reforges = 0;
  std::vector<std::string> runes;
  // phase 9 (trading): bound after its one trade (Epic/Legendary); party sharing window
  bool bound = false;
  int64_t droppedAt = 0;                 // epoch ms, world-boss drops only
  std::vector<std::string> sharedWith;   // account ids of party members who were there
  const ItemBase& def() const;
  const RarityDef& rar() const;
};
nlohmann::json itemToJson(const ItemInst& it);
ItemInst itemFromJson(const nlohmann::json& j);

struct DropCtx {
  int level = 1;
  std::string source = "monster";  // monster | elite | chest | boss
  std::string element;             // the enemy's element (Elemental sets drop from it)
  std::string mainJob;             // biases Relics toward the hero's own job
  int minRarity = 0;
  std::set<std::string> discovered;  // hidden jobs found so far: only their weapons and Relics drop
};
/** The hidden job this weapon belongs to, or "". */
std::string hiddenJobOf(const ItemBase& b);
/** Whether the hero may come across this piece: not if it belongs to a job still undiscovered. */
bool itemFindable(const ItemBase& b, const std::set<std::string>& discovered);
/** A job's exclusive weapon (its Archetype's own), or null. */
const ItemBase* exclusiveWeapon(const std::string& jobId);
ItemInst rollItem(const DropCtx& ctx);
/** A fresh unique id (items received in a trade get one). */
int64_t newItemUid();
/** A specific piece (starter gear, tests). */
ItemInst makeItem(const std::string& baseId, int rarity, int ilvl);
/** One affix for this base, not one of `skip` (Reforge). */
std::pair<std::string, double> rollAffix(const ItemInst& it, const std::vector<std::string>& skip);
/** Main stats after Enhance. */
std::map<std::string, double> enhancedMain(const ItemInst& it);

std::string itemName(const ItemInst& it);
std::string statName(const std::string& stat);
std::string statValue(const std::string& stat, double v);
/** Who may equip it ("" = anyone) and whether this build can. */
std::string lockText(const ItemInst& it);
bool canEquip(const ItemInst& it, const Build& b, std::string* why = nullptr);
/** No proficiency penalty for this Main Job (weapons: -30% Attack; armor: speed penalties). */
bool proficient(const ItemInst& it, const Build& b);

}  // namespace hc
