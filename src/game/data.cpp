#include "game/data.hpp"
#include "game/economy.hpp"
#include "game/progression.hpp"
#include "game/build.hpp"

#include <cstdio>
#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

#include "game/state.hpp"

namespace hc {

// ------------------------------------------------------------------ characters
// The game only reads heroes through this registry: add an entry (plus art)
// and the title screen, textures, animations, hitbox, stats and skills follow.

static Character makeShadowblade() {
  Character c;
  c.id = "shadowblade";
  c.className = "Shadowblade";
  c.defaultName = "Wanderer";
  c.description = "A silver-haired drifter in a tattered coat. Quick blade, shadow magic.";
  // Sheets are built at their in-game size by tools/build_shadowblade.py (scale 1).
  c.sprite.url = "assets/characters/shadowblade/walk.png";
  c.sprite.frameWidth = 48;
  c.sprite.frameHeight = 84;
  c.sprite.scale = 1;
  c.sprite.framesPerDir = 5;
  c.sprite.rows = {{"down", 0}, {"left", 5}, {"right", 10}, {"up", 15}};
  c.sprite.body = {21, 12, 13.5, 70.5};
  c.run = {"assets/characters/shadowblade/run.png", 80, 84, 4, 11, {{"down", 0}, {"left", 4}, {"right", 8}, {"up", 12}}};
  c.idle = {"assets/characters/shadowblade/idle.png", 48, 84, 2, 1.6, {{"down", 0}, {"left", 2}, {"right", 4}, {"up", 6}}};
  // Single-frame poses used for attacks and death (side view, faces right).
  c.attack = {"assets/characters/shadowblade/attack.png", 0.3, 0.97};
  c.die = {"assets/characters/shadowblade/die.png", 0.5, 0.9};
  c.art = {"assets/art/hud_avatar.png", "assets/art/portrait.png", "assets/art/fullbody.png", "assets/equipment/sword.png"};
  // Keys the game asks for; `critical` shows at low HP.
  c.emotes = {{"neutral", "assets/emotes/0_neutral.png"}, {"happy", "assets/emotes/1_happy.png"},
              {"calm", "assets/emotes/2_calm.png"},       {"angry", "assets/emotes/3_angry.png"},
              {"serious", "assets/emotes/4_serious.png"}, {"laugh", "assets/emotes/5_laugh.png"},
              {"hurt", "assets/emotes/6_hurt.png"},       {"critical", "assets/emotes/6_hurt.png"},
              {"cool", "assets/emotes/7_cool.png"}};
  c.traits = {"Shadow Bolt: ranged magic", "Fast sword and light feet"};
  // critRate is a 0..1 chance; critDmg is the damage multiplier on a crit.
  c.baseStats = {{"maxHp", 100}, {"maxMp", 50},   {"atk", 28},   {"def", 2},       {"speed", 170},
                 {"critRate", 0.5}, {"critDmg", 1.8}, {"magic", 1}, {"stamina", 100}};
  c.growth = {{"maxHp", 12}, {"maxMp", 6}, {"atk", 4}, {"def", 2}};
  // reach: swing length; halfWidth: half the swing's width; power: x Attack.
  c.slash = {"J / Space", 320, 66, 30, 1, 240};
  c.special = {"bolt", "Shadow Bolt", "K", "assets/generated/orb.png", 450, 8, 1.4, 0};
  c.dash = {750, 170, 560};
  // Hold to run faster; drains stamina per second, refills after a short pause.
  c.sprint = {1.75, 30, 24, 600};
  c.charged = {"Rending Arc", 700, 2.4, 1.9, 1.5, 0, 380};
  c.ult = {"Umbral Storm", "Two rings of shadow bolts burst outward; untouchable while they fly.",
           "assets/generated/ult_shadowblade.png", 20000, 1.6, "storm"};
  c.boltTint = 0xc8b8ff;
  c.skillLine = "J sword · K Shadow Bolt · hold J Rending Arc · U Umbral Storm";
  return c;
}

static Character makeBerserker() {
  Character c;
  c.id = "berserker";
  c.className = "Berserker";
  c.defaultName = "Revee";
  c.description = "A silent sellsword with a notched claymore. Slow, crushing swings that cleave whole packs apart.";
  c.sprite.url = "assets/characters/revee/walk.png";
  c.sprite.frameWidth = 55;
  c.sprite.frameHeight = 91;
  c.sprite.scale = 0.92;
  c.sprite.framesPerDir = 5;
  // The source sheet has no back view: "up" reuses a side-walk row.
  c.sprite.rows = {{"down", 0}, {"left", 5}, {"right", 10}, {"up", 15}};
  c.sprite.body = {26, 14, 14, 76};
  c.attack = {"assets/characters/revee/attack.png", 0.32, 0.98};
  c.die = {"assets/characters/revee/die.png", 0.5, 0.9};
  c.art = {"assets/characters/revee/hud_avatar.png", "assets/characters/revee/portrait.png",
           "assets/characters/revee/fullbody.png", "assets/characters/revee/weapon.png"};
  c.emotes = {{"neutral", "assets/characters/revee/emote_neutral.png"},  {"happy", "assets/characters/revee/emote_smile.png"},
              {"calm", "assets/characters/revee/emote_neutral.png"},     {"angry", "assets/characters/revee/emote_angry.png"},
              {"serious", "assets/characters/revee/emote_shout.png"},    {"laugh", "assets/characters/revee/emote_laugh.png"},
              {"hurt", "assets/characters/revee/emote_hurt.png"},        {"critical", "assets/characters/revee/emote_bloody.png"},
              {"cool", "assets/characters/revee/emote_sunglasses.png"}};
  c.traits = {"Bloodlust: heals 4% of damage dealt", "Whirlwind: claymore spin hits all around"};
  c.baseStats = {{"maxHp", 200},   {"maxMp", 50},     {"atk", 16},    {"def", 4},        {"speed", 150},
                 {"critRate", 0.05}, {"critDmg", 2.2}, {"magic", 0.8}, {"stamina", 130}, {"lifesteal", 0.04}};
  c.growth = {{"maxHp", 20}, {"maxMp", 3}, {"atk", 3}, {"def", 1}};
  c.slash = {"J / Space", 560, 88, 42, 1.35, 340};
  c.special = {"whirlwind", "Whirlwind", "K", "assets/characters/revee/weapon.png", 1300, 12, 1.2, 115};
  c.dash = {900, 170, 520};
  c.sprint = {1.45, 26, 22, 700};
  c.charged = {"Earthsplitter", 850, 2.8, 1, 1, 150, 420};
  c.ult = {"Blood Frenzy", "Three crushing spins in a row, healing 20% Max HP.", "assets/generated/ult_berserker.png", 20000, 1.6,
           "frenzy"};
  c.boltTint = 0xff8a8a;
  return c;
}

// ---- Phase 3 job kits. Each starting job gets its own skills; the art and the
// old gear set are borrowed from Shadowblade or Revee until gear is redone.
static Character makePaladin() {
  Character c = makeBerserker();
  c.id = "paladin";
  c.className = "Paladin";
  c.defaultName = "Aldric";
  c.description = "A holy knight. Shield bashes that break guards, and light that shields the body.";
  c.gearOwner = "berserker";
  c.boltTint = 0x9fd0ff;
  c.traits = {"Shield Bash: stuns and raises your shield", "Aegis of Dawn: a barrier and a burst of light"};
  c.skillLine = "J sword · K Shield Bash · hold J Judgment · U Aegis of Dawn";
  c.baseStats = {{"speed", 155}};
  c.slash = {"J / Space", 460, 76, 36, 1.45, 280};
  c.special = {"bash", "Shield Bash", "K", "assets/icons/shield.png", 3000, 10, 2.0, 70};
  c.charged = {"Judgment", 750, 2.6, 1.2, 1.2, 0, 380};
  c.ult = {"Aegis of Dawn", "A barrier of 35% Max HP and a ring of light around you.", "assets/generated/ult_berserker.png", 20000,
           2.4, "aegis"};
  return c;
}

static Character makePyromancer() {
  Character c = makeShadowblade();
  c.id = "pyromancer";
  c.className = "Pyromancer";
  c.defaultName = "Ember";
  c.description = "A fire caster. Firebolts from range, Fireballs that burst, and a falling meteor.";
  c.gearOwner = "shadowblade";
  c.rangedBasic = true;
  c.boltTint = 0xff8a3a;
  c.art.weapon = "assets/icons/staff.png";
  c.traits = {"Firebolt: every attack is a spell", "Fireball: bursts on impact"};
  c.skillLine = "J Firebolt · K Fireball · hold J Flame Fan · U Meteor";
  c.baseStats = {{"speed", 165}};
  c.slash = {"J / Space", 420, 0, 0, 0.6, 120};
  c.special = {"fireball", "Fireball", "K", "assets/icons/el_fire.png", 2200, 14, 1.6, 80};
  c.charged = {"Flame Fan", 700, 1.2, 1, 1, 0, 200};
  c.ult = {"Meteor", "Three meteors crash down in front of you.", "assets/generated/ult_shadowblade.png", 20000, 3.0, "meteor"};
  return c;
}

static Character makePriest() {
  Character c = makeShadowblade();
  c.id = "priest";
  c.className = "Priest";
  c.defaultName = "Seren";
  c.description = "A healer of light. Holy bolts, Mend to heal and shield, and a Sanctuary that restores.";
  c.gearOwner = "shadowblade";
  c.rangedBasic = true;
  c.boltTint = 0xffe08a;
  c.art.weapon = "assets/icons/wand.png";
  c.traits = {"Mend: heals and grants a barrier", "Sanctuary: big heal and shield"};
  c.skillLine = "J Holy Bolt · K Mend · hold J Smite · U Sanctuary";
  c.baseStats = {{"speed", 160}};
  c.slash = {"J / Space", 460, 0, 0, 1.05, 120};
  c.special = {"mend", "Mend", "K", "assets/icons/buff_regen.png", 6000, 18, 0.6, 110};
  c.charged = {"Smite", 700, 1.0, 1, 1, 0, 200};
  c.ult = {"Sanctuary", "Heals 50% Max HP, a barrier of 25%, and burns foes around you.", "assets/generated/ult_shadowblade.png",
           20000, 1.8, "sanctuary"};
  return c;
}

const std::vector<Character> CHARACTERS = {makeShadowblade(), makeBerserker(), makePaladin(), makePyromancer(), makePriest()};
const char* DEFAULT_CHARACTER = "shadowblade";

const Character& character(const std::string& id) {
  for (const auto& c : CHARACTERS)
    if (c.id == id) return c;
  if (const Character* k = jobKit(id)) return *k;  // phase 8: every job's own kit
  return CHARACTERS[0];
}

// ------------------------------------------------------------------ items

const std::vector<std::string> EQUIP_SLOTS = {"weapon", "head", "armor", "hands", "wrist", "belt", "boots", "ring"};

const char* slotLabel(const std::string& slot) {
  static const std::map<std::string, const char*> L = {{"weapon", "Weapon"}, {"head", "Head"},   {"armor", "Armor"},
                                                       {"hands", "Hands"},   {"wrist", "Bracer"}, {"belt", "Belt"},
                                                       {"boots", "Boots"},   {"ring", "Ring"}};
  auto it = L.find(slot);
  return it == L.end() ? "" : it->second;
}

// `owner` is the character id that can wear the piece. Chests and bosses drop
// a slot and the hero receives their own set's piece.
const std::vector<Item> ITEMS = {
    // ---- Shadowblade
    {"sword", "shadowblade", "Moonsteel Blade", "weapon", "assets/equipment/sword.png", {{"atk", 17}, {"critRate", 0.5}},
     "Pried from the Golem's mossy core. Hums faintly at night."},
    {"coat", "shadowblade", "Nightweave Coat", "armor", "assets/equipment/coat.png", {{"def", 4}, {"maxHp", 25}},
     "Tattered, but the thread drinks in blows."},
    {"ring", "shadowblade", "Band of Echoes", "ring", "assets/equipment/ring.png", {{"maxMp", 20}, {"magic", 0.3}},
     "Your shadow bolts ring twice as loud."},
    {"belt", "shadowblade", "Hunter's Belt", "belt", "assets/equipment/belt.png", {{"def", 1}, {"magnet", 70}},
     "Loose gold seems to find their way to you."},
    {"boots", "shadowblade", "Shadowstep Boots", "boots", "assets/equipment/boot_left.png", {{"speed", 35}},
     "Soles that make no sound on stone."},
    // ---- Berserker (Revee)
    {"rv_claymore", "berserker", "Silencer", "weapon", "assets/characters/revee/item_claymore.png", {{"atk", 10}, {"critDmg", 0.3}},
     "A notched claymore. A blade that cuts silence."},
    {"rv_hood", "berserker", "Shade Hood", "head", "assets/characters/revee/item_hood.png", {{"def", 1}, {"dodge", 0.05}},
     "No face, no name, no witnesses."},
    {"rv_coat", "berserker", "Mourning Coat", "armor", "assets/characters/revee/item_coat.png", {{"def", 5}, {"maxHp", 40}},
     "Heavy black wool, strapped for a long war."},
    {"rv_gloves", "berserker", "Iron Grip", "hands", "assets/characters/revee/item_gloves.png", {{"atk", 3}, {"critRate", 0.04}},
     "The claymore never slips, even wet."},
    {"rv_bracer", "berserker", "Bloodbound Bracer", "wrist", "assets/characters/revee/item_bracer.png", {{"atk", 2}, {"lifesteal", 0.03}},
     "Taken from the Hollow King's hoard. It drinks what the blade spills."},
    {"rv_belt", "berserker", "Harness of Burdens", "belt", "assets/characters/revee/item_belt.png", {{"stamina", 30}, {"magnet", 50}},
     "Buckles for every blade and every coin."},
    {"rv_boots", "berserker", "Sellsword Boots", "boots", "assets/characters/revee/item_boots.png", {{"speed", 30}, {"def", 1}},
     "Worn through on a hundred roads."},
    {"rv_ring", "berserker", "Chain of Oaths", "ring", "assets/characters/revee/item_ring.png", {{"maxMp", 15}, {"hpRegen", 1}},
     "Every link a promise he kept."},
};

const Item* item(const std::string& id) {
  for (const auto& it : ITEMS)
    if (it.id == id) return &it;
  return nullptr;
}

/** Kits without their own gear borrow another hero's set. */
static std::string gearOwnerOf(const std::string& id) {
  const Character& c = character(id);
  return c.gearOwner.empty() ? c.id : c.gearOwner;
}

std::vector<std::string> gearSet(const std::string& rawId) {
  std::string characterId = gearOwnerOf(rawId);
  std::vector<std::string> out;
  for (const auto& it : ITEMS)
    if (it.owner == characterId) out.push_back(it.id);
  return out;
}

std::string gearFor(const std::string& rawId, const std::string& slot) {
  std::string characterId = gearOwnerOf(rawId);
  for (const auto& it : ITEMS)
    if (it.owner == characterId && it.slot == slot) return it.id;
  return "";
}

std::vector<std::string> slotsFor(const std::string& characterId) {
  std::vector<std::string> out;
  for (const auto& slot : EQUIP_SLOTS)
    if (!gearFor(characterId, slot).empty()) out.push_back(slot);
  return out;
}

const std::vector<Consumable> CONSUMABLES = {
    {"potion", "Potion Flask", "assets/items/icons/potion_flask.png", "1", "Heals 35% HP over 2 s. Refills at shrines and as you fight."},
    {"ether", "Mana Tonic", "assets/items/icons/mana_tonic.png", "2", "Restores 40% MP. Refills at shrines."},
    {"stamina", "Stamina Draught", "assets/generated/stamina.png", "3", "Refills stamina; sprint freely for 10 s."},
};
const Consumable& consumable(const std::string& id) {
  for (const auto& c : CONSUMABLES)
    if (c.id == id) return c;
  return CONSUMABLES[0];
}

const std::vector<Currency> CURRENCIES = {
    {"gold", "Gold", "assets/items/icons/gold.png"},
    {"essence", "Essence", "assets/items/icons/essence.png"},
    {"seals", "Job Seals", "assets/items/icons/job_seal.png"},
    {"shards", "Soul Shards", "assets/generated/shard.png"},
};
const Currency& currency(const std::string& id) {
  for (const auto& c : CURRENCIES)
    if (c.id == id) return c;
  return CURRENCIES[0];
}

const char* statLabel(const std::string& stat) {
  static const std::map<std::string, const char*> L = {
      {"maxHp", "Max HP"},       {"maxMp", "Max MP"},          {"atk", "Attack"},        {"def", "Defense"},
      {"speed", "Speed"},        {"critRate", "Crit Rate"},    {"critDmg", "Crit Damage"}, {"magic", "Magic"},
      {"magnet", "Magnet"},      {"stamina", "Stamina"},       {"expBoost", "EXP Gain"},  {"gemBoost", "Gold Find"},
      {"dropBoost", "Drop Chance"}, {"lifesteal", "Lifesteal"}, {"hpRegen", "HP Regen"},  {"mpRegen", "MP Regen"},
      {"mpOnKill", "MP on Kill"}, {"dodge", "Dodge"},          {"thorns", "Thorns"},      {"reach", "Slash Reach"},
      {"dashCdr", "Dash Cooldown"}, {"sprintMult", "Sprint Speed"}, {"luck", "Luck"}};
  auto it = L.find(stat);
  return it == L.end() ? stat.c_str() : it->second;
}

static std::string trimNum(double v) {
  char buf[32];
  if (std::fabs(v - std::round(v)) < 1e-9)
    std::snprintf(buf, sizeof buf, "%.0f", v);
  else
    std::snprintf(buf, sizeof buf, "%g", v);
  return buf;
}

std::string formatStat(const std::string& stat, double v) {
  static const std::set<std::string> PCT = {"critRate", "critDmg", "magic", "expBoost", "gemBoost", "dropBoost",
                                            "lifesteal", "dodge", "thorns", "reach", "sprintMult", "luck"};
  if (stat == "dashCdr") return "-" + std::to_string((int)std::lround(v * 100)) + "%";
  if (PCT.count(stat)) return "+" + std::to_string((int)std::lround(v * 100)) + "%";
  if (stat == "hpRegen" || stat == "mpRegen") return "+" + trimNum(v) + "/s";
  return "+" + trimNum(v);
}

// Blessings get pricier each time you buy them.
const std::vector<ShopEntry> SHOP = {
    {"stamina", "consumable", "stamina", "", "", 0, {{"gold", 40}}},
    {"flask", "upgrade", "", "Bigger Flask", "flask", 2, {}},
    {"stashtab", "upgrade", "", "Stash Tab", "stash", 3, {}},
    {"vigor", "blessing", "", "Blessing of Vigor", "maxHp", 10, {{"shards", 2}}},
    {"edge", "blessing", "", "Blessing of Edge", "atk", 4, {{"shards", 3}}},
    {"focus", "blessing", "", "Blessing of Focus", "maxMp", 8, {{"shards", 2}}},
    {"ward", "blessing", "", "Blessing of Ward", "def", 1, {{"shards", 3}}},
};

std::vector<std::pair<std::string, int>> shopPrice(const ShopEntry& e, int timesBought) {
  if (e.kind == "upgrade") return e.stat == "flask" ? econ::flaskCost(econ::FLASK_BASE + timesBought) : econ::stashTabCost(1 + timesBought);
  auto out = e.cost;
  if (e.kind == "blessing")
    for (auto& [cur, n] : out) n += timesBought;
  return out;
}

// ------------------------------------------------------------------ monsters

static MonsterDef mon(std::string name, std::string texture, std::string ai, bool flying, double hp, double atk, double def,
                      double speed, double aggro, double exp, Drops drops) {
  MonsterDef m;
  m.name = std::move(name), m.texture = std::move(texture), m.ai = std::move(ai);
  m.flying = flying, m.hp = hp, m.atk = atk, m.def = def, m.speed = speed, m.aggro = aggro, m.exp = exp;
  m.drops = drops;
  return m;
}
static Drops drops(int gmin, int gmax, double heart, double potion, double ether, double shard, double stamina = 0) {
  Drops d;
  d.gemsMin = gmin, d.gemsMax = gmax, d.heart = heart, d.potion = potion, d.ether = ether, d.shard = shard;
  d.stamina = stamina;
  return d;
}
static MonsterDef withRanged(MonsterDef m, Ranged r) {
  m.hasRanged = true;
  m.ranged = std::move(r);
  return m;
}

// Monster stat blocks. drops.gems is a [min, max] total value, other drops are chances (0..1).

// ---- Phase 3: enemies on the new stat scale.
// The tables below keep the old hand-tuned numbers; rescaleEnemies() turns them
// into new-scale stats at each monster's level, keeping how they felt against an
// old hero of that level: hits to kill and the share of HP one of its hits takes.
// Phase 7 replaces this with enemy roles and area level bands.
static const std::map<std::string, int> ENEMY_LEVEL = {
    {"slime", 1}, {"bat", 2}, {"redslime", 3}, {"skeleton", 4}, {"imp", 7}, {"scorpion", 8}, {"wolf", 10}, {"wisp", 11},
    {"shadow", 1}, {"golem", 5}, {"wraith", 9}, {"pyre", 13}, {"rime", 16},
    // phase 7 role enemies (their stats come from enemies.cpp at the spawn's level; this is the EXP/Gold reference level)
    {"brute", 8}, {"cutthroat", 8}, {"acolyte", 8}, {"lantern", 8}, {"mender", 8}, {"plague", 8}, {"boneimp", 8}};

// Elements (phase 4): {attack element, weak to, resists}. Bosses: two of each.
struct Affinity { const char *element, *weak, *resist; };
static const std::map<std::string, Affinity> AFFINITY = {
    {"slime", {"water", "fire", "water"}},         {"redslime", {"fire", "water", "fire"}},
    {"bat", {"dark", "light", "dark"}},            {"skeleton", {"physical", "light", "dark"}},
    {"imp", {"fire", "water", "fire"}},            {"scorpion", {"earth", "water", "earth"}},
    {"wolf", {"physical", "fire", "wind"}},        {"wisp", {"light", "dark", "light"}},
    {"brute", {"physical", "lightning", "physical"}}, {"cutthroat", {"dark", "light", "dark"}},
    {"acolyte", {"water", "lightning", "water"}},     {"lantern", {"dark", "light", "dark"}},
    {"mender", {"earth", "fire", "earth"}},           {"plague", {"dark", "fire", "water"}},
    {"boneimp", {"physical", "light", "dark"}},
    {"golem", {"earth", "water,lightning", "earth,physical"}},
    {"wraith", {"dark", "light,fire", "dark,water"}},
    {"pyre", {"fire", "water,wind", "fire,earth"}},
    {"rime", {"water", "fire,lightning", "water,wind"}}};

static std::map<std::string, MonsterDef> rescaleEnemies(std::map<std::string, MonsterDef> table, bool bosses) {
  for (auto& [id, m] : table) {
    if (AFFINITY.count(id)) {
      const Affinity& a = AFFINITY.at(id);
      m.element = a.element, m.weak = a.weak, m.resist = a.resist;
    }
    if (id == "shadow") continue;  // EXP Rush shadows copy the hero at spawn
    int L = ENEMY_LEVEL.count(id) ? ENEMY_LEVEL.at(id) : 1;
    EnemyStats e = enemyStats(m.hp, m.atk, m.def, L);
    double atkScale = m.atk > 0 ? e.atk / m.atk : 1;
    m.hp = e.hp, m.atk = e.atk, m.def = e.def, m.level = L;
    if (m.hasRanged) m.ranged.atk = std::round(m.ranged.atk * atkScale);
    m.poise = bosses ? 600 : 100;
  }
  return table;
}

/** --dev test arena: a training dummy that never moves or fights back. */
static std::map<std::string, MonsterDef> withDummy(std::map<std::string, MonsterDef> t) {
  MonsterDef d = mon("Training Dummy", "totem", "dummy", false, 9999999, 0, 100, 0, 0, 0, Drops{});
  d.def = 100, d.level = 1, d.poise = 1e12;
  d.element = "physical";
  t["dummy"] = d;
  return t;
}

const std::map<std::string, MonsterDef> MONSTERS = withDummy(rescaleEnemies({
    {"slime", mon("Slime", "slime_green", "hopper", false, 22, 6, 0, 55, 180, 5, drops(1, 3, 0.14, 0.02, 0.05, 0, 0.02))},
    {"redslime", mon("Ember Slime", "slime_red", "hopper", false, 46, 11, 1, 72, 210, 11, drops(3, 8, 0.16, 0.05, 0, 0.03, 0.04))},
    {"bat", mon("Dusk Bat", "bat", "flutter", true, 14, 7, 0, 105, 240, 7, drops(1, 4, 0.1, 0, 0.1, 0))},
    {"skeleton", withRanged(mon("Bonewalker", "skeleton", "chaser", false, 52, 12, 2, 72, 270, 15, drops(4, 10, 0.16, 0.05, 0, 0.08)),
                            {"bone", -1, 230, 2400, 320, 9})},
    // ---- Ashen Wastes
    {"scorpion", mon("Dune Scorpion", "scorpion", "chaser", false, 95, 17, 4, 82, 250, 28, drops(6, 14, 0.15, 0.06, 0, 0.08, 0.05))},
    {"imp", withRanged(mon("Cinder Imp", "imp", "flutter", true, 55, 14, 2, 115, 280, 24, drops(5, 12, 0, 0, 0.1, 0.06)),
                       {"orb", 0xff7a2a, 250, 2000, 300, 13})},
    // ---- Frostmere
    {"wolf", mon("Frost Wolf", "wolf", "chaser", false, 80, 16, 3, 125, 300, 26, drops(6, 13, 0.18, 0.05, 0, 0.06, 0.06))},
    // EXP Rush shadows: stats are copied from the hero when the rush starts.
    {"shadow", mon("Shadow", "", "shadow", false, 1, 1, 0, 100, 2000, 0, Drops{})},
    {"wisp", withRanged(mon("Ice Wisp", "wisp", "flutter", true, 50, 14, 2, 95, 290, 25, drops(5, 12, 0, 0, 0.12, 0.07)),
                        {"orb", 0x9fe8ff, 230, 1800, 320, 12})},
    // ---- phase 7: one enemy per role (art: assets/enemies/<role>.png). ai = role.
    {"brute", mon("Ironclad Brute", "role:brute", "brute", false, 120, 20, 5, 62, 260, 34, drops(8, 16, 0.2, 0.06, 0, 0.08, 0.04))},
    {"cutthroat", mon("Hollow Cutthroat", "role:skirmisher", "skirmisher", false, 60, 14, 2, 150, 320, 24, drops(5, 12, 0.12, 0.04, 0, 0.06))},
    {"acolyte", withRanged(mon("Drowned Acolyte", "role:caster", "caster", false, 55, 14, 2, 80, 360, 26, drops(5, 12, 0, 0, 0.12, 0.06)),
                           {"orb", 0x6fd0ff, 260, 2200, 360, 14})},
    {"lantern", mon("Lantern Warden", "role:summoner", "summoner", false, 70, 12, 2, 70, 380, 30, drops(6, 14, 0, 0, 0.1, 0.1))},
    {"mender", mon("Masked Mender", "role:healer", "healer", false, 70, 10, 3, 85, 380, 30, drops(6, 14, 0.2, 0.08, 0, 0.06))},
    {"plague", withRanged(mon("Plague Alchemist", "role:disruptor", "disruptor", false, 75, 14, 3, 90, 340, 28, drops(6, 14, 0, 0.06, 0.06, 0.06)),
                          {"orb", 0x9be36a, 220, 2600, 300, 12})},
    {"boneimp", mon("Bone Imp", "role:minion", "minion", true, 20, 8, 0, 135, 400, 6, drops(1, 3, 0.05, 0, 0, 0))},
}, false));

static MonsterDef boss(std::string name, std::string title, std::string texture, std::string ai, std::string shotTex,
                       int64_t shotTint, double hp, double atk, double def, double speed, double exp, int gmin, int gmax,
                       int shards, std::string gear) {
  MonsterDef m;
  m.name = std::move(name), m.title = std::move(title), m.texture = std::move(texture), m.ai = std::move(ai);
  m.shotTexture = std::move(shotTex), m.shotTint = shotTint;
  m.hp = hp, m.atk = atk, m.def = def, m.speed = speed, m.exp = exp;
  m.drops.gemsMin = gmin, m.drops.gemsMax = gmax, m.drops.shards = shards, m.drops.gear = std::move(gear);
  return m;
}

const std::map<std::string, MonsterDef> BOSS_TYPES = rescaleEnemies({
    {"golem", boss("Mossback Golem", "Warden of the Ruins", "golem", "golem", "boulder", -1, 650, 18, 4, 70, 150, 60, 80, 5, "weapon")},
    {"wraith", boss("The Hollow King", "Lord of the Sunken Sanctum", "wraith", "wraith", "orb", 0xb070ff, 1100, 22, 5, 90, 400, 120, 150, 10, "wrist")},
    {"pyre", boss("Pyre Colossus", "Heart of the Cinder Forge", "pyre", "golem", "orb", 0xff6a1a, 1600, 30, 8, 75, 700, 160, 210, 8, "")},
    {"rime", boss("The Rime Witch", "Keeper of the Frozen Hollow", "rime", "wraith", "orb", 0x9fe8ff, 1800, 32, 7, 95, 800, 170, 230, 10, "")},
}, true);
const std::vector<std::string> BOSS_ORDER = {"golem", "wraith", "pyre", "rime"};

const std::vector<std::pair<std::string, int>> REMATCH_COST = {{"shards", 3}};

MonsterDef bossForTier(const std::string& id, int tier) {
  MonsterDef b = BOSS_TYPES.at(id);
  if (!tier) return b;
  auto more = [&](double v, double per) { return (double)std::lround(v * (1 + per * tier)); };
  b.hp = more(b.hp, 0.4);
  b.atk = more(b.atk, 0.2);
  b.def = std::round(b.def * (1 + 0.15 * tier));
  b.level += 2 * tier;
  b.exp = more(b.exp, 0.5);
  b.drops.gemsMin = (int)more(b.drops.gemsMin, 0.5);
  b.drops.gemsMax = (int)more(b.drops.gemsMax, 0.5);
  b.drops.shards += 2 * tier;
  return b;
}

// ------------------------------------------------------------------ EXP Rush

const std::vector<RushTier> RUSH_TIERS = {
    {"easy", "Easy", 0.5, 0.3, 1.5, 0.25, 4, 0x7ddf64},
    {"normal", "Normal", 0.75, 1.0, 2.0, 0.25, 5, 0xe8b93c},
    {"hard", "Hard", 1.25, 2.0, 2.5, 0.25, 6, 0xff4d6d},
};
const RushTier& rushTier(const std::string& id) {
  for (const auto& t : RUSH_TIERS)
    if (t.id == id) return t;
  return RUSH_TIERS[1];
}

// ------------------------------------------------------------------ passives
//   stats: flat bonuses per rank, added like gear stats
//   pct:   percentage bonuses per rank, applied after all flat bonuses
//   flag:  a unique behaviour the game checks for
//   requires: only offered to heroes whose special skill has this type

const std::vector<Rarity> RARITIES = {
    {"common", "Common", 56, 0xc9cad1}, {"rare", "Rare", 27, 0x5aa2ff},          {"ultraRare", "Ultra Rare", 11, 0xb070ff},
    {"legendary", "Legendary", 5, 0xffb020}, {"mythic", "Mythic", 1, 0xff4d6d},
};
const Rarity& rarity(const std::string& id) { return RARITIES[std::max(0, rarityIndex(id))]; }
int rarityIndex(const std::string& id) {
  for (size_t i = 0; i < RARITIES.size(); i++)
    if (RARITIES[i].id == id) return (int)i;
  return -1;
}

static Passive P(std::string id, std::string name, std::string rar, int max, std::string icon, StatBlock stats,
                 std::string desc, StatBlock pct = {}, std::string flag = "", std::string requires_ = "") {
  return {std::move(id), std::move(name), std::move(rar), max, std::move(icon), std::move(stats), std::move(pct),
          std::move(flag), std::move(requires_), std::move(desc)};
}

const std::vector<Passive> PASSIVES = {
    // ---- common
    P("vigor", "Vigor", "common", 5, "♥", {{"maxHp", 15}}, "+15 Max HP"),
    P("focus", "Focus", "common", 5, "◆", {{"maxMp", 10}}, "+10 Max MP"),
    P("might", "Might", "common", 5, "⚔", {{"atk", 3}}, "+3 Attack"),
    P("ironSkin", "Iron Skin", "common", 5, "⛨", {{"def", 2}}, "+2 Defense"),
    P("fleetFoot", "Fleet Foot", "common", 3, "»", {{"speed", 10}}, "+10 Speed"),
    P("keenEye", "Keen Eye", "common", 5, "✧", {{"critRate", 0.04}}, "+4% Crit Rate"),
    P("scholar", "Scholar", "common", 3, "✎", {{"expBoost", 0.1}}, "+10% EXP from all sources"),
    P("meditation", "Meditation", "common", 3, "☾", {{"mpRegen", 1}}, "Regenerate 1 MP per second"),
    P("endurance", "Endurance", "common", 3, "≋", {{"stamina", 25}}, "+25 Max Stamina for sprinting"),
    // ---- rare
    P("sage", "Sage", "rare", 2, "✎", {{"expBoost", 0.2}}, "+20% EXP from all sources"),
    P("cruelty", "Cruelty", "rare", 3, "✦", {{"critDmg", 0.3}}, "+30% Crit Damage"),
    P("trollBlood", "Troll Blood", "rare", 3, "✚", {{"hpRegen", 1.5}}, "Regenerate 1.5 HP per second"),
    P("thornhide", "Thornhide", "rare", 2, "✺", {{"thorns", 0.4}}, "Reflect 40% of contact damage back at the attacker"),
    P("luckyCharm", "Lucky Charm", "rare", 2, "☘", {{"dropBoost", 0.3}, {"luck", 0.15}}, "+30% drop chance, slightly rarer passive offers"),
    P("magpie", "Magpie", "rare", 3, "◈", {{"gemBoost", 0.25}}, "+25% gold from pickups"),
    P("wideArc", "Wide Arc", "rare", 2, "◠", {{"reach", 0.2}}, "+20% sword reach"),
    P("manaSiphon", "Mana Siphon", "rare", 2, "◇", {{"mpOnKill", 3}}, "Restore 3 MP per kill"),
    P("marathoner", "Marathoner", "rare", 2, "≫", {{"sprintMult", 0.2}, {"stamina", 30}}, "+20% sprint speed, +30 Max Stamina"),
    // ---- ultra rare
    P("vampiric", "Vampiric Edge", "ultraRare", 2, "✠", {{"lifesteal", 0.06}}, "Heal for 6% of the damage you deal"),
    P("shadowVeil", "Shadow Veil", "ultraRare", 2, "◐", {{"dodge", 0.1}}, "10% chance to dodge any hit"),
    P("phantomStep", "Phantom Step", "ultraRare", 2, "⇶", {{"dashCdr", 0.3}}, "-30% dash cooldown"),
    P("warlord", "Warlord", "ultraRare", 2, "♜", {}, "+12% Attack", {{"atk", 0.12}}),
    P("deadeye", "Deadeye", "ultraRare", 2, "◎", {{"critRate", 0.1}, {"critDmg", 0.25}}, "+10% Crit Rate, +25% Crit Damage"),
    P("twinBolt", "Twin Bolt", "ultraRare", 1, "⋔", {}, "Shadow bolts split into three", {}, "twinBolt", "bolt"),
    P("cyclone", "Cyclone", "ultraRare", 1, "↻", {}, "Whirlwind reaches 35% farther and costs 4 less MP", {}, "cyclone", "whirlwind"),
    // ---- legendary
    P("secondWind", "Second Wind", "legendary", 1, "❂", {}, "Once per life, survive a killing blow with 1 HP", {}, "secondWind"),
    P("executioner", "Executioner", "legendary", 1, "☠", {}, "+75% damage to enemies below 30% HP", {}, "executioner"),
    P("berserker", "Berserker's Rage", "legendary", 1, "♨", {}, "Up to +60% damage as your HP drops", {}, "berserker"),
    P("colossus", "Colossus", "legendary", 2, "♛", {}, "+15% Max HP, Attack and Defense", {{"maxHp", 0.15}, {"atk", 0.15}, {"def", 0.15}}),
    P("fortune", "Fortune's Favor", "legendary", 1, "✪", {{"luck", 0.6}}, "Future passive offers are far more likely to be rare"),
    // ---- mythic
    P("ascendant", "Ascendant", "mythic", 1, "☀", {{"expBoost", 0.5}}, "+50% EXP and +10% to every core stat",
      {{"maxHp", 0.1}, {"maxMp", 0.1}, {"atk", 0.1}, {"def", 0.1}, {"speed", 0.1}}),
    P("fatalBlossom", "Fatal Blossom", "mythic", 1, "❀", {}, "Critical hits burst, dealing 50% of the damage to nearby foes", {}, "fatalBlossom"),
    P("eclipse", "Eclipse", "mythic", 1, "◉", {}, "Every third sword slash also fires a free shadow bolt", {}, "eclipse"),
};

const Passive* passive(const std::string& id) {
  for (const auto& p : PASSIVES)
    if (p.id == id) return &p;
  return nullptr;
}

const std::vector<std::pair<std::string, int>> REROLL_COST = {{"shards", 1}};

std::vector<std::string> rollOffer(const std::map<std::string, int>& owned, double luck, const std::string& specialType,
                                   const std::function<double()>& rand) {
  std::vector<const Passive*> available;
  for (const auto& p : PASSIVES) {
    auto it = owned.find(p.id);
    int rank = it == owned.end() ? 0 : it->second;
    if (rank < p.max && (p.requiresType.empty() || p.requiresType == specialType)) available.push_back(&p);
  }
  std::vector<std::string> offer;
  while ((int)offer.size() < OFFER_SIZE) {
    std::vector<const Passive*> pool;
    for (auto* p : available)
      if (std::find(offer.begin(), offer.end(), p->id) == offer.end()) pool.push_back(p);
    if (pool.empty()) break;
    std::vector<std::string> tiers;
    std::vector<double> weights;
    for (size_t i = 0; i < RARITIES.size(); i++) {
      const auto& r = RARITIES[i];
      if (std::any_of(pool.begin(), pool.end(), [&](auto* p) { return p->rarity == r.id; })) {
        tiers.push_back(r.id);
        weights.push_back(r.weight * (1 + luck * (double)i));
      }
    }
    double total = 0;
    for (double w : weights) total += w;
    double roll = rand() * total;
    std::string tier = tiers.back();
    for (size_t i = 0; i < tiers.size(); i++) {
      roll -= weights[i];
      if (roll < 0) {
        tier = tiers[i];
        break;
      }
    }
    std::vector<const Passive*> inTier;
    for (auto* p : pool)
      if (p->rarity == tier) inTier.push_back(p);
    offer.push_back(inTier[(size_t)std::floor(rand() * inTier.size())]->id);
  }
  return offer;
}

// ------------------------------------------------------------------ achievements
// Checked against the persisted counters after every change. `progress`
// returns [current, goal] for the menu's progress bars.

static double kills(const GameState& s, const std::string& type) {
  auto it = s.counters.kills.find(type);
  return it == s.counters.kills.end() ? 0 : it->second;
}
static double passiveRanks(const GameState& s) {
  double n = 0;
  for (auto& [id, r] : s.passives) n += r;
  return n;
}
static bool ownsRarity(const GameState& s, const std::string& r) {
  for (auto& [id, rank] : s.passives) {
    const Passive* p = passive(id);
    if (p && rank > 0 && p->rarity == r) return true;
  }
  return false;
}
static double defeated(const GameState& s, const std::string& id) {
  return std::count(s.world.bossesDefeated.begin(), s.world.bossesDefeated.end(), id) ? 1 : 0;
}
static double wbKills(const GameState& s, const std::string& id) {
  auto it = s.counters.worldBossKills.find(id);
  return it == s.counters.worldBossKills.end() ? 0 : it->second;
}

using PR = std::pair<double, double>;
const std::vector<Achievement> ACHIEVEMENTS = {
    {"first_blood", "First Blood", "Defeat your first monster.", 5, [](const GameState& s) { return PR{s.counters.totalKills, 1}; }},
    {"slime_slayer", "Slime Slayer", "Defeat 15 slimes of any kind.", 20, [](const GameState& s) { return PR{kills(s, "slime") + kills(s, "redslime"), 15}; }},
    {"bat_bane", "Bat Bane", "Defeat 10 Dusk Bats.", 20, [](const GameState& s) { return PR{kills(s, "bat"), 10}; }},
    {"bone_breaker", "Bone Breaker", "Defeat 10 Bonewalkers.", 30, [](const GameState& s) { return PR{kills(s, "skeleton"), 10}; }},
    {"hunter", "Monster Hunter", "Defeat 100 monsters.", 80, [](const GameState& s) { return PR{s.counters.totalKills, 100}; }},
    {"lawn_keeper", "Lawn Keeper", "Cut 40 bushes or tufts of grass.", 10, [](const GameState& s) { return PR{s.counters.cut, 40}; }},
    {"pocket_change", "Pocket Change", "Collect 100 gold in total.", 10, [](const GameState& s) { return PR{s.counters.gemsEarned, 100}; }},
    {"hoarder", "Hoarder", "Collect 1,000 gold in total.", 100, [](const GameState& s) { return PR{s.counters.gemsEarned, 1000}; }},
    {"treasure_hunter", "Treasure Hunter", "Open every chest in the land.", 50,
     [](const GameState& s) { return PR{(double)s.world.chestsOpened.size(), (double)CHESTS.size()}; }},
    {"well_equipped", "Well Equipped", "Fill every equipment slot.", 40,
     [](const GameState& s) {
       auto slots = slotsFor(s.hero.characterId);
       double filled = 0;
       for (auto& k : slots) {
         auto it = s.equipment.find(k);
         if (it != s.equipment.end() && !it->second.empty()) filled++;
       }
       return PR{filled, (double)slots.size()};
     }},
    {"arcanist", "Arcanist", "Cast 30 shadow bolts.", 15, [](const GameState& s) { return PR{s.counters.bolts, 30}; }},
    {"patron", "Patron of the Shrine", "Buy something at the shrine.", 5, [](const GameState& s) { return PR{s.counters.purchases, 1}; }},
    {"level_5", "Seasoned", "Reach level 5.", 25, [](const GameState& s) { return PR{s.hero.level, 5}; }},
    {"level_10", "Veteran", "Reach level 10.", 75, [](const GameState& s) { return PR{s.hero.level, 10}; }},
    {"build_crafter", "Build Crafter", "Learn 10 ranks of passive skills.", 40, [](const GameState& s) { return PR{passiveRanks(s), 10}; }},
    {"legend_born", "Legend Born", "Learn a Legendary passive skill.", 60, [](const GameState& s) { return PR{ownsRarity(s, "legendary") ? 1.0 : 0.0, 1}; }},
    {"touched_by_myth", "Touched by Myth", "Learn a Mythic passive skill.", 120, [](const GameState& s) { return PR{ownsRarity(s, "mythic") ? 1.0 : 0.0, 1}; }},
    {"golem_fall", "Moss and Stone", "Defeat the Mossback Golem.", 50, [](const GameState& s) { return PR{defeated(s, "golem"), 1}; }},
    {"crownbreaker", "Crownbreaker", "Defeat the Hollow King.", 150, [](const GameState& s) { return PR{defeated(s, "wraith"), 1}; }},
    {"relentless", "Relentless", "Defeat an empowered boss that came back for more.", 80,
     [](const GameState& s) {
       bool any = false;
       for (auto& [id, n] : s.world.bossKills) any |= n >= 2;
       return PR{any ? 1.0 : 0.0, 1};
     }},
    {"blood_moon", "Blood Moon Breaker", "Defeat the Eclipse Titan with your allies.", 200, [](const GameState& s) { return PR{wbKills(s, "eclipse"), 1}; }},
    {"oathbreaker", "Oathbreaker", "Defeat the Bound Colossus with your allies.", 250, [](const GameState& s) { return PR{wbKills(s, "bound"), 1}; }},
    {"rush_runner", "Rush Runner", "Last a full EXP Rush.", 40,
     [](const GameState& s) {
       int n = 0;
       for (auto& [t, c] : s.counters.rushClears) n += c;
       return PR{(double)n, 1};
     }},
    {"shadow_breaker", "Shadow Breaker", "Last a full EXP Rush on Hard.", 120,
     [](const GameState& s) {
       auto it = s.counters.rushClears.find("hard");
       return PR{it == s.counters.rushClears.end() ? 0.0 : (double)it->second, 1};
     }},
    {"untouchable", "Untouchable", "Defeat a boss without taking damage.", 100, [](const GameState& s) { return PR{s.counters.flawlessBosses, 1}; }},
};

}  // namespace hc
