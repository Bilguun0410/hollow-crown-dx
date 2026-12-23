#pragma once
// The overworld scene (port of scenes/world-scene.js): terrain, hero,
// monsters, bosses, loot, interaction, co-op world bosses and effects.
#include <map>
#include <deque>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "game/entities.hpp"
#include "game/elements.hpp"
#include "game/fx.hpp"
#include "game/map.hpp"
#include "game/state.hpp"

namespace hc {

class NetClient;

constexpr int VIEW_W = 960;
constexpr int VIEW_H = 640;
constexpr double FX_DEPTH = 100000;

enum class DamageSource { Melee, Bolt, Thorns, Blossom, Reaction };

/** Anything the hero's attacks can hit: a local enemy or a server-run world boss. */
struct Target {
  Enemy* enemy = nullptr;
  WorldBossView* wb = nullptr;
  RectF bounds() const { return enemy ? enemy->bounds() : wb->bounds(); }
  double x() const { return enemy ? enemy->x : wb->x; }
  double y() const { return enemy ? enemy->y : wb->y; }
};

/** Hidden co-op bosses fight as enemies of this level (their server numbers are old-scale). */
constexpr int WB_LEVEL = 18;
constexpr double BREAK_DAMAGE = 1.3;     // a broken enemy takes +30% damage
constexpr double POISE_PER_POWER = 22;   // Poise damage per 1.0 skill power
/** --dev: appends one CSV line per hit to <save dir>/damage_log.csv. */
void logDamage(const std::string& who, double base, double roll, double crit, double def, int level, double mit, double other,
               double result);

struct ShotOpts {
  std::string texture;
  double speed, atk;
  std::optional<uint32_t> tint;
  bool spin = false;
  double scale = 1;
  int level = 0;  // the shooter's level (0: the hero's own)
  int element = -1;  // El of the shot (phase 4): may burn / chill / weaken the hero
  std::string status;  // phase 7 Disruptors: a status the hit always puts on the hero (slow | weaken)
};

class WorldScene {
 public:
  explicit WorldScene(NetClient* net);
  ~WorldScene();

  /** keysTapped: keys pressed this frame (raylib key codes), so quick taps are never missed. */
  void update(double dtMs, const std::vector<int>& keysTapped);
  void draw();  // into a VIEW_W x VIEW_H target
  void onWorldBossEvent(const std::string& name, const nlohmann::json& msg);

  // ---- used by entities
  double now = 0, dtMs = 1000.0 / 60;
  World world;
  std::unique_ptr<Player> player;
  Stats stats;
  Timers timers;

  void burst(Burst kind, double x, double y, int n, uint32_t tint = 0xffffff) { particles_.burst(kind, x, y, n, tint); }
  void floatText(double x, double y, const std::string& text, Color color = WHITE, float size = 24);
  void shockwave(double x, double y, double radius);
  std::shared_ptr<FxRing> telegraph(double x, double y, double radius, double windupMs);
  std::shared_ptr<FxImage> addImage(const Texture2D& t, double x, double y);
  void shake(double ms, double intensity);  // adds trauma; see updateCamera
  void hitStop(double ms);                   // brief local freeze on a heavy impact (feel only)
  void flash(double ms, Color c);
  void fireEnemyShot(double x, double y, double angle, const ShotOpts& o);
  void firePlayerBolt(double x, double y, double dirX, double dirY, double power = 1.4, uint32_t tint = 0x9ac4ff, double radius = 0);
  void meleeHit(const RectF& r, double power, double knock, double poiseMul = 1);
  void areaHit(double cx, double cy, double radius, double power, double knock, double poiseMul = 1);
  /** Spell damage (Magic Attack) on every foe within radius. */
  void magicArea(double cx, double cy, double radius, double power, uint32_t color);
  /** The next hero hits are crits (Duelist's Edge). */
  bool forceCrit = false;
  double hitMul = 1;  // extra multiplier on the hero's next hits (set around one skill)
  /** A monster at its zone's level band (5% Elites from level 4). */
  std::shared_ptr<Monster> spawnMonster(const std::string& type, double x, double y, const std::string& zone);
  /** A monster at a given level (phase 7 scaling); elite rolls its affixes. */
  void killFeats(bool boss);
  // phase 9: Tank skills taunt world bosses; healing adds threat
  void coopTaunt();
  void coopHealed(double amount);
  PlayerInput botInput();  // --bot: walk to the world boss, fight, form the party  // playstyle counters on a kill (phase 8)
  std::shared_ptr<Monster> spawnMonsterAt(const std::string& type, double x, double y, const std::string& zone, int level, bool elite);
  /** Living enemies within r (bosses included; the caller filters). */
  std::vector<Enemy*> enemiesNear(double x, double y, double r);
  void onPlayerDamaged(double dmg);
  void spawnBolt(double x, double y, double angle, double power, uint32_t tint = 0x9ac4ff, double radius = 0);

