#include "items.hpp"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <set>

#include "assets.hpp"
#include "build.hpp"
#include "util.hpp"

namespace hc {
using json = nlohmann::json;

namespace {

uint32_t hexColor(const std::string& s) {
  if (s.size() != 7 || s[0] != '#') return 0xffffff;
  return (uint32_t)std::stoul(s.substr(1), nullptr, 16);
}

ItemData load() {
  ItemData d;
  std::ifstream f((std::filesystem::path(assets::root()) / "assets" / "data" / "items.json").string());
  json j = f ? json::parse(f, nullptr, false) : json();
  if (!j.is_object()) return d;
  for (auto& s : j["slots"]) d.slots.push_back({s[0], s[1]});
  for (auto& b : j["bases"]) {
    ItemBase x;
    x.id = b["id"], x.name = b["name"], x.slot = b["slot"];
    x.attribute = b.value("attribute", ""), x.basic = b.value("basic", ""), x.weight = b.value("weight", "");
    x.lock = b.value("lock", "universal"), x.icon = b.value("icon", x.id);
    x.hands = b.value("hands", 1), x.drops = b.value("drops", true), x.atkSpeed = b.value("atkSpeed", 0.0);
    for (auto& [k, v] : b["main"].items()) x.main[k] = v;
    d.bases.push_back(x);
  }
  for (auto& r : j["rarities"]) {
    RarityDef x;
    x.id = r["id"], x.name = r["name"], x.color = hexColor(r["color"]), x.from = r.value("from", "");
    x.affixes = r["affixes"], x.minLevel = r.value("minLevel", 0), x.base = r["base"], x.weight = r["weight"];
    x.unique = r.value("unique", false), x.topRoll = r.value("topRoll", false);
    d.rarities.push_back(x);
  }
  for (auto& a : j["affixes"])
    d.affixes.push_back({a["stat"], a["min"], a["max"], a.value("avg", false), a["slots"].get<std::vector<std::string>>()});
  d.ringStats = j["ringStats"].get<std::vector<std::string>>();
  d.avgStats = j["avgStats"].get<std::vector<std::string>>();
  for (auto& [cls, p] : j["proficiency"].items()) d.proficiency[cls] = {p["weapons"].get<std::vector<std::string>>(), p["armor"]};
  for (auto& u : j["uniques"]) {
    UniqueDef x{u["id"], u["text"], u.value("flag", ""), {}};
    if (u.contains("stats"))
      for (auto& [k, v] : u["stats"].items()) x.stats[k] = v;
    d.uniques.push_back(x);
  }
  for (auto& s : j["sets"]) {
    SetDef x{s["id"], s["name"], s["family"], s.value("element", ""), s.value("archetype", ""), s["two"], s["four"], {}};
    if (s.contains("twoStats"))
      for (auto& [k, v] : s["twoStats"].items()) x.twoStats[k] = v;
    d.sets.push_back(x);
  }
  for (auto& r : j["relics"]) d.relics.push_back({r["id"], r["job"], r["name"], r["text"]});
  for (auto& [k, v] : j["starter"].items()) d.starter[k] = v.get<std::vector<std::string>>();
  return d;
}

template <class T>
const T& pick(const std::vector<T>& v) { return v[(size_t)between(0, (int)v.size() - 1)]; }

const char* ELEMENTS[] = {"physical", "fire", "water", "wind", "lightning", "earth", "light", "dark"};

double avgAt(const std::string& stat, int ilvl) {
  static const std::map<std::string, std::string> KEY = {{"maxHp", "hp"}, {"maxMp", "mp"}, {"atk", "atk"},
                                                         {"matk", "matk"}, {"def", "def"}, {"res", "res"}};
  auto it = KEY.find(stat);
  if (it == KEY.end()) return 0;
  return averageHero().at(it->second) * levelCurve(ilvl);
}

bool isAvg(const std::string& stat) {
  for (auto& s : itemData().avgStats)
    if (s == stat) return true;
  return false;
}

double round2(double v) { return std::round(v * 100) / 100; }

}  // namespace

const ItemData& itemData() {
  static const ItemData d = load();
  return d;
}

const ItemBase* ItemData::base(const std::string& id) const {
  for (auto& b : bases)
    if (b.id == id) return &b;
  return nullptr;
}
const SetDef* ItemData::set(const std::string& id) const {
  for (auto& s : sets)
    if (s.id == id) return &s;
  return nullptr;
}
const RelicDef* ItemData::relic(const std::string& id) const {
  for (auto& r : relics)
    if (r.id == id) return &r;
  return nullptr;
}
const UniqueDef* ItemData::unique(const std::string& id) const {
  for (auto& u : uniques)
    if (u.id == id) return &u;
  return nullptr;
}

const char* slotName(const std::string& slot) {
  for (auto& [id, label] : itemData().slots)
    if (id == slot) return label.c_str();
  return slot.c_str();
}

const ItemBase& ItemInst::def() const {
  static const ItemBase none{"", "Unknown", "ring"};
  const ItemBase* b = itemData().base(base);
  return b ? *b : none;
}
const RarityDef& ItemInst::rar() const {
  static const RarityDef none{"common", "Common"};
  const auto& r = itemData().rarities;
  return rarity >= 0 && rarity < (int)r.size() ? r[rarity] : none;
}

json itemToJson(const ItemInst& it) {
  json a = json::array();
  for (auto& [k, v] : it.affixes) a.push_back({k, v});
  return {{"uid", it.uid}, {"base", it.base}, {"rarity", it.rarity}, {"ilvl", it.ilvl}, {"main", it.main},
          {"affixes", a}, {"set", it.set}, {"unique", it.unique}, {"relic", it.relic},
          {"enhance", it.enhance}, {"reforges", it.reforges}, {"runes", it.runes},
          {"bound", it.bound}, {"droppedAt", it.droppedAt}, {"sharedWith", it.sharedWith}};
}

ItemInst itemFromJson(const json& j) {
  ItemInst it;
  it.uid = j.value("uid", (int64_t)0), it.base = j.value("base", ""), it.rarity = j.value("rarity", 0);
  it.ilvl = j.value("ilvl", 1);
  if (j.contains("main") && j["main"].is_object())
    for (auto& [k, v] : j["main"].items()) it.main[k] = v;
  if (j.contains("affixes"))
    for (auto& a : j["affixes"]) it.affixes.push_back({a[0], a[1]});
  it.set = j.value("set", ""), it.unique = j.value("unique", ""), it.relic = j.value("relic", "");
  it.enhance = j.value("enhance", 0), it.reforges = j.value("reforges", 0);
  if (j.contains("runes") && j["runes"].is_array())
    for (auto& r : j["runes"]) it.runes.push_back(r.is_string() ? r.get<std::string>() : "");
  it.bound = j.value("bound", false), it.droppedAt = j.value("droppedAt", (int64_t)0);
  if (j.contains("sharedWith") && j["sharedWith"].is_array())
    for (auto& u : j["sharedWith"])
      if (u.is_string()) it.sharedWith.push_back(u);
  return it;
}

int64_t newItemUid();
int64_t newItemUid() {
  static int64_t n = 0;
  int64_t t = (int64_t)std::time(nullptr) * 1000;
  return t + (++n % 1000) * 1000000000LL + between(0, 999) + 7;
}
static int64_t nextUid() {
  static int64_t n = 0;
  int64_t t = (int64_t)std::time(nullptr) * 1000;
  return t + (++n % 1000) * 1000000000LL + between(0, 999);
}

ItemInst makeItem(const std::string& baseId, int rarity, int ilvl) {
  const auto& D = itemData();
  ItemInst it;
  it.uid = nextUid();
  it.base = baseId, it.rarity = rarity, it.ilvl = std::max(1, ilvl);
  const ItemBase& b = it.def();
  const RarityDef& r = it.rar();
  double mul = r.base * (b.hands == 2 ? 1.0 : 1.0);
  for (auto& [k, v] : b.main) it.main[k] = isAvg(k) ? std::round(v * avgAt(k, it.ilvl) * mul) : round2(v * mul);
  if (b.atkSpeed > 0) it.main["atkSpeed"] += b.atkSpeed;
  if (b.slot == "ring" && it.main.empty()) {  // a ring rolls any single stat
    std::string k = pick(D.ringStats);
    double v = k == "critRate" ? 0.03 : 0.08;
    it.main[k] = isAvg(k) ? std::round(v * avgAt(k, it.ilvl) * mul) : round2(v * mul);
  }
  // affixes from the slot's pools
  for (int i = 0; i < r.affixes; i++) {
    std::vector<std::string> have;
    for (auto& [k, v] : it.affixes) have.push_back(k);
    auto a = rollAffix(it, have);
    if (a.first.empty()) break;
    it.affixes.push_back(a);
  }
  return it;
}

static std::string affixFamily(const std::string& stat) {
  for (const char* e : ELEMENTS) {
    std::string el = e;
    if (stat == el + "Dmg") return "elemDmg";
    if (stat == el + "Res") return "elemRes";
  }
  return stat;
}

std::pair<std::string, double> rollAffix(const ItemInst& it, const std::vector<std::string>& skip) {
  const auto& D = itemData();
  const ItemBase& b = it.def();
  const RarityDef& r = it.rar();
  std::set<std::string> taken;
  for (auto& k : skip) taken.insert(affixFamily(k));
  std::vector<const AffixDef*> pool;
  for (auto& a : D.affixes)
    for (auto& s : a.slots)
      if (s == b.slot && !taken.count(a.stat)) pool.push_back(&a);
  if (pool.empty()) return {"", 0};
  double lvlK = 0.6 + 0.4 * std::min(100, it.ilvl) / 100.0;
  const AffixDef& a = *pool[(size_t)between(0, (int)pool.size() - 1)];
  double roll = r.topRoll ? 1 : rnd();
  double v = a.min + (a.max - a.min) * roll;
  std::string stat = a.stat;
  if (stat == "elemDmg") stat = std::string(ELEMENTS[between(0, 7)]) + "Dmg";
  if (stat == "elemRes") stat = std::string(ELEMENTS[between(1, 7)]) + "Res";
  double val = a.avg ? std::round(v * avgAt(a.stat, it.ilvl))
               : (stat == "speed" || stat == "stamina" || stat == "mpRegen") ? std::round(v * lvlK)
                                                                             : round2(v * lvlK);
  if (val <= 0) val = a.avg ? 1 : 0.01;
  return {stat, val};
}

std::map<std::string, double> enhancedMain(const ItemInst& it) {
  std::map<std::string, double> m = it.main;
  if (it.enhance <= 0) return m;
  double k = 1 + 0.03 * it.enhance;
  for (auto& [stat, v] : m) {
    if (stat == "atkSpeed") continue;
    v = isAvg(stat) ? std::round(v * k) : round2(v * k);
  }
  return m;
}

std::string hiddenJobOf(const ItemBase& b) {
  if (b.lock.rfind("archetype:", 0) != 0) return "";
  const ArchetypeDef* a = jobs().archetype(b.lock.substr(10));
  if (!a || !a->hidden) return "";
  auto js = jobs().jobsOf(a->id);
  return js.empty() ? "" : js[0]->id;
}

bool itemFindable(const ItemBase& b, const std::set<std::string>& discovered) {
  std::string j = hiddenJobOf(b);
  return j.empty() || discovered.count(j) > 0;
}

const ItemBase* exclusiveWeapon(const std::string& jobId) {
  const JobDef* j = jobs().job(jobId);
  if (j)
    for (auto& b : itemData().bases)
      if (b.weapon() && b.lock == "archetype:" + j->archetype) return &b;
  return nullptr;
}

ItemInst rollItem(const DropCtx& ctx) {
  const auto& D = itemData();
  // rarity
  std::vector<double> w;
  for (size_t i = 0; i < D.rarities.size(); i++) {
    const RarityDef& r = D.rarities[i];
    bool ok = (int)i >= ctx.minRarity && ctx.level >= r.minLevel;
    if (r.from == "elite") ok = ok && ctx.source != "monster";
    if (r.from == "boss") ok = ok && ctx.source == "boss";
    w.push_back(ok ? r.weight : 0);
  }
  double total = 0;
  for (double x : w) total += x;
  int rarity = ctx.minRarity;
  double roll = rnd() * total;
  for (size_t i = 0; i < w.size(); i++) {
    if (roll < w[i]) {
      rarity = (int)i;
      break;
    }
    roll -= w[i];
  }
  // lock level: ~75% universal, 15% Class, 8% Archetype, 2% Job (Relics)
  double lr = rnd();
  std::string lockKind = lr < 0.75 ? "universal" : lr < 0.90 ? "class" : lr < 0.98 ? "archetype" : "job";
  if (lockKind == "job") {
    std::vector<const RelicDef*> all, rel;
    for (auto& r : D.relics) {
      const JobDef* j = jobs().job(r.job);
      if (j && (!j->hidden || ctx.discovered.count(r.job))) all.push_back(&r);
    }
    for (auto* r : all)
      if (rnd() < 0.5 || r->job == ctx.mainJob) rel.push_back(r);
    if (rel.empty()) rel = all;
    const RelicDef* r = rel[(size_t)between(0, (int)rel.size() - 1)];
    if (!ctx.mainJob.empty() && rnd() < 0.5)
      for (auto* x : all)
        if (x->job == ctx.mainJob && rnd() < 0.6) r = x;
    ItemInst it = makeItem("relic", std::max(rarity, 3), ctx.level);  // Relics are Epic or better
    it.relic = r->id;
    return it;
  }
  std::vector<const ItemBase*> bases;
  for (auto& b : D.bases) {
    if (!b.drops || b.slot == "relic" || !itemFindable(b, ctx.discovered)) continue;
    std::string kind = b.lock.substr(0, b.lock.find(':'));
    if (kind == lockKind) bases.push_back(&b);
  }
  if (bases.empty())
    for (auto& b : D.bases)
      if (b.drops && b.lock == "universal") bases.push_back(&b);
  const ItemBase* chosen = pick(bases);
  // a discovered job has one weapon type to itself, so half of these drops are that one
  if (const ItemBase* own = exclusiveWeapon(ctx.mainJob);
      lockKind == "archetype" && own && !hiddenJobOf(*own).empty() && itemFindable(*own, ctx.discovered) && rnd() < 0.5)
    chosen = own;
  const ItemBase& b = *chosen;
  // set items: Epic or better, roll one fewer affix (the bonus pays it back)
  std::string setId;
  if (rarity >= 3 && rnd() < 0.35) {
    std::vector<const SetDef*> sets;
    for (auto& s : D.sets) {
      if (s.family == "elemental" && !ctx.element.empty() && ctx.element != "physical" && s.element != ctx.element) continue;
      sets.push_back(&s);
    }
    if (!sets.empty()) setId = (*sets[(size_t)between(0, (int)sets.size() - 1)]).id;
  }
  ItemInst it = makeItem(b.id, rarity, ctx.level);
  if (!setId.empty()) {
    it.set = setId;
    if (!it.affixes.empty()) it.affixes.pop_back();
  }
  if (it.rar().unique && setId.empty()) it.unique = pick(D.uniques).id;
  return it;
}

static std::string baseName(const ItemInst& it);
std::string itemName(const ItemInst& it) {
  std::string n = baseName(it);
  return it.enhance > 0 ? "+" + std::to_string(it.enhance) + " " + n : n;
}
static std::string baseName(const ItemInst& it) {
  const auto& D = itemData();
  if (const RelicDef* r = D.relic(it.relic)) return r->name;
  std::string n = it.def().name;
  if (const SetDef* s = D.set(it.set)) return s->name + " " + n;
  static const std::map<std::string, std::string> TITLE = {{"lifesteal", "of the Leech"},   {"executioner", "of the Headsman"},
                                                           {"berserker", "of Fury"},         {"fatalBlossom", "of Blossoms"},
                                                           {"secondWind", "of Second Wind"}, {"thorns", "of Thorns"}};
  auto t = TITLE.find(it.unique);
  if (t != TITLE.end()) return n + " " + t->second;
  return n;
}

std::string statName(const std::string& stat) {
  static const std::map<std::string, std::string> L = {
      {"maxHp", "Max HP"},      {"maxMp", "Max MP"},          {"atk", "Attack"},       {"matk", "Magic Attack"},
      {"def", "Defense"},       {"res", "Resistance"},        {"critRate", "Crit Chance"}, {"critDmg", "Crit Damage"},
      {"atkSpeed", "Attack Speed"}, {"dodge", "Dodge"},       {"block", "Block"},      {"barrierHeal", "Healing & Barriers"},
      {"reactBonus", "Reaction Bonus"}, {"atkPct", "Attack"}, {"matkPct", "Magic Attack"}, {"pen", "Penetration"},
      {"cdr", "Cooldown Reduction"}, {"mpRegen", "MP Regen"}, {"dropBoost", "Find"},   {"speed", "Move Speed"},
      {"stamina", "Stamina"},   {"lifesteal", "Lifesteal"},   {"thorns", "Thorns"}};
  auto it = L.find(stat);
  if (it != L.end()) return it->second;
  for (const char* e : ELEMENTS) {
    std::string el = e;
    std::string cap = el;
    cap[0] = (char)std::toupper(cap[0]);
    if (stat == el + "Dmg") return cap + " Damage";
    if (stat == el + "Res") return cap + " Resistance";
  }
  return stat;
}

std::string statValue(const std::string& stat, double v) {
  bool flat = isAvg(stat) || stat == "speed" || stat == "stamina" || stat == "mpRegen";
  if (flat) return (v >= 0 ? "+" : "") + std::to_string((int)std::lround(v)) + (stat == "mpRegen" ? "/s" : "");
  return (v >= 0 ? "+" : "") + std::to_string((int)std::lround(v * 100)) + "%";
}

std::string lockText(const ItemInst& it) {
  const ItemBase& b = it.def();
  if (const RelicDef* r = itemData().relic(it.relic)) {
    const JobDef* j = jobs().job(r->job);
    return (j ? j->name : r->job) + " only";
  }
  std::string lock = b.lock;
  size_t c = lock.find(':');
  if (c == std::string::npos) return "";
  std::string kind = lock.substr(0, c), id = lock.substr(c + 1);
  if (kind == "class")
    if (const ClassDef* cd = jobs().cls(id)) return cd->name + " Main Job";
  if (kind == "archetype") {
    if (const ArchetypeDef* a = jobs().archetype(id)) return a->name + " Main Job";
    std::string n = id;
    n[0] = (char)std::toupper(n[0]);
    return n + " Main Job (hidden)";
  }
  if (kind == "job")
    if (const JobDef* j = jobs().job(id)) return j->name + " only";
  return "";
}

bool canEquip(const ItemInst& it, const Build& b, std::string* why) {
  const JobDef* j = jobs().job(b.mainJob);
  const ArchetypeDef* a = j ? jobs().archetype(j->archetype) : nullptr;
  bool ok = true;
  if (const RelicDef* r = itemData().relic(it.relic)) {
    ok = r->job == b.mainJob;
  } else {
    const std::string& lock = it.def().lock;
    size_t c = lock.find(':');
    if (c != std::string::npos) {
      std::string kind = lock.substr(0, c), id = lock.substr(c + 1);
      if (kind == "class") ok = a && a->classId == id;
      if (kind == "archetype") ok = a && a->id == id;
      if (kind == "job") ok = b.mainJob == id;
    }
  }
  if (!ok && why) *why = "Needs " + lockText(it);
  return ok;
}

bool proficient(const ItemInst& it, const Build& b) {
  const ItemBase& base = it.def();
  const JobDef* j = jobs().job(b.mainJob);
  const ArchetypeDef* a = j ? jobs().archetype(j->archetype) : nullptr;
  if (!a) return true;
  auto p = itemData().proficiency.find(a->classId);
  if (p == itemData().proficiency.end()) return true;
  if (!base.weight.empty()) {
    // heavier armor than the Class wears costs speed; lighter is fine
    static const std::map<std::string, int> W = {{"light", 0}, {"medium", 1}, {"heavy", 2}};
    return W.at(base.weight) <= W.at(p->second.second);
  }
  if (base.slot != "mainhand" && base.slot != "offhand") return true;
  if (base.lock.rfind("archetype:", 0) == 0) return true;  // Archetype weapons: own Archetype only (lock)
  if (base.lock.rfind("class:", 0) == 0) return true;
  for (auto& w : p->second.first)
    if (w == base.id) return true;
  return base.slot == "offhand" && (base.id == "grimoire" || base.id == "quiver");
}

}  // namespace hc
