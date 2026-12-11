#pragma once
// The overworld scene (port of scenes/world-scene.js): terrain, hero,
// monsters, bosses, loot, interaction, co-op world bosses and effects.
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "game/entities.hpp"
#include "game/fx.hpp"
#include "game/map.hpp"
#include "game/state.hpp"

namespace hc {

class NetClient;

constexpr int VIEW_W = 960;
constexpr int VIEW_H = 640;
constexpr double FX_DEPTH = 100000;

enum class DamageSource { Melee, Bolt, Thorns, Blossom };

/** Anything the hero's attacks can hit: a local enemy or a server-run world boss. */
struct Target {
  Enemy* enemy = nullptr;
  WorldBossView* wb = nullptr;
  RectF bounds() const { return enemy ? enemy->bounds() : wb->bounds(); }
  double x() const { return enemy ? enemy->x : wb->x; }
  double y() const { return enemy ? enemy->y : wb->y; }
};

struct ShotOpts {
  std::string texture;
  double speed, atk;
  std::optional<uint32_t> tint;
  bool spin = false;
  double scale = 1;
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
  void shake(double ms, double intensity);
  void flash(double ms, Color c);
  void fireEnemyShot(double x, double y, double angle, const ShotOpts& o);
  void firePlayerBolt(double x, double y, double dirX, double dirY, double power = 1.4);
  void meleeHit(const RectF& r, double power, double knock);
  void areaHit(double cx, double cy, double radius, double power, double knock);
  std::shared_ptr<Monster> spawnMonster(const std::string& type, double x, double y, const std::string& zone);
  void onPlayerDamaged(double dmg);
  void spawnBolt(double x, double y, double angle, double power);

  // ---- EXP Rush
  bool rushActive() const { return rush_.active; }
  /** The hero dropped to 0 HP inside the rush: end it as a loss (no death penalty). */
  void rushFallen();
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
  void damageEnemy(Target m, double base, DamageSource source, double fromX, double fromY, double knock = 0);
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
  void initMinimap();
  void updateMinimap();
  void dropLoot(const Drops& drops, double x, double y, bool bossGems = false);
  std::shared_ptr<Pickup> spawnPickup(const std::string& kind, double x, double y, int value = 1, const std::string& itemId = "");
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
  double camX_ = 0, camY_ = 0, shakeUntil_ = 0, shakeDur_ = 0, shakeIntensity_ = 0;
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
  RectF totemBody() const { return {totemX_ - 18, totemY_ - 14, 36, 14}; }

  // minimap
  Texture2D miniTex_{};
  std::vector<Color> tileColors_, miniPixels_;
  bool miniDirty_ = true;
  double nextMini_ = 0;
};

}  // namespace hc
