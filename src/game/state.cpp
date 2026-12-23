#include "game/state.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <cstdio>
#include <fstream>
#include <random>

#include <nlohmann/json.hpp>

#include "common/coop_rules.hpp"
#include "game/economy.hpp"
#include "game/progression.hpp"
#include "game/endgame.hpp"
#include "game/elements.hpp"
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
std::string kitFor(const std::string& jobId) {
  const JobDef* jb = jobs().job(jobId);
  std::string kit = jb ? jb->kit : DEFAULT_CHARACTER;
  return character(kit).id == kit ? kit : DEFAULT_CHARACTER;
}

std::string validJob(const std::string& jobId) {
  if (const JobDef* j = jobs().job(jobId); j && !j->hidden) return jobId;
  for (auto& jb : jobs().jobs)
    if (jb.kit == DEFAULT_CHARACTER) return jb.id;
  return jobs().jobs.empty() ? "" : jobs().jobs.front().id;
}

void resetProgress(GameState& s, const std::string& name, const std::string& mainJob) {
  std::string characterId = kitFor(mainJob);
  s.hero = Hero{};
  s.hero.name = name;
  s.hero.characterId = characterId;
  s.hero.build.mainJob = mainJob;
  s.hero.build.jobLevels[mainJob];  // job level 1
  s.wallet = {{"gold", 0}, {"shards", 0}, {"essence", 0}, {"seals", 0}};
  s.bag = {{"potion", econ::FLASK_BASE}, {"ether", econ::TONIC_MAX}, {"stamina", 1}};
  s.mats.clear();
  s.autoSalvage = 0, s.stashTabs = 1, s.flaskMax = econ::FLASK_BASE, s.flaskKills = 0, s.respecs = 0;
  s.elixir.clear(), s.elixirUntil = 0, s.flaskHealLeft = 0;
  s.owned.clear();
  s.equipment.clear();
  for (auto& slot : slotsFor(characterId)) s.equipment[slot] = "";
  // starter gear (phase 5): Common pieces the Main Job is proficient with
  s.worn.clear(), s.pack.clear(), s.stash.clear();
  {
    const auto& st = itemData().starter;
    std::vector<std::string> kit;
    if (st.count(mainJob)) kit = st.at(mainJob);
    else {
      const JobDef* j = jobs().job(mainJob);
      const ArchetypeDef* a = j ? jobs().archetype(j->archetype) : nullptr;
      std::string cls = a ? a->classId : "fighter";
      kit = cls == "tank" ? std::vector<std::string>{"sword", "shield", "plate"}
            : cls == "caster" ? std::vector<std::string>{"staff", "robe"}
            : cls == "support" ? std::vector<std::string>{"wand", "robe"}
                               : std::vector<std::string>{"sword", "coat"};
    }
    for (auto& b : kit) {
      ItemInst it = makeItem(b, 0, 1);
      s.worn[it.def().slot] = it;
    }
  }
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

json readSaveFile(const std::string& path) {
  std::ifstream f(path, std::ios::binary);
  if (!f) return nullptr;
  json j = json::parse(f, nullptr, false);
  return j.is_object() ? j : json(nullptr);
}

// The live save, or the backup of the last good one if the live file is missing or corrupt
// (a crash or a full disk mid-write). Saves from a newer build are refused, not half-loaded.
json readSave() {
  for (const std::string& p : {savePath(), savePath() + ".bak"}) {
    json j = readSaveFile(p);
    if (j.is_null()) continue;
    if (j.value("version", 0) > SAVE_VERSION) {  // keep a copy: a new game here would overwrite it
      std::error_code ec;
      fs::copy_file(p, savePath() + ".newer", fs::copy_options::skip_existing, ec);
      return nullptr;
    }
    return j;
  }
  return nullptr;
}
}  // namespace
void clampHeroVitals() { clampVitals(S()); }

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
  for (auto& [k, v] : ch.baseStats) st.v[k] = v;  // speed, lifesteal, ... still come from the kit
  // Items, blessings and passive cards still carry old-scale flat numbers: scale
  // them up to the new stat scale until gear (phase 5) and passives (phase 8) are redone.
  static const std::map<std::string, double> LEGACY = {{"maxHp", 5},  {"hpRegen", 5}, {"maxMp", 1.33},
                                                       {"mpRegen", 1.33}, {"atk", 2.86}, {"def", 20}};
  auto add = [&](const auto& bonus, double times) {
    for (auto& [k, v] : bonus) {
      auto it = LEGACY.find(k);
      st.v[k] += v * times * (it != LEGACY.end() ? it->second : 1);
    }
  };
  // The build's numbers (stats doc formulas) are the hero's combat stats.
  BuildStats b = computeBuild(s.hero.build, s.hero.level);
  st.v["maxHp"] = b.hp;
  st.v["maxMp"] = b.mp;
  st.v["atk"] = b.atk;
  st.v["matk"] = b.matk;
  st.v["def"] = b.def;
  st.v["res"] = b.res;
  st.v["magic"] = 1;  // spell multiplier on Magic Attack (old "magic" bonuses add to it)
  st.v["critRate"] = b.critRate;
  st.v["critDmg"] = b.critDmg;
  st.v["dodge"] = b.dodge;
  st.v["stamina"] = b.stamina;
  st.v["atkSpeed"] = b.atkSpeed;
  st.v["cdr"] = b.cdr;
  st.v["blockPower"] = b.blockPower;
  st.v["barrierHeal"] = b.barrierHeal;
  st.v["reactBonus"] = b.reactBonus;
  st.v["kitPower"] = 1, st.v["guard"] = 1;
  if (const JobDef* mj0 = jobs().job(s.hero.build.mainJob))
    if (const ArchetypeDef* a = jobs().archetype(mj0->archetype))
      st.v["kitPower"] = a->power * mj0->power, st.v["guard"] = a->guard * mj0->guard;
  add(s.blessings, 1);
  // ---- equipment (phase 5): worn items the Main Job may use
  {
    std::map<std::string, int> setCount;
    double weaponPenalty = 1;
    std::set<std::string> heavyOff, runes;
    const JobDef* mj = jobs().job(s.hero.build.mainJob);
    const JobDef* sj = jobs().job(s.hero.build.subJob);
    for (auto& [slot, it] : s.worn) {
      if (!canEquip(it, s.hero.build)) continue;
      const ItemBase& b = it.def();
      bool prof = proficient(it, s.hero.build);
      for (auto& [k, v] : enhancedMain(it)) {
        double m = (!prof && (k == "atk" || k == "matk") && b.weight.empty()) ? 0.7 : 1;
        st.v[k] += v * m;
      }
      for (auto& [k, v] : it.affixes) st.v[k] += v;
      // Runes: element Damage on weapons, element Resistance on everything else
      for (auto& r : it.runes)
        if (!r.empty()) {
          st.v[r + (b.weapon() ? "Dmg" : "Res")] += 0.06;
          runes.insert(r);
        }
      if (!prof && !b.weight.empty()) heavyOff.insert(b.weight);
      if (b.slot == "mainhand" && !b.attribute.empty()) {
        // the weapon's attribute adds +0.5 Attack (Magic Attack for Intellect/Spirit) per effective point
        double pts = effectivePoints(s.hero.build, b.attribute.c_str(), s.hero.level);
        st.v[b.attribute == "intellect" || b.attribute == "spirit" ? "matk" : "atk"] += 0.5 * pts * levelCurve(s.hero.level);  // grows with level like other flat attribute gains
        st.v["weaponRanged"] = b.ranged() ? 1 : 0;
        st.v["hasWeapon"] = 1;
        st.v["weaponPhysical"] = it.main.count("atk") ? 1 : 0;
        st.v["weaponHands"] = b.hands;
      }
      if (!it.set.empty()) setCount[it.set]++;
      if (const UniqueDef* u = itemData().unique(it.unique)) {
        for (auto& [k, v] : u->stats) st.v[k] += v;
        if (!u->flag.empty()) st.flags.insert(u->flag);
      }
      if (const RelicDef* r = itemData().relic(it.relic)) st.flags.insert("relic:" + r->id);
    }
    (void)weaponPenalty;
    // two Runes whose elements react (a Fusion pair): +5% reaction damage for each pair
    for (auto& a : runes)
      for (auto& c : runes)
        if (a < c && (react(elementFromId(a), elementFromId(c), false) || react(elementFromId(c), elementFromId(a), false)))
          st.v["reactBonus"] += 0.05;
    // elixir (10 min)
    if (const ElixirDef* e = elixir(s.elixir); e && s.elixirUntil > now()) {
      for (auto& [k, v] : e->stats) st.v[k] += v;
      for (auto& [k, v] : e->pct) st.v[k] *= 1 + v;
    }
    if (heavyOff.count("heavy")) st.v["atkSpeed"] -= 0.10, st.v["speed"] *= 0.95;
    else if (heavyOff.count("medium")) st.v["atkSpeed"] -= 0.05;
    for (auto& [id, n] : setCount) {
      const SetDef* sd = itemData().set(id);
      if (!sd) continue;
      int pieces = n;
      if (sd->family == "archetype") {
        bool main = mj && mj->archetype == sd->archetype, sub = sj && sj->archetype == sd->archetype;
        if (!main) pieces = sub ? std::min(n, 2) : 0;  // Sub-Job match: 2-piece bonus only
      }
      if (pieces >= 2) {
        for (auto& [k, v] : sd->twoStats) st.v[k] += v;
        if (sd->family == "elemental") st.v[sd->element + "Dmg"] += 0.10;
      }
      if (pieces >= 4) st.flags.insert("set4:" + sd->id);
    }
    st.v["atk"] *= 1 + st.v["atkPct"];
    st.v["matk"] *= 1 + st.v["matkPct"];
    for (const char* e : {"physical", "fire", "water", "wind", "lightning", "earth", "light", "dark"}) {
      st.v[std::string(e) + "Dmg"] = std::min(0.6, st.v[std::string(e) + "Dmg"]);
      st.v[std::string(e) + "Res"] = std::min(0.6, st.v[std::string(e) + "Res"]);
    }
    st.v["pen"] = std::min(0.5, st.v["pen"]);
    st.v["block"] = std::min(0.75, st.v["block"]);
    st.v["reactBonus"] = std::min(1.5, st.v["reactBonus"]);
  }

  std::map<std::string, double> pct;
  for (auto& [id, rank] : s.passives) {
    const Passive* p = passive(id);
    if (!p || !rank) continue;
    add(p->stats, rank);
    for (auto& [k, v] : p->pct) pct[k] += v * rank;
    if (!p->flag.empty()) st.flags.insert(p->flag);
  }
  // Paragon board (phase 10): +0.5% per point, added to the other percent bonuses
  for (auto& [k, n] : s.paragon.pts) {
    double v = n * paragon::PER_POINT;
    if (k == "critDmg") st.v["critDmg"] += v;
    else if (k == "find") st.v["expBoost"] += v, st.v["gemBoost"] += v, st.v["dropBoost"] += v;
    else pct[k] += v;
  }
  for (auto& [k, v] : pct) st.v[k] *= 1 + v;
  // Synergy Titles (phase 8): effects, not stats (Bloodreaver's Lifesteal is applied where it heals)
  if (const SynergyDef* sy = activeSynergy(s.hero.build)) st.flags.insert("syn:" + sy->id);
  if (fusionActive(s.hero.build)) st.flags.insert("fusion");
  for (const char* k : {"maxHp", "maxMp", "atk", "matk", "def", "res", "speed", "stamina"}) st.v[k] = std::round(st.v[k]);
  st.v["dashCdr"] = std::min(st.v["dashCdr"], 0.6);
  st.v["dodge"] = std::min(st.v["dodge"], 0.40);
  st.v["critRate"] = std::min(st.v["critRate"], 0.75);
  st.v["cdr"] = std::min(st.v["cdr"], 0.40);
  return st;
}
Stats getStats() { return getStats(S()); }

