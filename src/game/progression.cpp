#include "game/progression.hpp"

#include <algorithm>
#include <cstdio>
#include <cmath>
#include <deque>
#include <map>

#include "game/elements.hpp"
#include "game/sfx.hpp"
#include "game/state.hpp"

namespace hc {

namespace {

/**
 * Kit templates by Archetype: the body (sprites, gear set, fallback basic attack),
 * and which existing special and ultimate it uses. Names come from jobs.json.
 * special: bolt | whirlwind | bash | fireball | mend; ult: storm | frenzy | aegis | meteor | sanctuary
 */
struct KitTemplate { const char* body; const char* special; const char* ult; };
const std::map<std::string, KitTemplate>& templates() {
  static const std::map<std::string, KitTemplate> T = {
      {"barrier-tank", {"paladin", "mend", "aegis"}},     {"shield-tank", {"paladin", "bash", "aegis"}},
      {"drain-tank", {"berserker", "bash", "frenzy"}},    {"evasion-tank", {"shadowblade", "whirlwind", "storm"}},
      {"rogue", {"shadowblade", "bolt", "storm"}},        {"berserker", {"berserker", "whirlwind", "frenzy"}},
      {"duelist", {"shadowblade", "bolt", "storm"}},      {"brawler", {"berserker", "bash", "frenzy"}},
      {"mage", {"pyromancer", "fireball", "meteor"}},     {"warlock", {"pyromancer", "bolt", "meteor"}},
      {"summoner", {"priest", "fireball", "storm"}},      {"chronomancer", {"pyromancer", "bolt", "storm"}},
      {"cleric", {"priest", "mend", "sanctuary"}},        {"bard", {"priest", "mend", "storm"}},
      {"hexer", {"pyromancer", "bolt", "sanctuary"}},     {"artificer", {"pyromancer", "fireball", "meteor"}},
      {"cursed-tank", {"paladin", "bash", "aegis"}},      {"dragoon", {"berserker", "whirlwind", "meteor"}},
      {"magic-knight", {"shadowblade", "bolt", "storm"}}, {"necromancer", {"priest", "fireball", "meteor"}},
      {"onmyoji", {"priest", "mend", "sanctuary"}},       {"alchemy", {"pyromancer", "fireball", "sanctuary"}},
  };
  return T;
}
/** The base kit whose special / ultimate of this type is the reference version. */
const char* specialSource(const std::string& type) {
  if (type == "bash") return "paladin";
  if (type == "mend") return "priest";
  if (type == "fireball") return "pyromancer";
  if (type == "whirlwind") return "berserker";
  return "shadowblade";  // bolt
}
const char* ultSource(const std::string& type) {
  if (type == "aegis") return "paladin";
  if (type == "frenzy") return "berserker";
  if (type == "meteor") return "pyromancer";
  if (type == "sanctuary") return "priest";
  return "shadowblade";  // storm
}

bool isBaseCharacter(const std::string& id) {
  for (auto& c : CHARACTERS)
    if (c.id == id) return true;
  return false;
}

/** "shadowblade+2px" -> job, tier, feat path, fusion. */
struct KitKey { std::string job; int tier = 0; bool feat = false, fusion = false; };
KitKey parseKit(const std::string& id) {
  KitKey k;
  auto plus = id.find('+');
  k.job = id.substr(0, plus);
  if (plus != std::string::npos && plus + 1 < id.size()) {
    k.tier = std::clamp(id[plus + 1] - '0', 0, 2);
    k.feat = id.find('p', plus) != std::string::npos;
    k.fusion = id.find('x', plus) != std::string::npos;
  }
  return k;
}

Character buildKit(const KitKey& k, const JobDef& jb, const std::string& id) {
  Character c;
  if (isBaseCharacter(jb.id)) {
    c = character(jb.id);
  } else {
    auto it = templates().find(jb.archetype);
    KitTemplate t = it != templates().end() ? it->second : KitTemplate{"shadowblade", "bolt", "storm"};
    c = character(t.body);
    if (c.gearOwner.empty()) c.gearOwner = c.id;
    c.id = jb.id;
    c.className = jb.name;
    c.special = character(specialSource(t.special)).special;
    c.ult = character(ultSource(t.ult)).ult;
    c.special.name = jb.skills[0];
    c.charged.name = jb.skills[1];
    c.ult.name = jb.skills[2];
    El el = elementFromId(jb.element);
    if (el > Physical) c.boltTint = elementColor(el);
    const ArchetypeDef* a = jobs().archetype(jb.archetype);
    c.description = jb.name + ", the " + (a ? a->name : std::string("hero")) + ". " + elementName(el) + " is its native element.";
    c.traits = {jb.skills[0] + " (K)", jb.skills[1] + " (hold J)"};
    c.skillLine = "J attack · K " + jb.skills[0] + " · hold J " + jb.skills[1] + " · U " + jb.skills[2];
  }
  if (k.tier >= 1) {
    std::string name = k.feat && !jb.featAwakened.empty() ? jb.featAwakened : jb.awakened;
    c.special.power *= 1.25;  // signature passive: the job's skill hits 25% harder
    c.traits.push_back(name + " (Awakened): " + c.special.name + " +25% power");
  }
  if (k.tier >= 2) {
    std::string name = k.feat && !jb.featAscendant.empty() ? jb.featAscendant : jb.ascendant;
    c.ult.power *= 1.5;  // Ascendant Ultimate
    c.ult.name = name + ": " + c.ult.name;
    c.traits.push_back(name + " (Ascendant): Ultimate +50% power");
  }
  if (k.fusion) {
    c.charged.power *= 2.5, c.charged.radius = std::max(c.charged.radius, 120.0) * 1.4;
    c.charged.reachMul *= 1.3, c.charged.widthMul *= 1.5;
    c.traits.push_back("Fusion skill (hold J)");
  }
  c.id = id;
  return c;
}

bool hasArch(const std::string& jobId, const std::string& arch) {
  const JobDef* j = jobs().job(jobId);
  return j && j->archetype == arch;
}

std::string displayName(const std::string& jobId) {
  const JobDef* j = jobs().job(jobId);
  return j ? j->name : jobId;
}

}  // namespace

const Character* jobKit(const std::string& kitId) {
  static std::deque<Character> made;  // stable addresses
  static std::map<std::string, size_t> index;
  auto it = index.find(kitId);
  if (it != index.end()) return &made[it->second];
  KitKey k = parseKit(kitId);
  const JobDef* jb = jobs().job(k.job);
  if (!jb) return nullptr;
  made.push_back(buildKit(k, *jb, kitId));
  index[kitId] = made.size() - 1;
  return &made.back();
}

std::string kitIdFor(const Build& b) {
  const JobDef* jb = jobs().job(b.mainJob);
  if (!jb) return DEFAULT_CHARACTER;
  int tier = jobTier(b, b.mainJob);
  auto it = b.jobLevels.find(b.mainJob);
  bool feat = it != b.jobLevels.end() && it->second.feat;
  bool fusion = fusionActive(b);
  if (!tier && !fusion) return jb->id;
  std::string id = jb->id + "+" + std::to_string(tier);
  if (feat) id += "p";
  if (fusion) id += "x";
  return id;
}

std::string jobClass(const std::string& jobId) {
  const JobDef* j = jobs().job(jobId);
  const ArchetypeDef* a = j ? jobs().archetype(j->archetype) : nullptr;
  return a ? a->classId : "";
}

bool jobKnown(const GameState& s, const std::string& jobId) {
  const JobDef* j = jobs().job(jobId);
  return j && (!j->hidden || s.discovered.count(jobId));
}

double featCount(const GameState& s, const std::string& counter) {
  auto it = s.feats.find(counter);
  return it == s.feats.end() ? 0 : it->second;
}

bool ruleHolds(const GameState& s, const std::string& rule) {
  const Build& b = s.hero.build;
  std::string main = jobClass(b.mainJob), sub = jobClass(b.subJob);
  if (rule == "tankMain") return main == "tank";
  if (rule == "fighterMain") return main == "fighter";
  if (rule == "fighterMainCasterSub") return main == "fighter" && sub == "caster";
  if (rule == "supportMainCasterSub") return main == "support" && sub == "caster";
  if (rule == "summoner") return hasArch(b.mainJob, "summoner") || hasArch(b.subJob, "summoner");
  return true;
}

double discoverProgress(const GameState& s, const JobDef& jb) {
  if (s.discovered.count(jb.id)) return 1;
  if (!jb.discover.set()) return 0;
  return std::min(1.0, featCount(s, "d:" + jb.id) / jb.discover.n);
}

bool canAwaken(const GameState& s, const std::string& jobId, bool featPath, std::string* why) {
  auto say = [&](const std::string& t) { if (why) *why = t; return false; };
  const JobDef* jb = jobs().job(jobId);
  if (!jb || !jobKnown(s, jobId)) return say("Unknown job");
  auto it = s.hero.build.jobLevels.find(jobId);
  JobProgress jp = it != s.hero.build.jobLevels.end() ? it->second : JobProgress{};
  if (jp.tier != 0) return say("Already Awakened");
  if (featPath && !jb->feat.set()) return say("No feat path");
  if (jp.level < JOB_MAX_LEVEL) return say("Job Lv. " + std::to_string(JOB_MAX_LEVEL) + " needed");
  if (s.hero.level < AWAKEN_HERO_LEVEL) return say("Hero Lv. " + std::to_string(AWAKEN_HERO_LEVEL) + " needed");
  if (featPath && featCount(s, jb->feat.counter) < jb->feat.n) return say("Feat: " + jb->feat.hint);
  return true;
}

bool canAscend(const GameState& s, const std::string& jobId, std::string* why) {
  auto say = [&](const std::string& t) { if (why) *why = t; return false; };
  const JobDef* jb = jobs().job(jobId);
  if (!jb || !jobKnown(s, jobId)) return say("Unknown job");
  auto it = s.hero.build.jobLevels.find(jobId);
  JobProgress jp = it != s.hero.build.jobLevels.end() ? it->second : JobProgress{};
  if (jp.tier != 1) return say(jp.tier >= 2 ? "Already Ascendant" : "Awaken it first");
  if (jp.level < JOB_MAX_LEVEL) return say("Job Lv. " + std::to_string(JOB_MAX_LEVEL) + " needed");
  if (s.hero.level < ASCEND_HERO_LEVEL) return say("Hero Lv. " + std::to_string(ASCEND_HERO_LEVEL) + " needed");
  // discovered jobs: the Ascendant comes from a feat; feat paths need the feat done twice over
  if (jb->hidden && jb->ascFeat.set() && featCount(s, jb->ascFeat.counter) < jb->ascFeat.n) return say("Feat: " + jb->ascFeat.hint);
  if (jp.feat && jb->feat.set() && featCount(s, jb->feat.counter) < 2 * jb->feat.n)
    return say("Feat: " + jb->feat.hint + " (x2)");
  return true;
}

const SynergyDef* activeSynergy(const Build& b) {
  if (b.subJob.empty()) return nullptr;
  const JobDef* m = jobs().job(b.mainJob);
  const JobDef* s = jobs().job(b.subJob);
  if (!m || !s) return nullptr;
  for (auto& sy : jobs().synergies)
    if ((m->archetype == sy.a && s->archetype == sy.b) || (m->archetype == sy.b && s->archetype == sy.a)) return &sy;
  return nullptr;
}

bool fusionActive(const Build& b) {
  if (b.subJob.empty()) return false;
  auto full = [&](const std::string& id) {
    auto it = b.jobLevels.find(id);
    return it != b.jobLevels.end() && it->second.tier >= 2 && it->second.level >= JOB_MAX_LEVEL;
  };
  return full(b.mainJob) && full(b.subJob);
}

std::string fusionName(const std::string& a, const std::string& b) {
  for (auto& f : jobs().fusions)
    if ((f.a == a && f.b == b) || (f.a == b && f.b == a)) return f.name;
  const JobDef* ja = jobs().job(a);
  const JobDef* jb = jobs().job(b);
  if (!ja || !jb) return "Fusion";
  return ja->ascendant.substr(0, ja->ascendant.find(' ')) + " " + jb->ascendant.substr(jb->ascendant.rfind(' ') + 1) + " Fusion";
}
std::string fusionTitle(const std::string& a, const std::string& b) {
  for (auto& f : jobs().fusions)
    if ((f.a == a && f.b == b) || (f.a == b && f.b == a)) return f.title;
  return "Apex of " + displayName(a) + " and " + displayName(b);
}

namespace A {

namespace {
void reveal(const JobDef& jb) {
  auto& s = S();
  s.discovered.insert(jb.id);
  s.revealJob = jb.id;
  if (s.screen == Screen::Playing && s.overlay == Overlay::None) s.overlay = Overlay::Reveal;
  toast("New job discovered: " + jb.name, "achievement", "", jb.discover.hint);
  if (const ItemBase* w = exclusiveWeapon(jb.id)) {  // its own weapon comes with it, ready to use
    ItemInst it = makeItem(w->id, 2, s.hero.level);
    if (!addItem(it)) s.stash.push_back(it);
    toast("Found " + itemName(it), "item", "assets/items/icons/" + w->icon + ".png", it.rar().name + " · " + jb.name + " only");
  }
  sfx::achievement();
  saveSoon();
}
}  // namespace

void featEvent(const std::string& counter, double n) {
  auto& s = S();
  if (s.screen != Screen::Playing || s.noSave) return;
  s.feats[counter] += n;
  for (auto& jb : jobs().jobs) {
    if (!jb.hidden || s.discovered.count(jb.id) || jb.discover.counter != counter) continue;
    if (!ruleHolds(s, jb.discover.rule)) continue;
    double& c = s.feats["d:" + jb.id];
    double before = c;
    c += n;
    if (s.dev && (int)(c / 25) != (int)(before / 25)) std::printf("DISCOVER %s %.0f/%.0f\n", jb.id.c_str(), c, jb.discover.n), std::fflush(stdout);
    if (before < jb.discover.n * 0.5 && c >= jb.discover.n * 0.5)
      toast("Something stirs...", "perk", "", "\"" + jb.discover.hint + "\" (" + std::to_string((int)c) + "/" + std::to_string((int)jb.discover.n) + ")");
    if (c >= jb.discover.n) reveal(jb);
  }
  // feat paths: announce once when a feat is done
  for (auto& jb : jobs().jobs) {
    if (!jb.feat.set() || jb.feat.counter != counter) continue;
    if (featCount(s, counter) - n < jb.feat.n && featCount(s, counter) >= jb.feat.n && s.hero.build.jobLevels.count(jb.id))
      toast("Feat complete: " + jb.featAwakened, "achievement", "", "A second Awakened path for " + jb.name);
  }
}

bool evolveJob(const std::string& jobId, bool featPath) {
  auto& s = S();
  const JobDef* jb = jobs().job(jobId);
  if (!jb) return false;
  JobProgress& jp = s.hero.build.jobLevels[jobId];
  std::string why;
  if (jp.tier == 0) {
    if (!canAwaken(s, jobId, featPath, &why)) return toast(why), sfx::error(), false;
    jp.feat = featPath;
  } else if (!canAscend(s, jobId, &why)) {
    return toast(why), sfx::error(), false;
  }
  jp.tier++;
  jp.level = 1, jp.exp = 0;
  std::string name = jobTierName(s.hero.build, jobId);
  toast(jb->name + " became " + name, "achievement", "", tierName(jp.tier) + " job · job level starts again at 1");
  sfx::levelUp();
  refreshKit();
  return true;
}

bool setMainJob(const std::string& jobId, bool anywhere) {
  auto& s = S();
  if (!jobKnown(s, jobId)) return sfx::error(), false;
  if (!anywhere && !s.nearShrine) return toast("Change your Main Job at a shrine"), sfx::error(), false;
  if (jobId == s.hero.build.mainJob) return false;
  Stats before = getStats(s);
  Build& b = s.hero.build;
  if (b.subJob == jobId) b.subJob = b.mainJob;  // swap Main and Sub
  b.mainJob = jobId;
  b.jobLevels[jobId];
  // gear the new Main Job can't use goes back to the pack (or the stash when full)
  for (auto it = s.worn.begin(); it != s.worn.end();) {
    if (!canEquip(it->second, b)) {
      if ((int)s.pack.size() < 60) s.pack.push_back(it->second);
      else s.stash.push_back(it->second);
      it = s.worn.erase(it);
    } else {
      ++it;
    }
  }
  refreshKit();
  Stats after = getStats(s);
  if (before["maxHp"] > 0) s.hero.hp = std::min(after["maxHp"], s.hero.hp * after["maxHp"] / before["maxHp"]);
  if (before["maxMp"] > 0) s.hero.mp = std::min(after["maxMp"], s.hero.mp * after["maxMp"] / before["maxMp"]);
  s.meter = 0;
  toast("Main Job: " + jobTierName(b, jobId), "level");
  sfx::equip();
  saveSoon();
  return true;
}

void refreshKit() {
  auto& s = S();
  const Build& b = s.hero.build;
  s.hero.characterId = kitIdFor(b);
  if (const SynergyDef* sy = activeSynergy(b); sy && !s.titles.count(sy->id)) {
    s.titles.insert(sy->id);
    toast("Synergy Title: " + sy->name, "achievement", "", sy->text);
    sfx::achievement();
  }
  if (fusionActive(b)) {
    std::string key = "fusion:" + std::min(b.mainJob, b.subJob) + "+" + std::max(b.mainJob, b.subJob);
    if (!s.titles.count(key)) {
      s.titles.insert(key);
      toast("Ascendant Fusion: " + fusionName(b.mainJob, b.subJob), "achievement", "",
            "Apex Title \"" + fusionTitle(b.mainJob, b.subJob) + "\" · hold J for the Fusion skill");
      sfx::achievement();
    }
  }
  saveSoon();
}

void checkEvolutions() {
  auto& s = S();
  for (auto& [id, jp] : s.hero.build.jobLevels) {
    const JobDef* jb = jobs().job(id);
    if (!jb) continue;
    std::string key = "ready:" + id + ":" + std::to_string(jp.tier);
    if (s.titles.count(key)) continue;
    bool ready = jp.tier == 0 ? canAwaken(s, id, false) : jp.tier == 1 ? canAscend(s, id) : false;
    if (!ready) continue;
    s.titles.insert(key);
    std::string next = jp.tier == 0 ? jb->awakened : jb->ascendant;
    toast("A hidden job awaits: " + next, "achievement", "", "Evolve " + jb->name + " in the Jobs tab (Tab menu)");
    sfx::achievement();
  }
  refreshKit();  // Fusion turns on at job Lv. 50
}

}  // namespace A

}  // namespace hc
