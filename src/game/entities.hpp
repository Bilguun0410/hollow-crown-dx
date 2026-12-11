#pragma once
// World objects: the hero, monsters, bosses, projectiles, pickups, chests and
// the client-side view of server-run world bosses. Port of src/game/entities.
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

#include "game/assets.hpp"
#include "game/data.hpp"
#include "game/fx.hpp"
#include "game/map.hpp"
#include "game/state.hpp"
#include "game/util.hpp"

namespace hc {

class WorldScene;

/** Anything with an arcade-style physics body: position, velocity, AABB. */
struct Actor {
  double x = 0, y = 0, vx = 0, vy = 0;
  double bodyDX = 0, bodyDY = 0, bodyW = 0, bodyH = 0;  // body rect relative to (x, y)
  bool bodyEnabled = true, collideTiles = true, collideWorld = true, immovable = false;
  bool blocked = false;  // touched a wall or the world edge during the last step
  double dragX = 0, dragY = 0;
  double alpha = 1;
  bool active = true;  // false once destroyed
  Tweens tweens;

  virtual ~Actor() = default;
  RectF body() const { return {x + bodyDX, y + bodyDY, bodyW, bodyH}; }
  void setVelocity(double nx, double ny) { vx = nx, vy = ny; }
};

/** Shared behaviour for anything the hero can hit: HP, flashes, knockback, shadow. */
struct Enemy : Actor, std::enable_shared_from_this<Enemy> {
  MonsterDef def;
  double hp = 0, maxHp = 0;
  bool dead = false, flying = false, isBoss = false;
  double staggerUntil = 0, hover = 0;
  // sprite animation (a looping strip)
  std::string texName;
  SpriteDef sd{16, 16, 1};
  int frame = 0;
  double animClock = 0, fps = 3;
  bool animPaused = false, animLoop = false;
  double flashUntil = 0;
  std::optional<uint32_t> tint;
  double shadowSX = 1, shadowSY = 1, shakeX = 0;

  Enemy(WorldScene& scene, double x, double y, const MonsterDef& def);
  virtual double displayW() const { return sd.w * ART_SCALE; }
  virtual double displayH() const { return sd.h * ART_SCALE; }
  /** Sprite bounds (Phaser getBounds). */
  RectF bounds() const { return {x - displayW() / 2, y - displayH(), displayW(), displayH()}; }
  virtual double vulnerability(double now) const { return 1; }
  /** Returns true if this hit killed it. */
  virtual bool takeHit(WorldScene& w, double amount, double fromX, double fromY, double knock);
  void flash(double now) { flashUntil = now + 80; }
  virtual uint32_t currentTint() const { return tint.value_or(0xffffff); }
  void syncAttachments(double now);
  void animate(double dtMs);
  void playLoop() { animPaused = false; }
  virtual void think(WorldScene& w, double now) = 0;
  virtual void draw(double now) const;
  void drawShadow() const;
};

/** Regular overworld monsters with three simple AIs: hopper, flutter, chaser. */
struct Monster : Enemy {
  std::string type, zone;
  double nextThink = 0, hopUntil = 0, nextShot = 0, phase = 0;
  double wanderX = 0, wanderY = 0;

  Monster(WorldScene& scene, double x, double y, const std::string& type, const std::string& zone);
  void think(WorldScene& w, double now) override;
  void pickWander(double moveChance);
};

/**
 * EXP Rush "Shadow": a dark copy of the hero, with the hero's stats scaled by
 * the rush tier. Chases, winds up and lunges; on Hard it also throws shadow orbs.
 */
struct Shade : Monster {
  const Character* ch;
  std::string facing = "down";
  double animClock = 0, windupUntil = 0, lungeUntil = 0, nextLunge = 0, contact = 0;
  bool ranged = false;

  Shade(WorldScene& w, double x, double y, const Character& ch, const MonsterDef& stats, bool ranged);
  double displayW() const override { return ch->sprite.frameWidth * ch->sprite.scale; }
  double displayH() const override { return ch->sprite.frameHeight * ch->sprite.scale; }
  void think(WorldScene& w, double now) override;
  void draw(double now) const override;
};

/**
 * Boss state machine. Each boss cycles "move" -> attack pattern -> recover,
 * gets angrier below an HP threshold, and only acts once the hero steps into
 * its arena (the scene calls engage()).
 */
struct Boss : Enemy {
  std::string id;
  int tier = 0;
  RectF arena;
  BossSite cfg;
  bool engaged = false, busy = false, enraged = false, charging = false;
  double nextAction = 0, stunnedUntil = 0, contactMul = 1, chargeEnd = 0;
  std::set<int> summoned;  // 66, 33 (% HP thresholds)
  std::string ai;          // "golem" walks and slams, "wraith" floats and casts
  int64_t shotTint = -1;
  std::vector<std::weak_ptr<FxRing>> rings;  // telegraphs that must not outlive the boss

  Boss(WorldScene& scene, const BossSite& cfg, RectF arena, int tier);
  double vulnerability(double now) const override { return now < stunnedUntil ? 1.6 : 1; }
  void engage(WorldScene& w);
  bool takeHit(WorldScene& w, double amount, double fromX, double fromY, double knock) override;
  uint32_t currentTint() const override;
  void enrage(WorldScene& w);
  void think(WorldScene& w, double now) override;
  void clampToArena();
  /** Runs fn after ms unless the boss died or was removed meanwhile. */
  void later(WorldScene& w, double ms, std::function<void()> fn);

