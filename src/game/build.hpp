#pragma once
// Character building (phase 2): attributes, Classes, Archetypes and Jobs, and
// the stat formulas from the "Stats and leveling" design doc. The data lives in
// assets/data/jobs.json so it can be tuned without recompiling.
#include <algorithm>
#include <array>
#include <map>
#include <string>
#include <vector>

namespace hc {

/** The six attributes, in display order. */
inline const std::array<const char*, 6> ATTRS = {"might", "vitality", "agility", "precision", "intellect", "spirit"};
/** The six base stats a Class weights (sum 6.0). */
inline const std::array<const char*, 6> BASE_KEYS = {"hp", "def", "res", "atk", "matk", "mp"};

struct AttributeDef { std::string id, name, desc; };
struct ClassDef { std::string id, name, role; std::map<std::string, double> w; };
struct ArchetypeDef {
  std::string id, name, classId, from, to;
  bool hidden = false;
  // Balance tuning (phase 10, fitted by --balance-test): x damage dealt, x toughness (damage taken / guard).
  double power = 1, guard = 1;
};
/** A playstyle goal: a counter (progression.cpp) that must reach n. */
struct FeatGoal { std::string counter, hint, text, rule; double n = 0; bool set() const { return n > 0; } };
struct JobDef {
  std::string id, name, archetype, awakened, ascendant, element, flavour, kit;
  std::array<std::string, 2> affinity;
  std::array<std::string, 3> skills;  // special, charged, ultimate names (phase 8 kits)
  bool hidden = false;                // a discovered job: revealed by `discover`
  FeatGoal discover, ascFeat;         // discovered jobs: how to reveal it, and its Ascendant feat
  std::string featAwakened, featAscendant;  // feat path (second evolution path), opened by `feat`
  FeatGoal feat;
  double power = 1, guard = 1;  // per-job balance tuning on top of the Archetype's (phase 10)
};
/** Hidden Main + Sub pairs (Archetypes, either order). */
struct SynergyDef { std::string id, name, a, b, text; };
/** Both jobs Ascendant at job Lv. 50: a Fusion skill and an Apex Title. */
struct FusionDef { std::string a, b, name, title; };

struct JobData {
  std::vector<AttributeDef> attributes;
  std::vector<ClassDef> classes;        // order: tank, fighter, caster, support
  std::vector<ArchetypeDef> archetypes;  // file order
  std::vector<JobDef> jobs;              // file order
  std::vector<SynergyDef> synergies;
  std::vector<FusionDef> fusions;
  const ClassDef* cls(const std::string& id) const;
  const ArchetypeDef* archetype(const std::string& id) const;
  const JobDef* job(const std::string& id) const;
  std::vector<const ArchetypeDef*> archetypesOf(const std::string& classId, bool withHidden = false) const;
  std::vector<const JobDef*> jobsOf(const std::string& archetypeId) const;
};
/** Loaded once from assets/data/jobs.json (after assets::init). */
const JobData& jobs();

constexpr int HERO_MAX_LEVEL = 100;
constexpr int JOB_MAX_LEVEL = 50;
constexpr int START_POINTS = 20;
constexpr int POINTS_PER_LEVEL = 4;
constexpr int PASSIVE_EVERY = 5;
constexpr int SUBJOB_LEVEL = 10;
constexpr int FREE_RESPEC_LEVEL = 30;
constexpr double SUB_EXP_SHARE = 0.5;  // 0.75 once the Sub-Job is Awakened
constexpr double SUB_EXP_SHARE_AWAKENED = 0.75;

/** Job level within the job's current tier (each tier has its own levels 1-50). */
struct JobProgress { int level = 1; double exp = 0; int tier = 0; bool feat = false; };  // tier: 0 Base, 1 Awakened, 2 Ascendant
constexpr int AWAKEN_HERO_LEVEL = 40, ASCEND_HERO_LEVEL = 80;

/** What the player built: jobs and attribute points. Part of Hero. */
struct Build {
  std::string mainJob, subJob;  // job ids; subJob empty = none
  std::map<std::string, int> attrs;  // points spent per attribute
  std::map<std::string, JobProgress> jobLevels;
};

int jobTier(const Build& b, const std::string& jobId);
/** The job's name at its tier: "Shadowblade", "Nightblade" or "Kensei" (feat path). */
std::string jobTierName(const Build& b, const std::string& jobId);
std::string tierName(int tier);  // Base | Awakened | Ascendant

int pointsEarned(int heroLevel);  // 20 + 4 per level after 1
int pointsSpent(const Build& b);
/** Points after diminishing returns and job affinity (+20%). */
double effectivePoints(const Build& b, const std::string& attr, int heroLevel);
/** Level curve: 0.18 at level 1, 1.0 at 50, straight line on to 100. */
double levelCurve(int level);
/** The average level-50 hero (hp, def, res, atk, matk, mp). */
const std::map<std::string, double>& averageHero();
int jobExpToNext(int jobLevel);

/** The real numbers of the new system (shown on the character screen). */
struct BuildStats {
  double hp, def, res, atk, matk, mp;
  double critRate, critDmg, atkSpeed, dodge, stamina, cdr, blockPower, barrierHeal;
  double reactBonus;  // Reaction Bonus: +0.5% per effective Spirit point (cap +150%)
  double avgAtk, avgMatk;  // the average hero at this level, for the combat bridge
};
BuildStats computeBuild(const Build& b, int heroLevel);

// ---- combat (phase 3)
/** Share of damage that gets through: K / (K + def), K = 100 + 10 x attacker level. */
inline double mitigation(double def, int attackerLevel) {
  double K = 100.0 + 10.0 * std::max(1, attackerLevel);
  return K / (K + std::max(0.0, def));
}
struct EnemyStats { double hp, atk, def; };
/**
 * New-scale stats for an enemy of `level` from its old hand-tuned numbers.
 * Keeps hits-to-kill and the share of the hero's HP one hit takes (see data.cpp).
 */
EnemyStats enemyStats(double oldHp, double oldAtk, double oldDef, int level);

/**
 * Archetype meter (core systems doc): one per Archetype, only the Main Job's shows.
 * Gains per event; what a full meter does is coded per effect id.
 */
struct MeterDef {
  std::string id, name, effect;  // effect: bulwark | edge | heat | grace
  unsigned color;
  double onHit, onHurt, onBasic, onSpell, onHeal;
};
/** nullptr: this Archetype has no meter yet. */
const MeterDef* meterFor(const std::string& archetypeId);

/** Display helpers. */
std::string jobPath(const std::string& jobId);  // "Fighter › Duelist › Shadowblade"
std::string elementLabel(const JobDef& j);       // "Dark (Void)"

}  // namespace hc
