#pragma once
// Enemies and scaling (phase 7, core systems doc §6): enemy roles, Elites with
// affixes, area level bands and the scaling model. Enemy stats come from the
// same average-hero curve as players: HP is set so a reference hero with
// level-appropriate gear kills it in the role's target time, Attack so one hit
// takes the role's share of that hero's HP after Defense.
#include <string>
#include <vector>

#include "game/data.hpp"

namespace hc {

struct RoleDef {
  std::string id, name;
  double ttk;     // target seconds to kill at your own level (normal: 2-4 s)
  double hit;     // share of the reference hero's HP one normal hit takes (5-8%)
  double defMul;  // Defense and Resistance vs the average hero
  double expMul;
};
const std::vector<RoleDef>& roles();
const RoleDef& role(const std::string& id);  // brute | skirmisher | caster | summoner | healer | disruptor | minion | boss
/** The role an overworld monster type plays (old types get one too). */
std::string roleOf(const std::string& type);

struct EliteAffix { std::string id, name, icon, text; };
const std::vector<EliteAffix>& eliteAffixes();  // shielded hasted vampiric enraged explosive regenerating
const EliteAffix* eliteAffix(const std::string& id);
constexpr double ELITE_HP = 6.5, ELITE_ATK = 1.25;  // Elites: 15-25 s to kill

/** The reference hero at a level: average of the four starting jobs with Rare gear of that level. */
struct RefHero { double hp, def, res; };
/** Dresses a hero as the reference: points 50/30/20 (affinities, Vitality), Rare starter kit + armor at that level. */
struct GameState;
void referenceLoadout(GameState& s, const std::string& jobId, int level);
const RefHero& refHero(int level);
/** Reference damage per second against a target with this Defense, at this level. */
double refDps(int level, double targetDef);

/** A monster type's stats at a level (its role sets HP, Attack, Defense); elite multiplies. */
MonsterDef monsterAt(const std::string& type, int level, bool elite = false);
/** A boss's stats at a level (2-4 minutes to kill; a heavy hit takes 35-60% HP). */
MonsterDef bossAt(const std::string& id, int level, int tier);
/** The level a boss first appears at. */
int bossLevel(const std::string& id);

/** Area level bands: each spawn zone has a fixed band. */
struct LevelBand { int min, max; };
LevelBand zoneBand(const std::string& zone);
/** Elite chance for a spawn at this level. */
double eliteChance(int level);
/** Affixes for a new Elite (1 below level 15, up to 2 below 40, up to 3 after). */
std::vector<std::string> rollAffixes(int level);

}  // namespace hc