  void golem(WorldScene& w, double now);
  void stomp(WorldScene& w);
  void hurl(WorldScene& w);
  void charge(WorldScene& w);
  void wraith(WorldScene& w, double now);
  void spiral(WorldScene& w);
  void volley(WorldScene& w);
  void blink(WorldScene& w);
  void summon(WorldScene& w);
};

/** A projectile moved by hand each frame (no physics body). */
struct Projectile {
  std::string tex;
  double x, y, vx, vy, atk = 0, power = 1, rotation = 0, scale = 1;
  bool spin = false, trail = false;
  std::optional<uint32_t> tint;
  uint32_t color = 0xffffff;
  double expiresAt;
  void advance(double dt) {
    x += vx * dt;
    y += vy * dt;
    if (spin) rotation += 12 * dt;
  }
  void draw() const;
};

/** Gems, hearts, potions, shards and gear lying on the ground. */
struct Pickup : Actor {
  std::string kind, texPath, itemId;  // kind: gem | heart | potion | ether | shard | item
  int value = 1;
  double scale = 1, spawnedAt = 0, expiresAt = 0;
  const Texture2D* t = nullptr;
  void draw() const;
};

/** A treasure chest with a static body. */
struct Chest {
  ChestDef cfg;
  double x, y;
  bool opened;
  RectF body() const { return {x - 20, y - 6, 40, 26}; }
  void draw() const;
};

/** Client-side view of a server-run hidden boss: it only draws and smooths server state. */
struct WorldBossView {
  std::string id;
  const WorldBossDef* def;
  double x, y, tx, ty, hp, maxHp;
  bool shield = true, dead = false, flying = false;
  double alpha = 1, animClock = 0;
  Tweens tweens;
  double displayH() const { return 48 * ART_SCALE; }
  RectF bounds() const { return {x - 72, y - 144, 144, 144}; }
  double vulnerability(double) const { return 1; }
  void tick(double now, double dtMs);
  void draw(double now) const;
};

// ------------------------------------------------------------------ hero

struct Dir { double x, y, angle; };
const Dir& dirOf(const std::string& facing);

/** Visual centre of the hero, relative to the feet (sprite origin). */
constexpr double BODY_CENTER_Y = 38;

struct PlayerInput {
  bool up, down, left, right;
  bool attackPressed, attackHeld;  // tap J: slash; hold J: charge, release: charged strike
  bool special, dash, sprint, recall, ultimate;
};

struct Player : Actor {
  const Character* ch;
  std::string facing = "down";
  std::string mode = "idle";  // idle | move | attack | dash | knock | dead
  double modeUntil = 0;
  double readySlash = 0, readySpecial = 0, readyDash = 0;
  double invulnUntil = 0;
  double dashX = 0, dashY = 1;
  double stamina = 100;
  bool exhausted = false, sprinting = false, secondWindUsed = false;
  double lastSprintAt = 0, nextStaminaPush = 0, nextDust = 0;
  int slashCount = 0;
  // hold-attack charge
  bool attackWasHeld = false, charging = false, chargeFull = false;
  double holdSince = 0, chargeLevel = 0;
  // free sprinting from a Stamina Draught
  double freeSprintUntil = 0, nextRecallFx = 0;
  double readyRecall = 0, readyUlt = 0;
  double ultFxUntil = 0;  // while the ultimate plays out its hits don't refill the gauge
  // taps pressed mid-swing are buffered briefly so they still go off
  double slashQueuedUntil = 0, ultQueuedUntil = 0, recallQueuedUntil = 0;
  // drawing
  bool visible = true, poseVisible = false, poseFlip = false, poseIsDie = false;
  int frame = 0;
  bool animPlaying = false;
  double animClock = 0, timeScale = 1;
  std::string animDir = "down";
  std::optional<uint32_t> tint;

  Player(WorldScene& w, double x, double y, const Character& ch);
  double scale() const { return ch->sprite.scale; }
  double cx() const { return x; }
  double cy() const { return y - BODY_CENTER_Y; }
  void update(WorldScene& w, double now, const PlayerInput& in);
  void updateStamina(WorldScene& w, double now, bool wantsSprint, const Stats& st);
  void slash(WorldScene& w, double now);
  void special(WorldScene& w, double now);
  void bolt(WorldScene& w);
  void whirlwind(WorldScene& w, double now);
  void dash(WorldScene& w, double now, double vx, double vy);
  void chargedStrike(WorldScene& w, double now);
  void ultimate(WorldScene& w, double now);
  void beginRecall(WorldScene& w, double now);
  void cancelRecall(WorldScene& w, double now);
  void cancelCharge();
  void afterimage(WorldScene& w);
  void endPose() { poseVisible = false, visible = true; }
  bool isInvulnerable(double now) const { return mode == "dead" || now < invulnUntil; }
  /** Returns the damage actually taken (0 if avoided). */
  double hurt(WorldScene& w, double amount, double fromX, double fromY);
  void die(WorldScene& w);
  void playWalk(const std::string& dir);
  void stopAnim();
  void animate(double dtMs);
  void draw(bool drawBody = true, bool drawPose = true) const;
};

}  // namespace hc
