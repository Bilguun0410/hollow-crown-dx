#include "game/entities.hpp"

#include <cmath>

#include "game/sfx.hpp"
#include "game/state.hpp"
#include "game/world.hpp"

namespace hc {

namespace {
double loopFps(const std::string& tex) {
  if (tex == "bat") return 10;
  if (tex == "skeleton") return 5;
  if (tex == "wraith") return 3;
  if (tex == "golem") return 2;
  return 3;
}

void drawShadowAt(double x, double y, double sx, double sy) {
  const Texture2D& t = assets::sprite("shadow");
  drawFrame(t, 0, t.width, t.height, (float)x, (float)y, 0.5f, 0.5f, (float)sx, (float)sy, 0, WHITE);
}
}  // namespace

// ------------------------------------------------------------------ Enemy

Enemy::Enemy(WorldScene& w, double x_, double y_, const MonsterDef& d) : def(d) {
  x = x_, y = y_;
  hp = maxHp = d.hp;
  flying = d.flying;
  texName = d.texture;
  sd = spriteDef(texName);
  animLoop = sd.frames >= 2;
  fps = loopFps(texName);
  if (animLoop) {
    frame = between(0, 1);
    animClock = frame * 1000.0 / fps;
  }
  (void)w;
}

bool Enemy::takeHit(WorldScene& w, double amount, double fromX, double fromY, double knock) {
  if (dead) return false;
  hp -= amount;
  flash(w.now);
  if (knock > 0) {
    double a = angleTo(fromX, fromY, x, y);
    setVelocity(std::cos(a) * knock, std::sin(a) * knock);
    staggerUntil = w.now + 180;
  }
  if (hp <= 0) {
    dead = true;
    return true;
  }
  return false;
}

void Enemy::syncAttachments(double now) {
  if (flying) hover = 14 + std::sin(now / 180 + x) * 4;
}

void Enemy::animate(double dtMs) {
  if (!animLoop || animPaused) return;
  animClock += dtMs;
  frame = (int)std::floor(animClock * fps / 1000) % sd.frames;
}

void Enemy::draw(double now) const {
  const Texture2D& t = assets::sprite(texName);
  int fw = sd.w * ART_SCALE, fh = sd.h * ART_SCALE;
  if (now < flashUntil) {
    BeginShaderMode(assets::fillShader());
    drawFrame(t, frame, fw, fh, (float)(x + shakeX), (float)y, 0.5f, 1, 1, 1, 0, withAlpha(WHITE, (float)alpha));
    EndShaderMode();
  } else {
    drawFrame(t, frame, fw, fh, (float)(x + shakeX), (float)y, 0.5f, 1, 1, 1, 0, rgb(currentTint(), (float)alpha));
  }
}

void Enemy::drawShadow() const { drawShadowAt(x, y + hover - 2, shadowSX, shadowSY); }

// ------------------------------------------------------------------ Monster

Monster::Monster(WorldScene& w, double x_, double y_, const std::string& type_, const std::string& zone_)
    : Enemy(w, x_, y_, MONSTERS.at(type_)), type(type_), zone(zone_) {
  nextShot = w.now + 1500;
  phase = rnd() * 10;
  // Body rects in sprite space (48x48 frame, origin bottom-centre).
  if (flying) bodyDX = -24 + 11, bodyDY = -48 + 16, bodyW = 26, bodyH = 20;
  else bodyDX = -24 + 9, bodyDY = -48 + 28, bodyW = 30, bodyH = 18;
  collideTiles = !flying;
}

void Monster::pickWander(double moveChance) {
  if (rnd() > moveChance) {
    wanderX = wanderY = 0;
    return;
  }
  double a = rnd() * 2 * kPI;
  wanderX = std::cos(a);
  wanderY = std::sin(a);
}

void Monster::think(WorldScene& w, double now) {
  syncAttachments(now);
  if (now < staggerUntil) return;
  Player& player = *w.player;
  double px = player.cx();
  double d = dist(x, y, px, player.y);
  bool alive = player.mode != "dead";
  bool aggro = alive && d < def.aggro;
  double angle = angleTo(x, y, px, player.y - 8);
  double speed = def.speed;

  if (def.ai == "hopper") {
    if (aggro && now >= nextThink) {
      setVelocity(std::cos(angle) * speed * 2.4, std::sin(angle) * speed * 2.4);
      hopUntil = now + 300;
      nextThink = now + 850 + rnd() * 400;
    } else if (!aggro && now >= nextThink) {
      pickWander(0.6);
      nextThink = now + 1200 + rnd() * 1500;
    }
    if (aggro && now > hopUntil) {
      // velocity.scale(0.82) per frame at 60fps
      double k = std::pow(0.82, w.dtMs / (1000.0 / 60));
      vx *= k, vy *= k;
    }
    if (!aggro) setVelocity(wanderX * speed, wanderY * speed);
    return;
  }

  // Any monster with a ranged attack uses it while it has the hero in range.
  if (aggro && def.hasRanged && d < def.ranged.range && now >= nextShot) {
    const Ranged& r = def.ranged;
    nextShot = now + r.cooldown + rnd() * 800;
    ShotOpts o{r.texture, r.speed, r.atk};
    if (r.tint >= 0) o.tint = (uint32_t)r.tint;
    o.spin = r.texture == "bone";
    w.fireEnemyShot(x, y - 24 - hover, angle, o);
  }

  if (def.ai == "flutter") {
    double t = now / 1000 + phase;
    if (aggro) {
      double wob = std::sin(t * 7) * 0.9;
      setVelocity((std::cos(angle) - std::sin(angle) * wob) * speed, (std::sin(angle) + std::cos(angle) * wob) * speed);
    } else {
      setVelocity(std::cos(t * 0.8) * speed * 0.45, std::sin(t * 1.3) * speed * 0.45);
    }
    return;
  }

  // chaser
  if (aggro) {
    if (d > 34) setVelocity(std::cos(angle) * speed, std::sin(angle) * speed);
    else setVelocity(0, 0);
    playLoop();
  } else {
    if (now >= nextThink) {
      pickWander(0.55);
      nextThink = now + 1400 + rnd() * 1400;
    }
    setVelocity(wanderX * speed * 0.6, wanderY * speed * 0.6);
    animPaused = !wanderX && !wanderY;
  }
}

// ------------------------------------------------------------------ Shade (EXP Rush)

Shade::Shade(WorldScene& w, double x_, double y_, const Character& c, const MonsterDef& stats, bool ranged_)
    : Monster(w, x_, y_, "shadow", "rush"), ch(&c), ranged(ranged_) {
  def = stats;
  hp = maxHp = stats.hp;
  flying = false;
  collideTiles = true;
  animLoop = false;
  const auto& sp = c.sprite;
  double s = sp.scale;
  bodyDX = -sp.frameWidth * s * 0.5 + sp.body.offsetX * s;
  bodyDY = -sp.frameHeight * s + sp.body.offsetY * s;
  bodyW = sp.body.width * s;
  bodyH = sp.body.height * s;
  nextLunge = w.now + 900 + rnd() * 900;
  nextShot = w.now + 2200 + rnd() * 1500;
}

void Shade::think(WorldScene& w, double now) {
  syncAttachments(now);
  if (now < staggerUntil) return;
  Player& p = *w.player;
  double d = dist(x, y, p.x, p.y);
  double angle = angleTo(x, y, p.x, p.y);
  double speed = def.speed;
  bool alive = p.mode != "dead";

  if (windupUntil > 0) {
    // Telegraphed lunge: stand still glowing, then dash at the hero.
    if (now < windupUntil) {
      setVelocity(0, 0);
    } else {
      windupUntil = 0;
      lungeUntil = now + 260;
      setVelocity(std::cos(angle) * speed * 2.8, std::sin(angle) * speed * 2.8);
    }
  } else if (now < lungeUntil) {
    // keep flying along the lunge
  } else if (alive) {
    if (d < 150 && now >= nextLunge) {
      windupUntil = now + 380;
      nextLunge = now + 1500 + rnd() * 900;
      setVelocity(0, 0);
    } else if (d > 30) {
      setVelocity(std::cos(angle) * speed, std::sin(angle) * speed);
    } else {
      setVelocity(0, 0);
    }
    if (ranged && d < 420 && now >= nextShot) {
      nextShot = now + 2600 + rnd() * 1200;
      ShotOpts o{"orb", 240, def.atk};
      o.tint = 0x8a4bff;
      o.scale = 1.3;
      w.fireEnemyShot(x, y - 40, angleTo(x, y - 40, p.x, p.y - 30), o);
    }
  } else {
    setVelocity(0, 0);
  }

  if (std::abs(vx) + std::abs(vy) > 5) {
    facing = std::abs(vx) > std::abs(vy) ? (vx < 0 ? "left" : "right") : (vy < 0 ? "up" : "down");
    animClock += w.dtMs * (now < lungeUntil ? 2 : 1);
  } else if (windupUntil == 0) {
    animClock = 0;
  }
}

void Shade::draw(double now) const {
  const auto& sp = ch->sprite;
  int fr = sp.rows.at(facing) + (animClock > 0 ? (int)std::floor(animClock * 10 / 1000) % sp.framesPerDir : 0);
  const Texture2D& sheet = assets::tex(sp.url);
  float s = (float)sp.scale;
  if (now < flashUntil) {
    BeginShaderMode(assets::fillShader());
    drawFrame(sheet, fr, sp.frameWidth, sp.frameHeight, (float)x, (float)y, 0.5f, 1, s, s, 0, withAlpha(WHITE, (float)alpha));
    EndShaderMode();
    return;
  }
  // A violet rim (the sheet drawn flat and slightly larger) behind a near-black body.
  bool winding = windupUntil > 0;
  BeginShaderMode(assets::fillShader());
  drawFrame(sheet, fr, sp.frameWidth, sp.frameHeight, (float)x, (float)y + 1, 0.5f, 1, s * 1.06f, s * 1.03f, 0,
            withAlpha(rgb(winding ? 0xff5a7a : 0x7a4cff), (float)alpha * (winding ? 0.9f : 0.55f)));
  EndShaderMode();
  drawFrame(sheet, fr, sp.frameWidth, sp.frameHeight, (float)x, (float)y, 0.5f, 1, s, s, 0, withAlpha(rgb(0x241b36), (float)alpha));
}

// ------------------------------------------------------------------ Boss

Boss::Boss(WorldScene& w, const BossSite& c, RectF arena_, int tier_)
    : Enemy(w, c.x * TILE_SIZE, c.y * TILE_SIZE, bossForTier(c.id, tier_)), id(c.id), tier(tier_), arena(arena_), cfg(c) {
  isBoss = true;
  immovable = true;
  ai = def.ai;
  shotTint = def.shotTint;
  shadowSX = ai == "golem" ? 4 : 3.2;
  shadowSY = 2.2;
  if (ai == "golem") {
    bodyDX = -48 + 18, bodyDY = -96 + 62, bodyW = 60, bodyH = 30;
  } else {
    flying = true;
    collideTiles = false;
    bodyDX = -48 + 21, bodyDY = -96 + 30, bodyW = 54, bodyH = 50;
  }
}

void Boss::engage(WorldScene& w) {
  if (engaged) return;
  engaged = true;
  nextAction = w.now + 1200;
  A::engageBoss(id, hp, maxHp, tier);
  sfx::roar();
  w.shake(500, 0.008);
}

bool Boss::takeHit(WorldScene& w, double amount, double fromX, double fromY, double) {
  bool killed = Enemy::takeHit(w, amount, fromX, fromY, 0);
  if (!killed && !enraged && hp < maxHp * (ai == "golem" ? 0.5 : 0.4)) enrage(w);
  return killed;
}

uint32_t Boss::currentTint() const {
  if (tint) return *tint;
  if (enraged) return ai == "golem" ? 0xffb58a : 0xd6a8ff;
  return 0xffffff;
}

void Boss::enrage(WorldScene& w) {
  enraged = true;
  sfx::roar();
  w.shake(400, 0.01);
  w.floatText(x, y - 110, "ENRAGED!", rgb(0xff9a4d), 34);
}

void Boss::later(WorldScene& w, double ms, std::function<void()> fn) {
  std::weak_ptr<Enemy> self = shared_from_this();
  w.timers.after(w.now, ms, [self, fn = std::move(fn)] {
    auto s = self.lock();
    if (s && !s->dead && s->active) fn();
  });
}

void Boss::think(WorldScene& w, double now) {
  syncAttachments(now);
  if (!engaged || dead) return;
  if (ai == "golem") {
    golem(w, now);  // walks, so the arena walls contain it
  } else {
    wraith(w, now);
    clampToArena();  // floats over walls, so keep it inside by hand
  }
}

void Boss::clampToArena() {
  x = clampd(x, arena.left() + 40, arena.right() - 40);
  y = clampd(y, arena.top() + 70, arena.bottom() - 10);
}

void Boss::golem(WorldScene& w, double now) {
  Player& p = *w.player;
  double speed = def.speed * (enraged ? 1.35 : 1);
  double d = dist(x, y, p.x, p.y);
  double angle = angleTo(x, y, p.x, p.y);
  if (now < stunnedUntil) return setVelocity(0, 0);
  if (charging) {
    if (blocked || now > chargeEnd) {
      charging = false;
      contactMul = 1;
      setVelocity(0, 0);
      if (blocked) {
        stunnedUntil = now + 1300;
        sfx::stomp();
        w.shake(300, 0.012);
        w.floatText(x, y - 110, "STUNNED", rgb(0xffe08a), 28);
        w.burst(Burst::Puff, x, y - 20, 18, 0xb6b9c3);
      }
      nextAction = now + 900;
    }
    return;
  }
  if (busy) return;
  if (now < nextAction) {
    setVelocity(std::cos(angle) * speed, std::sin(angle) * speed);
    return;
  }
  setVelocity(0, 0);
  double roll = rnd();
  if (d < 170 && roll < 0.55) stomp(w);
  else if (roll < 0.6) hurl(w);
  else charge(w);
}

void Boss::stomp(WorldScene& w) {
  busy = true;
  double windup = enraged ? 480 : 720;
  double radius = 140;
  auto ring = w.telegraph(x, y - 10, radius, windup);
  rings.push_back(ring);
  frame = 1;
  animPaused = true;
  later(w, windup, [this, &w, ring, radius] {
    ring->alive = false;
    sfx::stomp();
    w.shake(260, 0.014);
    w.burst(Burst::Puff, x, y - 10, 26, 0x9d9585);
    w.shockwave(x, y - 10, radius);
    Player& p = *w.player;
    if (dist(x, y - 10, p.x, p.y) < radius + 8) p.hurt(w, def.atk * 1.25, x, y);
    animPaused = false;
    busy = false;
    nextAction = w.now + 900;
  });
}

void Boss::hurl(WorldScene& w) {
  busy = true;
  frame = 1;
  animPaused = true;
  later(w, 420, [this, &w] {
    Player& p = *w.player;
    int n = enraged ? 5 : 3;
    double base = angleTo(x, y - 50, p.x, p.y - 30);
    for (int i = 0; i < n; i++) {
      double a = base + (i - (n - 1) / 2.0) * 0.24;
      ShotOpts o{def.shotTexture, enraged ? 330.0 : 270.0, def.atk * 0.8};
      if (shotTint >= 0) o.tint = (uint32_t)shotTint;
      o.spin = true;
      o.scale = 1.4;
      w.fireEnemyShot(x, y - 60, a, o);
    }
    animPaused = false;
    busy = false;
    nextAction = w.now + 1100;
  });
}

void Boss::charge(WorldScene& w) {
  busy = true;
  tint = 0xff6a6a;
  auto& tw = tweens.add(&shakeX, 3, 50, w.now);
  tw.yoyo = true;
  tw.repeat = 5;
  later(w, 560, [this, &w] {
    tint.reset();
    Player& p = *w.player;
    double a = angleTo(x, y, p.x, p.y);
    double speed = enraged ? 480 : 400;
    setVelocity(std::cos(a) * speed, std::sin(a) * speed);
    charging = true;
    contactMul = 1.3;
    chargeEnd = w.now + 900;
    busy = false;
  });
}

void Boss::wraith(WorldScene& w, double now) {
  for (int f : {66, 33}) {
    if (hp < maxHp * f / 100.0 && !summoned.count(f) && !busy) {
      summoned.insert(f);
      summon(w);
      return;
    }
  }
  Player& p = *w.player;
  double d = dist(x, y, p.x, p.y);
  double angle = angleTo(x, y, p.x, p.y);
  double t = now / 1000;
  if (!busy) {
    double toward = d > 260 ? 1 : d < 170 ? -1 : 0;
    double s = def.speed * (enraged ? 1.3 : 1);
    setVelocity(std::cos(angle) * s * toward + std::cos(t * 1.7) * 40, std::sin(angle) * s * toward + std::sin(t * 2.3) * 30);
  } else {
    double k = std::pow(0.9, w.dtMs / (1000.0 / 60));
    vx *= k, vy *= k;
  }
  if (busy || now < nextAction) return;
  double roll = rnd();
  if (roll < 0.4) spiral(w);
  else if (roll < 0.75) volley(w);
  else blink(w);
}

void Boss::spiral(WorldScene& w) {
  busy = true;
  int arms = enraged ? 4 : 3;
  int shots = enraged ? 22 : 16;
  auto rot = std::make_shared<double>(rnd() * kPI);
  for (int i = 0; i < shots; i++) {
    later(w, i * 110, [this, &w, rot, arms] {
      *rot += 0.33;
      for (int k = 0; k < arms; k++) {
        ShotOpts o{"orb", 170, def.atk * 0.65};
        if (shotTint >= 0) o.tint = (uint32_t)shotTint;
        w.fireEnemyShot(x, y - 50, *rot + (k * kPI * 2) / arms, o);
      }
    });
  }
  later(w, shots * 110 + 200, [this, &w] {
    busy = false;
    nextAction = w.now + 900;
  });
}

void Boss::volley(WorldScene& w) {
  busy = true;
  int n = enraged ? 5 : 3;
  for (int i = 0; i < n; i++) {
    later(w, 200 + i * 160, [this, &w] {
      Player& p = *w.player;
      double a = angleTo(x, y - 50, p.x, p.y - 30);
      ShotOpts o{"orb", 320, def.atk * 0.75};
      o.tint = 0x6ff5ff;
      o.scale = 1.3;
      w.fireEnemyShot(x, y - 50, a, o);
    });
  }
  later(w, 200 + n * 160 + 300, [this, &w] {
    busy = false;
    nextAction = w.now + 800;
  });
}

void Boss::blink(WorldScene& w) {
  busy = true;
  std::weak_ptr<Enemy> self = shared_from_this();
  tweens.add(&alpha, 0, 260, w.now).done = [this, &w, self] {
    if (self.expired() || dead) return;
    Player& p = *w.player;
    double nx = 0, ny = 0;
    for (int i = 0; i < 20; i++) {
      nx = between((int)(arena.left() + 80), (int)(arena.right() - 80));
      ny = between((int)(arena.top() + 120), (int)(arena.bottom() - 40));
      if (dist(nx, ny, p.x, p.y) > 240) break;
    }
    x = nx, y = ny;
    w.burst(Burst::Spark, nx, ny - 50, 14, 0xb070ff);
    tweens.add(&alpha, 1, 260, w.now);
    later(w, 300, [this, &w] {
      busy = false;
      nextAction = w.now + 400;
    });
  };
}

void Boss::summon(WorldScene& w) {
  busy = true;
  sfx::roar();
  w.floatText(x, y - 110, "RISE, MY SERVANTS", rgb(0xd6a8ff), 26);
  // Each caster calls minions that suit its lair.
  std::string a = id == "rime" ? "wisp" : "bat";
  std::string b = id == "rime" ? "wolf" : "skeleton";
  struct Spot { double dx, dy; std::string type; };
  for (const Spot& s : {Spot{-120, 40, a}, Spot{120, 40, a}, Spot{0, 120, b}}) {
    double sx = clampd(x + s.dx, arena.left() + 60, arena.right() - 60);
    double sy = clampd(y + s.dy, arena.top() + 80, arena.bottom() - 30);
    w.burst(Burst::Spark, sx, sy - 20, 12, 0xb070ff);
    std::string type = s.type;
    later(w, 350, [&w, sx, sy, type] { w.spawnMonster(type, sx, sy, "boss"); });
  }
  later(w, 900, [this, &w] {
    busy = false;
    nextAction = w.now + 600;
  });
}

// ------------------------------------------------------------------ props

void Projectile::draw() const {
  const Texture2D& t = assets::sprite(tex);
  drawFrame(t, 0, t.width, t.height, (float)x, (float)y, 0.5f, 0.5f, (float)scale, (float)scale, (float)rotation,
            tint ? rgb(*tint) : WHITE);
}

void Pickup::draw() const {
  if (!t) return;
  drawFrame(*t, 0, t->width, t->height, (float)x, (float)y, 0.5f, 0.5f, (float)scale, (float)scale, 0, withAlpha(WHITE, (float)alpha));
}

void Chest::draw() const {
  const Texture2D& t = assets::sprite("chest");
  drawFrame(t, opened ? 1 : 0, 48, 48, (float)x, (float)y, 0.5f, 0.5f, 1, 1, 0, WHITE);
}

void WorldBossView::tick(double now, double dtMs) {
  double k = 1 - std::pow(0.8, dtMs / (1000.0 / 60));
  x += (tx - x) * k;
  y += (ty - y) * k;
  animClock += dtMs;
  tweens.update(now);
}

void WorldBossView::draw(double now) const {
  const Texture2D& t = assets::sprite(def->texture);
  int frame = (int)std::floor(animClock * 3 / 1000) % 2;
  drawFrame(t, frame, 144, 144, (float)x, (float)y, 0.5f, 1, 1, 1, 0, withAlpha(WHITE, (float)alpha));
}

// ------------------------------------------------------------------ Player

const Dir& dirOf(const std::string& facing) {
  static const Dir down{0, 1, kPI / 2}, up{0, -1, -kPI / 2}, left{-1, 0, kPI}, right{1, 0, 0};
  if (facing == "up") return up;
  if (facing == "left") return left;
  if (facing == "right") return right;
  return down;
}

Player::Player(WorldScene& w, double x_, double y_, const Character& c) : ch(&c) {
  (void)w;
  x = x_, y = y_;
  const auto& sp = c.sprite;
  double s = sp.scale;
  bodyDX = -sp.frameWidth * s * 0.5 + sp.body.offsetX * s;
  bodyDY = -sp.frameHeight * s + sp.body.offsetY * s;
  bodyW = sp.body.width * s;
  bodyH = sp.body.height * s;
  frame = sp.rows.at("down");
  stamina = A::getStats()["stamina"];
}

void Player::playWalk(const std::string& dir) {
  if (animPlaying && animDir == dir) return;
  animPlaying = true;
  animDir = dir;
  animClock = 0;
  frame = ch->sprite.rows.at(dir);
}

void Player::stopAnim() { animPlaying = false; }

void Player::animate(double dtMs) {
  if (!animPlaying) return;
  animClock += dtMs * timeScale;
  int i = (int)std::floor(animClock * 10 / 1000) % ch->sprite.framesPerDir;
  frame = ch->sprite.rows.at(animDir) + i;
}

void Player::update(WorldScene& w, double now, const PlayerInput& in) {
  if (mode == "dead") return;

  if ((mode == "attack" || mode == "dash" || mode == "knock") && now >= modeUntil) {
    endPose();
    mode = "idle";
  }

  int ix = (in.right ? 1 : 0) - (in.left ? 1 : 0);
  int iy = (in.down ? 1 : 0) - (in.up ? 1 : 0);
  bool moving = ix != 0 || iy != 0;

  // Recall: channel in place, then return to the shrine. Moving cancels it.
  if (mode == "channel") {
    if (moving) {
      cancelRecall(w, now);
    } else {
      setVelocity(0, 0);
      stopAnim();
      frame = ch->sprite.rows.at("down");
      if (now >= nextRecallFx) {
        nextRecallFx = now + 110;
        w.burst(Burst::Spark, x + rnd() * 44 - 22, y - rnd() * 80, 2, 0x9fe8ff);
      }
      if (now >= modeUntil) {
        mode = "idle";
        w.finishRecall();
      }
      attackWasHeld = in.attackHeld;
      return;
    }
  }

  if (mode == "dash") {
    setVelocity(dashX * ch->dash.speed, dashY * ch->dash.speed);
    if (std::fmod(now, 40) < 17) afterimage(w);
  } else if (mode != "knock") {
    Stats st = A::getStats();
    updateStamina(w, now, in.sprint && moving && mode != "attack" && !charging, st);
    double sprintMult = sprinting ? ch->sprint.mult + st["sprintMult"] : 1;
    double speed = st["speed"] * (mode == "attack" ? 0.3 : charging ? 0.45 : sprintMult);
    double len = std::hypot(ix, iy);
    if (len == 0) len = 1;
    setVelocity(ix / len * speed, iy / len * speed);
    if (moving && mode != "attack") {
      // Zelda-style: on diagonals keep the current facing if it's one of the two.
      std::vector<std::string> options;
      if (ix) options.push_back(ix < 0 ? "left" : "right");
      if (iy) options.push_back(iy < 0 ? "up" : "down");
      if (std::find(options.begin(), options.end(), facing) == options.end()) facing = options[0];
    }
    if (mode != "attack") mode = moving ? "move" : "idle";
  }

  if (mode == "move" || mode == "dash") {
    playWalk(facing);
    timeScale = sprinting ? 1.6 : charging ? 0.6 : 1;
  } else if (mode == "idle") {
    stopAnim();
    frame = ch->sprite.rows.at(facing);
  }

  // Hold attack: holding J charges; releasing a full charge looses the charged strike.
  bool canAct = mode == "idle" || mode == "move";
  if (in.attackHeld && !attackWasHeld) holdSince = now;
  if (in.attackHeld && canAct && now - holdSince >= 220) {
    charging = true;
    chargeLevel = clampd((now - holdSince - 220) / ch->charged.chargeMs, 0, 1);
    if (chargeLevel >= 1 && !chargeFull) {
      chargeFull = true;
      sfx::equip();
      w.burst(Burst::Spark, cx(), cy(), 14, 0xffe08a);
    }
  }
  if (!in.attackHeld && attackWasHeld && charging) {
    bool full = chargeFull;
    cancelCharge();
    if (full && canAct) chargedStrike(w, now);
  }
  attackWasHeld = in.attackHeld;
  S().chargeLevel = charging ? chargeLevel : -1;

  if (in.attackPressed) slashQueuedUntil = now + 250;
  if (in.ultimate) ultQueuedUntil = now + 400;
  if (in.recall) recallQueuedUntil = now + 400;
  canAct = mode == "idle" || mode == "move";
  if (canAct) {
    if (now < slashQueuedUntil && now >= readySlash) {
      slashQueuedUntil = 0;
      slash(w, now);
    } else if (now < ultQueuedUntil) {
      ultQueuedUntil = 0;
      ultimate(w, now);
    }
    else if (in.special && !charging && now >= readySpecial) special(w, now);
    else if (in.dash && now >= readyDash) {
      cancelCharge();
      const Dir& d = dirOf(facing);
      if (moving) dash(w, now, ix, iy);
      else dash(w, now, d.x, d.y);
    } else if (now < recallQueuedUntil && !charging) {
      recallQueuedUntil = 0;
      beginRecall(w, now);
    }
  }
}

void Player::cancelCharge() {
  charging = chargeFull = false;
  chargeLevel = 0;
  S().chargeLevel = -1;
}

namespace {
/** A full spin of blade arcs: Whirlwind, Earthsplitter and Blood Frenzy share it. */
void spinStrike(Player& p, WorldScene& w, double radius, double power, double knock, double durMs) {
  for (int i = 0; i < 4; i++) {
    auto fx = w.addImage(assets::sprite("slash"), p.cx(), p.cy());
    fx->scale = radius / 60;
    fx->depth = p.y + 1;
    fx->alpha = 0.9;
    fx->rotation = i * kPI / 2;
    fx->tweens.add(&fx->rotation, i * kPI / 2 + kPI * 2, durMs, w.now);
    fx->tweens.add(&fx->alpha, 0, durMs, w.now).done = [fx] { fx->alive = false; };
  }
  w.shockwave(p.cx(), p.cy() + 20, radius);
  w.areaHit(p.cx(), p.cy(), radius, power, knock);
}
}  // namespace

void Player::chargedStrike(WorldScene& w, double now) {
  const ChargedSkill& c = ch->charged;
  const Dir& dir = dirOf(facing);
  mode = "attack";
  modeUntil = now + 340;
  readySlash = now + ch->slash.cooldown;
  setVelocity(0, 0);
  sfx::crit();
  sfx::slash();
  w.shake(160, 0.008);
  w.floatText(x, y - 104, c.name, rgb(0xffe08a), 24);
  Stats st = A::getStats();
  double sc = 1 + st["reach"];
  if (dir.x != 0 || c.radius > 0) {
    poseFlip = dir.x < 0;
    poseIsDie = false;
    poseVisible = true;
    visible = false;
  }
  if (c.radius > 0) {
    // Ground slam all around the hero.
    double r = c.radius * sc;
    w.shockwave(x, y - 6, r);
    w.timers.after(now, 90, [&w, this, r] { w.shockwave(x, y - 6, r * 0.6); });
    w.burst(Burst::Puff, x, y - 6, 24, 0x9d9585);
    sfx::stomp();
    w.areaHit(cx(), cy() + 10, r, c.power, c.knock);
    return;
  }
  // A long, wide arc in the facing direction.
  double reach = ch->slash.reach * c.reachMul * sc;
  double half = ch->slash.halfWidth * c.widthMul * sc;
  RectF rect = dir.x != 0 ? RectF{dir.x > 0 ? cx() : cx() - reach, cy() - half, reach, half * 2}
                          : RectF{cx() - half, dir.y > 0 ? cy() + 6 : cy() - reach - 6, half * 2, reach};
  for (int i = 0; i < 3; i++) {
    double k = 0.35 + i * 0.3;
    auto fx = w.addImage(assets::sprite("slash"), cx() + dir.x * reach * k, cy() + dir.y * reach * k);
    fx->rotation = dir.angle;
    fx->scale = reach / 70 * (0.7 + i * 0.15);
    fx->depth = y + 2;
    fx->tint = rgb(i == 1 ? 0xffe08a : 0xc8b8ff);
    fx->tweens.add(&fx->alpha, 0, 260, w.now, i * 30).done = [fx] { fx->alive = false; };
    fx->tweens.add(&fx->scale, fx->scale * 1.35, 260, w.now, i * 30);
  }
  w.meleeHit(rect, c.power, c.knock);
}

void Player::ultimate(WorldScene& w, double now) {
  const UltimateSkill& u = ch->ult;
  if (S().ultGauge < 100) {
    sfx::error();
    A::toast(u.name + " isn't ready", "info", u.icon, "Land hits and slay foes to fill the gauge.");
    return;
  }
  if (now < readyUlt) return sfx::error();
  S().ultGauge = 0;
  readyUlt = now + u.cooldown;
  ultFxUntil = now + 1500;
  A::setCooldown("ult", A::now() + u.cooldown, u.cooldown);
  cancelCharge();
  sfx::roar();
  w.shake(400, 0.01);
  w.floatText(x, y - 110, u.name, rgb(ch->special.type == "bolt" ? 0xc8b8ff : 0xff8a8a), 32);

  if (ch->special.type == "bolt") {
    // Umbral Storm: two offset rings of shadow bolts; untouchable while they fly.
    w.flash(220, Color{150, 110, 255, 255});
    invulnUntil = std::max(invulnUntil, now + 1200);
    for (int ring = 0; ring < 2; ring++) {
      w.timers.after(now, ring * 260, [this, &w, ring] {
        if (mode == "dead") return;
        sfx::bolt();
        for (int i = 0; i < 12; i++) w.spawnBolt(cx(), cy(), i * kPI * 2 / 12 + ring * kPI / 12, ch->ult.power);
        w.burst(Burst::Spark, cx(), cy(), 20, 0xb070ff);
      });
    }
  } else {
    // Blood Frenzy: three crushing spins and a gulp of stolen life.
    w.flash(220, Color{255, 90, 90, 255});
    A::heal(std::round(A::getStats()["maxHp"] * 0.2));
    w.burst(Burst::Spark, x, y - 40, 24, 0xff6b6b);
    mode = "attack";
    modeUntil = now + 3 * 300;
    setVelocity(0, 0);
    endPose();
    stopAnim();
    static const char* TURN[] = {"down", "right", "up", "left"};
    for (int step = 0; step < 18; step++)
      w.timers.after(now, step * 50, [this, step] {
        if (mode == "attack") frame = ch->sprite.rows.at(TURN[step % 4]);
      });
    for (int k = 0; k < 3; k++) {
      w.timers.after(now, k * 300, [this, &w] {
        if (mode == "dead") return;
        sfx::slash();
        spinStrike(*this, w, ch->special.radius * 1.3, ch->ult.power, 300, 280);
      });
    }
  }
}

void Player::beginRecall(WorldScene& w, double now) {
  std::string why = w.recallBlocked();
  if (!why.empty()) {
    sfx::error();
    A::toast(why);
    return;
  }
  if (now < readyRecall) {
    sfx::error();
    A::toast("Recall is still recharging");
    return;
  }
  mode = "channel";
  modeUntil = now + RECALL_CHANNEL_MS;
  setVelocity(0, 0);
  w.floatText(x, y - 100, "Recalling…", rgb(0x9fe8ff), 22);
  sfx::shrine();
}

void Player::cancelRecall(WorldScene& w, double now) {
  if (mode != "channel") return;
  mode = "idle";
  readyRecall = now + 3000;
  A::setCooldown("recall", A::now() + 3000, 3000);
  w.floatText(x, y - 100, "Recall interrupted", rgb(0x8d93a3), 20);
}

void Player::updateStamina(WorldScene& w, double now, bool wantsSprint, const Stats& st) {
  const auto& sp = ch->sprint;
  double dt = w.dtMs / 1000;
  bool free = now < freeSprintUntil;  // a Stamina Draught is working
  sprinting = wantsSprint && (free || (!exhausted && stamina > 0));
  if (sprinting) {
    if (!free) stamina = std::max(0.0, stamina - sp.drain * dt);
    lastSprintAt = now;
    if (stamina == 0) exhausted = true;
    if (now >= nextDust) {
      nextDust = now + 90;
      w.burst(Burst::Puff, x, y - 4, 2, free ? 0x9be36a : 0xd8c9a0);
    }
  } else if (now - lastSprintAt > sp.regenDelay) {
    stamina = std::min(st["stamina"], stamina + sp.regen * dt);
    if (exhausted && stamina >= st["stamina"] * 0.3) exhausted = false;
  }
  if (now >= nextStaminaPush) {
    nextStaminaPush = now + 100;
    A::setStamina(std::round(stamina));
  }
}

void Player::slash(WorldScene& w, double now) {
  const Dir& dir = dirOf(facing);
  const SlashSkill& skill = ch->slash;
  mode = "attack";
  modeUntil = now + std::max(200.0, skill.cooldown * 0.45);  // heavy weapons hold the pose longer
  readySlash = now + skill.cooldown;
  setVelocity(0, 0);
  sfx::slash();

  if (dir.x != 0) {
    // Side slashes use the character's hand-drawn attack pose.
    poseFlip = dir.x < 0;
    poseIsDie = false;
    poseVisible = true;
    visible = false;
  } else {
    auto fx = w.addImage(assets::sprite("slash"), cx() + dir.x * 30, cy() + dir.y * 36);
    fx->rotation = dir.angle;
    fx->scale = skill.reach / 66;
    fx->depth = y + dir.y * 10;
    fx->tweens.add(&fx->alpha, 0, 180, w.now).done = [fx] { fx->alive = false; };
    fx->tweens.add(&fx->scale, fx->scale * 1.3, 180, w.now);
  }

  Stats st = A::getStats();
  double sc = 1 + st["reach"];
  double reach = skill.reach * sc;
  double half = skill.halfWidth * sc;  // half-width of the swing across the facing axis
  RectF rect = dir.x != 0 ? RectF{dir.x > 0 ? cx() : cx() - reach, cy() - half, reach, half * 2}
                          : RectF{cx() - half, dir.y > 0 ? cy() + 6 : cy() - reach - 6, half * 2, reach};
  w.meleeHit(rect, skill.power, skill.knock);

  // Eclipse: every third slash also looses a free shadow bolt.
  slashCount++;
  if (st.has("eclipse") && slashCount % 3 == 0) w.firePlayerBolt(cx() + dir.x * 20, cy() + dir.y * 20, dir.x, dir.y);
}

void Player::special(WorldScene& w, double now) {
  const SpecialSkill& skill = ch->special;
  bool cyclone = skill.type == "whirlwind" && A::getStats().has("cyclone");
  if (!A::spendMp(skill.mpCost - (cyclone ? 4 : 0))) {
    readySpecial = now + 400;
    sfx::error();
    A::toast("Not enough MP");
    return;
  }
  readySpecial = now + skill.cooldown;
  A::setCooldown("special", A::now() + skill.cooldown, skill.cooldown);
  if (skill.type == "whirlwind") whirlwind(w, now);
  else bolt(w);
}

void Player::bolt(WorldScene& w) {
  A::recordBolt();
  sfx::bolt();
  const Dir& dir = dirOf(facing);
  w.firePlayerBolt(cx() + dir.x * 20, cy() + dir.y * 20, dir.x, dir.y, ch->special.power);
}

void Player::whirlwind(WorldScene& w, double now) {
  const double spinMs = 360;
  endPose();
  mode = "attack";
  modeUntil = now + spinMs;
  setVelocity(0, 0);
  stopAnim();
  sfx::slash();
  sfx::dash();

  // Face each way in turn so the sprite reads as spinning.
  static const char* TURN[] = {"down", "right", "up", "left"};
  for (int step = 0; step < 8; step++) {
    w.timers.after(now, spinMs / 8 * (step + 1), [this, step] {
      if (mode == "attack") frame = ch->sprite.rows.at(TURN[step % 4]);
    });
  }

  Stats st = A::getStats();
  double radius = ch->special.radius * (1 + st["reach"]) * (st.has("cyclone") ? 1.35 : 1);
  spinStrike(*this, w, radius, ch->special.power, 320, spinMs);
}

void Player::dash(WorldScene& w, double now, double dx, double dy) {
  double len = std::hypot(dx, dy);
  if (len == 0) len = 1;
  dashX = dx / len;
  dashY = dy / len;
  mode = "dash";
  modeUntil = now + ch->dash.duration;
  double cooldown = ch->dash.cooldown * (1 - A::getStats()["dashCdr"]);
  readyDash = now + cooldown;
  invulnUntil = std::max(invulnUntil, now + ch->dash.duration + 60);
  A::setCooldown("dash", A::now() + (int64_t)cooldown, (int)cooldown);
  sfx::dash();
}

void Player::afterimage(WorldScene& w) {
  const Texture2D& sheet = assets::tex(ch->sprite.url);
  auto g = w.addImage(sheet, x, y);
  g->frame = frame;
  g->frameW = ch->sprite.frameWidth;
  g->frameH = ch->sprite.frameHeight;
  g->ox = 0.5, g->oy = 1;
  g->scale = scale();
  g->depth = y - 1;
  g->alpha = 0.45;
  g->tint = rgb(0x8a6bff);
  g->tweens.add(&g->alpha, 0, 220, w.now).done = [g] { g->alive = false; };
}

double Player::hurt(WorldScene& w, double amount, double fromX, double fromY) {
  double now = w.now;
  if (isInvulnerable(now)) return 0;
  Stats st = A::getStats();
  if (rnd() < st["dodge"]) {
    invulnUntil = now + 250;
    afterimage(w);
    w.floatText(x, y - 70, "DODGE", rgb(0xb8a8ff), 22);
    return 0;
  }
  double dmg = std::max(1.0, std::round(amount * (0.9 + rnd() * 0.2) - st["def"] * 0.6));
  double heroHp = S().hero.hp;
  if (st.has("secondWind") && !secondWindUsed && dmg >= heroHp) {
    // Second Wind: this blow leaves 1 HP and a moment of grace instead.
    secondWindUsed = true;
    dmg = std::max(0.0, heroHp - 1);
    invulnUntil = now + 2000;
    w.burst(Burst::Spark, x, y - 40, 30, 0xffb020);
    w.floatText(x, y - 96, "SECOND WIND", rgb(0xffb020), 30);
    sfx::levelUp();
  }
  if (mode == "channel") cancelRecall(w, now);
  cancelCharge();
  double hp = A::damageHero(dmg);
  w.onPlayerDamaged(dmg);
  A::addUlt(1);
  sfx::hurt();
  w.shake(120, 0.006);
  w.floatText(x, y - 70, "-" + std::to_string((int)dmg), rgb(0xff6b6b));

  if (hp <= 0) {
    // Falling in the EXP Rush ends the run instead (no death penalty).
    if (w.rushActive()) w.rushFallen();
    else die(w);
    return dmg;
  }
  double a = angleTo(fromX, fromY, x, y);
  endPose();
  mode = "knock";
  modeUntil = now + 160;
  setVelocity(std::cos(a) * 300, std::sin(a) * 300);
  invulnUntil = std::max(invulnUntil, now + 1000);
  tint = 0xff7070;
  tweens.clear();
  alpha = 1;
  auto& t = tweens.add(&alpha, 0.35, 90, now);
  t.yoyo = true;
  t.repeat = 5;
  t.done = [this] {
    alpha = 1;
    tint.reset();
  };
  return dmg;
}

void Player::die(WorldScene& w) {
  mode = "dead";
  setVelocity(0, 0);
  bodyEnabled = false;
  stopAnim();
  visible = false;
  poseIsDie = true;
  poseFlip = false;
  poseVisible = true;
  tweens.clear();
  alpha = 1;
  tint.reset();
  w.shake(250, 0.01);
  A::heroDied();
}

void Player::draw(bool drawBody, bool drawPose) const {
  const auto& sp = ch->sprite;
  if (visible && drawBody) {
    const Texture2D& sheet = assets::tex(sp.url);
    drawFrame(sheet, frame, sp.frameWidth, sp.frameHeight, (float)x, (float)y, 0.5f, 1, (float)scale(), (float)scale(), 0,
              rgb(tint.value_or(0xffffff), (float)alpha));
  }
  if (poseVisible && drawPose) {
    const Pose& pose = poseIsDie ? ch->die : ch->attack;
    const Texture2D& t = assets::tex(pose.url);
    float ox = (float)(poseFlip ? 1 - pose.originX : pose.originX);
    drawFrame(t, 0, t.width, t.height, (float)x, (float)y, ox, (float)pose.originY, (float)scale(), (float)scale(), 0,
              rgb(tint.value_or(0xffffff), poseIsDie ? 1.f : (float)alpha), poseFlip);
  }
}

}  // namespace hc
