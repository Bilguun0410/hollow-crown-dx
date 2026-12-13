#include "game/build.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>

#include <nlohmann/json.hpp>

#include "game/assets.hpp"

namespace hc {

using json = nlohmann::json;

namespace {

// Average hero at level 50 (weight 1.0). Defense/Resistance are a tuning guess.
// A function-local static: enemy tables in data.cpp use it during static init.
const std::map<std::string, double>& avg50() {
  static const std::map<std::string, double> m = {{"hp", 2500}, {"def", 200}, {"res", 200}, {"atk", 250}, {"matk", 250}, {"mp", 400}};
  return m;
}

JobData load() {
  JobData d;
  std::ifstream f((std::filesystem::path(assets::root()) / "assets" / "data" / "jobs.json").string());
  json j = f ? json::parse(f, nullptr, false) : json();
  if (!j.is_object()) return d;
  for (auto& a : j["attributes"]) d.attributes.push_back({a["id"], a["name"], a["desc"]});
  for (const char* id : {"tank", "fighter", "caster", "support"}) {
    if (!j["classes"].contains(id)) continue;
    auto& c = j["classes"][id];
    ClassDef cd{id, c["name"], c["role"], {}};
    for (auto& [k, v] : c["w"].items()) cd.w[k] = v.get<double>();
    d.classes.push_back(cd);
  }
  for (auto& [id, a] : j["archetypes"].items())
    d.archetypes.push_back({id, a["name"], a["class"], a["from"], a["to"], a.value("hidden", false), a.value("power", 1.0),
                            a.value("guard", 1.0)});
  auto goal = [](const json& g) {
    FeatGoal f;
    if (!g.is_object()) return f;
    f.counter = g.value("counter", ""), f.hint = g.value("hint", ""), f.text = g.value("text", f.hint);
    f.rule = g.value("rule", "any"), f.n = g.value("n", 0.0);
    return f;
  };
  // json objects are sorted by key: restore class order, then file order of jobs
  std::vector<ArchetypeDef> ordered;
  for (auto& jb : j["jobs"]) {
    JobDef jd;
    jd.id = jb["id"];
    jd.name = jb["name"];
    jd.archetype = jb["archetype"];
    jd.awakened = jb["awakened"];
    jd.ascendant = jb["ascendant"];
    jd.element = jb["element"];
    jd.flavour = jb.value("flavour", "");
    jd.kit = jb.value("kit", "shadowblade");
    jd.power = jb.value("power", 1.0), jd.guard = jb.value("guard", 1.0);
    jd.affinity = {jb["affinity"][0], jb["affinity"][1]};
    if (jb.contains("skills") && jb["skills"].size() == 3) jd.skills = {jb["skills"][0], jb["skills"][1], jb["skills"][2]};
    jd.hidden = jb.value("hidden", false);
    jd.discover = goal(jb.value("discover", json()));
    jd.ascFeat = goal(jb.value("ascFeat", json()));
    if (jb.contains("feat")) {
      jd.feat = goal(jb["feat"]);
      jd.featAwakened = jb["feat"].value("awakened", ""), jd.featAscendant = jb["feat"].value("ascendant", "");
    }
    d.jobs.push_back(jd);
    if (std::none_of(ordered.begin(), ordered.end(), [&](auto& a) { return a.id == jd.archetype; }))
      for (auto& a : d.archetypes)
        if (a.id == jd.archetype) ordered.push_back(a);
  }
  d.archetypes = ordered;
  for (auto& x : j.value("synergies", json::array())) d.synergies.push_back({x["id"], x["name"], x["a"], x["b"], x["text"]});
  for (auto& x : j.value("fusions", json::array())) d.fusions.push_back({x["a"], x["b"], x["name"], x["title"]});
  return d;
}

std::string titleCase(std::string s) {
  if (!s.empty()) s[0] = (char)std::toupper((unsigned char)s[0]);
  return s;
}

}  // namespace

const std::map<std::string, double>& averageHero() { return avg50(); }

const JobData& jobs() {
  static JobData d = load();
  return d;
}

const ClassDef* JobData::cls(const std::string& id) const {
  for (auto& c : classes)
    if (c.id == id) return &c;
  return nullptr;
}
const ArchetypeDef* JobData::archetype(const std::string& id) const {
  for (auto& a : archetypes)
    if (a.id == id) return &a;
  return nullptr;
}
const JobDef* JobData::job(const std::string& id) const {
  for (auto& jb : jobs)
    if (jb.id == id) return &jb;
  return nullptr;
}
std::vector<const ArchetypeDef*> JobData::archetypesOf(const std::string& classId, bool withHidden) const {
  std::vector<const ArchetypeDef*> out;
  for (auto& a : archetypes)
    if (a.classId == classId && (withHidden || !a.hidden)) out.push_back(&a);
  return out;
}
std::vector<const JobDef*> JobData::jobsOf(const std::string& archetypeId) const {
  std::vector<const JobDef*> out;
  for (auto& jb : jobs)
    if (jb.archetype == archetypeId) out.push_back(&jb);
  return out;
}

int jobTier(const Build& b, const std::string& jobId) {
  auto it = b.jobLevels.find(jobId);
  return it == b.jobLevels.end() ? 0 : it->second.tier;
}
std::string tierName(int tier) { return tier >= 2 ? "Ascendant" : tier == 1 ? "Awakened" : "Base"; }
std::string jobTierName(const Build& b, const std::string& jobId) {
  const JobDef* jb = jobs().job(jobId);
  if (!jb) return "";
  auto it = b.jobLevels.find(jobId);
  int t = it == b.jobLevels.end() ? 0 : it->second.tier;
  bool feat = it != b.jobLevels.end() && it->second.feat;
  if (t >= 2) return feat && !jb->featAscendant.empty() ? jb->featAscendant : jb->ascendant;
  if (t == 1) return feat && !jb->featAwakened.empty() ? jb->featAwakened : jb->awakened;
  return jb->name;
}

int pointsEarned(int heroLevel) { return START_POINTS + POINTS_PER_LEVEL * (std::max(1, heroLevel) - 1); }

int pointsSpent(const Build& b) {
  int n = 0;
  for (auto& [k, v] : b.attrs) n += v;
  return n;
}

double levelCurve(int level) { return 0.18 + (std::max(1, level) - 1) * (0.82 / 49.0); }

int jobExpToNext(int jobLevel) { return (int)std::floor(18 * std::pow(jobLevel, 1.6)); }

double effectivePoints(const Build& b, const std::string& attr, int heroLevel) {
  double p = 0;
  if (auto it = b.attrs.find(attr); it != b.attrs.end()) p = it->second;
  const JobDef* jb = jobs().job(b.mainJob);
  // Archetypes that shift weight into Agility get free points: 0.1 weight = 0.5 per level.
  if (attr == "agility" && jb)
    if (auto* a = jobs().archetype(jb->archetype); a && a->to == "agility") p += 0.5 * heroLevel;
  if (jb && (jb->affinity[0] == attr || jb->affinity[1] == attr)) p *= 1.2;
  // Diminishing returns: full to 100, half to 300, a quarter after.
  double e = std::min(p, 100.0);
  if (p > 100) e += (std::min(p, 300.0) - 100) * 0.5;
  if (p > 300) e += (p - 300) * 0.25;
  return e;
}

BuildStats computeBuild(const Build& b, int L) {
  std::map<std::string, double> w = {{"hp", 1}, {"def", 1}, {"res", 1}, {"atk", 1}, {"matk", 1}, {"mp", 1}};
  if (const JobDef* jb = jobs().job(b.mainJob)) {
    const ArchetypeDef* a = jobs().archetype(jb->archetype);
    if (a)
      if (const ClassDef* c = jobs().cls(a->classId)) w = c->w;
    if (a) {
      w[a->from] -= 0.1;
      if (a->to != "agility") w[a->to] += 0.1;  // agility: handled as free points
    }
  }
  double m = levelCurve(L) * (1 + 0.1 * std::min(2, jobTier(b, b.mainJob)));  // Awakened +10%, Ascendant +20% base stats
  auto E = [&](const char* k) { return effectivePoints(b, k, L); };
  double might = E("might"), vit = E("vitality"), agi = E("agility"), pre = E("precision"), intl = E("intellect"),
         spi = E("spirit");
  // Flat attribute gains grow with the level curve (x1 at level 50), so a point of Might is worth
  // the same share as a point of Agility at every level (phase 10 balance fix: "one point is one point").
  double f = levelCurve(L);
  BuildStats s{};
  s.hp = std::round(avg50().at("hp") * w["hp"] * m + vit * 10 * f);
  s.def = std::round(avg50().at("def") * w["def"] * m + vit * f);
  s.res = std::round(avg50().at("res") * w["res"] * m + spi * f);
  s.atk = std::round(avg50().at("atk") * w["atk"] * m + might * f);
  s.matk = std::round(avg50().at("matk") * w["matk"] * m + intl * f);
  s.mp = std::round(avg50().at("mp") * w["mp"] * m + intl * 4 * f);
  s.critRate = std::min(0.75, 0.05 + pre * 0.0025);
  s.critDmg = std::min(4.0, 1.5 + pre * 0.01);
  s.atkSpeed = std::min(1.0, agi * 0.004);
  s.dodge = std::min(0.40, agi * 0.001);
  s.stamina = std::round(100 + agi);
  s.cdr = std::min(0.40, spi * 0.0015);
  s.blockPower = 0.5 + might * 0.002;
  s.barrierHeal = spi * 0.004;
  s.reactBonus = std::min(1.5, spi * 0.005);
  s.avgAtk = avg50().at("atk") * levelCurve(L);
  s.avgMatk = avg50().at("matk") * levelCurve(L);
  return s;
}

EnemyStats enemyStats(double oldHp, double oldAtk, double oldDef, int L) {
  double m = levelCurve(L);
  double avgHp = avg50().at("hp") * m, avgAtk = avg50().at("atk") * m, avgDef = avg50().at("def") * m;
  double oldHeroHp = 100 + 12.0 * (L - 1);  // the old Shadowblade at this level
  EnemyStats e;
  e.def = std::round(avgDef * (0.5 + 0.1 * oldDef));
  // A Fighter hit at this level (Attack ~1.4x average) against this Defense.
  double fighterHit = 1.4 * avgAtk * mitigation(e.def, L);
  double hits = std::max(1.0, 4.0 * (oldHp / oldHeroHp) / 0.35);
  e.hp = std::round(hits * fighterHit);
  // Same share of HP per hit as before, after the average hero's Defense.
  double share = oldAtk / oldHeroHp;
  e.atk = std::round(share * avgHp / mitigation(avgDef, L));
  return e;
}

const MeterDef* meterFor(const std::string& archetypeId) {
  static const std::vector<MeterDef> METERS = {
      {"shield-tank", "Bulwark", "bulwark", 0x9fd0ff, 4, 15, 0, 0, 0},  // full: next Shield Bash also shields you
      {"duelist", "Edge", "edge", 0xc8a8ff, 7, 0, 0, 0, 0},             // full: next charged strike is a x1.5 crit
      {"mage", "Heat", "heat", 0xff8a3a, 0, 0, 5, 20, 0},               // full: Overheat, spells +30% for 6 s
      {"cleric", "Grace", "grace", 0xffe08a, 3, 0, 0, 0, 34},           // full: next Mend heals and shields twice as much
  };
  for (auto& m : METERS)
    if (m.id == archetypeId) return &m;
  return nullptr;
}

std::string jobPath(const std::string& jobId) {
  const JobDef* jb = jobs().job(jobId);
  if (!jb) return "No job";
  const ArchetypeDef* a = jobs().archetype(jb->archetype);
  const ClassDef* c = a ? jobs().cls(a->classId) : nullptr;
  return (c ? c->name + " > " : "") + (a ? a->name + " > " : "") + jb->name;
}

std::string elementLabel(const JobDef& j) {
  if (j.element == "choice") return "Any core element (chosen)";
  if (j.element == "sub") return "Sub-Job's element x2";
  return titleCase(j.element) + (j.flavour.empty() ? "" : " (" + titleCase(j.flavour) + ")");
}

}  // namespace hc
