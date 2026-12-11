#pragma once
// Single source of truth shared by the world (writes during play) and the UI
// (draws the HUD/menus and calls actions). Port of state/store.js and
// state/actions.js: stats, EXP/levels, currencies, loot, equipment, shop,
// achievements and saving.
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "game/data.hpp"
#include "game/map.hpp"

namespace hc {

enum class Screen { Title, Playing, Dead };
enum class Overlay { None, Menu, Shop, Victory, Rush, RushResult };

struct Hero {
  std::string name, characterId = DEFAULT_CHARACTER;
  int level = 1;
  double exp = 0;
  double hp = -1, mp = -1;  // -1: not set yet (filled to max on start)
};

struct Toast {
  int id;
  std::string text, kind, icon, sub;  // kind: info | level | item | achievement | perk
  int64_t born, expires;
};

struct BossBar { std::string id, name, title; double hp, maxHp; int tier; };
struct WorldBossBar { std::string id, name, title; double hp, maxHp; bool shield; };
struct Cooldown { int64_t readyAt; int duration; };

/** Live EXP Rush numbers for the HUD. */
struct RushHud {
  std::string tier;
  double msLeft = 0, meter = 0, damage = 0, killExp = 0, damageExp = 0, slayMult = 1;
  int kills = 0;
};
/** How a finished rush paid out. */
struct RushResult {
  RushHud run;
  bool cleared = false;
  double mult = 1, payout = 0, gained = 0;  // gained: after the hero's EXP boost
  int levelsGained = 0;
};

/** Final hero stats: base + growth + blessings + gear + passives. */
struct Stats {
  std::map<std::string, double> v;
  std::set<std::string> flags;
  double operator[](const std::string& k) const {
    auto it = v.find(k);
    return it == v.end() ? 0 : it->second;
  }
  bool has(const std::string& flag) const { return flags.count(flag) > 0; }
};

struct GameState {
  // ---- persisted progress
  Hero hero;
  std::map<std::string, int> wallet{{"gems", 0}, {"shards", 0}};
  std::map<std::string, int> bag{{"potion", 1}, {"ether", 0}};
  std::vector<std::string> owned;
  std::map<std::string, std::string> equipment;  // slot -> item id ("" = empty)
  // (bag also holds "stamina": Stamina Draughts)
  std::map<std::string, double> blessings;
  std::map<std::string, int> purchases;
  std::map<std::string, int> passives;  // passive id -> rank
  std::vector<std::string> perkOffer;   // passive ids offered for the current level-up pick
  int pendingPerks = 0;                 // level-ups not yet spent on a passive
  int rerolls = 0;
  struct {
    std::vector<std::string> chestsOpened, bossesDefeated;
    std::map<std::string, int> bossKills;           // times beaten (= its tier on return)
    std::map<std::string, int64_t> bossReturnsAt;   // epoch ms when a defeated boss reappears
  } world;
  struct {
    std::map<std::string, int> kills;
    int totalKills = 0, cut = 0, gemsEarned = 0, bolts = 0, purchases = 0, deaths = 0, flawlessBosses = 0;
    std::map<std::string, int> worldBossKills;
    std::map<std::string, int> rushClears;  // EXP Rush runs lasted, by tier
    int rushBest = 0;                       // most EXP from one rush
  } counters;
  std::map<std::string, int64_t> achievements;
  struct { bool muted = false; std::string server; } settings;