// ------------------------------------------------------------------ save / load

std::string saveDir() {
  fs::path dir;
  if (const char* o = std::getenv("HC_SAVE_DIR"); o && *o) dir = o;  // tests and portable installs
  else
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
  if (s.hero.name.empty() || s.noSave) return;
  json j;
  j["version"] = SAVE_VERSION;
  json jl = json::object();
  for (auto& [id, p] : s.hero.build.jobLevels) jl[id] = {{"level", p.level}, {"exp", p.exp}, {"tier", p.tier}, {"feat", p.feat}};
  j["hero"] = {{"name", s.hero.name}, {"characterId", s.hero.characterId}, {"level", s.hero.level}, {"exp", s.hero.exp},
               {"hp", s.hero.hp}, {"mp", s.hero.mp}, {"mainJob", s.hero.build.mainJob}, {"subJob", s.hero.build.subJob},
               {"attrs", s.hero.build.attrs}, {"jobLevels", jl},
               {"look", {{"hair", s.hero.look.hair}, {"dye", s.hero.look.dye}, {"skin", s.hero.look.skin}, {"body", s.hero.look.body}}}};
  j["wallet"] = s.wallet;
  j["bag"] = s.bag;
  j["owned"] = s.owned;
  json eq = json::object();
  for (auto& [slot, id] : s.equipment) eq[slot] = id.empty() ? json(nullptr) : json(id);
  j["equipment"] = eq;
  {
    json worn = json::object(), pack = json::array(), stash = json::array();
    for (auto& [slot, it] : s.worn) worn[slot] = itemToJson(it);
    for (auto& it : s.pack) pack.push_back(itemToJson(it));
    for (auto& it : s.stash) stash.push_back(itemToJson(it));
    j["gear"] = {{"worn", worn}, {"pack", pack}, {"stash", stash}, {"filter", s.lootFilter}};
    j["economy"] = {{"mats", s.mats},           {"autoSalvageMask", s.autoSalvage}, {"stashTabs", s.stashTabs},
                    {"flaskMax", s.flaskMax},   {"flaskKills", s.flaskKills},   {"respecs", s.respecs},
                    {"elixir", s.elixir},       {"elixirUntil", s.elixirUntil}};
  }
  j["progression"] = {{"feats", s.feats},
                      {"discovered", s.discovered},
                      {"titles", s.titles},
                      {"paragon", {{"level", s.paragon.level}, {"exp", s.paragon.exp}, {"pts", s.paragon.pts}}},
                      {"riftBest", s.riftBest}};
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
                   {"goldSpent", s.counters.goldSpent},   {"goldFromSales", s.counters.goldFromSales},
                   {"salvaged", s.counters.salvaged},     {"enhances", s.counters.enhances}, {"crafted", s.counters.crafted},
                   {"bolts", s.counters.bolts},           {"purchases", s.counters.purchases},
                   {"deaths", s.counters.deaths},         {"flawlessBosses", s.counters.flawlessBosses},
                   {"worldBossKills", s.counters.worldBossKills},
                   {"rushClears", s.counters.rushClears},
                   {"rushBest", s.counters.rushBest}};
  j["achievements"] = s.achievements;
  j["settings"] = {{"muted", s.settings.muted},
                   {"server", s.settings.server},
                   {"volume", s.settings.volume},
                   {"shake", s.settings.shake},
                   {"reduceFlash", s.settings.reduceFlash},
                   {"hitStop", s.settings.hitStop}};
  // Crash-safe write (save-systems): write a temp file and check it, keep the last good save
  // as .bak, then rename into place. A failed write never replaces a good save.
  static bool warned = false;
  bool ok = false;
  try {
    std::string path = savePath(), tmp = path + ".tmp";
    {
      std::ofstream f(tmp, std::ios::binary | std::ios::trunc);
      f << j.dump(2);
      f.flush();
      ok = f.good();
    }
    std::error_code ec;
    if (ok) {
      if (fs::exists(path, ec) && !readSaveFile(path).is_null()) fs::copy_file(path, path + ".bak", fs::copy_options::overwrite_existing, ec);
      fs::rename(tmp, path, ec);
      ok = !ec;
    }
    if (!ok) fs::remove(tmp, ec);
  } catch (...) {
    ok = false;
  }
  if (!ok && !warned) toast("Could not save your progress", "info", "", "Check free disk space; the game keeps trying.");
  warned = !ok;
}

