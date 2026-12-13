#pragma once
// Progression depth (phase 8): a kit for every job, Awakened and Ascendant
// evolutions, feat paths, discovered jobs revealed by playstyle, Synergy Titles
// and Ascendant Fusion. Data: assets/data/jobs.json.
#include <string>

#include "game/build.hpp"
#include "game/data.hpp"

namespace hc {

struct GameState;

/**
 * The kit for a job, built from its Archetype's template, or nullptr.
 * Id: "<job>" or "<job>+<tier>" with optional suffixes: p (feat path), x (Fusion).
 * Awakened kits hit 25% harder with the special; Ascendant ultimates 50% harder.
 */
const Character* jobKit(const std::string& kitId);
/** The kit id for a build: its Main Job, tier, path and Fusion. */
std::string kitIdFor(const Build& b);

std::string jobClass(const std::string& jobId);  // tank | fighter | caster | support
/** Every non-hidden job, and hidden jobs once discovered. */
bool jobKnown(const GameState& s, const std::string& jobId);
/** A discovery rule holds right now ("any", "tankMain", "fighterMainCasterSub", ...). */
bool ruleHolds(const GameState& s, const std::string& rule);
/** Progress (0..1) toward revealing a hidden job. */
double discoverProgress(const GameState& s, const JobDef& jb);
double featCount(const GameState& s, const std::string& counter);

/** Can evolve now (job Lv. 50 and the hero level; feats where needed). `why` explains a no. */
bool canAwaken(const GameState& s, const std::string& jobId, bool featPath, std::string* why = nullptr);
bool canAscend(const GameState& s, const std::string& jobId, std::string* why = nullptr);

/** The active Synergy Title for this Main + Sub, or nullptr. */
const SynergyDef* activeSynergy(const Build& b);
/** True once Main and Sub are both Ascendant at job Lv. 50. */
bool fusionActive(const Build& b);
/** The Fusion skill name and Apex Title for a pair (named ones from jobs.json, otherwise built from the jobs). */
std::string fusionName(const std::string& a, const std::string& b);
std::string fusionTitle(const std::string& a, const std::string& b);

namespace A {
/** A playstyle event: counts toward feats and hidden jobs (reveals them when complete). */
void featEvent(const std::string& counter, double n = 1);
/** Evolves a job one tier (its job level starts again at 1). */
bool evolveJob(const std::string& jobId, bool featPath);
/** Main Job switch: free, at a shrine (or right after a reveal). */
bool setMainJob(const std::string& jobId, bool anywhere = false);
/** Refreshes the hero's kit after a job change, and announces new Titles and Fusions. */
void refreshKit();
/** Announces evolutions that just became available (after a level up). */
void checkEvolutions();
}  // namespace A

}  // namespace hc
