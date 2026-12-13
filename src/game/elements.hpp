#pragma once
// Elements, auras and reactions (stats doc, "Elements: Native + Sub-Infusion").
#include <cstdint>
#include <string>
#include <vector>

namespace hc {

enum El : int { NoEl = -1, Physical = 0, Fire, Water, Wind, Lightning, Earth, Light, Dark, EL_COUNT };

El elementFromId(const std::string& id);  // "fire" -> Fire; "" / unknown -> Physical
const char* elementId(El e);
const char* elementName(El e);
uint32_t elementColor(El e);
bool isCore(El e);

enum class ReactKind { Amplify, Burst, Control };

/** What one element hitting another's aura does. */
struct Reaction {
  std::string id, name;  // id: plasma | steam | magma | scorch | tempest | blast | frost | verdant | magnet |
                         //     static | radiant | corrupt | twilight | impact | shatter
  ReactKind kind;
  double value;          // Amplify: multiplier M; Burst/Control: coefficient (0 = none)
  uint32_t color;
};

/** The reaction when `hit` lands on an enemy carrying `aura`, or nullptr. frozen: the enemy is frozen. */
const Reaction* react(El aura, El hit, bool frozen);

/** The elements of the hero's attacks, from Main and Sub-Job (infusion rules). */
struct HitElements {
  El native = Physical, sub = NoEl;
  double subShare = 0;      // part of each hit that is the Sub-Job's element
  double resonance = 0;     // +15% when Main and Sub share an element
  double pen = 0;           // +10% Penetration from a Physical Sub-Job
  std::string nativeFlavour, subFlavour;
};
struct Build;
/** Awakened Sub: 50% infusion (70% on a Physical Main). Spellblade takes its Sub's element as Native, at double Resonance. */
HitElements heroElements(const Build& b);

/** Dev test arena: force the hero's elements (-2 = use the jobs). */
extern int devNative, devSub;

}  // namespace hc
