#include "game/entities.hpp"
#include "game/look.hpp"

#include <algorithm>
#include <cmath>

#include "game/enemies.hpp"
#include "game/progression.hpp"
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

namespace {
/** Role sheets (phase 7): 15 frames a row, rows right / left. */
struct RoleSheet { int w, h; };
RoleSheet roleSheet(const std::string& tex) {
  static const std::map<std::string, RoleSheet> S = {
      {"role:brute", {53, 85}},  {"role:skirmisher", {53, 50}}, {"role:caster", {53, 64}}, {"role:summoner", {53, 62}},
      {"role:healer", {53, 70}}, {"role:disruptor", {53, 54}},  {"role:minion", {53, 46}}};
  auto it = S.find(tex);
  return it == S.end() ? RoleSheet{53, 64} : it->second;
}
struct Clip { int start, frames; double fps; };
Clip roleClip(const std::string& c) {
  if (c == "move") return {2, 4, 8};
  if (c == "telegraph") return {6, 1, 1};
  if (c == "attack") return {7, 3, 10};
  if (c == "hurt") return {10, 1, 1};
  return {0, 2, 3};
}
}  // namespace

double Enemy::displayW() const { return (roleSheet() ? ::hc::roleSheet(texName).w : sd.w * ART_SCALE) * scale; }
double Enemy::displayH() const { return (roleSheet() ? ::hc::roleSheet(texName).h : sd.h * ART_SCALE) * scale; }

bool Enemy::hasAffix(const std::string& a) const { return std::find(def.affixes.begin(), def.affixes.end(), a) != def.affixes.end(); }
double Enemy::atkMul() const { return hasAffix("enraged") && hp < maxHp * 0.5 ? 1.4 : 1; }
double Enemy::speedMul() const {
  double m = hasAffix("hasted") ? 1.4 : 1;
  if (hasAffix("enraged") && hp < maxHp * 0.5) m *= 1.25;
  return m;
}

