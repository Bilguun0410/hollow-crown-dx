#include "game/endgame.hpp"

#include <algorithm>
#include <cmath>
#include <map>

#include "game/build.hpp"
#include "game/enemies.hpp"
#include "game/sfx.hpp"
#include "game/state.hpp"

namespace hc {

// ------------------------------------------------------------------ Paragon

namespace paragon {

const std::vector<StatDef>& stats() {
  static const std::vector<StatDef> S = {
      {"maxHp", "Max HP", "+0.5% Max HP"},
      {"atk", "Attack", "+0.5% Attack"},
      {"matk", "Magic Attack", "+0.5% Magic Attack"},
      {"def", "Defense", "+0.5% Defense"},
      {"res", "Resistance", "+0.5% Resistance"},
      {"critDmg", "Crit Damage", "+0.5% Crit Damage"},
      {"find", "Find", "+0.5% EXP, Gold and gear drops"},
  };
  return S;
}

double expToNext(int) {
  // About 2 hours of level-100 play (stats doc): 10 kills a minute of a level-100 normal enemy,
  // and never less than two level-99 levels.
  static const double v = std::max(1200.0 * monsterAt("cutthroat", HERO_MAX_LEVEL).exp, 2.0 * A::expToNext(HERO_MAX_LEVEL - 1));
  return v;
}

int spent(const GameState& s) {
  int n = 0;
  for (auto& [k, v] : s.paragon.pts) n += v;
  return n;
}

int unspent(const GameState& s) { return std::max(0, std::min(s.paragon.level, FULL) - spent(s)); }

std::string titleFor(int L) {
  if (L >= 1000) return "Eternal Paragon";
  if (L >= 500) return "Paragon Exalted";
  if (L >= FULL) return "Board Master";
  if (L >= 200) return "Paragon Vanguard";
  if (L >= 100) return "Paragon Centurion";
  if (L >= 1) return "Paragon";
  return "";
}

}  // namespace paragon

// ------------------------------------------------------------------ Rifts

namespace rift {

double hpMul(int tier) { return std::pow(1.17, std::max(0, tier - 1)); }
double atkMul(int tier) { return std::pow(1.10, std::max(0, tier - 1)); }

std::string element(int tier) {
  static const char* E[] = {"fire", "water", "wind", "lightning", "earth", "light", "dark"};
  return E[(std::max(1, tier) - 1) % 7];
}

double mythicChance(int tier) { return std::min(0.5, 0.05 + 0.03 * tier); }
double primordialChance(int tier) { return tier < 5 ? 0 : std::min(0.4, 0.04 * (tier - 4)); }

int unlockedTier(const GameState& s) { return s.riftBest + 1; }

}  // namespace rift

// ------------------------------------------------------------------ balance targets

namespace balance {

std::pair<double, double> classTarget(const std::string& classId) {
  static std::map<std::string, std::pair<double, double>> T;
  if (T.empty()) {
    double sumD = 0, sumS = 0;
    for (auto& c : jobs().classes) {
      double d = std::max(c.w.at("atk"), c.w.at("matk"));
      double v = c.w.at("hp") * (c.w.at("def") + c.w.at("res")) / 2;
      T[c.id] = {d, v};
      sumD += d, sumS += v;
    }
    for (auto& [id, p] : T) p.first /= sumD / T.size(), p.second /= sumS / T.size();
  }
  auto it = T.find(classId);
  return it == T.end() ? std::pair<double, double>{1, 1} : it->second;
}

}  // namespace balance

// ------------------------------------------------------------------ actions

namespace A {

bool paragonSpend(const std::string& stat) {
  auto& s = S();
  if (paragon::unspent(s) <= 0) return false;
  int& p = s.paragon.pts[stat];
  if (p >= paragon::CAP) return false;
  p++;
  saveSoon();
  return true;
}

void paragonReset() {
  S().paragon.pts.clear();
  toast("Paragon board reset", "info", "", "Every point is back to spend.");
  saveSoon();
}

void paragonGain(double exp) {
  auto& s = S();
  if (s.hero.level < HERO_MAX_LEVEL || exp <= 0) return;
  s.paragon.exp += exp;
  int before = s.paragon.level;
  while (s.paragon.exp >= paragon::expToNext(s.paragon.level)) {
    s.paragon.exp -= paragon::expToNext(s.paragon.level);
    s.paragon.level++;
  }
  if (s.paragon.level == before) return;
  std::string title = paragon::titleFor(s.paragon.level);
  if (!title.empty() && title != paragon::titleFor(before)) {
    s.titles.insert("paragon:" + title);
    toast("Title earned: " + title, "achievement");
  }
  toast("Paragon " + std::to_string(s.paragon.level), "level", "",
        s.paragon.level <= paragon::FULL ? "+1 Paragon point (menu: Paragon)" : "The board is full: this level is for glory");
  sfx::levelUp();
}

void riftFinished(int tier, bool cleared, int kills, double secs) {
  auto& s = S();
  s.counters.riftRuns++;
  if (!cleared) {
    toast("The Rift closes", "info", "", "Tier " + std::to_string(tier) + " · " + std::to_string(kills) + " slain. Try again from the totem.");
    saveSoon();
    return;
  }
  bool first = tier > s.riftBest;
  if (first) s.riftBest = tier;
  char t[64];
  std::snprintf(t, sizeof t, "%d:%02d", (int)secs / 60, (int)secs % 60);
  std::string sub = std::string("Cleared in ") + t;
  if (first && tier % rift::SEAL_EVERY == 0) {
    s.wallet["seals"]++;
    sub += " · +1 Job Seal";
  }
  if (first) sub += " · Tier " + std::to_string(tier + 1) + " unlocked";
  toast("Rift Tier " + std::to_string(tier) + " cleared!", "achievement", "", sub);
  sfx::levelUp();
  saveSoon();
}

}  // namespace A

}  // namespace hc
