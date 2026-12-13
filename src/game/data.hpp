#pragma once
// Game data: heroes, gear, monsters, bosses, passives, achievements, shop.
// Ported from src/game/data/*.js with the same numbers.
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace hc {

using StatBlock = std::vector<std::pair<std::string, double>>;  // ordered, like JS objects

// ------------------------------------------------------------------ characters

struct SlashSkill { const char* key; int cooldown; double reach, halfWidth, power, knock; };
struct SpecialSkill {
  std::string type, name, key, icon;  // type: bolt | whirlwind | bash | fireball | mend
  int cooldown, mpCost;
  double power, radius;
};
struct DashSkill { int cooldown, duration; double speed; };
struct SprintSkill { double mult, drain, regen; int regenDelay; };
/** Hold J: release a fully charged strike. radius > 0 makes it a ground slam around the hero. */
struct ChargedSkill { std::string name; int chargeMs; double power, reachMul, widthMul, radius, knock; };
/** U: spends a full ultimate gauge (filled by landing hits and kills). */
struct UltimateSkill {
  std::string name, desc, icon;
  int cooldown;
  double power;
  std::string type = "";  // storm | frenzy | aegis | meteor | sanctuary (empty: from the special)
};

/** H: channel, then return to the shrine. Shared by every hero. */
constexpr int RECALL_CHANNEL_MS = 1200;
constexpr int RECALL_COOLDOWN_MS = 45000;

struct Pose { std::string url; double originX, originY; };

/**
 * An optional looping clip on its own sheet: one row of framesPerDir frames per
 * facing, drawn at the hero's sprite scale and anchored at the feet (bottom
 * centre), so frames may be wider or taller than the walk sheet's.
 */
struct SheetAnim {
  std::string url;  // empty: the hero has no such clip
  int frameWidth = 0, frameHeight = 0;
  int framesPerDir = 1;
  double fps = 10;
  std::map<std::string, int> rows;  // facing -> first frame
  bool loop = true;                  // false: holds the last frame
  bool has() const { return !url.empty(); }
};

struct Character {
  std::string id, className, defaultName, description;
  struct {
    std::string url;
    int frameWidth, frameHeight;
    double scale;
    int framesPerDir;
    std::map<std::string, int> rows;  // facing -> first frame
    struct { double width, height, offsetX, offsetY; } body;  // feet hitbox, unscaled frame px
  } sprite;  // the walk sheet; also gives the scale and feet hitbox for every clip
  SheetAnim run;   // plays while sprinting (falls back to the walk sheet, sped up)
  SheetAnim idle;  // plays while standing still (falls back to the walk sheet's first frame)
  Pose attack, die;
  // Optional full clips (the built hero): used instead of the single poses when set.
  SheetAnim attackAnim, skillAnim, hurtAnim, dieAnim;
  struct { std::string avatar, portrait, fullbody, weapon; } art;
  std::map<std::string, std::string> emotes;
  std::vector<std::string> traits;
  StatBlock baseStats, growth;
  SlashSkill slash;
  SpecialSkill special;
  DashSkill dash;
  SprintSkill sprint;
  ChargedSkill charged;
  UltimateSkill ult;
  // Phase 3 job kits
  bool rangedBasic = false;      // J casts a bolt (Magic Attack) instead of a melee swing
  uint32_t boltTint = 0x9ac4ff;  // colour of this kit's bolts
  std::string gearOwner;         // whose old gear set it uses (empty: its own id)
  std::string skillLine;         // one line for the title screen
};

extern const std::vector<Character> CHARACTERS;
extern const char* DEFAULT_CHARACTER;
const Character& character(const std::string& id);

// ------------------------------------------------------------------ items

extern const std::vector<std::string> EQUIP_SLOTS;
const char* slotLabel(const std::string& slot);

struct Item {
  std::string id, owner, name, slot, icon;
  StatBlock stats;
  std::string desc;
};
extern const std::vector<Item> ITEMS;
const Item* item(const std::string& id);

/** The slots a hero can fill, in display order. */
std::vector<std::string> slotsFor(const std::string& characterId);
/** The hero's own piece for a slot, or "" if their set has none. */
std::string gearFor(const std::string& characterId, const std::string& slot);
/** Item ids of a hero's set, in ITEMS order. */
std::vector<std::string> gearSet(const std::string& characterId);

struct Consumable { std::string id, name, icon, hotkey, desc; };
extern const std::vector<Consumable> CONSUMABLES;
const Consumable& consumable(const std::string& id);

struct Currency { std::string id, name, icon; };
extern const std::vector<Currency> CURRENCIES;
const Currency& currency(const std::string& id);

const char* statLabel(const std::string& stat);
std::string formatStat(const std::string& stat, double v);

struct ShopEntry {
  std::string id, kind, item, name, stat;  // kind: "consumable" | "blessing"
  double amount;
  std::vector<std::pair<std::string, int>> cost;
};
extern const std::vector<ShopEntry> SHOP;
std::vector<std::pair<std::string, int>> shopPrice(const ShopEntry& e, int timesBought);

// ------------------------------------------------------------------ monsters & bosses

struct Ranged { std::string texture; int64_t tint; double speed; int cooldown; double range, atk; };  // tint -1: none

struct Drops {
  int gemsMin = 0, gemsMax = 0;
  double heart = 0, potion = 0, ether = 0, shard = 0, stamina = 0;
  int shards = 0;    // bosses: guaranteed shard pickups
  std::string gear;  // bosses: gear slot
};

/** Stat block shared by monsters and bosses ("def" is defense). */
struct MonsterDef {
  std::string name, title, texture, ai;
  bool flying = false;
  double hp, atk, def, speed, aggro = 0, exp;
  int level = 1;       // drives its Defense check against the hero (K = 100 + 10 x level)
  double poise = 100;  // Poise bar: full -> Break (stunned 3 s, +30% damage taken)
  // Elements (phase 4): its attacks' element; comma lists of elements it is weak to (x1.3) / resists (x0.7)
  std::string element = "physical", weak, resist;
  bool hasRanged = false;
  Ranged ranged{};
  Drops drops;
  std::string shotTexture;
  int64_t shotTint = -1;
  // phase 7: role (brute | skirmisher | caster | summoner | healer | disruptor | minion | boss) and Elite affixes
  std::string role;
  bool elite = false;
  std::vector<std::string> affixes;
};

extern const std::map<std::string, MonsterDef> MONSTERS;
extern const std::map<std::string, MonsterDef> BOSS_TYPES;
extern const std::vector<std::string> BOSS_ORDER;

/** How long a defeated boss stays gone before returning to its arena. */
constexpr int64_t BOSS_RETURN_MS = 10 * 60 * 1000;
/** Price to call a defeated boss back early at the shrine. */
extern const std::vector<std::pair<std::string, int>> REMATCH_COST;

/** A boss's stats and rewards for its Nth appearance (tier 0 = first fight). */
MonsterDef bossForTier(const std::string& id, int tier);

// ------------------------------------------------------------------ EXP Rush

/**
 * A difficulty of the EXP Rush. Shadows copy the hero's stats x statMult.
 * Kill EXP is the rush base (see A::rushBaseExp) x expMult; the collected
 * meter is paid out x clearMult if the hero lasts the full time, or x fallMult
 * if they fall.
 */
struct RushTier {
  std::string id, label;
  double statMult, expMult, clearMult, fallMult;
  int maxAlive;
  uint32_t color;
};
extern const std::vector<RushTier> RUSH_TIERS;
const RushTier& rushTier(const std::string& id);
constexpr int RUSH_DURATION_MS = 2 * 60 * 1000;
/** Shadow contact damage, as a fraction of the shadow's Attack. */
constexpr double SHADOW_CONTACT = 0.4;
/** Slay bonus: +1% per slay, capped. */
constexpr double RUSH_SLAY_BONUS = 0.01;
constexpr int RUSH_SLAY_BONUS_CAP = 50;
/** Damage EXP: this share of a kill's EXP per shadow-HP worth of damage dealt. */
constexpr double RUSH_DAMAGE_SHARE = 0.25;

// ------------------------------------------------------------------ passives

struct Rarity { std::string id, label; double weight; uint32_t color; };
extern const std::vector<Rarity> RARITIES;  // in order common .. mythic
const Rarity& rarity(const std::string& id);
int rarityIndex(const std::string& id);

struct Passive {
  std::string id, name, rarity;
  int max;
  std::string icon;
  StatBlock stats, pct;
  std::string flag, requiresType, desc;
};
extern const std::vector<Passive> PASSIVES;
const Passive* passive(const std::string& id);

constexpr int OFFER_SIZE = 3;
extern const std::vector<std::pair<std::string, int>> REROLL_COST;

/** Weighted random offer of passives the hero can still rank up. */
std::vector<std::string> rollOffer(const std::map<std::string, int>& owned, double luck, const std::string& specialType,
                                   const std::function<double()>& rand);

// ------------------------------------------------------------------ achievements

struct GameState;
struct Achievement {
  std::string id, name, desc;
  int reward;
  std::function<std::pair<double, double>(const GameState&)> progress;  // [current, goal]
};
extern const std::vector<Achievement> ACHIEVEMENTS;

}  // namespace hc
