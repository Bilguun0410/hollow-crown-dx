#include "game/enemies.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "game/build.hpp"
#include "game/items.hpp"
#include "game/state.hpp"
#include "game/util.hpp"

namespace hc {

// One global calibration factor on enemy HP, fitted to the measured times to kill
// (dev: --dev, F12 runs the time-to-kill test and writes ttk_log.csv).
static constexpr double TTK_CAL = 1.0;

const std::vector<RoleDef>& roles() {
  static const std::vector<RoleDef> R = {
      // id, name, ttk s, hit share, Defense x, EXP x
      {"brute", "Brute", 3.6, 0.07, 1.3, 1.4},
      {"skirmisher", "Skirmisher", 2.5, 0.06, 0.8, 1.0},
      {"caster", "Caster", 2.5, 0.07, 0.7, 1.0},
      {"summoner", "Summoner", 3.0, 0.05, 0.8, 1.2},
      {"healer", "Healer", 3.0, 0.05, 0.9, 1.2},
      {"disruptor", "Disruptor", 3.0, 0.06, 0.9, 1.1},
      {"minion", "Minion", 2.0, 0.04, 0.6, 0.4},
      {"boss", "Boss", 180.0, 0.30, 1.3, 1.0},
  };
  return R;
}

const RoleDef& role(const std::string& id) {
  for (auto& r : roles())
    if (r.id == id) return r;
  return roles()[1];
}

std::string roleOf(const std::string& type) {
  static const std::map<std::string, std::string> OLD = {
      {"slime", "minion"},  {"redslime", "brute"}, {"bat", "skirmisher"}, {"skeleton", "caster"},
      {"scorpion", "brute"}, {"imp", "caster"},     {"wolf", "skirmisher"}, {"wisp", "disruptor"},
  };
  auto it = OLD.find(type);
  if (it != OLD.end()) return it->second;
  auto m = MONSTERS.find(type);
  if (m == MONSTERS.end()) return "skirmisher";
  if (!m->second.role.empty()) return m->second.role;
  for (auto& r : roles())
    if (r.id == m->second.ai) return r.id;  // the role enemies use their role as their AI
  return "skirmisher";
}

const std::vector<EliteAffix>& eliteAffixes() {
  static const std::vector<EliteAffix> A = {
      {"shielded", "Shielded", "assets/icons/aff_shielded.png", "A barrier of 30% Max HP that returns after 5 s without hits"},
      {"hasted", "Hasted", "assets/icons/aff_hasted.png", "+40% move speed, attacks 30% more often"},
      {"vampiric", "Vampiric", "assets/icons/aff_vampiric.png", "Heals for its hits on you"},
      {"enraged", "Enraged", "assets/icons/aff_enraged.png", "Below half HP: +40% Attack, +25% speed"},
      {"explosive", "Explosive", "assets/icons/aff_explosive.png", "Explodes 1 s after it dies"},
      {"regenerating", "Regenerating", "assets/icons/aff_regenerating.png", "Heals 2% HP a second when not hit for 3 s"},
  };
  return A;
}

const EliteAffix* eliteAffix(const std::string& id) {
  for (auto& a : eliteAffixes())
    if (a.id == id) return &a;
  return nullptr;
}

// ------------------------------------------------------------------ reference hero

namespace {
struct JobRef { double hp, def, res, base, hitsPerSec, critMul, levelK; };
}  // namespace
namespace {

}  // namespace

void referenceLoadout(GameState& s, const std::string& jobId, int L) {
  const JobDef* jb = jobs().job(jobId);
  s.hero.level = L;
  s.hero.build.mainJob = jobId;
  s.hero.build.attrs.clear();
  s.hero.characterId = jb ? jb->kit : DEFAULT_CHARACTER;
  if (character(s.hero.characterId).id != s.hero.characterId) s.hero.characterId = DEFAULT_CHARACTER;
  // points: 50% / 30% into the job's affinities, 20% Vitality
  int pts = pointsEarned(L);
  std::string a1 = jb ? jb->affinity[0] : "might", a2 = jb ? jb->affinity[1] : "vitality";
  s.hero.build.attrs[a1] += pts * 5 / 10;
  s.hero.build.attrs[a2] += pts * 3 / 10;
  s.hero.build.attrs["vitality"] += pts - pts * 5 / 10 - pts * 3 / 10;
  std::vector<std::string> kit = itemData().starter.count(jobId) ? itemData().starter.at(jobId) : itemData().starter.at("_default");
  std::string body = "coat";
  for (auto& b : kit)
    if (const ItemBase* ib = itemData().base(b); ib && ib->slot == "body") body = b;
  if (body == "plate") kit.insert(kit.end(), {"helm", "gauntlets", "greaves"});
  else if (body == "robe") kit.insert(kit.end(), {"circlet", "bracers", "sandals"});
  else kit.insert(kit.end(), {"hood", "gloves", "boots"});
  kit.insert(kit.end(), {"amulet", "ring"});
  s.worn.clear();
  for (auto& b : kit) {
    ItemInst it = makeItem(b, 2, L);
    it.affixes.clear();  // main stats only: a fair floor for "level-appropriate"
    s.worn[it.def().slot] = it;
  }
}

namespace {
/** One starting job at a level, dressed by referenceLoadout. */
JobRef jobRef(const std::string& jobId, int L) {
  static GameState s;  // scratch state, never the player's
  s = GameState{};
  referenceLoadout(s, jobId, L);
  Stats st = A::getStats(s);
  const Character& ch = character(s.hero.characterId);
  bool ranged = st["hasWeapon"] > 0 ? st["weaponRanged"] > 0 : ch.rangedBasic;
  bool physical = !ranged || st["weaponPhysical"] > 0;
  JobRef r;
  r.hp = st["maxHp"], r.def = st["def"], r.res = st["res"];
  double power = ch.slash.power > 0 ? ch.slash.power : 1;
  r.base = (physical ? st["atk"] : st["matk"] * st["magic"]) * power;
  r.hitsPerSec = 1000.0 / std::max(150, ch.slash.cooldown) * (1 + st["atkSpeed"]);
  r.critMul = 1 + std::min(0.75, st["critRate"]) * (st["critDmg"] - 1);
  r.levelK = 100 + 10.0 * L;
  return r;
}

const std::vector<std::string>& refJobs() {
  static const std::vector<std::string> J = {"paladin", "shadowblade", "pyromancer", "priest"};
  return J;
}
}  // namespace

const RefHero& refHero(int level) {
  static std::map<int, RefHero> cache;
  level = std::clamp(level, 1, 200);
  auto it = cache.find(level);
  if (it != cache.end()) return it->second;
  RefHero h{0, 0, 0};
  for (auto& j : refJobs()) {
    JobRef r = jobRef(j, level);
    h.hp += r.hp / refJobs().size(), h.def += r.def / refJobs().size(), h.res += r.res / refJobs().size();
  }
  return cache[level] = h;
}

double refDps(int level, double targetDef) {
  static std::map<int, std::vector<JobRef>> cache;
  level = std::clamp(level, 1, 200);
  auto& v = cache[level];
  if (v.empty())
    for (auto& j : refJobs()) v.push_back(jobRef(j, level));
  // Basic attacks plus skills: skills add about a quarter on top of basic attack damage.
  constexpr double SKILL_MIX = 1.25;
  double dps = 0;
  for (auto& r : v) dps += r.base * r.hitsPerSec * r.critMul * SKILL_MIX * r.levelK / (r.levelK + targetDef);
  return dps / v.size();
}

// ------------------------------------------------------------------ monsters and bosses

static double avgDef(int L) { return averageHero().at("def") * levelCurve(L); }

static void scaleStats(MonsterDef& m, const RoleDef& r, int L, double hpMul, double atkMul) {
  double oldAtk = m.atk;
  const RefHero& h = refHero(L);
  m.level = L;
  m.def = std::round(avgDef(L) * r.defMul);
  m.hp = std::round(std::max(1.0, r.ttk * refDps(L, m.def) * TTK_CAL * hpMul));
  m.atk = std::round(r.hit * h.hp / mitigation(h.def, L) * atkMul);
  if (m.hasRanged && oldAtk > 0) m.ranged.atk = std::round(m.ranged.atk / oldAtk * m.atk);
}

MonsterDef monsterAt(const std::string& type, int level, bool elite) {
  MonsterDef m = MONSTERS.at(type);
  if (m.ai == "dummy" || m.ai == "shadow") return m;
  int baseL = m.level;
  m.role = roleOf(type);
  const RoleDef& r = role(m.role);
  scaleStats(m, r, level, elite ? ELITE_HP : 1, elite ? ELITE_ATK : 1);
  // EXP follows the EXP curve from the level the type was tuned at; Gold grows gently.
  double expK = (double)A::expToNext(level) / A::expToNext(std::max(1, baseL));
  m.exp = std::max(1.0, std::round(m.exp * expK * (elite ? 5 : 1)));
  double goldK = std::pow((double)level / std::max(1, baseL), 0.7) * (elite ? 4 : 1);
  m.drops.gemsMin = (int)std::lround(m.drops.gemsMin * goldK);
  m.drops.gemsMax = std::max(m.drops.gemsMin, (int)std::lround(m.drops.gemsMax * goldK));
  m.elite = elite;
  if (elite) m.poise *= 3;
  return m;
}

int bossLevel(const std::string& id) {
  static const std::map<std::string, int> L = {{"golem", 8}, {"wraith", 12}, {"pyre", 17}, {"rime", 22}};
  auto it = L.find(id);
  return it == L.end() ? 10 : it->second;
}

MonsterDef bossAt(const std::string& id, int level, int tier) {
  MonsterDef b = bossForTier(id, 0);
  double oldAtk = b.atk;
  int baseL = b.level;
  b.role = "boss";
  scaleStats(b, role("boss"), level, 1, 1);
  if (b.hasRanged && oldAtk > 0) b.ranged.atk = std::round(b.ranged.atk / oldAtk * b.atk);
  double expK = (double)A::expToNext(level) / A::expToNext(std::max(1, baseL));
  b.exp = std::round(b.exp * expK * (1 + 0.5 * tier));
  b.drops.gemsMin = (int)std::lround(b.drops.gemsMin * (1 + 0.5 * tier));
  b.drops.gemsMax = (int)std::lround(b.drops.gemsMax * (1 + 0.5 * tier));
  b.drops.shards += 2 * tier;
  b.poise = 600;
  return b;
}

// ------------------------------------------------------------------ areas

LevelBand zoneBand(const std::string& zone) {
  static const std::map<std::string, LevelBand> B = {
      {"meadow", {1, 3}},  {"lake", {2, 4}},   {"south", {3, 5}},    {"woods", {3, 6}},   {"east", {5, 8}},
      {"grove", {7, 10}},  {"ruins", {9, 12}}, {"wastes", {12, 16}}, {"frost", {16, 20}}, {"crater", {20, 25}},
  };
  auto it = B.find(zone);
  return it == B.end() ? LevelBand{1, 1} : it->second;
}

double eliteChance(int level) { return level < 4 ? 0 : 0.05; }

std::vector<std::string> rollAffixes(int level) {
  int most = level < 15 ? 1 : level < 40 ? 2 : 3;
  int n = between(1, most);
  std::vector<std::string> pool;
  for (auto& a : eliteAffixes()) pool.push_back(a.id);
  std::vector<std::string> out;
  for (int i = 0; i < n && !pool.empty(); i++) {
    size_t k = (size_t)between(0, (int)pool.size() - 1);
    out.push_back(pool[k]);
    pool.erase(pool.begin() + (long)k);
  }
  return out;
}

}  // namespace hc
