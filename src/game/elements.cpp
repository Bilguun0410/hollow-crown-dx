#include "elements.hpp"

#include "build.hpp"

namespace hc {

int devNative = -2, devSub = -2;

static const char* IDS[] = {"physical", "fire", "water", "wind", "lightning", "earth", "light", "dark"};
static const char* NAMES[] = {"Physical", "Fire", "Water", "Wind", "Lightning", "Earth", "Light", "Dark"};
static const uint32_t COLORS[] = {0xd8d8d8, 0xff7a3a, 0x4aa8ff, 0x8af0b0, 0xc89bff, 0xc8a060, 0xffe58a, 0x9a5aff};

El elementFromId(const std::string& id) {
  if (id == "choice") return Fire;  // Elementalist: picking the element comes with the job screen
  for (int i = 0; i < EL_COUNT; i++)
    if (id == IDS[i]) return (El)i;
  return Physical;
}
const char* elementId(El e) { return e < 0 ? "" : IDS[e]; }
const char* elementName(El e) { return e < 0 ? "" : NAMES[e]; }
uint32_t elementColor(El e) { return e < 0 ? 0xffffff : COLORS[e]; }
bool isCore(El e) { return e >= Fire && e <= Earth; }

const Reaction* react(El aura, El hit, bool frozen) {
  static const Reaction PLASMA_L{"plasma", "Plasma", ReactKind::Amplify, 2.0, 0xd8a0ff};
  static const Reaction PLASMA_F{"plasma", "Plasma", ReactKind::Amplify, 1.6, 0xd8a0ff};
  static const Reaction STEAM_F{"steam", "Steam", ReactKind::Amplify, 1.5, 0xe8f0ff};
  static const Reaction STEAM_W{"steam", "Steam", ReactKind::Amplify, 1.3, 0xe8f0ff};
  static const Reaction MAGMA{"magma", "Magma", ReactKind::Burst, 1.2, 0xff5a20};
  static const Reaction SCORCH{"scorch", "Scorch", ReactKind::Burst, 0.3, 0xffa040};
  static const Reaction TEMPEST{"tempest", "Tempest", ReactKind::Burst, 0.6, 0x7ac8ff};
  static const Reaction BLAST{"blast", "Blast", ReactKind::Burst, 1.8, 0xffd060};
  static const Reaction FROST{"frost", "Frost", ReactKind::Control, 0, 0xaee8ff};
  static const Reaction VERDANT{"verdant", "Verdant", ReactKind::Control, 0.8, 0x7ee07a};
  static const Reaction MAGNET{"magnet", "Magnet", ReactKind::Control, 0.5, 0xb0a0ff};
  static const Reaction STATIC{"static", "Static", ReactKind::Control, 0, 0xf0e070};
  static const Reaction RADIANT{"radiant", "Radiant", ReactKind::Burst, 0.8, 0xfff0a0};
  static const Reaction CORRUPT{"corrupt", "Corrupt", ReactKind::Burst, 1.2, 0xa060ff};
  static const Reaction TWILIGHT{"twilight", "Twilight", ReactKind::Burst, 4.0, 0xff9ae8};
  static const Reaction IMPACT{"impact", "Impact", ReactKind::Amplify, 1.25, 0xffffff};
  static const Reaction SHATTER{"shatter", "Shatter", ReactKind::Burst, 1.5, 0xcff4ff};

  if (hit == NoEl) return nullptr;
  if (hit == Physical) {
    if (frozen) return &SHATTER;
    return aura > Physical ? &IMPACT : nullptr;
  }
  if (aura <= Physical || aura == hit) return nullptr;
  auto pair = [&](El a, El b) { return (aura == a && hit == b) || (aura == b && hit == a); };
  if (pair(Light, Dark)) return &TWILIGHT;
  if (hit == Light || aura == Light) return &RADIANT;
  if (hit == Dark || aura == Dark) return &CORRUPT;
  if (pair(Fire, Lightning)) return hit == Lightning ? &PLASMA_L : &PLASMA_F;
  if (pair(Fire, Water)) return hit == Fire ? &STEAM_F : &STEAM_W;
  if (pair(Fire, Earth)) return &MAGMA;
  if (pair(Fire, Wind)) return &SCORCH;
  if (pair(Water, Lightning)) return &TEMPEST;
  if (pair(Earth, Lightning)) return &BLAST;
  if (pair(Water, Wind)) return &FROST;
  if (pair(Earth, Water)) return &VERDANT;
  if (pair(Wind, Earth)) return &MAGNET;
  if (pair(Wind, Lightning)) return &STATIC;
  return nullptr;
}

HitElements heroElements(const Build& b) {
  const std::string &mainJob = b.mainJob, &subJob = b.subJob;
  bool subAwakened = !subJob.empty() && jobTier(b, subJob) >= 1;
  HitElements h;
  const JobDef* m = jobs().job(mainJob);
  const JobDef* s = subJob.empty() ? nullptr : jobs().job(subJob);
  h.native = devNative >= -1 ? (El)devNative : m ? elementFromId(m->element) : Physical;
  if (h.native == NoEl) h.native = Physical;
  h.nativeFlavour = m ? m->flavour : "";
  El sub = devSub >= -1 ? (El)devSub : s ? elementFromId(s->element) : NoEl;
  h.subFlavour = s ? s->flavour : "";
  if (sub == NoEl) return h;
  if (m && m->element == "sub" && devNative < -1) {  // Spellblade: the Sub's element becomes Native, infused at double strength
    if (sub != Physical) {
      h.native = sub, h.nativeFlavour = h.subFlavour;
      h.resonance = 0.30;
    } else {
      h.pen = 0.20;
    }
    return h;
  }
  if (sub == Physical) {
    h.pen = 0.10;  // a Physical Sub gives Penetration instead of an infusion
  } else if (sub == h.native) {
    h.resonance = 0.15;
  } else {
    h.sub = sub;
    h.subShare = h.native == Physical ? (subAwakened ? 0.7 : 0.5) : (subAwakened ? 0.5 : 0.3);
  }
  return h;
}

}  // namespace hc