Enemy::Enemy(WorldScene& w, double x_, double y_, const MonsterDef& d) : def(d) {
  x = x_, y = y_;
  hp = maxHp = d.hp;
  flying = d.flying;
  texName = d.texture;
  sd = spriteDef(texName);
  if (d.elite) {
    scale = 1.25;
    if (hasAffix("shielded")) shield = shieldMax = std::round(maxHp * 0.3);
  }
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
  lastHitAt = w.now;
  if (shield > 0) {  // Shielded Elites: the barrier soaks hits first
    double soak = std::min(shield, amount);
    shield -= soak, amount -= soak;
  }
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

double Enemy::poiseNow(double now) const {
  double idle = now - lastPoiseHit - 2000;
  if (idle <= 0) return poise;
  return std::max(0.0, poise - def.poise * 0.3 * idle / 1000);
}

bool Enemy::addPoise(double amount, double now) {
  if (broken(now) || dead) return false;
  poise = poiseNow(now) + amount;
  lastPoiseHit = now;
  if (poise < def.poise) return false;
  poise = 0;
  brokenUntil = now + 3000;
  staggerUntil = brokenUntil;
  setVelocity(0, 0);
  return true;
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
  bool rs = roleSheet();
  const Texture2D& t = rs ? assets::tex("assets/enemies/" + texName.substr(5) + ".png") : assets::sprite(texName);
  int fw = rs ? ::hc::roleSheet(texName).w : sd.w * ART_SCALE, fh = rs ? ::hc::roleSheet(texName).h : sd.h * ART_SCALE;
  int fr = frame;
  if (rs) {
    std::string c = clip;
    if (now < clipUntil) c = clip;
    Clip k = roleClip(c);
    fr = (faceLeft ? 15 : 0) + k.start + (int)std::floor((now + x * 7) / (1000.0 / k.fps)) % k.frames;
  }
  float sc = (float)scale;
  if (def.elite && !dead) {  // Elites: a glowing ring at their feet
    float pulse = 0.5f + 0.25f * (float)std::sin(now / 200);
    DrawEllipse((int)x, (int)(y + hover - 2), 26 * sc, 9 * sc, withAlpha(rgb(0xffb050), 0.25f * pulse));
    DrawEllipseLines((int)x, (int)(y + hover - 2), 28 * sc, 10 * sc, withAlpha(rgb(0xffc870), 0.8f * pulse));
  }
  if (now < flashUntil) {
    BeginShaderMode(assets::fillShader());
    drawFrame(t, fr, fw, fh, (float)(x + shakeX), (float)y, 0.5f, 1, sc, sc, 0, withAlpha(WHITE, (float)alpha));
    EndShaderMode();
  } else {
    uint32_t tc = has("freeze", now) ? 0x9fdcff : hasAffix("enraged") && hp < maxHp * 0.5 ? 0xff9a8a : currentTint();
    drawFrame(t, fr, fw, fh, (float)(x + shakeX), (float)y, 0.5f, 1, sc, sc, 0, rgb(tc, (float)alpha));
  }
  fw = (int)(fw * sc), fh = (int)(fh * sc);
  // Aura and status icons (phase 4) over its head.
  if (!dead) {
    std::vector<std::string> icons;
    int a = auraNow(now);
    if (a > 0) icons.push_back(std::string("assets/icons/el_") + elementId((El)a) + ".png");
    for (const char* sid : {"freeze", "stun", "root", "burn", "chill", "slow", "shock", "blind", "break"})
      if (has(sid, now)) icons.push_back(std::string("assets/icons/st_") + sid + ".png");
    for (auto& a : def.affixes) icons.push_back("assets/icons/aff_" + a + ".png");
    float iy = (float)(y - fh + (flying ? 6 : 10) - hover - 22), size = 16;
    float ix = (float)x - icons.size() * (size + 2) / 2;
    for (auto& path : icons) {
      const Texture2D& tex = assets::tex(path);
      DrawTexturePro(tex, {0, 0, (float)tex.width, (float)tex.height}, {ix, iy, size, size}, {0, 0}, 0, WHITE);
      ix += size + 2;
    }
    // Boss build-up bars
    if (isBoss) {
      float by = (float)(y - fh - 6 - hover), bw = 70;
      for (auto& [sid, v] : buildup) {
        if (v <= 0) continue;
        double need = 100 * (now < buildupHardUntil.at(sid) ? 1.5 : 1);
        DrawRectangleRec({(float)x - bw / 2 - 1, by - 1, bw + 2, 6}, withAlpha(BLACK, 0.6f));
        DrawRectangleRec({(float)x - bw / 2, by, (float)(bw * std::min(1.0, v / need)), 4},
                         rgb(sid == "freeze" ? 0x9fdcff : sid == "root" ? 0x7ee07a : 0xf0e070));
        by -= 8;
      }
    }
  }
  // Small HP and Poise bars once it has been hit (bosses use the boss bar).
  double pz = poiseNow(now);
  if (!isBoss && !dead && (hp < maxHp || pz > 0 || broken(now) || def.elite)) {
    float bw = def.elite ? 56 : 34, bx = (float)x - bw / 2, by = (float)(y - fh + (flying ? 6 : 10) - hover);
    DrawRectangleRec({bx - 1, by - 1, bw + 2, 8}, withAlpha(BLACK, 0.6f));
    DrawRectangleRec({bx, by, (float)(bw * std::max(0.0, hp / maxHp)), 3}, rgb(def.elite ? 0xffa040 : 0xd8394a));
    if (shield > 0) DrawRectangleRec({bx, by - 3, (float)(bw * shield / std::max(1.0, shieldMax)), 2}, rgb(0x8ad0ff));
    float pf = broken(now) ? (float)((brokenUntil - now) / 3000) : (float)std::min(1.0, pz / def.poise);
    DrawRectangleRec({bx, by + 4, bw * pf, 2}, broken(now) ? rgb(0xffd34a) : rgb(0xe8e0c0));
  }
  if (broken(now)) {
    // dizzy stars over a broken enemy
    for (int i = 0; i < 3; i++) {
      double a = now / 220 + i * 2.1;
      DrawCircle((int)(x + std::cos(a) * 14), (int)(y - fh + 2 - hover + std::sin(a) * 4), 2.5f, rgb(0xffd34a));
    }
  }
}

void Enemy::drawShadow() const { drawShadowAt(x, y + hover - 2, shadowSX, shadowSY); }

// ------------------------------------------------------------------ Monster

Monster::Monster(WorldScene& w, double x_, double y_, const std::string& type_, const std::string& zone_)
    : Monster(w, x_, y_, type_, zone_, MONSTERS.at(type_)) {}

Monster::Monster(WorldScene& w, double x_, double y_, const std::string& type_, const std::string& zone_, const MonsterDef& d)
    : Enemy(w, x_, y_, d), type(type_), zone(zone_) {
  nextShot = w.now + 1500;
  actAt = w.now + 800 + rnd() * 800;
  phase = rnd() * 10;
  if (roleSheet()) {
    // feet box at the bottom of the frame
    double bw = displayW() * 0.5, bh = 18 * scale;
    bodyDX = -bw / 2, bodyDY = -bh - (flying ? 12 : 0), bodyW = bw, bodyH = bh;
  } else if (flying) {
    // Body rects in sprite space (48x48 frame, origin bottom-centre).
    bodyDX = (-24 + 11) * scale, bodyDY = (-48 + 16) * scale, bodyW = 26 * scale, bodyH = 20 * scale;
  } else {
    bodyDX = (-24 + 9) * scale, bodyDY = (-48 + 28) * scale, bodyW = 30 * scale, bodyH = 18 * scale;
  }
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
  if (def.ai == "dummy") return setVelocity(0, 0);
  // Elite upkeep: Regenerating heals, Shielded rebuilds its barrier
  if (def.elite) {
    if (hasAffix("regenerating") && now - lastHitAt > 3000 && hp < maxHp) hp = std::min(maxHp, hp + maxHp * 0.02 * w.dtMs / 1000);
    if (hasAffix("shielded") && now - lastHitAt > 5000) shield = shieldMax;
  }
  if (zone == "test") {  // time-to-kill targets stand still (knockback is undone)
    setVelocity(0, 0);
    if (aimX != 0 || aimY != 0) x = aimX, y = aimY;
    if (roleSheet()) clip = now < staggerUntil ? "hurt" : "idle";
    return;
  }
  if (now < staggerUntil) {
    if (roleSheet()) clip = "hurt";
    return;
  }
  Player& player = *w.player;
  double px = player.cx();
  double d = dist(x, y, px, player.y);
  bool alive = player.mode != "dead";
  bool aggro = alive && d < def.aggro * (def.elite ? 1.2 : 1);
  double angle = angleTo(x, y, px, player.y - 8);
  double speed = def.speed * speedMul();
  if (roleThink(w, now, d, angle, aggro)) return;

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
    o.level = def.level, o.element = elementFromId(def.element);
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

// ------------------------------------------------------------------ role AI (phase 7)

void Monster::windup(WorldScene& w, const std::string& action, double ms, double ringRadius) {
  pending = action;
  windupEnd = w.now + ms * cdMul();
  clip = "telegraph";
  setVelocity(0, 0);
  if (ringRadius > 0) ring = w.telegraph(x, y - 6, ringRadius * scale, ms * cdMul());
}

void Monster::keepRange(double angle, double d, double nearD, double farD, double speed) {
  double toward = d > farD ? 1 : d < nearD ? -1 : 0;
  double side = std::sin(phase + x * 0.01) > 0 ? 1 : -1;  // drift sideways while in range
  double sx = -std::sin(angle) * side * 0.35, sy = std::cos(angle) * side * 0.35;
  setVelocity((std::cos(angle) * toward + sx) * speed, (std::sin(angle) * toward + sy) * speed);
}

bool Monster::roleThink(WorldScene& w, double now, double d, double angle, bool aggro) {
  const std::string& ai = def.ai;
  static const std::set<std::string> ROLE_AI = {"brute", "skirmisher", "caster", "summoner", "healer", "disruptor", "minion"};
  if (!ROLE_AI.count(ai)) return false;
  Player& p = *w.player;
  double speed = def.speed * speedMul();
  double cd = cdMul();
  if (aggro) faceLeft = p.cx() < x;
  else if (std::fabs(vx) > 4) faceLeft = vx < 0;
  auto setMoveClip = [&] {
    if (now < clipUntil) return;
    clip = std::hypot(vx, vy) > 8 ? "move" : "idle";
  };
  auto attackClip = [&](double ms) { clip = "attack", clipUntil = now + ms; };
  auto shoot = [&](double a, double atkMul, uint32_t tint, const std::string& status) {
    ShotOpts o{def.ranged.texture.empty() ? "orb" : def.ranged.texture, def.ranged.speed > 0 ? def.ranged.speed : 240,
               (def.ranged.atk > 0 ? def.ranged.atk : def.atk) * atkMul * this->atkMul()};
    o.tint = tint;
    o.scale = 1.3;
    o.level = def.level, o.element = elementFromId(def.element);
    o.status = status;
    w.fireEnemyShot(x, y - displayH() * 0.55 - hover, a, o);
  };

  // a wind-up in progress resolves when it ends; nothing else happens meanwhile
  if (!pending.empty()) {
    if (now < windupEnd) {
      setVelocity(0, 0);
      clip = "telegraph";
      return true;
    }
    std::string act = pending;
    pending.clear();
    if (auto r = ring.lock()) r->alive = false;
    if (act == "slam") {  // Brute: heavy hit around it
      sfx::stomp();
      w.shake(160, 0.008);
      w.shockwave(x, y - 6, 85 * scale);
      if (dist(x, y - 6, p.x, p.y) < 85 * scale + 8) {
        double taken = p.hurt(w, def.atk * 1.6 * atkMul(), x, y, def.level, elementFromId(def.element));
        if (taken > 0 && hasAffix("vampiric")) hp = std::min(maxHp, hp + taken);
      }
      attackClip(420);
      actAt = now + 2200 * cd;
    } else if (act == "dash") {  // Skirmisher: dash through where the hero stood
      double a = angleTo(x, y, aimX, aimY);
      setVelocity(std::cos(a) * speed * 3.4, std::sin(a) * speed * 3.4);
      dashUntil = now + 380;
      retreatUntil = dashUntil + 650;
      attackClip(380);
      actAt = now + (1800 + rnd() * 800) * cd;
    } else if (act == "bolt") {  // Caster
      shoot(angleTo(x, y - 30, p.cx(), p.y - 30), 1, def.ranged.tint >= 0 ? (uint32_t)def.ranged.tint : 0x6fd0ff, "");
      sfx::bolt();
      attackClip(300);
      actAt = now + (def.ranged.cooldown > 0 ? def.ranged.cooldown : 2200) * cd;
    } else if (act == "flask") {  // Disruptor: a status on the hero
      shoot(angleTo(x, y - 30, p.cx(), p.y - 30), 0.8, 0x9be36a, rnd() < 0.5 ? "slow" : "weaken");
      attackClip(300);
      actAt = now + (def.ranged.cooldown > 0 ? def.ranged.cooldown : 2600) * cd;
    } else if (act == "summon") {  // Summoner: two minions of its level, at most 4 alive
      for (int i = 0; i < 2; i++) {
        double a = rnd() * 2 * kPI;
        double sx = x + std::cos(a) * 50, sy = y + std::sin(a) * 30;
        w.burst(Burst::Spark, sx, sy - 20, 10, 0x9fe8ff);
        if (auto m = w.spawnMonsterAt("boneimp", sx, sy, zone == "test" ? "test" : "summon", def.level, false)) minions.push_back(m);
      }
      attackClip(500);
      actAt = now + 7000 * cd;
    } else if (act == "heal") {  // Healer: the most hurt ally nearby (or itself)
      Enemy* best = this;
      for (Enemy* e : w.enemiesNear(x, y, 280))
        if (!e->isBoss && e->hp / e->maxHp < best->hp / best->maxHp) best = e;
      double amt = std::round(best->maxHp * 0.2);
      best->hp = std::min(best->maxHp, best->hp + amt);
      w.burst(Burst::Spark, best->x, best->y - best->displayH() / 2, 14, 0x7ee07a);
      w.floatText(best->x, best->y - best->displayH() - 20, "+" + std::to_string((int)amt), rgb(0x7ee07a), 18);
      attackClip(450);
      actAt = now + 3500 * cd;
    }
    return true;
  }

  if (!aggro) {
    if (now >= nextThink) {
      pickWander(0.55);
      nextThink = now + 1400 + rnd() * 1400;
    }
    setVelocity(wanderX * def.speed * 0.5, wanderY * def.speed * 0.5);
    setMoveClip();
    return true;
  }

  if (ai == "brute") {
    if (d < 80 * scale && now >= actAt) windup(w, "slam", 750, 85);
    else if (d > 34) setVelocity(std::cos(angle) * speed, std::sin(angle) * speed);
    else setVelocity(0, 0);
  } else if (ai == "skirmisher") {
    if (now < dashUntil) {
      // keep the dash velocity
    } else if (now < retreatUntil) {
      setVelocity(-std::cos(angle) * speed, -std::sin(angle) * speed);
    } else if (now >= actAt && d < 260) {
      aimX = p.cx() + std::cos(angle) * 60, aimY = p.y + std::sin(angle) * 60;  // run through the hero
      windup(w, "dash", 320);
    } else {
      // circle the hero at ~130 px
      double side = std::sin(phase) > 0 ? 1 : -1;
      double radial = (d - 130) / 60;
      setVelocity((std::cos(angle) * radial - std::sin(angle) * side) * speed * 0.8,
                  (std::sin(angle) * radial + std::cos(angle) * side) * speed * 0.8);
    }
  } else if (ai == "caster") {
    if (now >= actAt && d < 380) windup(w, "bolt", 450);
    else keepRange(angle, d, 200, 300, speed);
  } else if (ai == "disruptor") {
    if (now >= actAt && d < 320) windup(w, "flask", 500);
    else keepRange(angle, d, 150, 240, speed);
  } else if (ai == "summoner") {
    minions.erase(std::remove_if(minions.begin(), minions.end(),
                                 [](auto& m) { auto e = m.lock(); return !e || e->dead || !e->active; }),
                  minions.end());
    if (now >= actAt && minions.size() < 4) windup(w, "summon", 900, 40);
    else keepRange(angle, d, 240, 340, speed);
  } else if (ai == "healer") {
    bool someoneHurt = hp < maxHp * 0.9;
    double cx = 0, cy = 0;
    int n = 0;
    for (Enemy* e : w.enemiesNear(x, y, 280)) {
      if (e->isBoss) continue;
      someoneHurt = someoneHurt || e->hp < e->maxHp * 0.9;
      cx += e->x, cy += e->y, n++;
    }
    if (now >= actAt && someoneHurt) windup(w, "heal", 600, 30);
    else if (d < 180) setVelocity(-std::cos(angle) * speed, -std::sin(angle) * speed);  // keep away from the hero
    else if (n && dist(x, y, cx / n, cy / n) > 120) {
      double a = angleTo(x, y, cx / n, cy / n);
      setVelocity(std::cos(a) * speed, std::sin(a) * speed);
    } else {
      keepRange(angle, d, 200, 320, speed * 0.6);
    }
  } else if (ai == "minion") {
    double t = now / 1000 + phase;
    double wob = std::sin(t * 6) * 0.6;
    setVelocity((std::cos(angle) - std::sin(angle) * wob) * speed, (std::sin(angle) + std::cos(angle) * wob) * speed);
  }
  setMoveClip();
  return true;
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
      o.level = def.level, o.element = elementFromId(def.element);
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
    : Enemy(w, c.x * TILE_SIZE, c.y * TILE_SIZE, bossAt(c.id, bossLevel(c.id) + 2 * tier_, tier_)), id(c.id), tier(tier_), arena(arena_),
      cfg(c) {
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
  nextAction = w.now + 1200 * tempo();
  A::engageBoss(id, hp, maxHp, tier);
  sfx::roar();
  w.shake(500, 0.008);
}

bool Boss::takeHit(WorldScene& w, double amount, double fromX, double fromY, double) {
  bool killed = Enemy::takeHit(w, amount, fromX, fromY, 0);
  // Phases (phase 7): 2 below 66% HP (faster, bigger attacks), 3 below 33% (enraged)
  if (!killed && phase < 2 && hp < maxHp * 0.66) enterPhase(w, 2);
  if (!killed && phase < 3 && hp < maxHp * 0.33) enterPhase(w, 3);
  return killed;
}

void Boss::enterPhase(WorldScene& w, int n) {
  phase = n;
  if (n >= 3) return enrage(w);
  sfx::roar();
  w.shake(300, 0.008);
  w.floatText(x, y - 110, "PHASE " + std::to_string(n), rgb(0xffd34a), 30);
  w.shockwave(x, y - 10, 160);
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
  if (broken(now)) {
    setVelocity(0, 0);
    return;
  }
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
  double speed = def.speed * (enraged ? 1.35 : phase >= 2 ? 1.15 : 1);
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
  double radius = phase >= 2 ? 175 : 140;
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
    if (dist(x, y - 10, p.x, p.y) < radius + 8) p.hurt(w, def.atk * 1.25, x, y, def.level);
    animPaused = false;
    busy = false;
    nextAction = w.now + 900 * tempo();
  });
}

void Boss::hurl(WorldScene& w) {
  busy = true;
  frame = 1;
  animPaused = true;
  later(w, 420, [this, &w] {
    Player& p = *w.player;
    int n = enraged ? 5 : phase >= 2 ? 4 : 3;
    double base = angleTo(x, y - 50, p.x, p.y - 30);
    for (int i = 0; i < n; i++) {
      double a = base + (i - (n - 1) / 2.0) * 0.24;
      ShotOpts o{def.shotTexture, enraged ? 330.0 : 270.0, def.atk * 0.8};
      if (shotTint >= 0) o.tint = (uint32_t)shotTint;
      o.spin = true;
      o.scale = 1.4;
      o.level = def.level, o.element = elementFromId(def.element);
      w.fireEnemyShot(x, y - 60, a, o);
    }
    animPaused = false;
    busy = false;
    nextAction = w.now + 1100 * tempo();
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
        o.level = def.level, o.element = elementFromId(def.element);
      w.fireEnemyShot(x, y - 50, *rot + (k * kPI * 2) / arms, o);
      }
    });
  }
  later(w, shots * 110 + 200, [this, &w] {
    busy = false;
    nextAction = w.now + 900 * tempo();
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
      o.level = def.level, o.element = elementFromId(def.element);
      w.fireEnemyShot(x, y - 50, a, o);
    });
  }
  later(w, 200 + n * 160 + 300, [this, &w] {
    busy = false;
    nextAction = w.now + 800 * tempo();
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
      nextAction = w.now + 400 * tempo();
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
    int lvl = std::max(1, def.level - 2);
    later(w, 350, [&w, sx, sy, type, lvl] { w.spawnMonsterAt(type, sx, sy, "boss", lvl, false); });
  }
  later(w, 900, [this, &w] {
    busy = false;
    nextAction = w.now + 600 * tempo();
  });
}