void saveSoon() { saveDueAt = now() + 800; }

// --save-test: round trip, corrupt-primary fallback to .bak, newer-version refusal (save-systems).
// Runs only in the folder HC_SAVE_DIR names, never in the real save folder.
bool saveSelfTest() {
  auto& s = S();
  bool ok = true;
  auto check = [&](bool c, const char* what) {
    std::printf("%s  %s\n", c ? "PASS" : "FAIL", what);
    ok = ok && c;
  };
  const char* dirEnv = std::getenv("HC_SAVE_DIR");
  if (!dirEnv || !*dirEnv) {  // never touch the player's real save
    std::printf("--save-test needs HC_SAVE_DIR set to an empty scratch folder\n");
    return false;
  }
  std::error_code ec;
  for (const char* ext : {"", ".bak", ".tmp", ".newer"}) fs::remove(savePath() + ext, ec);
  newGame("Saver", "");
  s.hero.level = 7;
  saveNow();
  s.hero.level = 9;
  saveNow();  // level 7 is now the backup
  check(readSaveFile(savePath())["hero"].value("level", 0) == 9, "save round-trips");
  check(readSaveFile(savePath() + ".bak")["hero"].value("level", 0) == 7, "previous save kept as .bak");
  check(!fs::exists(savePath() + ".tmp"), "no temp file left behind");
  { std::ofstream(savePath(), std::ios::trunc) << "{\"version\": 2, \"he"; }  // a crash mid-write
  detectSave();
  check(s.hasSave && readSave()["hero"].value("level", 0) == 7, "corrupt save falls back to .bak");
  s.hero.level = 11;
  saveNow();
  check(readSaveFile(savePath() + ".bak")["hero"].value("level", 0) == 7, "corrupt file never becomes the backup");
  json newer = readSaveFile(savePath());
  newer["version"] = SAVE_VERSION + 1;
  { std::ofstream(savePath(), std::ios::trunc) << newer.dump(); }
  fs::remove(savePath() + ".bak", ec);
  detectSave();
  check(!s.hasSave && fs::exists(savePath() + ".newer"), "newer save refused and kept aside");
  for (const char* ext : {"", ".bak", ".tmp", ".newer"}) fs::remove(savePath() + ext, ec);
  std::printf("%s\n", ok ? "SAVE_ROUNDTRIP ok" : "SAVE_ROUNDTRIP FAIL");
  return ok;
}