  // ---- elements and statuses (phase 4)
  HitElements heroEls;
  int reactionElement_ = 0;  // element of the reaction hit being dealt
  double nextBoltBurn = 0, nextBoltHeal = 0;
  bool nextBoltPhysical = false;  // set around a cast: the bolts it spawns carry Relic effects
  /** The 4-piece Elemental set of this element is worn. */
  bool elemSet4(int element) const;
  /** Damage multiplier for an element on this enemy: 1.3 weak, 0.7 resisted, else 1. */
  double affinity(const Enemy* e, int element) const;
  /** A reaction's own hit (Burst / DoT tick): pre-mitigation amount, no crit, no poise. */
  void reactionHit(Enemy* e, double amount, int element, uint32_t color);
  void applyReaction(Enemy* e, const Reaction& r, El trigger, El aura);
  /** A crowd-control status; bosses fill a build-up bar instead (triggers at 100, then x1.5 for 30 s). */
  void applyControl(Enemy* e, const std::string& status, double ms, double buildAmount);
  void addDot(Enemy* e, double total, double ms, int element, uint32_t color);
  void tickStatuses(Enemy* e);
  /** Hero statuses from an enemy's elemental hit. */
  void heroStatusFrom(int element);
  // ---- --dev test arena
  void spawnDummy();
  void devCycleElement(bool sub);
  /** Hits a fresh dummy with every element pair and toasts / logs the reactions. */
  void reactionSelfTest();

  // ---- EXP Rush
  bool rushActive() const { return rush_.active; }
  /** The hero dropped to 0 HP inside the rush: end it as a loss (no death penalty). */
  void rushFallen();
  // ---- Rifts and the balance arena (phase 10)
  bool riftActive() const { return rift_.active; }
  /** The hero fell in a Rift: the run fails, no death penalty. */
  void riftFallen();
  // ---- Recall
  /** Why Recall can't be used right now ("" if it can). */
  std::string recallBlocked() const;
  void finishRecall();
  // ---- map
  /** Draws the world map into r (UI coordinates); `big` adds region names. */
  void drawMinimap(Rectangle r, bool big) const;
  bool isAlive(const Enemy* e) const;
  int tileAt(int tx, int ty) const { return world.inMap(tx, ty) ? world.ids[ty][tx] : -1; }

 private:
  std::vector<Target> targets();
  void syncPause();
  void createChests();
  void createBosses();
  std::shared_ptr<Boss> spawnBoss(const BossSite& cfg, int tier);
  void returnBosses();
  void setDoors(const BossSite& cfg, bool closed);
  void regenTick();
  void cutTiles(const std::vector<std::pair<int, int>>& tiles);
  void damageEnemy(Target m, double base, DamageSource source, double fromX, double fromY, double knock = 0, double poiseMul = 1);
  void blossom(Target origin, double dmg);
  void killEnemy(Enemy* m);
  void killBoss(Boss* b);
  void updateBosses();
  void contact(Enemy* m);
  WorldBossView& upsertWorldBoss(const nlohmann::json& st);
  void worldBossAttack(const nlohmann::json& msg);
  void updateWorldBossBar();
  void updateProjectiles();
  void startRush(const std::string& tier);
  void updateRush();
  void computeRushHud();
  void spawnShade();
  void endRush(bool cleared);
  void setRushGate(bool closed);
  void startRift(int tier);
  void updateRift();
  void spawnRiftMonster(bool guardian);
  void endRift(bool cleared);
  void riftKilled(Monster* m);
  void clearArena();
  void startArena();
  void stopArena();
  void updateArena();
  void initMinimap();
  void updateMinimap();
  void dropLoot(const Drops& drops, double x, double y, bool bossGems = false);
  std::shared_ptr<Pickup> spawnPickup(const std::string& kind, double x, double y, int value = 1, const std::string& itemId = "");
  /** A rolled item on the ground (phase 5). */
  void dropGear(const ItemInst& it, double x, double y);
  void updatePickups();
  void collect(Pickup& it);
  void onCut(double x, double y);
  std::string findInteractable(Chest** chest);
  std::string altarPrompt();
  void updatePrompt();
  void interact();
  void respawnTick();
  void levelUpFx();