// ------------------------------------------------------------------ props

void Projectile::draw() const {
  const Texture2D& t = assets::sprite(tex);
  if (tint && tex == "orb") DrawCircleV({(float)x, (float)y}, (float)(9 * scale), rgb(*tint, 0.45f));
  drawFrame(t, 0, t.width, t.height, (float)x, (float)y, 0.5f, 0.5f, (float)scale, (float)scale, (float)rotation,
            tint ? rgb(*tint) : WHITE);
}

void Pickup::draw() const {
  if (!t) return;
  if (gear) {  // rarity glow, and a beam for Epic and up
    Color c = rgb(gear->rar().color);
    double pulse = 0.5 + 0.5 * std::sin(GetTime() * 4);
    if (gear->rarity >= 3) DrawRectangle((int)x - 3, (int)(y - 120), 6, 110, withAlpha(c, (float)(0.25 * alpha)));
    DrawCircleV({(float)x, (float)y + 4}, 22, withAlpha(c, (float)((0.25 + 0.15 * pulse) * alpha)));
  }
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

void Player::play(const SheetAnim* anim, const std::string& dir) {
  if (animPlaying && animDir == dir && clip == anim) return;
  animPlaying = true;
  animDir = dir;
  animClock = 0;
  clip = anim;
  frame = clip ? clip->rows.at(dir) : ch->sprite.rows.at(dir);
}

void Player::stopAnim() {
  animPlaying = false;
  if (clip) {
    clip = nullptr;
    frame = ch->sprite.rows.at(animDir);
  }
}

void Player::animate(double dtMs) {
  if (!animPlaying) return;
  animClock += dtMs * timeScale;
  double fps = clip ? clip->fps : 10;
  int perDir = clip ? clip->framesPerDir : ch->sprite.framesPerDir;
  int i = (int)std::floor(animClock * fps / 1000);
  i = clip && !clip->loop ? std::min(i, perDir - 1) : i % perDir;
  frame = (clip ? clip->rows.at(animDir) : ch->sprite.rows.at(animDir)) + i;
}

void Player::update(WorldScene& w, double now, const PlayerInput& in) {
  drawNow = now;
  if (mode == "dead") return;
  if (A::heroHas("burn") && now >= nextBurn) {  // Burn: 1% Max HP every half second
    nextBurn = now + 500;
    double d = std::max(1.0, std::round(A::getStats()["maxHp"] * 0.01));
    if (S().hero.hp > d) {
      A::damageHero(d);
      w.floatText(x + 16, y - 60, "-" + std::to_string((int)d), rgb(0xff8a3a), 18);
    }
  }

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
    if (A::heroHas("chill")) speed *= 0.75;
    else if (A::heroHas("slow")) speed *= 0.8;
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
    // Sprinting plays the run clip; heroes without one walk faster instead.
    bool run = sprinting && mode == "move" && ch->run.has();
    play(run ? &ch->run : nullptr, facing);
    timeScale = run ? 1 : sprinting ? 1.6 : charging ? 0.6 : 1;
  } else if (mode == "idle") {
    if (ch->idle.has() && !charging) {
      play(&ch->idle, facing);
      timeScale = 1;
    } else {
      stopAnim();
      frame = ch->sprite.rows.at(facing);
    }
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
  if (ch->rangedBasic) return castFan(w, now);
  // Duelist's Edge: a full meter makes this strike a guaranteed x1.5 crit.
  bool edge = A::spendMeter("edge");
  if (edge) {
    w.forceCrit = true;
    w.hitMul = 1.5;
    w.floatText(x, y - 128, "Edge!", rgb(0xc8a8ff), 26);
  }
  struct Reset {
    WorldScene& w;
    ~Reset() { w.forceCrit = false, w.hitMul = 1; }
  } reset{w};
  if (A::getStats().has("relic:rend_core") && A::heroMeter() && A::heroMeter()->effect == "edge") S().meter = std::min(100.0, S().meter + 30);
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
    w.areaHit(cx(), cy() + 10, r, c.power, c.knock, 2.0);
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
  w.meleeHit(rect, c.power, c.knock, 2.0);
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
  w.floatText(x, y - 110, u.name, rgb(ch->boltTint), 32);
  Stats st = A::getStats();
  const Dir& dir = dirOf(facing);

  if (u.type == "aegis") {
    // Aegis of Dawn: a big barrier and a holy nova that staggers everything near.
    w.flash(220, Color{160, 210, 255, 255});
    addBarrier(st["maxHp"] * 0.35);
    shieldUntil = now + 2500;
    if (int n = A::heroDebuffs(); n > 0 && st.has("relic:dread_core")) {
      A::heal(std::round(st["maxHp"] * 0.08 * n));
      A::cleanseHero();
    }
    if (st.has("relic:dawn_core")) A::heal(std::round(st["maxHp"] * 0.25));
    w.burst(Burst::Spark, cx(), cy(), 30, 0x9fd0ff);
    w.areaHit(cx(), cy() + 10, 150, u.power, 260, 4.0);
    return;
  }
  if (u.type == "meteor") {
    // Meteor: three blasts walking out in front of the caster.
    w.flash(220, Color{255, 140, 60, 255});
    int blasts = st.has("relic:comet_core") ? 5 : 3;
    for (int k = 0; k < blasts; k++) {
      double tx = cx() + dir.x * (110 + k * 120), ty = cy() + dir.y * (110 + k * 120);
      auto ring = w.telegraph(tx, ty, 110, 350 + k * 300);
      w.timers.after(now, 350 + k * 300, [&w, ring, tx, ty, p = u.power] {
        ring->alive = false;
        sfx::stomp();
        w.shake(160, 0.008);
        w.magicArea(tx, ty, 110, p, 0xff8a3a);
      });
    }
    return;
  }
  if (u.type == "sanctuary") {
    // Sanctuary: a burst of healing light that also scorches nearby foes.
    w.flash(220, Color{255, 230, 150, 255});
    A::heal(std::round(st["maxHp"] * 0.5));
    addBarrier(st["maxHp"] * 0.25);
    w.burst(Burst::Spark, x, y - 40, 36, 0xffe08a);
    w.magicArea(cx(), cy(), 160, u.power, 0xffe08a);
    if (st.has("relic:eclipse_core"))
      w.timers.after(now, 500, [this, &w, p = u.power] {
        if (mode != "dead") w.magicArea(cx(), cy(), 160, p, 0xb8a8ff);
      });
    if (st.has("relic:panacea_core")) A::restoreMp(st["maxMp"]);
    sfx::heart();
    return;
  }
  if (u.type == "storm") {
    // Umbral Storm: two offset rings of shadow bolts; untouchable while they fly.
    w.flash(220, Color{150, 110, 255, 255});
    invulnUntil = std::max(invulnUntil, now + 1200);
    int rings = st.has("relic:tempest_core") ? 3 : 2;
    for (int ring = 0; ring < rings; ring++) {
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
  // The weapon sets the basic attack (phase 5); with none, the kit's own.
  Stats st0 = A::getStats();
  bool ranged = st0["hasWeapon"] > 0 ? st0["weaponRanged"] > 0 : ch->rangedBasic;
  if (ranged) return castBasic(w, now);
  const Dir& dir = dirOf(facing);
  SlashSkill skill = ch->slash;
  if (skill.reach <= 0) skill = {skill.key, 460, 72, 34, 0.9, 200};  // a caster swinging a melee weapon
  double poiseMul = 1;
  if (const ItemInst* wpn = A::wornIn("mainhand")) {
    const std::string& basic = wpn->def().basic;
    if (basic == "wide") skill.cooldown = (int)(skill.cooldown * 1.2), skill.reach *= 1.1, skill.halfWidth *= 1.3, poiseMul = 1.5;
    if (basic == "thrust") skill.reach *= 1.5, skill.halfWidth *= 0.6;
    if (basic == "stab") skill.cooldown = (int)(skill.cooldown * 0.75), skill.reach *= 0.8;
  }
  double speed = 1 + st0["atkSpeed"] + (A::heroHas("haste") ? 0.1 : 0);
  mode = "attack";
  modeUntil = now + std::max(200.0, skill.cooldown * 0.45 / speed);  // heavy weapons hold the pose longer
  readySlash = now + skill.cooldown / speed;
  swingStart = now, swingEnd = modeUntil;
  setVelocity(0, 0);
  sfx::slash();

  if (ch->attackAnim.has()) {
    // Built heroes have a full attack clip for every facing, plus the swing arc.
    const SheetAnim& a = ch->attackAnim;
    animPlaying = false;  // restart the swing even when the last one faced the same way
    play(&a, facing);
    timeScale = a.framesPerDir * 1000.0 / a.fps / std::max(1.0, modeUntil - now);
    auto fx = w.addImage(assets::sprite("slash"), cx() + dir.x * 30, cy() + dir.y * 36);
    fx->rotation = dir.angle;
    fx->scale = skill.reach / 66;
    fx->depth = y + dir.y * 10;
    fx->tweens.add(&fx->alpha, 0, 180, w.now).done = [fx] { fx->alive = false; };
    fx->tweens.add(&fx->scale, fx->scale * 1.3, 180, w.now);
  } else if (dir.x != 0) {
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
  w.meleeHit(rect, skill.power, skill.knock, poiseMul);

  // Eclipse: every third slash also looses a free shadow bolt.
  slashCount++;
  if (st.has("eclipse") && slashCount % 3 == 0) w.firePlayerBolt(cx() + dir.x * 20, cy() + dir.y * 20, dir.x, dir.y);
}

void Player::addBarrier(double amount) {
  double cap = A::getStats()["maxHp"] * 0.6;
  S().hero.barrier = std::min(cap, S().hero.barrier + std::round(amount));
}

/** Casters' J: a quick bolt of Magic Attack. */
void Player::castBasic(WorldScene& w, double now) {
  const Dir& dir = dirOf(facing);
  double speed = 1 + A::getStats()["atkSpeed"] + (A::heroHas("haste") ? 0.1 : 0);
  mode = "attack";
  modeUntil = now + 200 / speed;
  readySlash = now + ch->slash.cooldown / speed;
  setVelocity(0, 0);
  if (ch->skillAnim.has()) {
    animPlaying = false;
    play(&ch->skillAnim, facing);
    timeScale = 2;
  }
  sfx::bolt();
  A::meterEvent("basic");
  w.nextBoltHeal = w.stats.has("relic:choir_core") ? 0.01 : 0;
  w.nextBoltPhysical = w.stats["hasWeapon"] > 0 && w.stats["weaponPhysical"] > 0;  // bows and launchers
  double power = ch->slash.power > 0 ? ch->slash.power : 1;
  uint32_t tint = w.nextBoltPhysical ? 0xe8d8b0 : ch->boltTint;
  w.firePlayerBolt(cx() + dir.x * 20, cy() + dir.y * 20, dir.x, dir.y, power, tint);
  w.nextBoltHeal = 0, w.nextBoltPhysical = false;
  swingStart = now, swingEnd = modeUntil;
}

/** Casters' charged J: a fan of bolts (Flame Fan, Smite). */
void Player::castFan(WorldScene& w, double now) {
  const ChargedSkill& c = ch->charged;
  const Dir& dir = dirOf(facing);
  mode = "attack";
  modeUntil = now + 300;
  readySlash = now + ch->slash.cooldown;
  setVelocity(0, 0);
  if (ch->skillAnim.has()) {
    animPlaying = false;
    play(&ch->skillAnim, facing);
  }
  sfx::crit();
  w.floatText(x, y - 104, c.name, rgb(0xffe08a), 24);
  A::meterEvent("spell");
  int n = ch->special.type == "fireball" ? 5 : 3;
  if (A::getStats().has("relic:ossuary_core")) n += 2;
  double spread = ch->special.type == "fireball" ? 0.22 : 0.1;
  double base = std::atan2(dir.y, dir.x);
  for (int i = 0; i < n; i++)
    w.spawnBolt(cx() + dir.x * 20, cy() + dir.y * 20, base + (i - (n - 1) / 2.0) * spread, c.power, ch->boltTint);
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
  double cd = skill.cooldown * (1 - A::getStats()["cdr"]);
  readySpecial = now + cd;
  A::setCooldown("special", A::now() + (int64_t)cd, (int)cd);
  if (skill.type != "whirlwind" && skill.type != "bash") A::meterEvent("spell");
  if (jobClass(S().hero.build.mainJob) == "tank") w.coopTaunt();  // co-op: Tank skills taunt (4 s)
  const Dir& dir = dirOf(facing);
  Stats st = A::getStats();
  if (skill.type == "bash") {
    // Shield Bash: a short shove that breaks guards, then the shield stays up.
    mode = "attack";
    modeUntil = now + 300;
    setVelocity(0, 0);
    if (ch->attackAnim.has()) {
      animPlaying = false;
      play(&ch->attackAnim, facing);
      timeScale = 1.6;
    }
    double reach = skill.radius, half = 40;
    RectF rect = dir.x != 0 ? RectF{dir.x > 0 ? cx() : cx() - reach, cy() - half, reach, half * 2}
                            : RectF{cx() - half, dir.y > 0 ? cy() + 6 : cy() - reach - 6, half * 2, reach};
    w.burst(Burst::Puff, cx() + dir.x * 40, cy() + dir.y * 40, 12, 0xcfd8ff);
    w.shake(120, 0.006);
    sfx::stomp();
    w.meleeHit(rect, skill.power, 320, 3.0);
    shieldUntil = now + (st.has("relic:bastion_core") ? 3000 : 1500);
    w.floatText(x, y - 104, "Shield up", rgb(0x9fd0ff), 22);
    if (A::spendMeter("bulwark")) {
      addBarrier(st["maxHp"] * 0.2);
      w.floatText(x, y - 128, "Bulwark!", rgb(0x9fd0ff), 26);
    }
    return;
  }
  if (skill.type == "fireball") {
    if (ch->skillAnim.has() && (mode == "idle" || mode == "move")) {
      mode = "attack";
      modeUntil = now + 220;
      setVelocity(0, 0);
      animPlaying = false;
      play(&ch->skillAnim, facing);
    }
    sfx::bolt();
    w.nextBoltBurn = st.has("relic:cinder_core") ? 0.8 : 0;
    w.nextBoltHeal = st.has("relic:marrow_core") ? 0.03 : 0;
    w.firePlayerBolt(cx() + dir.x * 20, cy() + dir.y * 20, dir.x, dir.y, skill.power, ch->boltTint,
                     skill.radius * (st.has("relic:volatile_core") ? 1.5 : 1));
    w.nextBoltBurn = 0, w.nextBoltHeal = 0;
    return;
  }
  if (skill.type == "mend") {
    bool grace = A::spendMeter("grace");
    double k = (1 + st["barrierHeal"]) * (grace ? 2 : 1) * (st.has("relic:halo_core") ? 1.3 : 1);
    A::heal(std::round(st["maxHp"] * 0.22 * k));
    A::featEvent("heals");
    w.coopHealed(std::round(st["maxHp"] * 0.22 * k));
    addBarrier(st["maxHp"] * 0.10 * k + (st.has("set4:grace_vestments") ? st["maxHp"] * 0.10 : 0));
    A::meterEvent("heal");
    A::cleanseHero();
    if (st.has("relic:ofuda_core")) shieldUntil = std::max(shieldUntil, now + 1500);
    w.burst(Burst::Spark, x, y - 40, 24, 0xffe08a);
    w.floatText(x, y - 110, grace ? "Mend (Grace!)" : "Mend", rgb(0xffe08a), 24);
    w.magicArea(cx(), cy(), skill.radius, skill.power, ch->boltTint);
    sfx::heart();
    return;
  }
  if (skill.type == "whirlwind") {
    whirlwind(w, now);
  } else {
    if (ch->skillAnim.has() && (mode == "idle" || mode == "move")) {
      const SheetAnim& a = ch->skillAnim;
      mode = "attack";
      modeUntil = now + a.framesPerDir * 1000.0 / a.fps;
      setVelocity(0, 0);
      animPlaying = false;
      play(&a, facing);
      timeScale = 1;
    }
    bolt(w);
  }
}

void Player::bolt(WorldScene& w) {
  A::recordBolt();
  if (w.stats.has("relic:spellforge_core")) A::heroBuff("spellforge", 6000);
  sfx::bolt();
  const Dir& dir = dirOf(facing);
  w.firePlayerBolt(cx() + dir.x * 20, cy() + dir.y * 20, dir.x, dir.y, ch->special.power);
  if (w.stats.has("relic:umbral_core"))  // a second bolt, slightly apart
    w.firePlayerBolt(cx() + dir.x * 20 - dir.y * 14, cy() + dir.y * 20 + dir.x * 14, dir.x, dir.y, ch->special.power);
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
  if (st.has("relic:wyvern_core")) invulnUntil = std::max(invulnUntil, now + spinMs + 60);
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
  const Texture2D& sheet = assets::tex(clip ? clip->url : ch->sprite.url);
  auto g = w.addImage(sheet, x, y);
  g->frame = frame;
  g->frameW = clip ? clip->frameWidth : ch->sprite.frameWidth;
  g->frameH = clip ? clip->frameHeight : ch->sprite.frameHeight;
  g->ox = 0.5, g->oy = 1;
  g->scale = scale();
  g->depth = y - 1;
  g->alpha = 0.45;
  g->tint = rgb(0x8a6bff);
  g->tweens.add(&g->alpha, 0, 220, w.now).done = [g] { g->alive = false; };
}

double Player::hurt(WorldScene& w, double amount, double fromX, double fromY, int attackerLevel, int element) {
  double now = w.now;
  if (isInvulnerable(now)) {
    if (mode == "dash" && S().boss && now >= dashDodgeCountedUntil) {  // Dragoon: dashing through boss attacks
      dashDodgeCountedUntil = now + 400;
      A::featEvent("bossDashDodges");
    }
    if (mode == "dash" && now < readySpecial && A::getStats().has("relic:updraft_core")) {
      readySpecial = now;
      A::setCooldown("special", A::now(), 0);
      w.floatText(x, y - 104, "Updraft!", rgb(0x9fe8ff), 22);
    }
    return 0;
  }
  Stats st = A::getStats();
  if (rnd() < st["dodge"]) {
    invulnUntil = now + 250;
    A::featEvent("dodges");
    if (element > 0) A::featEvent("spellsWarded");
    if (st.has("syn:phantom_sentinel")) addBarrier(st["maxHp"] * 0.06);  // Phantom Sentinel
    afterimage(w);
    w.floatText(x, y - 70, "DODGE", rgb(0xb8a8ff), 22);
    return 0;
  }
  // Hit order (core systems doc): invulnerable, dodge (above), block, Defense, barrier, HP.
  int level = attackerLevel > 0 ? attackerLevel : S().hero.level;
  double roll = 0.9 + rnd() * 0.2, raw = amount * roll;
  double blocked = 1;
  A::meterEvent("hurt");
  if (now < shieldUntil || (st["block"] > 0 && rnd() < st["block"])) {
    blocked = 1 - std::min(0.9, st["blockPower"]);
    w.floatText(x, y - 92, "BLOCK", rgb(0x9fd0ff), 22);
    A::featEvent("blocks");
    if (element > 0) A::featEvent("spellsWarded");
    if (st.has("syn:runic_bastion")) A::heroBuff("runic", 6000);  // Runic Bastion: the next hit +50%
    if (st.has("set4:aegis_wall")) addBarrier(st["maxHp"] * 0.10);  // Aegis of the Wall
  }
  // Physical hits meet Defense, the other seven elements meet Resistance (stats doc, damage formula).
  double mit = mitigation(element > 0 ? st["res"] : st["def"], level);
  double elemRes = element > 0 ? st[std::string(elementId((El)element)) + "Res"] : 0;  // Aff = 1 - Elemental Resistance
  double guard = st["guard"] > 0 ? st["guard"] : 1;  // Archetype balance tuning
  double dmg = std::max(1.0, std::round(raw * blocked * mit * (1 - elemRes) / guard));
  if (S().dev) logDamage("enemy>hero", amount, roll, 1, st["def"], level, mit, blocked * (1 - elemRes), dmg);
  double& barrier = S().hero.barrier;
  if (barrier > 0) {
    double soak = std::min(barrier, dmg);
    barrier -= soak;
    dmg -= soak;
    w.floatText(x + 20, y - 70, "-" + std::to_string((int)soak), rgb(0xbfe6ff), 20);
    if (dmg <= 0) {
      invulnUntil = std::max(invulnUntil, now + 300);
      sfx::hit();
      return 0;
    }
  }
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
    else if (w.riftActive()) w.riftFallen();
    else die(w);
    return dmg;
  }
  double a = angleTo(fromX, fromY, x, y);
  endPose();
  mode = "knock";
  modeUntil = now + 160;
  if (ch->hurtAnim.has()) {
    play(&ch->hurtAnim, facing);
    timeScale = 1;
  }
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
  if (ch->dieAnim.has()) {
    play(&ch->dieAnim, "down");
    timeScale = 1;
  } else {
    stopAnim();
    visible = false;
    poseIsDie = true;
    poseFlip = false;
    poseVisible = true;
  }
  tweens.clear();
  alpha = 1;
  tint.reset();
  w.shake(250, 0.01);
  A::heroDied();
}

/** Weapon and off-hand drawn at the hands (phase 5); `front`: the pass after the body. */
void Player::drawHeld(bool front) const {
  if (!visible || mode == "dead" || poseVisible) return;
  const Dir& dir = dirOf(facing);
  double faceDeg = dir.angle * 180 / kPI;
  bool swinging = mode == "attack" && drawNow < swingEnd && swingEnd > swingStart;
  double t = swinging ? (drawNow - swingStart) / (swingEnd - swingStart) : 0;
  auto drawOne = [&](const ItemInst& it, bool main) {
    const Texture2D& tex = assets::tex("assets/items/held/" + it.def().icon + ".png");
    if (tex.width <= 1) return;
    bool upFacing = facing == "up";
    bool sideFar = (facing == "left" || facing == "right") && !main;
    bool inFront = upFacing ? false : sideFar ? false : true;
    if (inFront != front) return;
    double side = facing == "left" ? -1 : 1;
    double hx = x + (facing == "down" ? (main ? 13 : -13) : facing == "up" ? (main ? -13 : 13) : side * (main ? 9 : -6));
    double hy = y - 30;
    // The built hero's sheets know where the hands are in every frame: hold things there.
    float hdx, hdy;
    if (heroHand(clip ? clip->url : ch->sprite.url, frame, main, hdx, hdy)) hx = x + hdx * scale(), hy = y + hdy * scale();
    float sc = (float)(it.def().slot == "offhand" ? 0.45 : 0.55);
    if (!main && it.def().slot == "offhand") {  // shields and books: upright, no swing
      drawFrame(tex, 0, tex.width, tex.height, (float)hx, (float)hy, 0.5f, 0.5f, sc, sc, 0, rgb(0xffffff, (float)alpha),
                facing == "left");
      return;
    }
    double ang;
    if (swinging && !it.def().ranged()) ang = faceDeg - 75 + 150 * t;  // a sweep across the facing
    else if (swinging) ang = faceDeg;                                     // casters point the weapon
    else ang = facing == "right" ? -35 : facing == "left" ? 215 : facing == "down" ? 70 : -110;
    drawFrame(tex, 0, tex.width, tex.height, (float)hx, (float)hy, 0.18f, 0.5f, sc, sc, (float)(ang * kPI / 180),
              rgb(0xffffff, (float)alpha));
  };
  if (const ItemInst* off = A::wornIn("offhand")) drawOne(*off, false);
  if (const ItemInst* wpn = A::wornIn("mainhand")) drawOne(*wpn, true);
}

void Player::draw(bool drawBody, bool drawPose) const {
  const auto& sp = ch->sprite;
  if (drawBody) drawHeld(false);
  if (visible && drawBody) {
    const Texture2D& sheet = assets::tex(clip ? clip->url : sp.url);
    int fw = clip ? clip->frameWidth : sp.frameWidth, fh = clip ? clip->frameHeight : sp.frameHeight;
    drawFrame(sheet, frame, fw, fh, (float)x, (float)y, 0.5f, 1, (float)scale(), (float)scale(), 0,
              rgb(tint.value_or(0xffffff), (float)alpha));
  }
  if (drawBody) drawHeld(true);
  if (poseVisible && drawPose) {
    const Pose& pose = poseIsDie ? ch->die : ch->attack;
    const Texture2D& t = assets::tex(pose.url);
    float ox = (float)(poseFlip ? 1 - pose.originX : pose.originX);
    drawFrame(t, 0, t.width, t.height, (float)x, (float)y, ox, (float)pose.originY, (float)scale(), (float)scale(), 0,
              rgb(tint.value_or(0xffffff), poseIsDie ? 1.f : (float)alpha), poseFlip);
  }
}

}  // namespace hc