void detectSave() {
  auto& s = S();
  json save = readSave();
  // Saves from before the job system (no version) are ignored: fresh start.
  s.hasSave = !save.is_null() && save.contains("hero") && save.value("version", 0) >= SAVE_VERSION;
  if (!save.is_null() && save.contains("settings")) {
    s.settings.muted = save["settings"].value("muted", false);
    s.settings.server = save["settings"].value("server", std::string());
    s.settings.volume = std::clamp(save["settings"].value("volume", 1.0), 0.0, 1.0);
    s.settings.shake = std::clamp(save["settings"].value("shake", 1.0), 0.0, 1.0);
    s.settings.reduceFlash = save["settings"].value("reduceFlash", false);
    s.settings.hitStop = save["settings"].value("hitStop", true);
  }
  s.savedName = s.hasSave ? save["hero"].value("name", std::string()) : "";
  s.savedCharacter = s.hasSave ? save["hero"].value("characterId", std::string()) : "";
  s.savedJob = s.hasSave ? save["hero"].value("mainJob", std::string()) : "";
  sfx::setMuted(s.settings.muted);
  sfx::setVolume(s.settings.volume);
}

void newGame(const std::string& rawName, const std::string& rawJob, const Look& look) {
  auto& s = S();
  std::string mainJob = validJob(rawJob);
  std::string characterId = kitFor(mainJob);
  std::string name = rawName;
  name.erase(0, name.find_first_not_of(" \t"));
  name.erase(name.find_last_not_of(" \t") + 1);
  if (name.empty()) name = character(characterId).defaultName;
  resetProgress(s, name, mainJob);
  s.hero.look = validLook(look);
  startPlaying();
  clampVitals(s);
  saveNow();
  s.hasSave = true;
  s.savedName = name;
  s.savedCharacter = characterId;
  s.savedJob = mainJob;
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
  if (save.is_null() || !save.contains("hero") || save.value("version", 0) < SAVE_VERSION) return newGame("", "");
  auto& s = S();
  const json& h = save["hero"];
  resetProgress(s, h.value("name", std::string("Wanderer")), validJob(h.value("mainJob", std::string())));
  s.hero.level = std::clamp(h.value("level", 1), 1, MAX_LEVEL);
  if (h.contains("look") && h["look"].is_object()) {
    const json& lk = h["look"];
    s.hero.look = validLook({lk.value("hair", std::string()), lk.value("dye", std::string()), lk.value("skin", std::string()), lk.value("body", std::string())});
  }
  {
    Build& b = s.hero.build;
    std::string sub = h.value("subJob", std::string());
    if (jobs().job(sub) && sub != b.mainJob) b.subJob = sub;
    if (h.contains("attrs") && h["attrs"].is_object())
      for (const char* a : ATTRS)
        if (h["attrs"].contains(a) && h["attrs"][a].is_number_integer()) b.attrs[a] = std::max(0, h["attrs"][a].get<int>());
    if (pointsSpent(b) > pointsEarned(s.hero.level)) b.attrs.clear();  // corrupt: refund all
    if (h.contains("jobLevels") && h["jobLevels"].is_object())
      for (auto& [id, v] : h["jobLevels"].items())
        if (jobs().job(id) && v.is_object())
          b.jobLevels[id] = {std::clamp(v.value("level", 1), 1, JOB_MAX_LEVEL), std::max(0.0, v.value("exp", 0.0)),
                             std::clamp(v.value("tier", 0), 0, 2), v.value("feat", false)};
  }
  if (save.contains("progression") && save["progression"].is_object()) {
    const json& pg = save["progression"];
    if (pg.contains("feats") && pg["feats"].is_object())
      for (auto& [k, v] : pg["feats"].items())
        if (v.is_number()) s.feats[k] = v.get<double>();
    for (const char* key : {"discovered", "titles"})
      if (pg.contains(key) && pg[key].is_array())
        for (auto& v : pg[key])
          if (v.is_string()) (std::string(key) == "discovered" ? s.discovered : s.titles).insert(v.get<std::string>());
    if (pg.contains("paragon") && pg["paragon"].is_object()) {
      const json& pa = pg["paragon"];
      s.paragon.level = std::max(0, pa.value("level", 0));
      s.paragon.exp = std::max(0.0, pa.value("exp", 0.0));
      if (pa.contains("pts") && pa["pts"].is_object())
        for (auto& [k, v] : pa["pts"].items())
          if (v.is_number_integer()) s.paragon.pts[k] = std::clamp(v.get<int>(), 0, paragon::CAP);
      if (paragon::spent(s) > std::min(s.paragon.level, paragon::FULL)) s.paragon.pts.clear();  // corrupt: refund
    }
    s.riftBest = std::max(0, pg.value("riftBest", 0));
  }
  {  // a hidden Main/Sub Job that isn't discovered (edited save): fall back
    Build& b = s.hero.build;
    std::string savedMain = h.value("mainJob", std::string());
    if (savedMain != b.mainJob && jobKnown(s, savedMain)) {
      b.mainJob = savedMain;
      b.jobLevels[savedMain];
    }
    if (!b.subJob.empty() && !jobKnown(s, b.subJob)) b.subJob.clear();
    s.hero.characterId = kitIdFor(b);
    const BodyOption* skin = bodyOption(s.hero.look.body);
    if (skin && !bodyKnown(s, *skin)) s.hero.look.body.clear();
  }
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
  s.worn.clear(), s.pack.clear(), s.stash.clear();
  if (save.contains("gear") && save["gear"].is_object()) {
    const json& g = save["gear"];
    if (g.contains("worn") && g["worn"].is_object())
      for (auto& [slot, v] : g["worn"].items()) {
        ItemInst it = itemFromJson(v);
        if (itemData().base(it.base)) s.worn[slot] = it;
      }
    for (const char* key : {"pack", "stash"})
      if (g.contains(key) && g[key].is_array())
        for (auto& v : g[key]) {
          ItemInst it = itemFromJson(v);
          if (itemData().base(it.base)) (std::string(key) == "pack" ? s.pack : s.stash).push_back(it);
        }
    s.lootFilter = g.value("filter", false);
  }
  s.mats.clear();
  if (save.contains("economy") && save["economy"].is_object()) {
    const json& e = save["economy"];
    if (e.contains("mats") && e["mats"].is_object())
      for (auto& [k, v] : e["mats"].items())
        if (v.is_number()) s.mats[k] = v;
    // older saves kept one "up to this rarity" number (-1 off .. 2 Rare)
    int upTo = std::clamp(e.value("autoSalvage", -1), -1, 2);
    s.autoSalvage = e.value("autoSalvageMask", (1 << (upTo + 1)) - 1) & ((1 << (AUTO_SALVAGE_MAX + 1)) - 1);
    s.stashTabs = e.value("stashTabs", 1), s.flaskMax = e.value("flaskMax", 3);
    s.flaskKills = e.value("flaskKills", 0), s.respecs = e.value("respecs", 0);
    s.elixir = e.value("elixir", ""), s.elixirUntil = e.value("elixirUntil", (int64_t)0);
  } else {
    s.autoSalvage = 0, s.stashTabs = std::max(1, ((int)s.stash.size() + 49) / 50), s.flaskMax = 3, s.respecs = 0;
  }
  if (s.wallet.count("gems")) s.wallet["gold"] += s.wallet["gems"], s.wallet.erase("gems");  // phase 5 saves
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
    k.goldSpent = c.value("goldSpent", 0), k.goldFromSales = c.value("goldFromSales", 0);
    k.salvaged = c.value("salvaged", 0), k.enhances = c.value("enhances", 0), k.crafted = c.value("crafted", 0);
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
  s.pendingPerks = save.value("pendingPerks", 0);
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
  int lost = (int)std::floor(s.wallet["gold"] * 0.1);
  Stats st = getStats(s);
  s.screen = Screen::Playing;
  s.wallet["gold"] -= lost;
  s.hero.hp = st["maxHp"];
  s.hero.mp = st["maxMp"];
  refillFlasks();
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
  double overflow = 0;
  if (level >= MAX_LEVEL) overflow = exp, exp = 0;  // past level 100: Paragon levels
  int from = s.hero.level;
  s.hero.level = level;
  s.hero.exp = exp;
  // Shared EXP pool: Main Job 100%, Sub-Job 50%.
  auto jobGain = [&](const std::string& id, double share) {
    if (id.empty()) return;
    JobProgress& p = s.hero.build.jobLevels[id];
    if (p.level >= JOB_MAX_LEVEL) return;
    p.exp += amount * share;
    int before = p.level;
    while (p.level < JOB_MAX_LEVEL && p.exp >= jobExpToNext(p.level)) p.exp -= jobExpToNext(p.level), p.level++;
    if (p.level >= JOB_MAX_LEVEL) p.exp = 0;
    // Job levels mostly track hero levels, so only milestones get a toast.
    if (p.level / 10 > before / 10)
      if (const JobDef* jb = jobs().job(id)) toast(jb->name + " reached job Lv. " + std::to_string(p.level), "level");
  };
  jobGain(s.hero.build.mainJob, 1.0);
  jobGain(s.hero.build.subJob, jobTier(s.hero.build, s.hero.build.subJob) >= 1 ? SUB_EXP_SHARE_AWAKENED : SUB_EXP_SHARE);
  checkEvolutions();
  paragonGain(overflow);
  if (leveled) {
    Stats st = getStats(s);
    s.hero.hp = st["maxHp"];
    s.hero.mp = st["maxMp"];
    // A passive pick every 5 hero levels; every level gives attribute points.
    int picks = level / PASSIVE_EVERY - from / PASSIVE_EVERY;
    s.pendingPerks += picks;
    if (picks && s.perkOffer.empty()) s.perkOffer = offerFor(s);
    std::string sub = "+" + std::to_string(POINTS_PER_LEVEL * leveled) + " attribute points (menu: Hero)";
    if (picks) sub += " · choose a passive skill";
    if (from < SUBJOB_LEVEL && level >= SUBJOB_LEVEL) sub += " · Sub-Job slot unlocked";
    toast("Level up! Lv. " + std::to_string(s.hero.level), "level", "", sub);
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
  if (kind == "gold") s.counters.gemsEarned += amount;
  checkAchievements();
  saveSoon();
}

void addConsumable(const std::string& id, int n) {
  auto& s = S();
  s.bag[id] += n;
  // the flask and tonic hold charges: pickups refill them up to their size
  if (id == "potion") s.bag[id] = std::min(s.bag[id], s.flaskMax);
  if (id == "ether") s.bag[id] = std::min(s.bag[id], econ::TONIC_MAX);
  saveSoon();
}

void useConsumable(const std::string& id) {
  auto& s = S();
  if (s.bag[id] <= 0 || s.screen != Screen::Playing) return;
  Stats st = getStats(s);
  if (id == "potion" && s.hero.hp + s.flaskHealLeft >= st["maxHp"]) return toast("HP is already full");
  if (id == "ether" && s.hero.mp >= st["maxMp"]) return toast("MP is already full");
  if (id == "stamina" && (s.stamina < 0 || s.stamina >= st["stamina"])) return toast("Stamina is already full");
  s.bag[id]--;
  featEvent("consumables");
  if (id == "potion") {  // flask: 35% Max HP over 2 s
    s.flaskHealLeft += std::ceil(st["maxHp"] * econ::FLASK_HEAL);
    s.flaskHealRate = s.flaskHealLeft / 2;
  }
  if (id == "ether") restoreMp(std::ceil(st["maxMp"] * econ::TONIC_MP));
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
  // Chests that held a named piece now hold a rolled item (phase 5), Uncommon or better.
  if (!loot.item.empty() || !loot.gear.empty()) {
    DropCtx ctx;
    ctx.level = S().hero.level, ctx.source = "chest", ctx.minRarity = 1, ctx.mainJob = S().hero.build.mainJob, ctx.discovered = S().discovered;
    ItemInst it = rollItem(ctx);
    const RarityDef& r = it.rar();
    if (addItem(it)) toast("Found " + itemName(it), "item", "assets/items/icons/" + it.def().icon + ".png", r.name + " " + slotName(it.def().slot));
    else toast("Your bag is full: " + itemName(it) + " was left behind");
  }
  for (auto& [cur, n] : {std::pair<std::string, int>{"gold", loot.gems}, {"shards", loot.shards}}) {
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
  const Character& kit = character(s.hero.characterId);
  std::string owner = kit.gearOwner.empty() ? kit.id : kit.gearOwner;
  if (!it || (!it->owner.empty() && it->owner != owner)) return;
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

// ---- equipment (phase 5)

bool addItem(const ItemInst& it) {
  auto& s = S();
  if ((int)s.pack.size() >= PACK_SIZE) return false;
  s.pack.push_back(it);
  saveSoon();
  return true;
}

const ItemInst* wornIn(const std::string& slot) {
  auto it = S().worn.find(slot);
  return it == S().worn.end() ? nullptr : &it->second;
}

void equipFromPack(size_t index) {
  auto& s = S();
  if (index >= s.pack.size()) return;
  ItemInst item = s.pack[index];
  std::string why;
  if (!canEquip(item, s.hero.build, &why)) {
    sfx::error();
    toast(why);
    return;
  }
  const ItemBase& b = item.def();
  std::vector<std::string> out = {b.slot};
  if (b.slot == "mainhand" && b.hands == 2) out.push_back("offhand");
  if (b.slot == "offhand")
    if (const ItemInst* w = wornIn("mainhand"); w && w->def().hands == 2) out.push_back("mainhand");
  int freeNeeded = 0;
  for (auto& sl : out) freeNeeded += s.worn.count(sl) ? 1 : 0;
  if ((int)s.pack.size() - 1 + freeNeeded > PACK_SIZE) {
    sfx::error();
    toast("Your bag is full");
    return;
  }
  s.pack.erase(s.pack.begin() + (long)index);
  for (auto& sl : out)
    if (auto w = s.worn.find(sl); w != s.worn.end()) {
      s.pack.insert(s.pack.begin() + (long)std::min(index, s.pack.size()), w->second);
      s.worn.erase(w);
    }
  s.worn[b.slot] = item;
  clampVitals(s);
  sfx::equip();
  saveSoon();
}

void unequipSlot(const std::string& slot) {
  auto& s = S();
  auto w = s.worn.find(slot);
  if (w == s.worn.end()) return;
  if ((int)s.pack.size() >= PACK_SIZE) {
    sfx::error();
    toast("Your bag is full");
    return;
  }
  s.pack.push_back(w->second);
  s.worn.erase(w);
  clampVitals(s);
  sfx::equip();
  saveSoon();
}

void packToStash(size_t index) {
  auto& s = S();
  if (index >= s.pack.size()) return;
  if ((int)s.stash.size() >= stashSize()) return toast("Your stash is full: buy another tab at the shrine");
  s.stash.push_back(s.pack[index]);
  s.pack.erase(s.pack.begin() + (long)index);
  saveSoon();
}

void stashToPack(size_t index) {
  auto& s = S();
  if (index >= s.stash.size()) return;
  if ((int)s.pack.size() >= PACK_SIZE) return toast("Your bag is full");
  s.pack.push_back(s.stash[index]);
  s.stash.erase(s.stash.begin() + (long)index);
  saveSoon();
}

void discardFromPack(size_t index) {
  auto& s = S();
  if (index >= s.pack.size()) return;
  toast("Dropped " + itemName(s.pack[index]));
  s.pack.erase(s.pack.begin() + (long)index);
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
  if (e->kind == "upgrade" && e->stat == "flask" && s.flaskMax >= econ::FLASK_MAX) return false;
  if (e->kind == "upgrade" && e->stat == "stash" && s.stashTabs >= econ::STASH_TABS) return false;
  for (auto& [cur, n] : price) {
    s.wallet[cur] -= n;
    if (cur == "gold") s.counters.goldSpent += n;
  }
  s.purchases[entryId]++;
  s.counters.purchases++;
  if (e->kind == "consumable") s.bag[e->item]++;
  if (e->kind == "upgrade" && e->stat == "flask") s.flaskMax++, s.bag["potion"] = s.flaskMax;
  if (e->kind == "upgrade" && e->stat == "stash") s.stashTabs++;
  if (e->kind == "blessing") {
    s.blessings[e->stat] += e->amount;
    clampVitals(s);
  }
  sfx::coin();
  checkAchievements();
  saveSoon();
  return true;
}

void openForge() {
  S().overlay = Overlay::Forge;
  sfx::shrine();
}

void prayAtShrine() {
  auto& s = S();
  Stats st = getStats(s);
  s.hero.hp = st["maxHp"];
  s.hero.mp = st["maxMp"];
  refillFlasks();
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
  if (!bossDefeated(s, id)) {
    s.world.bossesDefeated.push_back(id);
    s.wallet["seals"]++;  // Job Seal: first clear of each boss
    toast("+1 Job Seal", "info", "assets/items/icons/job_seal.png", "First clear");
  }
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

void worldBossReward(const std::string& id, int exp, int gems, int shards, int team, const std::vector<std::string>& shareWith) {
  const WorldBossDef* def = worldBossDef(id);
  if (!def) return;
  {  // personal loot (phase 9): an Epic or better for each hero, shareable with party members who were there for 2 hours
    DropCtx ctx;
    ctx.level = S().hero.level, ctx.source = "boss", ctx.minRarity = 3, ctx.mainJob = S().hero.build.mainJob, ctx.discovered = S().discovered;
    ItemInst it = rollItem(ctx);
    it.droppedAt = now(), it.sharedWith = shareWith;
    if (!addItem(it)) S().stash.push_back(it);
    toast("Personal loot: " + itemName(it), "item", "", shareWith.empty() ? "Yours alone" : "Can go to your party for 2 hours");
    if (S().dev) std::printf("COOP loot %s rarity %d ilvl %d sharedWith %zu\n", itemName(it).c_str(), it.rarity, it.ilvl, shareWith.size()), std::fflush(stdout);
  }
  S().counters.worldBossKills[id]++;
  toast(std::string(def->name) + " is vanquished!", "level", "",
        "Victory with " + std::to_string(team) + " heroes · +" + std::to_string(exp) + " EXP");
  sfx::achievement();
  flashEmote("laugh", 2000);
  addCurrency("gold", gems);
  addCurrency("shards", shards);
  S().wallet["seals"]++;  // Job Seal for each world boss victory
  gainExp(exp);
  saveNow();
}

void setWorldBossBar(const std::optional<WorldBossBar>& bar) { S().worldBoss = bar; }

const std::string& accountId() {
  static std::string id;
  if (!id.empty()) return id;
  fs::path p = fs::path(saveDir()) / "account.json";
  if (!S().noSave) {
    std::ifstream f(p.string());
    json j = f ? json::parse(f, nullptr, false) : json();
    if (j.is_object()) id = j.value("id", std::string());
  }
  if (id.empty()) {
    static const char* HEX = "0123456789abcdef";
    std::random_device rd;
    for (int i = 0; i < 16; i++) id += HEX[rd() % 16];
    if (!S().noSave) std::ofstream(p.string()) << json{{"id", id}}.dump();
  }
  return id;
}

std::string tradeBlockFor(const ItemInst& it, int toLevel, const std::string& toUid) {
  return coop::tradeBlock(itemToJson(it), toLevel, toUid, now());
}

void applyTrade(const json& gave, int gaveGold, const json& got, int gotGold) {
  auto& s = S();
  for (auto& g : gave) {
    int64_t uid = g.value("uid", (int64_t)0);
    auto it = std::find_if(s.pack.begin(), s.pack.end(), [&](const ItemInst& x) { return x.uid == uid; });
    if (it != s.pack.end()) s.pack.erase(it);
  }
  s.wallet["gold"] = std::max(0, s.wallet["gold"] - gaveGold) + std::max(0, gotGold);
  int n = 0;
  for (auto& g : got) {
    ItemInst it = itemFromJson(g);
    it.uid = newItemUid();
    if (coop::bindsOnTrade(it.rarity)) it.bound = true;  // Epic and Legendary: tradeable once
    it.sharedWith.clear(), it.droppedAt = 0;
    if (!addItem(it)) s.stash.push_back(it);
    n++;
  }
  toast("Trade complete", "item", "", "+" + std::to_string(n) + " items, " + std::to_string(gotGold - gaveGold) + " gold");
  sfx::coin();
  saveNow();
}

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
    s.wallet["gold"] += a->reward;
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


// ------------------------------------------------------------------ character building

BuildStats buildStats() { return computeBuild(S().hero.build, S().hero.level); }

int unspentPoints() { return pointsEarned(S().hero.level) - pointsSpent(S().hero.build); }

bool canRespec() { return S().hero.level <= FREE_RESPEC_LEVEL; }

namespace {
/** Keep HP/MP fractions when max values change. */
template <class F>
void keepVitals(F&& change) {
  auto& s = S();
  Stats before = getStats(s);
  change();
  Stats after = getStats(s);
  if (before["maxHp"] > 0) s.hero.hp = std::min(after["maxHp"], s.hero.hp * after["maxHp"] / before["maxHp"]);
  if (before["maxMp"] > 0) s.hero.mp = std::min(after["maxMp"], s.hero.mp * after["maxMp"] / before["maxMp"]);
  saveSoon();
}
}  // namespace

void allocate(const std::string& attr, int delta) {
  auto& b = S().hero.build;
  if (std::find(ATTRS.begin(), ATTRS.end(), attr) == ATTRS.end()) return;
  if (delta > 0) delta = std::min(delta, unspentPoints());
  if (delta < 0) {
    if (!canRespec()) return sfx::error();
    delta = std::max(delta, -b.attrs[attr]);
  }
  if (!delta) return sfx::error();
  keepVitals([&] { b.attrs[attr] += delta; });
}

void resetAttributes() {
  if (!canRespec()) return paidRespec();
  keepVitals([] { S().hero.build.attrs.clear(); });
}

void paidRespec() {
  auto& s = S();
  if (canRespec()) return resetAttributes();
  if (!pay(econ::respecCost(s.hero.level, s.respecs))) return;
  s.respecs++;
  keepVitals([] { S().hero.build.attrs.clear(); });
  toast("Attributes reset");
}

void setSubJob(const std::string& jobId) {
  auto& s = S();
  if (s.hero.level < SUBJOB_LEVEL && !jobId.empty()) return sfx::error();
  if (!jobId.empty() && (!jobKnown(s, jobId) || jobId == s.hero.build.mainJob)) return sfx::error();
  s.hero.build.subJob = jobId;
  if (!jobId.empty()) s.hero.build.jobLevels[jobId];  // starts at job level 1
  refreshKit();
  saveSoon();
}

// ------------------------------------------------------------------ archetype meter

const MeterDef* heroMeter() {
  const JobDef* jb = jobs().job(S().hero.build.mainJob);
  return jb ? meterFor(jb->archetype) : nullptr;
}

void meterEvent(const std::string& event) {
  const MeterDef* m = heroMeter();
  if (!m) return;
  auto& s = S();
  if (m->effect == "heat" && overheated()) return;  // no build-up while overheated
  double setMul = m->effect == "edge" && getStats().has("set4:edge_dusk") ? 1.5 : 1;  // Edge of Dusk
  double gain = setMul * (event == "hit" ? m->onHit : event == "hurt" ? m->onHurt : event == "basic" ? m->onBasic
              : event == "spell" ? m->onSpell : event == "heal" ? m->onHeal : 0);
  if (gain <= 0) return;
  bool wasFull = s.meter >= 100;
  s.meter = std::min(100.0, s.meter + gain);
  if (s.meter >= 100 && !wasFull) {
    if (m->effect == "heat") {
      s.overheatUntil = now() + (getStats().has("set4:cinder_regalia") ? 9000 : 6000);
      s.meter = 0;
      toast("Overheat!", "perk", "", "Spells deal 30% more damage for 6 s");
    } else {
      toast(m->name + " is full", "perk");
    }
    sfx::equip();
  }
}

bool spendMeter(const std::string& effect) {
  const MeterDef* m = heroMeter();
  if (!m || m->effect != effect || S().meter < 100) return false;
  S().meter = 0;
  return true;
}

bool overheated() { return now() < S().overheatUntil; }

bool heroHas(const std::string& status) {
  auto it = S().heroStatus.find(status);
  return it != S().heroStatus.end() && now() < it->second;
}
void heroBuff(const std::string& status, int64_t ms) {
  auto& until = S().heroStatus[status];
  until = std::max(until, now() + ms);
}
int heroDebuffs() {
  int n = 0;
  for (const char* d : {"burn", "chill", "slow", "weaken"}) n += heroHas(d);
  return n;
}
void cleanseHero() {
  for (const char* bad : {"burn", "chill", "slow", "weaken"}) S().heroStatus.erase(bad);
}

}  // namespace A
}  // namespace hc