  // ---- session
  Screen screen = Screen::Title;
  Overlay overlay = Overlay::None;
  std::string menuTab = "hero";
  bool hasSave = false;
  std::string savedName, savedCharacter;
  std::vector<Toast> toasts;
  std::optional<BossBar> boss;
  std::optional<WorldBossBar> worldBoss;  // nearest co-op boss for the HUD bar
  std::string region;
  int64_t regionSince = 0;
  std::string prompt;
  std::string emote = "neutral";
  std::map<std::string, Cooldown> cooldowns;
  double stamina = -1;  // -1 = full; the player pushes updates while sprinting
  std::string netStatus;  // shown on the HUD when playing online
  double ultGauge = 0;     // 0..100, fills from hits and kills
  double chargeLevel = -1; // hold-attack charge 0..1, -1 when not charging
  bool bigMap = false;     // N: full world map
  std::optional<RushHud> rush;
  std::optional<RushResult> rushResult;
};

GameState& S();

/** One-off signals from actions to the world scene (not state). */
struct Events {
  std::function<void()> start, respawn, debugWarp;
  std::function<void(int)> levelUp;
  std::function<void(const std::string&)> consumed, debugSummon, startRush;
};
Events& events();

namespace A {

constexpr int MAX_LEVEL = 999;
int expToNext(int level);
/** Wall-clock milliseconds (Date.now()). */
int64_t now();

Stats getStats(const GameState& s);
Stats getStats();

// save / load
void detectSave();
void saveNow();
void saveSoon();
/** Runs pending timers (debounced save, toast expiry, emote reset, death screen). */
void tick();
std::string saveDir();

void newGame(const std::string& name, const std::string& characterId);
/** Saves and goes back to the title screen. */
void returnToTitle();
/** Saves and asks the app to close. */
void quitGame();
bool quitRequested();
void continueGame();

// toasts & emotes
void toast(const std::string& text, const std::string& kind = "info", const std::string& icon = "", const std::string& sub = "");
void flashEmote(const std::string& emote, int ms = 900);

// vitals
double damageHero(double amount);
void heal(double amount);
void restoreMp(double amount);
bool spendMp(double amount);
void heroDied();
void respawn();

// progression
double gainExp(double base);
void choosePerk(std::string id);  // by value: callers pass ids from perkOffer, which this replaces
void rerollPerks();
void setStamina(double v);
void addCurrency(const std::string& kind, int amount);
void addConsumable(const std::string& id, int n = 1);
void useConsumable(const std::string& id);
void recordCut();
void recordBolt();
void recordKill(const std::string& type);

// items & loot
void grantItem(const std::string& id);
std::string heroGear(const std::string& slot, const GameState& s);
std::string heroGear(const std::string& slot);
void grantLoot(const Loot& loot);
bool openChest(const std::string& id, const Loot& loot);
void equip(const std::string& id, bool quiet = false);
void unequip(const std::string& slot);
bool isOwned(const std::string& id);

// shrine
bool buy(const std::string& entryId);
void prayAtShrine();

// bosses
int bossTier(const GameState& s, const std::string& id);
bool bossPresent(const GameState& s, const std::string& id);
bool bossDefeated(const GameState& s, const std::string& id);
void engageBoss(const std::string& id, double hp, double maxHp, int tier);
void summonBoss(const std::string& id);
void updateBossHp(double hp);
void defeatBoss(const std::string& id, bool flawless);

// ultimate gauge
void addUlt(double amount);

// EXP Rush
/** EXP one shadow is worth before the tier multiplier, for a hero of `level`. */
double rushBaseExp(int level);
/** Pays out a finished rush and opens the results screen. */
void finishRush(const RushHud& run, bool cleared);

// co-op world bosses
void worldBossReward(const std::string& id, int exp, int gems, int shards, int team);
void setWorldBossBar(const std::optional<WorldBossBar>& bar);

void checkAchievements();
/** Chance of each rarity per perk card, mirroring rollOffer's weighting. */
std::vector<std::pair<std::string, double>> rarityOdds(const GameState& s);

// UI helpers
void openOverlay(Overlay o, const std::string& tab = "");
void closeOverlay();
void setPrompt(const std::string& p);
void setRegion(const std::string& r);
void setCooldown(const std::string& skill, int64_t readyAt, int duration);
void toggleMute();

}  // namespace A
}  // namespace hc
