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

#include "game/build.hpp"
#include "game/data.hpp"
#include "game/items.hpp"
#include "game/look.hpp"
#include "game/map.hpp"

namespace hc {

enum class Screen { Title, Playing, Dead };
enum class Overlay { None, Menu, Shop, Forge, Victory, Rush, RushResult, Reveal, Social, Trade };

struct Hero {
  std::string name, characterId = DEFAULT_CHARACTER;
  int level = 1;
  double exp = 0;
  double hp = -1, mp = -1;  // -1: not set yet (filled to max on start)
  Build build;  // jobs and attribute points (characterId follows the Main Job's kit)
  Look look;    // hair style, hair dye, skin tone
  double barrier = 0;  // shield that soaks damage after Defense (not saved)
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
/** Live Rift numbers for the HUD (phase 10). */
struct RiftHud {
  int tier = 1, kills = 0, goal = 0;
  double msLeft = 0;
  std::string element;
  bool guardian = false;
  double guardianHp = 0, guardianMax = 1;
};
/** Live balance arena numbers for the HUD (phase 10): DPS meter and damage taken. */
struct ArenaHud {
  double dps10 = 0, dpsAll = 0, total = 0, secs = 0, target = 0;  // target: this hero's Class target DPS here
  double takenPerSec = 0, timeToDie = 0, survTarget = 0;
  bool strikers = false;
  std::string cls;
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
  bool dev = false;
  bool noSave = false;  // dev tests (--ttk-test) never touch the save
  // Archetype meter (runtime): 0..100, and Heat's Overheat window (A::now() ms)
  double meter = 0;
  int64_t overheatUntil = 0;
  /** Hero statuses and short buffs (phase 4), until A::now(): burn | chill | slow | weaken | haste | attackup. Not saved. */
  std::map<std::string, int64_t> heroStatus;  // --dev: test keys and the damage log
  // ---- persisted progress
  Hero hero;
  std::map<std::string, int> wallet{{"gold", 0}, {"shards", 0}};
  std::map<std::string, int> bag{{"potion", 1}, {"ether", 0}};
  std::vector<std::string> owned;
  std::map<std::string, std::string> equipment;  // legacy named gear (phase 5 replaced it; kept for old code paths)
  // ---- equipment (phase 5)
  std::map<std::string, ItemInst> worn;  // slot -> item
  std::vector<ItemInst> pack, stash;     // bag (60) and stash (200)
  bool lootFilter = false;               // hide gear the Main Job can't use
  // ---- economy (phase 6)
  std::map<std::string, int> mats;       // materials pouch, no limit: shard_<el>, rune_<el>
  int autoSalvage = 0;                   // rarities salvaged on pickup, one bit each (bit 0 Common .. bit 5 Mythic)
  int stashTabs = 1;                     // 50 slots each
  int flaskMax = 3;                      // potion flask charges (bag["potion"] holds the current ones)
  int flaskKills = 0;                    // kills toward the next free charge
  int respecs = 0;                       // paid attribute resets
  std::string elixir;                    // the active elixir
  int64_t elixirUntil = 0;
  double flaskHealLeft = 0, flaskHealRate = 0;  // flask heal over time (not saved)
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
    int totalKills = 0, cut = 0, gemsEarned = 0, goldSpent = 0, goldFromSales = 0, salvaged = 0, enhances = 0, crafted = 0, bolts = 0, purchases = 0, deaths = 0, flawlessBosses = 0;
    std::map<std::string, int> worldBossKills;
    std::map<std::string, int> rushClears;  // EXP Rush runs lasted, by tier
    int rushBest = 0;                       // most EXP from one rush
    int riftRuns = 0;
  } counters;
  std::map<std::string, int64_t> achievements;
  // ---- progression depth (phase 8)
  std::map<std::string, double> feats;   // playstyle counters; "d:<job>" = progress toward a hidden job
  std::set<std::string> discovered;      // hidden jobs revealed
  std::set<std::string> titles;          // Synergy Titles and Fusions found, evolution notices shown
  // ---- endgame (phase 10)
  struct { int level = 0; double exp = 0; std::map<std::string, int> pts; } paragon;
  int riftBest = 0;                      // highest Rift tier cleared
  std::optional<RiftHud> rift;
  std::optional<ArenaHud> arena;
  struct {
    bool muted = false;
    std::string server;
    double volume = 1.0;       // master volume 0..1
    double shake = 1.0;        // screen-shake strength 0..1 (accessibility)
    bool reduceFlash = false;  // bright full-screen flashes become a faint tint
    bool hitStop = true;       // brief freeze on heavy hits
  } settings;