  // physics
  bool solidTile(int tx, int ty) const;
  void step(Actor& a, double dt);
  void moveAxis(Actor& a, double d, bool horizontal);
  void separate(Actor& a, Actor& b);
  void separateStatic(Actor& a, const RectF& wall);
  void physics();
  void cleanup();
  void updateCamera();

  NetClient* net_;
  std::vector<std::shared_ptr<Enemy>> monsters_;  // includes bosses
  std::vector<std::shared_ptr<Boss>> bosses_;
  std::vector<std::shared_ptr<Pickup>> pickups_;
  std::vector<Chest> chests_;
  std::vector<Projectile> shots_, bolts_;
  std::map<std::string, std::shared_ptr<WorldBossView>> worldBosses_;
  std::vector<std::shared_ptr<WorldBossView>> fading_;
  struct AltarStatus { int count, needed; double progress; bool sleeping; double at; };
  std::optional<AltarStatus> altar_;
  Particles particles_;
  std::vector<std::shared_ptr<FxImage>> images_;
  std::vector<std::shared_ptr<FxRing>> rings_;
  std::vector<FloatText> texts_;
  std::set<std::string> tapped_;
  double bossDamageTaken_ = 0, nextTick_ = 0, nextRespawn_ = 0, nextRegen_ = 0, nextImmuneHint_ = 0;
  // camera
  double camX_ = 0, camY_ = 0, leadX_ = 0, leadY_ = 0;
  double trauma_ = 0, shakeT_ = 0, shakeReal_ = 0;          // trauma-based shake, decays in real time
  double hitStopUntil_ = 0, hitStopEnded_ = 0;              // real-time ms (GetTime)
  double flashUntil_ = 0, flashDur_ = 0;
  Color flashColor_ = WHITE;
  Vector2 shakeOffset_{0, 0};

  // EXP Rush
  struct RushRun {
    bool active = false;
    std::string tier;
    double endsAt = 0, nextSpawn = 0, damage = 0, base = 0, shadeHp = 1;
    int kills = 0;
    MonsterDef shade;
  } rush_;
  double totemX_ = 0, totemY_ = 0;
  struct {
    bool active = false, guardianUp = false;
    int tier = 1, kills = 0;
    double startedAt = 0, endsAt = 0, nextSpawn = 0;
    std::weak_ptr<Enemy> guardian;
  } rift_;
  struct {
    bool active = false, strikers = false;
    std::vector<std::weak_ptr<Enemy>> dummies;
    std::map<Enemy*, double> lastHp;
    std::deque<std::pair<double, double>> dealt, taken;  // (time, amount)
    double total = 0, firstHit = 0, nextStrike = 0, lastHeroHp = 0, takenTotal = 0, strikeStart = 0;
    int strikes = 0;
  } arena_;

  // ---- time-to-kill test (phase 7, `--ttk-test <job>`): reference hero vs every role at levels 1, 25, 50, 100
 public:
  void startTtkTest(const std::string& job);
  /** Phase 10 balance test (`--balance-test [level]`): every job's damage and survival vs its Class target. */
  void startBalanceTest(int level, const std::string& only = "");
  bool ttkActive() const { return ttk_.active; }
  bool ttkDone() const { return ttk_.done; }
 private:
  struct TtkCase {
    int level; std::string type, label; bool elite = false, boss = false; double target = 3;
    std::string kind = "ttk", job;  // balance: kind "dps" or "surv", run for `target` seconds
  };
  struct {
    bool active = false, done = false, balance = false;
    std::string job;
    double taken = 0, lastHp = 0, nextHit = 0, hitAtk = 0;
    int hits = 0;
    std::map<std::string, double> dps, surv;  // per job
    std::weak_ptr<Enemy> target2;
    std::vector<TtkCase> cases;
    size_t idx = 0;
    int level = 0;
    std::weak_ptr<Enemy> target;
    double spawnedAt = 0, nextAt = 0;
    std::vector<std::string> rows;
  } ttk_;
  void ttkStep();
  void ttkKilled(Enemy* e);
  void ttkFinish(double secs, bool timeout);
  void balanceFinish();
  PlayerInput ttkInput();
  RectF totemBody() const { return {totemX_ - 18, totemY_ - 14, 36, 14}; }

  // minimap
  Texture2D miniTex_{};
  std::vector<Color> tileColors_, miniPixels_;
  bool miniDirty_ = true;
  double nextMini_ = 0;
};

}  // namespace hc
