#pragma once
// Endgame (phase 10, stats doc "Paragon" and core systems doc §6):
//  - Paragon: after hero level 100, EXP fills Paragon levels. Each gives 1 point for a small board of
//    seven stats, +0.5% per point, 50 points per stat (+25%), so the board is full at Paragon 350.
//    After that, levels only give titles.
//  - Rift tiers: timed runs in the Proving Grounds at level 100. Each tier makes enemies tougher;
//    Rifts drop Mythic gear, their Guardians drop Primordial gear, and every 5th tier's first clear
//    gives a Job Seal.
#include <string>
#include <utility>
#include <vector>

namespace hc {

struct GameState;

namespace paragon {
struct StatDef { const char* id; const char* name; const char* text; };
const std::vector<StatDef>& stats();  // maxHp atk matk def res critDmg find
constexpr double PER_POINT = 0.005;
constexpr int CAP = 50;
constexpr int FULL = 350;  // 7 x 50
/** EXP for one Paragon level: about 2 hours of level-100 play (1,200 level-100 kills). */
double expToNext(int paragonLevel);
int spent(const GameState& s);
int unspent(const GameState& s);
/** Titles earned by Paragon level (cosmetic). */
std::string titleFor(int paragonLevel);
}  // namespace paragon

namespace rift {
constexpr int LEVEL = 100;           // Rift enemies are level 100; tiers multiply them
constexpr int KILL_GOAL = 40;        // slays before the Guardian comes
constexpr double TIME_MS = 5 * 60 * 1000;  // whole run, Guardian included
constexpr int MAX_ALIVE = 6;
constexpr int SEAL_EVERY = 5;        // first clear of tier 5, 10, 15 ... gives a Job Seal
double hpMul(int tier);              // 1.17^(tier-1)
double atkMul(int tier);             // 1.10^(tier-1)
/** The Rift's element: tiers cycle through the seven non-Physical elements. */
std::string element(int tier);
double mythicChance(int tier);       // per gear drop in a Rift
double primordialChance(int tier);   // the Guardian's guaranteed drop
int unlockedTier(const GameState& s);
}  // namespace rift

namespace balance {
/**
 * A Class's targets as a share of the all-jobs average: damage follows the Class's main offense
 * weight, survival its Max HP x average of Defense and Resistance (Class weights in jobs.json).
 * Each set averages 1.0 over the four Classes. Returns {damage, survival}.
 */
std::pair<double, double> classTarget(const std::string& classId);
/** Seconds the average hero lasts against the balance test's hit stream (a brute's hit every 1.1 s), measured at level 100. */
constexpr double REF_SURVIVAL_S = 16.3;
/** The all-jobs average DPS over the reference formula, measured at level 100. */
constexpr double DPS_CAL = 0.97;
}  // namespace balance

namespace A {
bool paragonSpend(const std::string& stat);
void paragonReset();
/** Adds EXP past level 100 to Paragon levels. */
void paragonGain(double exp);
/** A Rift was cleared (or failed): rewards, records. */
void riftFinished(int tier, bool cleared, int kills, double secs);
}  // namespace A

}  // namespace hc