  // ---- session
  Screen screen = Screen::Title;
  Overlay overlay = Overlay::None;
  std::string menuTab = "hero";
  std::string groundsTab = "rush";  // Proving Grounds overlay: rush | arena | rift
  bool hasSave = false;
  std::string savedName, savedCharacter, savedJob;
  std::vector<Toast> toasts;
  std::optional<BossBar> boss;
  std::optional<WorldBossBar> worldBoss;  // nearest co-op boss for the HUD bar
  std::string region;
  int64_t regionSince = 0;
  bool nearShrine = false;
  /** --bot (co-op test): this instance plays itself. */
  struct { bool on = false, lead = false, summoned = false, warped = false; double defeatedAt = 0, nextInvite = 0; } bot;   // the world sets it each frame (Main Job switching)
  std::string revealJob;     // the job on the full-screen reveal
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
  std::function<void(int)> levelUp, debugArena;  // debugArena: --dev F2-F5 test arena keys
  std::function<void(const std::string&)> consumed, debugSummon, startRush;
  std::function<void(int)> startRift;                 // phase 10: open a Rift tier at the Proving Grounds
  std::function<void(const std::string&)> arena;      // phase 10 balance arena: open | close | strike
};
Events& events();

namespace A {

constexpr int MAX_LEVEL = HERO_MAX_LEVEL;
constexpr int SAVE_VERSION = 2;  // 2: job system; older saves are not loaded (fresh start)
int expToNext(int level);
/** Wall-clock milliseconds (Date.now()). */
int64_t now();

Stats getStats(const GameState& s);
Stats getStats();
/** Keeps HP/MP within the current max values. */
void clampHeroVitals();

// save / load
void detectSave();
void saveNow();
void saveSoon();
bool saveSelfTest();  // --save-test
/** Runs pending timers (debounced save, toast expiry, emote reset, death screen). */
void tick();
std::string saveDir();

void newGame(const std::string& name, const std::string& mainJob, const Look& look = {});
// ---- character building
int unspentPoints();
void allocate(const std::string& attr, int delta);  // -1 only while respec is free (level <= 30)
void resetAttributes();                              // free up to level 30, then paidRespec()
bool canRespec();
void setSubJob(const std::string& jobId);            // "" clears; needs level 10
BuildStats buildStats();
// ---- archetype meter
const MeterDef* heroMeter();
/** event: hit | hurt | basic | spell | heal */
void meterEvent(const std::string& event);
/** True (and empties the meter) if it was full: for effects that fire on the next skill. */
bool spendMeter(const std::string& effect);
bool overheated();
/** Hero statuses and short buffs (phase 4). */
bool heroHas(const std::string& status);
void heroBuff(const std::string& status, int64_t ms);
void cleanseHero();
/** Harmful statuses on the hero right now (0-4). */
int heroDebuffs();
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
// ---- equipment (phase 5)
constexpr int PACK_SIZE = 60, STASH_SIZE = 200;  // stash: 50 a tab, see stashSize()
/** Puts a dropped item in the bag; false if the bag is full. */
bool addItem(const ItemInst& it);
void equipFromPack(size_t index);
void unequipSlot(const std::string& slot);
void packToStash(size_t index);
void stashToPack(size_t index);
void discardFromPack(size_t index);
/** The worn item in a slot, or nullptr. */
const ItemInst* wornIn(const std::string& slot);
// ---- economy (phase 6, economy.cpp). Items are found by uid in worn, bag or stash.
bool canPay(const std::vector<std::pair<std::string, int>>& cost);
bool pay(const std::vector<std::pair<std::string, int>>& cost);
int holding(const std::string& key);  // wallet, pouch, or "anyShard"
void addMat(const std::string& key, int n = 1);
bool salvageItem(int64_t uid);
int salvageItems(const std::vector<int64_t>& uids);  // bag items picked by hand; worn ones are skipped. Returns how many
bool sellItem(int64_t uid);
constexpr int AUTO_SALVAGE_MAX = 5;  // Mythic; Primordial is never auto-salvaged
bool autoSalvages(const ItemInst& it);  // its rarity is selected, and it isn't a set piece or Relic
int bagSalvageCount();                  // bag items salvageBag() would take
int salvageBag();                       // bag items of the selected rarities (not enhanced ones)
void gainSalvage(const ItemInst& it);
int enhanceItem(int64_t uid);  // 1 success, 0 failed (materials spent), -1 not possible
bool reforgeItem(int64_t uid, size_t affix);
bool addSocket(int64_t uid);
bool socketRune(int64_t uid, size_t socket, const std::string& element);
bool craftRune(const std::string& element);
bool craftItem(const std::string& baseId, int rarity);
bool transmute(const std::vector<int64_t>& uids);
bool craftElixir(const std::string& id);
bool drinkElixir(const std::string& id);
int stashSize();
void refillFlasks();
void tickFlask(double dt);
void killRewards(const std::string& element, bool boss);
void paidRespec();
void openForge();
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
void worldBossReward(const std::string& id, int exp, int gems, int shards, int team, const std::vector<std::string>& shareWith = {});
// ---- co-op (phase 9)
/** This install's account id (kept in account.json, across heroes): party loot sharing and trades. */
const std::string& accountId();
/** Why this item can't be offered to that player ("" = it can). Same rules the server enforces. */
std::string tradeBlockFor(const ItemInst& it, int toLevel, const std::string& toUid);
/** A finished trade: remove what we gave (by uid), add what we got (Epic/Legendary bind). */
void applyTrade(const nlohmann::json& gave, int gaveGold, const nlohmann::json& got, int gotGold);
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
