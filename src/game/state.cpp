#include "game/state.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

#include "game/sfx.hpp"
#include "game/util.hpp"

namespace hc {

using json = nlohmann::json;
namespace fs = std::filesystem;

GameState& S() {
  static GameState s;
  return s;
}
Events& events() {
  static Events e;
  return e;
}

namespace A {

namespace {
int64_t saveDueAt = 0;  // debounced save
int64_t emoteUntil = 0;
int64_t deadAt = 0;  // death -> game over screen
int toastId = 0;

template <class C, class V>
bool contains(const C& c, const V& v) {
  return std::find(c.begin(), c.end(), v) != c.end();
}

/** Fresh progress for a new hero (persisted fields only). */
void resetProgress(GameState& s, const std::string& name, const std::string& characterId) {
  s.hero = Hero{};
  s.hero.name = name;
  s.hero.characterId = characterId;
  s.wallet = {{"gems", 0}, {"shards", 0}};
  s.bag = {{"potion", 1}, {"ether", 0}, {"stamina", 1}};
  s.owned.clear();
  s.equipment.clear();
  for (auto& slot : slotsFor(characterId)) s.equipment[slot] = "";
  s.blessings.clear();
  s.purchases.clear();
  s.passives.clear();
  s.perkOffer.clear();
  s.pendingPerks = 0;
  s.rerolls = 0;
  s.world = {};
  s.counters = {};
  s.achievements.clear();
}

void clampVitals(GameState& s) {
  Stats st = getStats(s);
  s.hero.hp = std::min(s.hero.hp < 0 ? st["maxHp"] : s.hero.hp, st["maxHp"]);
  s.hero.mp = std::min(s.hero.mp < 0 ? st["maxMp"] : s.hero.mp, st["maxMp"]);
}

std::vector<std::string> offerFor(const GameState& s) {
  double luck = getStats(s)["luck"] + s.hero.level * 0.02;
  return rollOffer(s.passives, luck, character(s.hero.characterId).special.type, rnd);
}

bool affordable(const std::vector<std::pair<std::string, int>>& cost) {
  for (auto& [cur, n] : cost)
    if (S().wallet[cur] < n) return false;
  return true;
}

void startPlaying() {
  auto& s = S();
  s.screen = Screen::Playing;
  s.overlay = Overlay::None;
  s.toasts.clear();
  s.boss.reset();
  s.worldBoss.reset();
  s.prompt.clear();
  s.region.clear();
  s.cooldowns.clear();
  s.stamina = -1;
  s.emote = "neutral";
  s.ultGauge = 0;
  s.chargeLevel = -1;
  s.bigMap = false;
  s.rush.reset();
  s.rushResult.reset();
}

std::string savePath() { return (fs::path(saveDir()) / "save.json").string(); }

json readSave() {
  std::ifstream f(savePath());
  if (!f) return nullptr;
  json j = json::parse(f, nullptr, false);
  return j.is_object() ? j : json(nullptr);
}
}  // namespace

int expToNext(int level) { return (int)std::floor(18 * std::pow(level, 1.6)); }

int64_t now() {
  using namespace std::chrono;
  return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

// ------------------------------------------------------------------ stats

Stats getStats(const GameState& s) {
  static const std::map<std::string, double> DEFAULTS = {
      {"magnet", 40},  {"critRate", 0}, {"critDmg", 1.5}, {"stamina", 100}, {"expBoost", 0}, {"gemBoost", 0},
      {"dropBoost", 0}, {"lifesteal", 0}, {"hpRegen", 0},  {"mpRegen", 0},    {"mpOnKill", 0}, {"dodge", 0},
      {"thorns", 0},   {"reach", 0},    {"dashCdr", 0},   {"sprintMult", 0}, {"luck", 0}};
  const Character& ch = character(s.hero.characterId);
  Stats st;
  st.v = DEFAULTS;
  for (auto& [k, v] : ch.baseStats) st.v[k] = v;
  auto add = [&](const auto& bonus, double times) {
    for (auto& [k, v] : bonus) st.v[k] += v * times;
  };
  add(ch.growth, s.hero.level - 1);
  add(s.blessings, 1);
  for (auto& [slot, id] : s.equipment)
    if (const Item* it = item(id)) add(it->stats, 1);

  std::map<std::string, double> pct;
  for (auto& [id, rank] : s.passives) {
    const Passive* p = passive(id);
    if (!p || !rank) continue;
    add(p->stats, rank);
    for (auto& [k, v] : p->pct) pct[k] += v * rank;
    if (!p->flag.empty()) st.flags.insert(p->flag);
  }
  for (auto& [k, v] : pct) st.v[k] *= 1 + v;
  for (const char* k : {"maxHp", "maxMp", "atk", "def", "speed", "stamina"}) st.v[k] = std::round(st.v[k]);
  st.v["dashCdr"] = std::min(st.v["dashCdr"], 0.6);
  st.v["dodge"] = std::min(st.v["dodge"], 0.5);
  return st;
}
Stats getStats() { return getStats(S()); }

// ------------------------------------------------------------------ save / load

std::string saveDir() {
  fs::path dir;
#ifdef _WIN32
  if (const char* a = std::getenv("APPDATA")) dir = fs::path(a) / "HollowCrownDX";
#elif defined(__APPLE__)
  if (const char* h = std::getenv("HOME")) dir = fs::path(h) / "Library" / "Application Support" / "HollowCrownDX";
#else
  if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x) dir = fs::path(x) / "hollow-crown-dx";
  else if (const char* h = std::getenv("HOME")) dir = fs::path(h) / ".local" / "share" / "hollow-crown-dx";
#endif
  if (dir.empty()) dir = "save";
  std::error_code ec;
  fs::create_directories(dir, ec);
  return dir.string();
}

void saveNow() {
  saveDueAt = 0;
  const auto& s = S();
  if (s.hero.name.empty()) return;
  json j;
  j["hero"] = {{"name", s.hero.name}, {"characterId", s.hero.characterId}, {"level", s.hero.level}, {"exp", s.hero.exp},
               {"hp", s.hero.hp}, {"mp", s.hero.mp}};
  j["wallet"] = s.wallet;
  j["bag"] = s.bag;
  j["owned"] = s.owned;
  json eq = json::object();
  for (auto& [slot, id] : s.equipment) eq[slot] = id.empty() ? json(nullptr) : json(id);
  j["equipment"] = eq;
  j["blessings"] = s.blessings;
  j["purchases"] = s.purchases;
  j["passives"] = s.passives;
  j["perkOffer"] = s.perkOffer.empty() ? json(nullptr) : json(s.perkOffer);
  j["pendingPerks"] = s.pendingPerks;
  j["rerolls"] = s.rerolls;
  j["world"] = {{"chestsOpened", s.world.chestsOpened},
                {"bossesDefeated", s.world.bossesDefeated},
                {"bossKills", s.world.bossKills},
                {"bossReturnsAt", s.world.bossReturnsAt}};
  j["counters"] = {{"kills", s.counters.kills},           {"totalKills", s.counters.totalKills},
                   {"cut", s.counters.cut},               {"gemsEarned", s.counters.gemsEarned},
                   {"bolts", s.counters.bolts},           {"purchases", s.counters.purchases},
                   {"deaths", s.counters.deaths},         {"flawlessBosses", s.counters.flawlessBosses},
                   {"worldBossKills", s.counters.worldBossKills},
                   {"rushClears", s.counters.rushClears},
                   {"rushBest", s.counters.rushBest}};
  j["achievements"] = s.achievements;
  j["settings"] = {{"muted", s.settings.muted}, {"server", s.settings.server}};
  try {
    std::string tmp = savePath() + ".tmp";
    {
      std::ofstream f(tmp);
      f << j.dump(2);
    }
    std::error_code ec;
    fs::rename(tmp, savePath(), ec);
  } catch (...) {
    // storage unavailable: play on without saving
  }
}

void saveSoon() { saveDueAt = now() + 800; }

void detectSave() {
  auto& s = S();
  json save = readSave();
  s.hasSave = !save.is_null() && save.contains("hero");
  if (!save.is_null() && save.contains("settings")) {
    s.settings.muted = save["settings"].value("muted", false);
    s.settings.server = save["settings"].value("server", std::string());
  }
  s.savedName = s.hasSave ? save["hero"].value("name", std::string()) : "";
  s.savedCharacter = s.hasSave ? save["hero"].value("characterId", std::string()) : "";
  sfx::setMuted(s.settings.muted);
}

void newGame(const std::string& rawName, const std::string& characterId) {
  auto& s = S();
  std::string name = rawName;
  name.erase(0, name.find_first_not_of(" \t"));
  name.erase(name.find_last_not_of(" \t") + 1);
  if (name.empty()) name = character(characterId).defaultName;
  resetProgress(s, name, characterId);
  startPlaying();
  clampVitals(s);
  saveNow();
  s.hasSave = true;
  s.savedName = name;
  s.savedCharacter = characterId;
  if (events().start) events().start();
}

namespace {
bool quitFlag = false;
}

void returnToTitle() {
  auto& s = S();
  saveNow();  // a rush in progress is abandoned without a payout
  s.screen = Screen::Title;
  s.overlay = Overlay::None;
  s.rush.reset();
  s.rushResult.reset();
  s.boss.reset();
  s.worldBoss.reset();
  s.toasts.clear();
  s.bigMap = false;
  deadAt = 0;
  detectSave();
}

void quitGame() {
  if (S().screen != Screen::Title) saveNow();
  quitFlag = true;
}

bool quitRequested() { return quitFlag; }

void continueGame() {
  json save = readSave();
  if (save.is_null() || !save.contains("hero")) return newGame("", DEFAULT_CHARACTER);
  auto& s = S();
  const json& h = save["hero"];
  std::string cid = h.value("characterId", std::string(DEFAULT_CHARACTER));
  if (character(cid).id != cid) cid = DEFAULT_CHARACTER;
  resetProgress(s, h.value("name", std::string("Wanderer")), cid);
  s.hero.level = std::clamp(h.value("level", 1), 1, MAX_LEVEL);
  s.hero.exp = h.value("exp", 0.0);
  s.hero.hp = h.contains("hp") && h["hp"].is_number() ? h["hp"].get<double>() : -1;
  s.hero.mp = h.contains("mp") && h["mp"].is_number() ? h["mp"].get<double>() : -1;

  auto mergeMap = [&](const char* key, auto& into) {
    if (save.contains(key) && save[key].is_object())
      for (auto& [k, v] : save[key].items())
        if (v.is_number()) into[k] = v.get<typename std::decay_t<decltype(into)>::mapped_type>();
  };
  auto readList = [&](const json& src, const char* key, std::vector<std::string>& into) {
    if (src.contains(key) && src[key].is_array())
      for (auto& v : src[key])
        if (v.is_string()) into.push_back(v);
  };
  mergeMap("wallet", s.wallet);
  mergeMap("bag", s.bag);
  readList(save, "owned", s.owned);
  if (save.contains("equipment") && save["equipment"].is_object())
    for (auto& [slot, v] : save["equipment"].items())
      if (s.equipment.count(slot)) s.equipment[slot] = v.is_string() ? v.get<std::string>() : "";
  mergeMap("blessings", s.blessings);
  mergeMap("purchases", s.purchases);
  mergeMap("passives", s.passives);
  readList(save, "perkOffer", s.perkOffer);
  s.rerolls = save.value("rerolls", 0);
  if (save.contains("world") && save["world"].is_object()) {
    const json& w = save["world"];
    readList(w, "chestsOpened", s.world.chestsOpened);
    readList(w, "bossesDefeated", s.world.bossesDefeated);
    if (w.contains("bossKills"))
      for (auto& [k, v] : w["bossKills"].items()) s.world.bossKills[k] = v.get<int>();
    if (w.contains("bossReturnsAt"))
      for (auto& [k, v] : w["bossReturnsAt"].items())
        if (v.is_number()) s.world.bossReturnsAt[k] = v.get<int64_t>();
  }
  if (save.contains("counters") && save["counters"].is_object()) {
    const json& c = save["counters"];
    auto& k = s.counters;
    if (c.contains("kills"))
      for (auto& [t, v] : c["kills"].items()) k.kills[t] = v.get<int>();
    k.totalKills = c.value("totalKills", 0);
    k.cut = c.value("cut", 0);
    k.gemsEarned = c.value("gemsEarned", 0);
    k.bolts = c.value("bolts", 0);
    k.purchases = c.value("purchases", 0);
    k.deaths = c.value("deaths", 0);
    k.flawlessBosses = c.value("flawlessBosses", 0);
    if (c.contains("worldBossKills"))
      for (auto& [t, v] : c["worldBossKills"].items()) k.worldBossKills[t] = v.get<int>();
    if (c.contains("rushClears"))
      for (auto& [t, v] : c["rushClears"].items()) k.rushClears[t] = v.get<int>();
    k.rushBest = c.value("rushBest", 0);
  }
  if (save.contains("achievements"))
    for (auto& [k, v] : save["achievements"].items())
      if (v.is_number()) s.achievements[k] = v.get<int64_t>();

  startPlaying();
  clampVitals(s);
  // Saves from before passives existed get one pick per level already gained.
  s.pendingPerks = save.contains("pendingPerks") ? save.value("pendingPerks", 0) : s.hero.level - 1;
  if (s.pendingPerks > 0 && s.perkOffer.empty()) s.perkOffer = offerFor(s);
  checkAchievements();  // catches achievements added since this save was made
  if (events().start) events().start();
}

void tick() {
  auto& s = S();
  int64_t t = now();
  if (saveDueAt && t >= saveDueAt) saveNow();
  s.toasts.erase(std::remove_if(s.toasts.begin(), s.toasts.end(), [&](const Toast& x) { return t >= x.expires; }), s.toasts.end());
  if (emoteUntil && t >= emoteUntil) {
    emoteUntil = 0;
    s.emote = "neutral";
  }
  if (deadAt && t >= deadAt) {
    deadAt = 0;
    s.screen = Screen::Dead;
  }
}

// ------------------------------------------------------------------ toasts & emotes

void toast(const std::string& text, const std::string& kind, const std::string& icon, const std::string& sub) {
  auto& s = S();
  if (s.toasts.size() > 4) s.toasts.erase(s.toasts.begin(), s.toasts.end() - 4);
  int64_t t = now();
  s.toasts.push_back({++toastId, text, kind, icon, sub, t, t + (kind == "achievement" ? 4200 : 2800)});
}

void flashEmote(const std::string& emote, int ms) {
  S().emote = emote;
  emoteUntil = now() + ms;
}

// ------------------------------------------------------------------ vitals

double damageHero(double amount) {
  auto& s = S();
  s.hero.hp = std::max(0.0, s.hero.hp - amount);
  if (s.hero.hp > 0) flashEmote("hurt", 600);
  return s.hero.hp;
}

void heal(double amount) {
  auto& s = S();
  s.hero.hp = std::min(getStats(s)["maxHp"], s.hero.hp + amount);
}

void restoreMp(double amount) {
  auto& s = S();
  s.hero.mp = std::min(getStats(s)["maxMp"], s.hero.mp + amount);
}

bool spendMp(double amount) {
  auto& s = S();
  if (s.hero.mp < amount) return false;
  s.hero.mp -= amount;
  return true;
}

void heroDied() {
  auto& s = S();
  s.counters.deaths++;
  s.boss.reset();
  s.prompt.clear();
  sfx::death();
  deadAt = now() + 1400;
}

void respawn() {
  auto& s = S();
  int lost = (int)std::floor(s.wallet["gems"] * 0.1);
  Stats st = getStats(s);
  s.screen = Screen::Playing;
  s.wallet["gems"] -= lost;
  s.hero.hp = st["maxHp"];
  s.hero.mp = st["maxMp"];
  saveNow();
  if (events().respawn) events().respawn();
}

// ------------------------------------------------------------------ progression

double gainExp(double base) {
  auto& s = S();
  double amount = std::round(base * (1 + getStats(s)["expBoost"]));
  int leveled = 0;
  int level = s.hero.level;
  double exp = s.hero.exp + amount;
  while (level < MAX_LEVEL && exp >= expToNext(level)) {
    exp -= expToNext(level);
    level++;
    leveled++;
  }
  if (level >= MAX_LEVEL) exp = 0;
  s.hero.level = level;
  s.hero.exp = exp;
  if (leveled) {
    Stats st = getStats(s);
    s.hero.hp = st["maxHp"];
    s.hero.mp = st["maxMp"];
    s.pendingPerks += leveled;
    if (s.perkOffer.empty()) s.perkOffer = offerFor(s);
    toast("Level up! Lv. " + std::to_string(s.hero.level), "level", "", "HP & MP restored · choose a passive skill");
    flashEmote("laugh", 1400);
    sfx::levelUp();
    if (events().levelUp) events().levelUp(s.hero.level);
  }
  checkAchievements();
  saveSoon();
  return amount;
}

void choosePerk(std::string id) {
  auto& s = S();
  if (!contains(s.perkOffer, id)) return;
  Stats before = getStats(s);
  int rank = s.passives[id] + 1;
  s.passives[id] = rank;
  s.pendingPerks = std::max(0, s.pendingPerks - 1);
  s.perkOffer.clear();
  // Extra max HP/MP from the pick arrives filled rather than empty.
  Stats after = getStats(s);
  s.hero.hp = std::min(after["maxHp"], s.hero.hp + std::max(0.0, after["maxHp"] - before["maxHp"]));
  s.hero.mp = std::min(after["maxMp"], s.hero.mp + std::max(0.0, after["maxMp"] - before["maxMp"]));
  if (s.pendingPerks > 0) s.perkOffer = offerFor(s);

  const Passive* p = passive(id);
  toast(rank > 1 ? p->name + " · rank " + std::to_string(rank) : p->name, "perk", "", p->desc);
  if (p->rarity == "legendary" || p->rarity == "mythic") sfx::achievement();
  else sfx::equip();
  checkAchievements();
  saveNow();
}

void rerollPerks() {
  auto& s = S();
  if (s.perkOffer.empty() || !affordable(REROLL_COST)) return sfx::error();
  for (auto& [cur, n] : REROLL_COST) s.wallet[cur] -= n;
  s.rerolls++;
  s.perkOffer = offerFor(s);
  sfx::coin();
  saveSoon();
}

void setStamina(double v) { S().stamina = v; }

void addCurrency(const std::string& kind, int amount) {
  if (!amount) return;
  auto& s = S();
  s.wallet[kind] += amount;
  if (kind == "gems") s.counters.gemsEarned += amount;
  checkAchievements();
  saveSoon();
}

void addConsumable(const std::string& id, int n) {
  S().bag[id] += n;
  saveSoon();
}

void useConsumable(const std::string& id) {
  auto& s = S();
  if (s.bag[id] <= 0 || s.screen != Screen::Playing) return;
  Stats st = getStats(s);
  if (id == "potion" && s.hero.hp >= st["maxHp"]) return toast("HP is already full");
  if (id == "ether" && s.hero.mp >= st["maxMp"]) return toast("MP is already full");
  if (id == "stamina" && (s.stamina < 0 || s.stamina >= st["stamina"])) return toast("Stamina is already full");
  s.bag[id]--;
  if (id == "potion") heal(std::ceil(st["maxHp"] * 0.5));
  if (id == "ether") restoreMp(std::ceil(st["maxMp"] * 0.5));
  sfx::drink();
  if (events().consumed) events().consumed(id);
  saveSoon();
}

void recordCut() {
  S().counters.cut++;
  checkAchievements();
  saveSoon();
}
void recordBolt() {
  S().counters.bolts++;
  checkAchievements();
  saveSoon();
}
void recordKill(const std::string& type) {
  auto& s = S();
  s.counters.totalKills++;
  s.counters.kills[type]++;
  checkAchievements();
}

// ------------------------------------------------------------------ items & loot

bool isOwned(const std::string& id) { return contains(S().owned, id); }

void grantItem(const std::string& id) {
  const Item* it = item(id);
  auto& s = S();
  if (!it || isOwned(id)) return;
  s.owned.push_back(id);
  toast("Found " + it->name + "!", "item", it->icon, it->desc);
  if (s.equipment[it->slot].empty()) equip(id, true);
  flashEmote("happy", 1400);
  saveSoon();
}

std::string heroGear(const std::string& slot, const GameState& s) {
  return slot.empty() ? "" : gearFor(s.hero.characterId, slot);
}
std::string heroGear(const std::string& slot) { return heroGear(slot, S()); }

void grantLoot(const Loot& loot) {
  if (!loot.item.empty()) grantItem(loot.item);
  std::string gear = heroGear(loot.gear);
  if (!gear.empty()) grantItem(gear);
  for (auto& [cur, n] : {std::pair<std::string, int>{"gems", loot.gems}, {"shards", loot.shards}}) {
    if (!n) continue;
    addCurrency(cur, n);
    toast("+" + std::to_string(n) + " " + currency(cur).name, "info", currency(cur).icon);
  }
  for (auto& [c, n] : {std::pair<std::string, int>{"potion", loot.potion}, {"ether", loot.ether}}) {
    if (!n) continue;
    addConsumable(c, n);
    toast("+" + std::to_string(n) + " " + consumable(c).name, "info", consumable(c).icon);
  }
}

bool openChest(const std::string& id, const Loot& loot) {
  auto& s = S();
  if (contains(s.world.chestsOpened, id)) return false;
  s.world.chestsOpened.push_back(id);
  sfx::chest();
  grantLoot(loot);
  checkAchievements();
  saveSoon();
  return true;
}

void equip(const std::string& id, bool quiet) {
  const Item* it = item(id);
  auto& s = S();
  if (!it || (!it->owner.empty() && it->owner != s.hero.characterId)) return;
  s.equipment[it->slot] = id;
  clampVitals(s);
  if (!quiet) sfx::equip();
  checkAchievements();
  saveSoon();
}

void unequip(const std::string& slot) {
  auto& s = S();
  s.equipment[slot] = "";
  clampVitals(s);
  sfx::equip();
  saveSoon();
}

// ------------------------------------------------------------------ shrine shop

bool buy(const std::string& entryId) {
  auto e = std::find_if(SHOP.begin(), SHOP.end(), [&](const ShopEntry& x) { return x.id == entryId; });
  if (e == SHOP.end()) return false;
  auto& s = S();
  auto price = shopPrice(*e, s.purchases[entryId]);
  if (!affordable(price)) {
    sfx::error();
    return false;
  }
  for (auto& [cur, n] : price) s.wallet[cur] -= n;
  s.purchases[entryId]++;
  s.counters.purchases++;
  if (e->kind == "consumable") s.bag[e->item]++;
  if (e->kind == "blessing") {
    s.blessings[e->stat] += e->amount;
    clampVitals(s);
  }
  sfx::coin();
  checkAchievements();
  saveSoon();
  return true;
}

void prayAtShrine() {
  auto& s = S();
  Stats st = getStats(s);
  s.hero.hp = st["maxHp"];
  s.hero.mp = st["maxMp"];
  s.overlay = Overlay::Shop;
  sfx::shrine();
  saveNow();
}

// ------------------------------------------------------------------ bosses

int bossTier(const GameState& s, const std::string& id) {
  auto it = s.world.bossKills.find(id);
  return it == s.world.bossKills.end() ? 0 : it->second;
}

bool bossDefeated(const GameState& s, const std::string& id) { return contains(s.world.bossesDefeated, id); }

bool bossPresent(const GameState& s, const std::string& id) {
  if (!bossDefeated(s, id)) return true;
  auto it = s.world.bossReturnsAt.find(id);
  return it != s.world.bossReturnsAt.end() && now() >= it->second;
}

void engageBoss(const std::string& id, double hp, double maxHp, int tier) {
  const auto& b = BOSS_TYPES.at(id);
  S().boss = BossBar{id, b.name, b.title, hp, maxHp, tier};
  flashEmote("angry", 2500);
}

void summonBoss(const std::string& id) {
  auto& s = S();
  if (bossPresent(s, id) || !affordable(REMATCH_COST)) return sfx::error();
  for (auto& [cur, n] : REMATCH_COST) s.wallet[cur] -= n;
  s.world.bossReturnsAt[id] = now();
  toast(BOSS_TYPES.at(id).name + " stirs in its lair…", "level", "", "Empowered ★" + std::to_string(bossTier(s, id)));
  sfx::gate();
  saveNow();
}

void updateBossHp(double hp) {
  auto& s = S();
  if (s.boss) s.boss->hp = std::max(0.0, hp);
}

void defeatBoss(const std::string& id, bool flawless) {
  auto& s = S();
  if (s.boss && s.boss->id == id) s.boss.reset();
  if (!bossDefeated(s, id)) s.world.bossesDefeated.push_back(id);
  s.world.bossKills[id] = bossTier(s, id) + 1;
  s.world.bossReturnsAt[id] = now() + BOSS_RETURN_MS;
  if (flawless) s.counters.flawlessBosses++;
  toast(BOSS_TYPES.at(id).name + " has fallen!", "level", "",
        "Returns stronger in " + std::to_string(BOSS_RETURN_MS / 60000) + " min, or sooner via the shrine");
  checkAchievements();
  saveNow();
}

// ------------------------------------------------------------------ ultimate & EXP Rush

void addUlt(double amount) {
  auto& s = S();
  bool wasFull = s.ultGauge >= 100;
  s.ultGauge = std::min(100.0, s.ultGauge + amount);
  if (!wasFull && s.ultGauge >= 100) {
    toast(character(s.hero.characterId).ult.name + " is ready", "perk", character(s.hero.characterId).ult.icon, "Press U to unleash it.");
    sfx::equip();
  }
}

double rushBaseExp(int level) { return 1 + 0.006 * expToNext(level); }

void finishRush(const RushHud& run, bool cleared) {
  auto& s = S();
  const RushTier& tier = rushTier(run.tier);
  RushResult r;
  r.run = run;
  r.cleared = cleared;
  r.mult = cleared ? tier.clearMult : tier.fallMult;
  r.payout = std::round(run.meter * r.mult);
  int before = s.hero.level;
  r.gained = r.payout > 0 ? gainExp(r.payout) : 0;
  r.levelsGained = s.hero.level - before;
  if (cleared) s.counters.rushClears[tier.id]++;
  s.counters.rushBest = std::max(s.counters.rushBest, (int)r.gained);
  s.rush.reset();
  s.rushResult = r;
  s.overlay = Overlay::RushResult;
  if (cleared) sfx::achievement();
  checkAchievements();
  saveNow();
}

// ------------------------------------------------------------------ co-op world bosses

void worldBossReward(const std::string& id, int exp, int gems, int shards, int team) {
  const WorldBossDef* def = worldBossDef(id);
  if (!def) return;
  S().counters.worldBossKills[id]++;
  toast(std::string(def->name) + " is vanquished!", "level", "",
        "Victory with " + std::to_string(team) + " heroes · +" + std::to_string(exp) + " EXP");
  sfx::achievement();
  flashEmote("laugh", 2000);
  addCurrency("gems", gems);
  addCurrency("shards", shards);
  gainExp(exp);
  saveNow();
}

void setWorldBossBar(const std::optional<WorldBossBar>& bar) { S().worldBoss = bar; }

// ------------------------------------------------------------------ achievements

void checkAchievements() {
  auto& s = S();
  std::vector<const Achievement*> unlocked;
  for (const auto& a : ACHIEVEMENTS) {
    if (s.achievements.count(a.id)) continue;
    auto [cur, goal] = a.progress(s);
    if (cur >= goal) unlocked.push_back(&a);
  }
  if (unlocked.empty()) return;
  int64_t t = now();
  for (auto* a : unlocked) {
    s.achievements[a->id] = t;
    s.wallet["gems"] += a->reward;
  }
  for (auto* a : unlocked) {
    toast(a->name, "achievement", "", a->desc + "  +" + std::to_string(a->reward) + " gems");
    sfx::achievement();
  }
  saveSoon();
}

std::vector<std::pair<std::string, double>> rarityOdds(const GameState& s) {
  double luck = getStats(s)["luck"] + s.hero.level * 0.02;
  std::vector<double> w;
  double total = 0;
  for (size_t i = 0; i < RARITIES.size(); i++) {
    w.push_back(RARITIES[i].weight * (1 + luck * (double)i));
    total += w.back();
  }
  std::vector<std::pair<std::string, double>> out;
  for (size_t i = 0; i < RARITIES.size(); i++) out.push_back({RARITIES[i].id, w[i] / total});
  return out;
}

// ------------------------------------------------------------------ UI helpers

void openOverlay(Overlay o, const std::string& tab) {
  S().overlay = o;
  if (!tab.empty()) S().menuTab = tab;
}
void closeOverlay() { S().overlay = Overlay::None; }
void setPrompt(const std::string& p) { S().prompt = p; }
void setRegion(const std::string& r) {
  auto& s = S();
  if (s.region == r) return;
  s.region = r;
  s.regionSince = now();
}
void setCooldown(const std::string& skill, int64_t readyAt, int duration) { S().cooldowns[skill] = {readyAt, duration}; }

void toggleMute() {
  auto& s = S();
  s.settings.muted = !s.settings.muted;
  sfx::setMuted(s.settings.muted);
  saveSoon();
}

}  // namespace A
}  // namespace hc
