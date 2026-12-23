#include "game/world.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>

#include "game/enemies.hpp"
#include "game/pad.hpp"
#include "game/progression.hpp"
#include "game/endgame.hpp"
#include "common/coop_rules.hpp"
#include "game/net_client.hpp"
#include "game/sfx.hpp"

namespace hc {

void logDamage(const std::string& who, double base, double roll, double crit, double def, int level, double mit, double other,
               double result) {
  static std::FILE* f = nullptr;
  static bool tried = false;
  if (!tried) {
    tried = true;
    std::string path = (std::filesystem::path(A::saveDir()) / "damage_log.csv").string();
    f = std::fopen(path.c_str(), "w");
    if (f) std::fprintf(f, "time_ms,who,base,roll,crit,defense,attacker_level,mitigation,other,result,expected\n");
  }
  if (!f) return;
  double expected = base * roll * crit * mit * other;
  std::fprintf(f, "%lld,%s,%.1f,%.3f,%.2f,%.0f,%d,%.4f,%.3f,%.0f,%.1f\n", (long long)A::now(), who.c_str(), base, roll, crit,
               def, level, mit, other, result, expected);
  std::fflush(f);
}


using json = nlohmann::json;
static constexpr double TS = TILE_SIZE;
static constexpr double WORLD_BOSS_BAR_RANGE = 1000;  // how close a hidden boss must be before its HP bar shows

namespace {

/** Splits a gem drop into pickups worth 20 / 5 / 1. */
std::vector<int> splitGems(int value) {
  std::vector<int> out;
  for (int d : {20, 5, 1})
    while (value >= d && out.size() < 8) value -= d, out.push_back(d);
  return out;
}
const char* gemTexture(int v) { return v >= 20 ? "gem_red" : v >= 5 ? "gem_blue" : "gem_green"; }
uint32_t gemColor(int v) { return v >= 20 ? 0xff7a8e : v >= 5 ? 0x7ab8ff : 0x6dff8a; }

std::string fmtInt(double v) { return std::to_string((long long)std::llround(v)); }

}  // namespace

// ------------------------------------------------------------------ setup

WorldScene::WorldScene(NetClient* net) : net_(net) {
  auto& s = S();
  world = buildWorld();
  stats = A::getStats();

  const Character& ch = heroCharacter(s);
  player = std::make_unique<Player>(*this, world.startX * TS, world.startY * TS, ch);

  createChests();
  createBosses();
  for (const auto& sp : world.spawns) spawnMonster(sp.type, sp.x * TS + TS / 2, sp.y * TS + TS - 6, sp.zone);

  // camera: snap onto the hero, then fade in from black
  camX_ = clampd(player->x - VIEW_W / 2.0, 0, world.width * TS - VIEW_W);
  camY_ = clampd(player->y - 38 - VIEW_H / 2.0, 0, world.height * TS - VIEW_H);
  flash(450, BLACK);

  events().levelUp = [this](int) { levelUpFx(); };
  events().consumed = [this](const std::string& id) {
    uint32_t c = id == "potion" ? 0xff6b8a : id == "stamina" ? 0x7ddf64 : 0x6fa8ff;
    burst(Burst::Spark, player->x, player->y - 40, 16, c);
    if (id == "stamina") {
      player->stamina = stats["stamina"];
      player->exhausted = false;
      player->freeSprintUntil = now + 10000;
      A::setStamina(player->stamina);
      floatText(player->x, player->y - 96, "Second breath!", rgb(0x9be36a), 24);
    }
  };
  events().startRush = [this](const std::string& tier) { startRush(tier); };
  events().startRift = [this](int tier) { startRift(tier); };
  events().arena = [this](const std::string& cmd) {
    if (cmd == "open") startArena();
    else if (cmd == "close") stopArena();
    else if (cmd == "strike" && arena_.active) {
      arena_.strikers = !arena_.strikers;
      arena_.taken.clear(), arena_.takenTotal = 0, arena_.strikeStart = now, arena_.nextStrike = now + 600;
      arena_.lastHeroHp = S().hero.hp;
    }
  };
  events().debugWarp = [this] {  // --dev F8: in front of the Proving Grounds
    player->x = (rush_arena::GATE_X1) * TS;
    player->y = (rush_arena::GATE_Y - 1) * TS + TS - 6;
    camX_ = clampd(player->x - VIEW_W / 2.0, 0, world.width * TS - VIEW_W);
    camY_ = clampd(player->y - 38 - VIEW_H / 2.0, 0, world.height * TS - VIEW_H);
  };
  events().debugSummon = [this](const std::string& id) {
    if (net_ && net_->online()) net_->debugSummon(id);
  };
  events().debugArena = [this](int key) {
    if (key == KEY_F8) {  // Shift+F8 in a Rift: slay every Rift enemy (tests the Guardian and the rewards)
      std::vector<Enemy*> list;
      for (auto& m : monsters_)
        if (m->active && !m->dead && !m->isBoss && static_cast<Monster*>(m.get())->zone == "rift") list.push_back(m.get());
      for (Enemy* e : list)
        if (!e->dead && e->takeHit(*this, e->hp + 1, e->x, e->y, 0)) killEnemy(e);
      return;
    }
    if (key == KEY_F2 && (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT))) {  // role parade: one of each role + an elite
      const char* types[] = {"brute", "cutthroat", "acolyte", "lantern", "mender", "plague", "boneimp"};
      int L = std::max(1, S().hero.level);
      for (int i = 0; i < 7; i++)
        spawnMonsterAt(types[i], player->x - 300 + i * 100, player->y - 170, "parade", L, false);
      spawnMonsterAt("brute", player->x, player->y + 170, "parade", L, true);
      return;
    }
    if (key == KEY_F2) spawnDummy();
    if (key == KEY_F3) devCycleElement(false);
    if (key == KEY_F4) devCycleElement(true);
    if (key == KEY_F5) reactionSelfTest();
    if (key == KEY_F6)  // test gear: a spread of sources around the hero
      for (int i = 0; i < 6; i++) {
        DropCtx ctx;
        ctx.level = std::max(1, S().hero.level), ctx.mainJob = S().hero.build.mainJob, ctx.discovered = S().discovered;
        ctx.source = i < 2 ? "monster" : i < 4 ? "chest" : "boss";
        ctx.minRarity = i >= 4 ? 3 : 0;
        dropGear(rollItem(ctx), player->x + std::cos(i) * 60, player->y + std::sin(i) * 60);
      }
  };
  A::setRegion(regionAt((int)std::floor(world.startX), (int)std::floor(world.startY)));
  totemX_ = (rush_arena::TOTEM_X + 0.5) * TS;
  totemY_ = (rush_arena::TOTEM_Y + 1) * TS - 4;
  initMinimap();
}

WorldScene::~WorldScene() {
  events().levelUp = nullptr;
  events().consumed = nullptr;
  events().debugSummon = nullptr;
  events().startRush = nullptr;
  events().startRift = nullptr;
  events().arena = nullptr;
  S().rift.reset();
  S().arena.reset();
  events().debugWarp = nullptr;
  events().debugArena = nullptr;
  A::setWorldBossBar(std::nullopt);
  S().rush.reset();
  S().chargeLevel = -1;
  if (miniTex_.id) UnloadTexture(miniTex_);
}

bool WorldScene::isAlive(const Enemy* e) const {
  return std::any_of(monsters_.begin(), monsters_.end(), [&](auto& m) { return m.get() == e && m->active; });
}

std::vector<Target> WorldScene::targets() {
  std::vector<Target> list;
  for (auto& m : monsters_) {
    if (!m->active || m->dead) continue;
    if (m->isBoss && !static_cast<Boss*>(m.get())->engaged) continue;
    list.push_back({m.get(), nullptr});
  }
  for (auto& [id, b] : worldBosses_) list.push_back({nullptr, b.get()});
  return list;
}

void WorldScene::createChests() {
  const auto& opened = S().world.chestsOpened;
  for (const auto& c : CHESTS) {
    bool was = std::find(opened.begin(), opened.end(), c.id) != opened.end();
    chests_.push_back({c, c.x * TS + TS / 2, c.y * TS + TS / 2, was});
  }
}

void WorldScene::createBosses() {
  const auto& s = S();
  for (const auto& cfg : BOSS_SITES) {
    bool sealed = !cfg.sealedUntil.empty() && !A::bossDefeated(s, cfg.sealedUntil);
    if (!sealed) setDoors(cfg, false);
    if (A::bossPresent(s, cfg.id)) spawnBoss(cfg, A::bossTier(s, cfg.id));
  }
}

std::shared_ptr<Boss> WorldScene::spawnBoss(const BossSite& cfg, int tier) {
  RectF arena{cfg.arena.x0 * TS, cfg.arena.y0 * TS, (cfg.arena.x1 - cfg.arena.x0 + 1) * TS, (cfg.arena.y1 - cfg.arena.y0 + 1) * TS};
  auto boss = std::make_shared<Boss>(*this, cfg, arena, tier);
  monsters_.push_back(boss);
  bosses_.push_back(boss);
  return boss;
}

void WorldScene::returnBosses() {
  const auto& s = S();
  for (const auto& cfg : BOSS_SITES) {
    bool here = std::any_of(bosses_.begin(), bosses_.end(), [&](auto& b) { return b->id == cfg.id; });
    if (here || !A::bossPresent(s, cfg.id)) continue;
    const Player& p = *player;
    bool inArena = p.x >= cfg.arena.x0 * TS && p.x <= (cfg.arena.x1 + 1) * TS && p.y >= cfg.arena.y0 * TS &&
                   p.y <= (cfg.arena.y1 + 2) * TS;
    if (inArena) continue;  // never pop in on top of the hero; wait until they leave
    auto boss = spawnBoss(cfg, A::bossTier(s, cfg.id));
    boss->alpha = 0;
    boss->tweens.add(&boss->alpha, 1, 800, now);
    A::toast(boss->def.name + " has returned", "level", "", "Empowered ★" + std::to_string(boss->tier));
  }
}

void WorldScene::setDoors(const BossSite& cfg, bool closed) {
  for (auto [x, y] : cfg.doors) world.ids[y][x] = closed ? (int)T::gate : cfg.openTile;
  miniDirty_ = true;
}

std::shared_ptr<Monster> WorldScene::spawnMonster(const std::string& type, double x, double y, const std::string& zone) {
  const MonsterDef& base = MONSTERS.at(type);
  if (base.ai == "dummy" || base.ai == "shadow") {
    auto m = std::make_shared<Monster>(*this, x, y, type, zone);
    monsters_.push_back(m);
    return m;
  }
  LevelBand band = zoneBand(zone);
  int level = between(band.min, band.max);
  return spawnMonsterAt(type, x, y, zone, level, rnd() < eliteChance(level));
}

std::vector<Enemy*> WorldScene::enemiesNear(double x, double y, double r) {
  std::vector<Enemy*> out;
  for (auto& m : monsters_)
    if (m->active && !m->dead && dist(m->x, m->y, x, y) <= r) out.push_back(m.get());
  return out;
}

std::shared_ptr<Monster> WorldScene::spawnMonsterAt(const std::string& type, double x, double y, const std::string& zone, int level,
                                                     bool elite) {
  MonsterDef d = monsterAt(type, level, elite);
  if (elite) {
    d.affixes = rollAffixes(level);
    d.name = "Elite " + d.name;
  }
  auto m = std::make_shared<Monster>(*this, x, y, type, zone, d);
  monsters_.push_back(m);
  m->alpha = 0;
  m->tweens.add(&m->alpha, 1, 300, now);
  return m;
}

// ------------------------------------------------------------------ loop

void WorldScene::update(double dt, const std::vector<int>& keysTapped) {
  // Hit-stop: the world runs at 5% speed for a few real milliseconds; input is still read and buffered.
  if (GetTime() * 1000 < hitStopUntil_) dt *= 0.05;
  dtMs = dt;
  now += dt;
  for (int k : keysTapped) {
    if (k == KEY_J || k == KEY_SPACE) tapped_.insert("attack");
    else if (k == KEY_K) tapped_.insert("special");
    else if (k == KEY_L) tapped_.insert("dash");
    else if (k == KEY_E) tapped_.insert("interact");
    else if (k == KEY_H) tapped_.insert("recall");
    else if (k == KEY_U) tapped_.insert("ultimate");
  }
  pad::Held gp = pad::held();
  PlayerInput in{
      IsKeyDown(KEY_W) || IsKeyDown(KEY_UP) || gp.up,
      IsKeyDown(KEY_S) || IsKeyDown(KEY_DOWN) || gp.down,
      IsKeyDown(KEY_A) || IsKeyDown(KEY_LEFT) || gp.left,
      IsKeyDown(KEY_D) || IsKeyDown(KEY_RIGHT) || gp.right,
      tapped_.count("attack") > 0,
      IsKeyDown(KEY_J) || IsKeyDown(KEY_SPACE) || gp.attack,
      tapped_.count("special") || IsKeyDown(KEY_K) || gp.special,
      tapped_.count("dash") || IsKeyDown(KEY_L) || gp.dash,
      IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT) || gp.sprint,
      tapped_.count("recall") > 0,
      tapped_.count("ultimate") > 0,
  };
  if (ttk_.active) {
    ttkStep();
    in = ttkInput();
  }
  if (S().bot.on) in = botInput();
  stats = A::getStats();
  heroEls = heroElements(S().hero.build);
  player->ch = &heroCharacter(S());  // the kit follows job changes (phase 8)
  S().nearShrine = dist(player->x, player->y, world.shrineX * TS + TS / 2, world.shrineY * TS + TS / 2) < 120;
  player->update(*this, now, in);
  if (tapped_.count("interact")) interact();
  tapped_.clear();

  Player& p = *player;
  for (size_t i = 0; i < monsters_.size(); i++) {
    auto m = monsters_[i];  // spawns during think() may grow the list
    if (m->dead || !m->active) continue;
    bool far = std::abs(m->x - p.x) > 900 || std::abs(m->y - p.y) > 700;
    if (far && !m->isBoss) {
      m->setVelocity(0, 0);
      continue;
    }
    tickStatuses(m.get());
    if (m->dead || !m->active) continue;
    if (m->held(now)) {  // frozen, stunned or rooted
      m->setVelocity(0, 0);
      continue;
    }
    double slow = m->slowPct;
    if (slow > 0) {
      double s0 = m->def.speed;
      m->def.speed = s0 * (1 - slow);
      m->think(*this, now);
      m->def.speed = s0;
    } else {
      m->think(*this, now);
    }
  }
  for (auto& [id, b] : worldBosses_) b->tick(now, dt);
  for (auto& b : fading_) b->tick(now, dt);

  updateBosses();
  updateRush();
  updateRift();
  updateArena();
  updateProjectiles();
  updatePickups();
  physics();
  timers.update(now);

  // animation & effects
  player->animate(dt);
  player->tweens.update(now);
  for (auto& m : monsters_) {
    m->animate(dt);
    m->tweens.update(now);
  }
  for (auto& it : pickups_) it->tweens.update(now);
  for (auto& img : images_) img->tweens.update(now);
  for (auto& r : rings_) r->tweens.update(now);
  particles_.update(dt);
  for (auto& t : texts_) {
    double age = now - t.born;
    t.y = t.y0 - 36 * ease::cubicOut(std::min(1.0, age / 850));
    t.alpha = age < 450 ? 1 : std::max(0.0, 1 - (age - 450) / 400);
  }

  if (now >= nextTick_) {
    nextTick_ = now + 200;
    A::setRegion(regionAt((int)std::floor(p.x / TS), (int)std::floor((p.y - 10) / TS)));
    updatePrompt();
    updateWorldBossBar();
  }
  if (now >= nextRespawn_ && !ttk_.active) {
    nextRespawn_ = now + 3000;
    respawnTick();
  }
  A::tickFlask(dt);
  if (now >= nextRegen_) {
    nextRegen_ = now + 1000;
    regenTick();
  }
  if (net_) net_->update(now, dt, *player, S());
  cleanup();
  updateCamera();
  updateMinimap();
}

void WorldScene::regenTick() {
  if (player->mode == "dead") return;
  const auto& hero = S().hero;
  if (stats["hpRegen"] > 0 && hero.hp < stats["maxHp"]) A::heal(stats["hpRegen"]);
  // Base MP regen: 2% of Max MP per second, plus gear and passives.
  if (hero.mp < stats["maxMp"]) A::restoreMp(stats["maxMp"] * 0.02 + stats["mpRegen"]);
}

void WorldScene::cleanup() {
  monsters_.erase(std::remove_if(monsters_.begin(), monsters_.end(),
                                 [](auto& m) {
                                   if (m->active) return false;
                                   if (m->isBoss)
                                     for (auto& r : static_cast<Boss*>(m.get())->rings)
                                       if (auto ring = r.lock()) ring->alive = false;
                                   return true;
                                 }),
                  monsters_.end());
  bosses_.erase(std::remove_if(bosses_.begin(), bosses_.end(), [](auto& b) { return !b->active; }), bosses_.end());
  pickups_.erase(std::remove_if(pickups_.begin(), pickups_.end(), [](auto& p) { return !p->active; }), pickups_.end());
  images_.erase(std::remove_if(images_.begin(), images_.end(), [](auto& i) { return !i->alive; }), images_.end());
  rings_.erase(std::remove_if(rings_.begin(), rings_.end(), [](auto& r) { return !r->alive; }), rings_.end());
  texts_.erase(std::remove_if(texts_.begin(), texts_.end(), [this](auto& t) { return now - t.born > 850; }), texts_.end());
  fading_.erase(std::remove_if(fading_.begin(), fading_.end(), [](auto& b) { return b->dead; }), fading_.end());
}

// ------------------------------------------------------------------ physics (arcade-style AABB)

bool WorldScene::solidTile(int tx, int ty) const {
  if (!world.inMap(tx, ty)) return false;  // the world edge is handled by bounds
  return isSolidTile(world.ids[ty][tx]);
}

void WorldScene::moveAxis(Actor& a, double d, bool horizontal) {
  if (d == 0) return;
  RectF before = a.body();
  (horizontal ? a.x : a.y) += d;
  if (!a.collideTiles) return;
  RectF b = a.body();
  int tx0 = (int)std::floor(b.left() / TS), tx1 = (int)std::floor((b.right() - 0.001) / TS);
  int ty0 = (int)std::floor(b.top() / TS), ty1 = (int)std::floor((b.bottom() - 0.001) / TS);
  double limit = d > 0 ? INFINITY : -INFINITY;
  bool hit = false;
  for (int ty = ty0; ty <= ty1; ty++) {
    for (int tx = tx0; tx <= tx1; tx++) {
      if (!solidTile(tx, ty)) continue;
      RectF t{tx * TS, ty * TS, TS, TS};
      // Ignore tiles we were already inside (e.g. a gate closing on us) so we can walk out.
      bool wasInside = before.left() < t.right() && before.right() > t.left() && before.top() < t.bottom() && before.bottom() > t.top();
      if (wasInside) continue;
      if (horizontal) limit = d > 0 ? std::min(limit, t.left()) : std::max(limit, t.right());
      else limit = d > 0 ? std::min(limit, t.top()) : std::max(limit, t.bottom());
      hit = true;
    }
  }
  if (!hit) return;
  if (horizontal) {
    a.x += d > 0 ? limit - b.right() : limit - b.left();
    a.vx = 0;
  } else {
    a.y += d > 0 ? limit - b.bottom() : limit - b.top();
    a.vy = 0;
  }
  a.blocked = true;
}

void WorldScene::step(Actor& a, double dt) {
  if (!a.bodyEnabled || !a.active) return;
  auto drag = [&](double& v, double d) {
    if (d <= 0) return;
    double dv = d * dt;
    v = std::abs(v) <= dv ? 0 : v - std::copysign(dv, v);
  };
  drag(a.vx, a.dragX);
  drag(a.vy, a.dragY);
  a.blocked = false;
  moveAxis(a, a.vx * dt, true);
  moveAxis(a, a.vy * dt, false);
  if (a.collideWorld) {
    RectF b = a.body();
    double W = world.width * TS, H = world.height * TS;
    if (b.left() < 0) a.x -= b.left(), a.vx = 0, a.blocked = true;
    if (b.right() > W) a.x -= b.right() - W, a.vx = 0, a.blocked = true;
    if (b.top() < 0) a.y -= b.top(), a.vy = 0, a.blocked = true;
    if (b.bottom() > H) a.y -= b.bottom() - H, a.vy = 0, a.blocked = true;
  }
}

void WorldScene::separate(Actor& a, Actor& b) {
  RectF ra = a.body(), rb = b.body();
  double ox = std::min(ra.right(), rb.right()) - std::max(ra.left(), rb.left());
  double oy = std::min(ra.bottom(), rb.bottom()) - std::max(ra.top(), rb.top());
  if (ox <= 0 || oy <= 0 || (a.immovable && b.immovable)) return;
  double wa = a.immovable ? 0 : b.immovable ? 1 : 0.5;
  double wb = 1 - wa;
  if (ox < oy) {
    double dir = ra.x + ra.w / 2 < rb.x + rb.w / 2 ? -1 : 1;
    a.x += dir * ox * wa;
    b.x -= dir * ox * wb;
  } else {
    double dir = ra.y + ra.h / 2 < rb.y + rb.h / 2 ? -1 : 1;
    a.y += dir * oy * wa;
    b.y -= dir * oy * wb;
  }
}

void WorldScene::separateStatic(Actor& a, const RectF& w) {
  RectF r = a.body();
  double ox = std::min(r.right(), w.right()) - std::max(r.left(), w.left());
  double oy = std::min(r.bottom(), w.bottom()) - std::max(r.top(), w.top());
  if (ox <= 0 || oy <= 0) return;
  if (ox < oy) {
    a.x += r.x + r.w / 2 < w.x + w.w / 2 ? -ox : ox;
    a.vx = 0;
  } else {
    a.y += r.y + r.h / 2 < w.y + w.h / 2 ? -oy : oy;
    a.vy = 0;
  }
}

void WorldScene::physics() {
  double dt = dtMs / 1000;
  step(*player, dt);
  if (player->bodyEnabled)
    for (auto& c : chests_) separateStatic(*player, c.body());
  if (player->bodyEnabled) separateStatic(*player, totemBody());
  for (auto& m : monsters_) {
    step(*m, dt);
    if (m->active && !m->flying) separateStatic(*m, totemBody());
  }
  for (size_t i = 0; i < monsters_.size(); i++) {
    Enemy& a = *monsters_[i];
    if (a.flying || !a.bodyEnabled || !a.active) continue;
    for (size_t j = i + 1; j < monsters_.size(); j++) {
      Enemy& b = *monsters_[j];
      if (b.flying || !b.bodyEnabled || !b.active) continue;
      if (std::abs(a.x - b.x) > 120 || std::abs(a.y - b.y) > 120) continue;
      separate(a, b);
    }
  }
  for (auto& it : pickups_) step(*it, dt);

  // overlaps: monster contact damage and pickup collection
  if (player->bodyEnabled) {
    RectF pb = player->body();
    for (size_t i = 0; i < monsters_.size(); i++) {
      auto m = monsters_[i];
      if (m->active && m->bodyEnabled && pb.intersects(m->body())) contact(m.get());
    }
    for (size_t i = 0; i < pickups_.size(); i++) {
      auto it = pickups_[i];
      if (it->active && pb.intersects(it->body())) collect(*it);
    }
  }
}

// ------------------------------------------------------------------ combat

void WorldScene::meleeHit(const RectF& rect, double power, double knock, double poiseMul) {
  double x = player->x, y = player->y;
  for (auto& m : targets())
    if (rect.intersects(m.bounds())) damageEnemy(m, stats["atk"] * power, DamageSource::Melee, x, y, knock, poiseMul);
  std::vector<std::pair<int, int>> tiles;
  for (int ty = (int)std::floor(rect.top() / TS); ty <= (int)std::floor(rect.bottom() / TS); ty++)
    for (int tx = (int)std::floor(rect.left() / TS); tx <= (int)std::floor(rect.right() / TS); tx++) tiles.push_back({tx, ty});
  cutTiles(tiles);
}

void WorldScene::areaHit(double cx, double cy, double radius, double power, double knock, double poiseMul) {
  for (auto& m : targets()) {
    RectF b = m.bounds();
    double nx = clampd(cx, b.left(), b.right());
    double ny = clampd(cy, b.top(), b.bottom());
    if (dist(cx, cy, nx, ny) <= radius) damageEnemy(m, stats["atk"] * power, DamageSource::Melee, cx, cy, knock, poiseMul);
  }
  std::vector<std::pair<int, int>> tiles;
  for (int ty = (int)std::floor((cy - radius) / TS); ty <= (int)std::floor((cy + radius) / TS); ty++)
    for (int tx = (int)std::floor((cx - radius) / TS); tx <= (int)std::floor((cx + radius) / TS); tx++)
      if (dist(cx, cy, tx * TS + TS / 2, ty * TS + TS / 2) <= radius) tiles.push_back({tx, ty});
  cutTiles(tiles);
}

void WorldScene::magicArea(double cx, double cy, double radius, double power, uint32_t color) {
  shockwave(cx, cy, radius);
  burst(Burst::Spark, cx, cy, 16, color);
  for (auto& m : targets()) {
    RectF b = m.bounds();
    double nx = clampd(cx, b.left(), b.right());
    double ny = clampd(cy, b.top(), b.bottom());
    if (dist(cx, cy, nx, ny) <= radius)
      damageEnemy(m, stats["matk"] * power * stats["magic"], DamageSource::Bolt, cx, cy, 160, 1.5);
  }
}

void WorldScene::cutTiles(const std::vector<std::pair<int, int>>& tiles) {
  for (auto [tx, ty] : tiles) {
    if (!world.inMap(tx, ty)) continue;
    int to = cutResult(world.ids[ty][tx]);
    if (to < 0) continue;
    world.ids[ty][tx] = to;
    miniDirty_ = true;
    onCut(tx * TS + TS / 2, ty * TS + TS / 2);
  }
}

/**
 * Melee | Bolt are the hero's own attacks, so crits and damage passives
 * apply. Thorns | Blossom are secondary damage: no crits, no chaining.
 */
void WorldScene::damageEnemy(Target m, double base, DamageSource source, double fromX, double fromY, double knock, double poiseMul) {
  if (m.enemy && m.enemy->dead) return;
  if (m.wb && m.wb->dead) return;
  const Stats& st = stats;
  bool byHero = source == DamageSource::Melee || source == DamageSource::Bolt;
  bool isReaction = source == DamageSource::Reaction;
  Enemy* e = m.enemy;
  // Damage = sum over element portions of Base x Share x roll x Mit x Aff x Dmg% x Amp,
  // then x Crit x passives x Break (stats doc). Mit = K / (K + Defense or Resistance x (1 - Pen)).
  double def = e ? e->def.def : m.wb->def->def;
  int level = S().hero.level;
  double roll = 0.9 + rnd() * 0.2;
  double passive = byHero || isReaction ? st["kitPower"] : 1;  // Archetype balance tuning
  bool crit = false;
  if (byHero) {
    double hp = S().hero.hp;
    if (st.has("berserker")) passive *= 1 + 0.6 * (1 - hp / st["maxHp"]);
    if (st.has("executioner") && e && e->hp < e->maxHp * 0.3) passive *= 1.75;
    crit = forceCrit || rnd() < st["critRate"];
    passive *= hitMul;
    if (source == DamageSource::Bolt && A::overheated()) passive *= 1.3;
    if (A::heroHas("attackup")) passive *= 1.1;
    if (A::heroHas("weaken")) passive *= 0.85;
    if (A::heroHas("runic")) {  // Runic Bastion: a block charged this hit
      passive *= 1.5;
      S().heroStatus.erase("runic");
    }
    if (st.has("relic:abyss_core")) passive *= 1 + 0.08 * A::heroDebuffs();
    if (source == DamageSource::Melee && A::heroHas("spellforge")) {  // Spellforge Core: Spell Edge charged this hit
      passive *= 1.5;
      S().heroStatus.erase("spellforge");
    }
    // playstyle: spell hits (Bolts, or Sub-infused hits) while holding a melee weapon
    bool melee = st["hasWeapon"] > 0 ? st["weaponRanged"] == 0 : !character(S().hero.characterId).rangedBasic;
    bool spell = source == DamageSource::Bolt || (heroEls.sub > Physical && heroEls.subShare > 0) ||
                 (heroEls.native > Physical && heroEls.resonance >= 0.3);
    if (melee && spell && e) A::featEvent("spellMeleeHits");
  }
  struct Portion { El el; double share; const std::string* flavour; };
  std::vector<Portion> portions;
  if (byHero) {
    portions.push_back({heroEls.native, 1 - heroEls.subShare, &heroEls.nativeFlavour});
    if (heroEls.sub != NoEl && heroEls.subShare > 0) portions.push_back({heroEls.sub, heroEls.subShare, &heroEls.subFlavour});
  } else {
    portions.push_back({isReaction ? (El)reactionElement_ : Physical, 1, nullptr});
  }
  double rb = st["reactBonus"];
  double sumMit = 0, sumAll = 0, extraKnock = 0, extraPoise = 1;
  std::vector<std::pair<const Reaction*, std::pair<El, El>>> pending;
  std::string tags;
  for (auto& p : portions) {
    double pen = byHero ? heroEls.pen + st["pen"] : 0;
    double amp = 1;
    if (e && byHero) {
      El aura = (El)e->auraNow(now);
      const Reaction* r = react(aura, p.el, e->has("freeze", now));
      if (r && r->kind == ReactKind::Amplify) {
        amp = 1 + (r->value - 1) * (1 + rb) * (elemSet4(p.el) || elemSet4(aura) ? 1.2 : 1);
        e->aura = -1;  // Amplify uses the aura up
        if (r->id == "impact") {
          const std::string& fl = *p.flavour;
          if (fl == "neutral") pen += 0.10;
          if (fl == "kinetic") extraKnock = 260, extraPoise = 2;
          if (fl == "martial" && !crit && rnd() < 0.15) crit = true;
        }
        if (r->id == "steam") e->statusUntil["blind"] = now + 4000;
        floatText(m.x(), e->y - e->displayH() - 40, r->name, rgb(r->color), 24);
        tags += std::string(" ") + r->name;
        A::featEvent("reactions");
      } else if (r) {
        double& ready = r->id == "twilight" ? e->twilightReadyAt : e->reactReadyAt;
        if (now >= ready) {
          ready = now + (r->id == "twilight" ? 10000 : 1000);
          if (r->id != "twilight") e->reactReadyAt = now + 1000;
          pending.push_back({r, {p.el, aura}});
          tags += std::string(" ") + r->name;
          A::featEvent("reactions");
        }
      } else if (p.el != Physical) {
        e->aura = p.el;
        e->auraUntil = now + (elemSet4(p.el) ? 6000 : 4000);
      }
    }
    double armour = p.el == Physical ? def * (1 - (e && e->has("break", now) ? e->defDownPct : 0))
                                     : def * (1 - (e && e->has("resdown", now) ? e->resDownPct : 0));
    double mitP = mitigation(armour * (1 - std::min(0.5, pen)), level);
    double dmgPct = 1 + (p.el == heroEls.native && byHero ? heroEls.resonance : 0) +
                    (byHero || isReaction ? st[std::string(elementId(p.el)) + "Dmg"] : 0);
    sumMit += p.share * mitP;
    sumAll += p.share * mitP * affinity(e, p.el) * dmgPct * amp;
  }
  double mit = sumMit;
  double critMul = crit ? st["critDmg"] : 1;
  double vuln = e ? e->vulnerability(now) : 1;
  double brk = e && e->broken(now) ? BREAK_DAMAGE : 1;
  double other = passive * vuln * brk * (sumMit > 0 ? sumAll / sumMit : 1);
  double dmg = std::max(1.0, std::round(base * roll * critMul * mit * other));
  if (S().dev) {
    std::string els = byHero ? std::string(elementName(heroEls.native)) +
                                   (heroEls.sub != NoEl ? std::string("+") + elementName(heroEls.sub) : std::string())
                             : isReaction ? std::string(elementName((El)reactionElement_)) : std::string("Physical");
    logDamage((isReaction ? "reaction>" : "hero>") + (e ? e->def.name : std::string(m.wb->def->name)) + " [" + els + tags + "]",
              base, roll, critMul, def, level, mit, other, dmg);
  }
  knock += extraKnock;
  if (isReaction) {
    // A reaction's own hit: no crit, no poise, no gauge; just numbers in its colour.
    double top = e->y - e->displayH() + (e->flying ? 10 : 0);
    floatText(m.x() + 14, top - 10, fmtInt(dmg), rgb(elementColor((El)reactionElement_)), 22);
    if (e->takeHit(*this, dmg, fromX, fromY, 0)) killEnemy(e);
    else if (e->isBoss) A::updateBossHp(e->hp);
    return;
  }
  // Poise: hits fill the bar (charged and heavy skills fill it faster); full = Break.
  if (e && byHero) {
    double ref = source == DamageSource::Bolt ? std::max(1.0, st["matk"] * st["magic"]) : std::max(1.0, st["atk"]);
    double poiseDmg = POISE_PER_POWER * (base / ref) * (poiseMul > 0 ? poiseMul : 1) * extraPoise;
    if (e->addPoise(poiseDmg, now)) {
      floatText(m.x(), e->y - e->displayH() - 24, "BREAK!", rgb(0xffd34a), 30);
      burst(Burst::Spark, m.x(), e->y - e->displayH() / 2, 18, 0xffd34a);
      shake(120, 0.006);
      hitStop(70);
      sfx::crit();
    }
  }
  // Burst and Control reactions land after the hit itself.
  if (e && !pending.empty()) {
    for (auto& [r, els] : pending) {
      if (e->dead) break;
      applyReaction(e, *r, els.first, els.second);
    }
    if (e->dead) return;
  }
  double top = m.enemy ? m.enemy->y - m.enemy->displayH() + (m.enemy->flying ? 10 : 0) : m.wb->y - m.wb->displayH();
  bool killed = false;

  if (m.wb) {
    // Hidden bosses: the server owns their HP and may bounce the hit off the Bond Shield.
    if (!byHero || !net_ || !net_->online()) return;
    net_->hitWorldBoss(m.wb->id, dmg, jobClass(S().hero.build.mainJob) == "tank" ? coop::TANK_THREAT : 1.0);
    if (m.wb->shield) {
      floatText(m.wb->x, top, "IMMUNE", rgb(0x9ff8ff), 24);
      sfx::error();
      return;
    }
  } else {
    double hpBefore = std::max(0.0, m.enemy->hp);
    killed = m.enemy->takeHit(*this, dmg, fromX, fromY, knock);
    if (m.enemy->isBoss) A::updateBossHp(m.enemy->hp);
    if (rush_.active && dynamic_cast<Shade*>(m.enemy)) rush_.damage += std::min(dmg, hpBefore);
  }
  if (byHero && now >= player->ultFxUntil) A::addUlt(2.5);
  if (byHero) A::meterEvent("hit");

  Color color = crit ? rgb(0xffe066) : byHero ? WHITE : rgb(0xff9ad5);
  double mx = m.x(), my = m.y();
  floatText(mx, top, crit ? fmtInt(dmg) + "!" : fmtInt(dmg), color, crit ? 32 : 24);
  double h = m.enemy ? m.enemy->displayH() : m.wb->displayH();
  burst(Burst::Spark, mx, my - h / 2, crit ? 10 : 5, 0xffffff);
  if (crit) {
    sfx::crit();
    shake(80, 0.004);
    hitStop(40);
  } else {
    sfx::hit();
  }

  {
    double ls = st["lifesteal"];
    if (st.has("syn:bloodreaver") && S().hero.hp < st["maxHp"] * 0.5) ls += 0.10;  // Bloodreaver
    if (byHero && ls > 0) A::heal(std::max(1.0, std::round(dmg * ls)));
  }
  if (crit && st.has("fatalBlossom")) blossom(m, dmg);
  if (killed && m.enemy) killEnemy(m.enemy);  // last: it removes the enemy
}

/** Fatal Blossom: a crit bursts outward, hitting nearby foes for half. */
void WorldScene::blossom(Target origin, double dmg) {
  double x = origin.x(), y = origin.y();
  shockwave(x, y - 20, 110);
  burst(Burst::Spark, x, y - 20, 16, 0xff7ac8);
  for (auto& o : targets()) {
    if (o.wb || o.enemy == origin.enemy) continue;
    if (dist(o.x(), o.y(), x, y) > 110) continue;
    damageEnemy(o, dmg * 0.5, DamageSource::Blossom, x, y, 140);
  }
}

void WorldScene::killEnemy(Enemy* m) {
  if (!m->active) return;
  if (m->isBoss) return killBoss(static_cast<Boss*>(m));
  auto* monster = static_cast<Monster*>(m);
  if (now >= player->ultFxUntil) A::addUlt(6);
  if (monster->zone != "test" && monster->zone != "rush") killFeats(false);
  if (monster->zone == "rift") riftKilled(monster);
  if (monster->zone == "rush") {
    // EXP Rush: nothing drops; the kill goes into the rush meter instead.
    sfx::kill();
    burst(Burst::Puff, m->x, m->y - 30, 18, 0x2a2040);
    burst(Burst::Spark, m->x, m->y - 40, 10, 0x8a4bff);
    double before = S().rush ? S().rush->meter : 0;
    rush_.kills++;
    computeRushHud();
    double gained = S().rush ? S().rush->meter - before : 0;
    floatText(m->x, m->y - 90, "+" + fmtInt(gained) + " rush EXP", rgb(0xc8a8ff), 20);
    if (stats["mpOnKill"] > 0) A::restoreMp(stats["mpOnKill"]);
    A::recordKill("shadow");
    m->active = false;
    return;
  }
  sfx::kill();
  shake(m->def.elite ? 300 : 100, m->def.elite ? 0.01 : 0.004);  // medium tier; elites read as large
  hitStop(m->def.elite ? 90 : 45);
  uint32_t c = monster->type == "redslime" ? 0xff8a6a : monster->type == "slime" ? 0x9be36a : 0xd6d0e6;
  burst(Burst::Puff, m->x, m->y - 20, 14, c);
  double gained = A::gainExp(m->def.exp);
  floatText(m->x, m->y - 56, "+" + fmtInt(gained) + " EXP", rgb(0xb4f06a), 20);
  if (stats["mpOnKill"] > 0) A::restoreMp(stats["mpOnKill"]);
  A::recordKill(monster->type);
  if (ttk_.active) ttkKilled(m);
  bool farmable = monster->zone != "boss" && monster->zone != "test" && monster->zone != "summon";
  if (monster->zone != "test") A::killRewards(m->def.element, false);  // flask charge, Element Shards
  if (farmable) dropLoot(m->def.drops, m->x, m->y - 16);
  // Gear (phase 5): item level = the monster's level. Elites always drop, and can drop Epics.
  if (farmable && (m->def.elite || rnd() < 0.06 * (1 + stats["dropBoost"]))) {
    DropCtx ctx;
    ctx.level = m->def.level, ctx.source = m->def.elite ? "elite" : "monster", ctx.element = m->def.element;
    ctx.mainJob = S().hero.build.mainJob, ctx.discovered = S().discovered;
    dropGear(rollItem(ctx), m->x, m->y - 16);
  }
  if (m->hasAffix("explosive")) {  // Explosive Elites: a ring, then a blast 1 s later
    double ex = m->x, ey = m->y - 6, r = 95, dmg = m->def.atk * 2.5;
    int lvl = m->def.level;
    auto ring = telegraph(ex, ey, r, 1000);
    timers.after(now, 1000, [this, ring, ex, ey, r, dmg, lvl] {
      ring->alive = false;
      sfx::stomp();
      burst(Burst::Puff, ex, ey, 22, 0xff8a3a);
      shockwave(ex, ey, r);
      if (dist(ex, ey, player->x, player->y) < r + 8) player->hurt(*this, dmg, ex, ey, lvl, Fire);
    });
  }
  m->active = false;
}

void WorldScene::coopTaunt() {
  if (net_ && net_->online() && !worldBosses_.empty()) net_->taunt();
}
void WorldScene::coopHealed(double amount) {
  if (net_ && net_->online() && !worldBosses_.empty() && amount > 0) net_->healed(amount);
}

void WorldScene::killFeats(bool boss) {
  const auto& s = S();
  const Build& b = s.hero.build;
  A::featEvent("kills");
  if (s.hero.hp < stats["maxHp"] * 0.5) A::featEvent("lowHpKills");
  if (A::heroDebuffs() >= 3) A::featEvent("debuffKills");
  if (ruleHolds(s, "summoner")) A::featEvent("summonKills");
  if (boss) {
    A::featEvent("bossKills");
    bool melee = stats["hasWeapon"] > 0 ? stats["weaponRanged"] == 0 : !character(s.hero.characterId).rangedBasic;
    const JobDef* mj = jobs().job(b.mainJob);
    if (melee && mj && mj->archetype == "magic-knight") A::featEvent("meleeBossKills");
  }
}

void WorldScene::killBoss(Boss* b) {
  bool flawless = bossDamageTaken_ == 0;
  killFeats(true);
  A::addUlt(25);
  auto self = std::static_pointer_cast<Boss>(b->shared_from_this());
  b->setVelocity(0, 0);
  b->bodyEnabled = false;
  for (auto& r : b->rings)
    if (auto ring = r.lock()) ring->alive = false;
  sfx::roar();
  shake(900, 0.012);
  hitStop(140);
  for (int i = 0; i < 9; i++) {
    timers.after(now, i * 110, [this, self, i] {
      burst(Burst::Puff, self->x + between(-40, 40), self->y - between(10, 90), 12, i % 2 ? 0xffffff : 0xffc36a);
      sfx::hit();
    });
  }
  b->tweens.add(&b->alpha, 0, 1000, now, 200);
  // Clear leftover minions and projectiles in the arena.
  for (auto& m : monsters_) {
    if (m->isBoss || !m->active) continue;
    auto* mon = static_cast<Monster*>(m.get());
    if (mon->zone == "boss") {
      burst(Burst::Puff, m->x, m->y - 20, 8, 0xd6a8ff);
      m->active = false;
    }
  }
  shots_.clear();

  bool firstKill = !A::bossDefeated(S(), b->id);
  timers.after(now, 1150, [this, self, flawless, firstKill] {
    Boss* b = self.get();
    const MonsterDef& def = b->def;  // tier-scaled stats and rewards
    double gained = A::gainExp(def.exp);
    floatText(b->x, b->y - 100, "+" + fmtInt(gained) + " EXP", rgb(0xb4f06a), 34);
    Drops gems;
    gems.gemsMin = def.drops.gemsMin, gems.gemsMax = def.drops.gemsMax;
    dropLoot(gems, b->x, b->y - 30);
    for (int i = 0; i < def.drops.shards; i++) spawnPickup("shard", b->x, b->y - 30);
    A::killRewards(def.element, true);
    // Gear (phase 5): one Epic-or-better piece and one more roll.
    for (int k = 0; k < 2; k++) {
      DropCtx ctx;
      ctx.level = def.level, ctx.source = "boss", ctx.element = def.element, ctx.mainJob = S().hero.build.mainJob, ctx.discovered = S().discovered;
      ctx.minRarity = k == 0 ? 3 : 1;
      dropGear(rollItem(ctx), b->x, b->y - 30);
    }
    setDoors(b->cfg, false);
    A::defeatBoss(b->id, flawless);
    b->active = false;
    if (!firstKill) return;  // story unlocks below only happen once
    for (const auto& sealed : BOSS_SITES) {
      if (sealed.sealedUntil != b->id) continue;
      setDoors(sealed, false);
      sfx::gate();
      A::toast("A distant seal shatters…", "info", "", "The Sanctum to the north is open.");
    }
    if (b->id == "wraith") timers.after(now, 2500, [] { A::openOverlay(Overlay::Victory); });
  });
}

void WorldScene::updateBosses() {
  Player& p = *player;
  if (p.mode == "dead") return;
  for (auto& b : bosses_) {
    if (b->engaged || b->dead || !b->arena.contains(p.x, p.y - 12)) continue;
    b->engage(*this);
    bossDamageTaken_ = 0;
    setDoors(b->cfg, true);
    sfx::gate();
  }
}

void WorldScene::contact(Enemy* m) {
  if (m->dead || (m->isBoss && !static_cast<Boss*>(m)->engaged) || m->alpha < 0.5) return;
  if (m->broken(now) || m->disabled(now)) return;  // broken, frozen or stunned
  if (m->def.atk <= 0) return;                       // training dummy
  if (!m->isBoss && static_cast<Monster*>(m)->zone == "test") return;  // time-to-kill targets never hit back
  if (m->has("blind", now) && rnd() < 0.2) return;   // Steam: misses 20% more
  double atk = m->def.atk * (m->isBoss ? static_cast<Boss*>(m)->contactMul : 1) * m->atkMul();
  double taken = player->hurt(*this, atk, m->x, m->y, m->def.level, elementFromId(m->def.element));
  if (taken > 0) heroStatusFrom(elementFromId(m->def.element));
  if (taken > 0 && m->hasAffix("vampiric")) m->hp = std::min(m->maxHp, m->hp + taken);
  if (taken > 0 && stats["thorns"] > 0)
    damageEnemy({m, nullptr}, atk * stats["thorns"], DamageSource::Thorns, player->x, player->y, 200);
}

void WorldScene::onPlayerDamaged(double dmg) {
  if (std::any_of(bosses_.begin(), bosses_.end(), [](auto& b) { return b->engaged; })) bossDamageTaken_ += dmg;
}

// ------------------------------------------------------------------ co-op world bosses

void WorldScene::onWorldBossEvent(const std::string& name, const json& msg) {
  if (name == "state") {
    std::set<std::string> alive;
    if (msg.contains("list"))
      for (auto& st : msg["list"]) {
        alive.insert(st.value("id", ""));
        upsertWorldBoss(st);
      }
    for (auto it = worldBosses_.begin(); it != worldBosses_.end();) {
      if (!alive.count(it->first)) it = worldBosses_.erase(it);
      else ++it;
    }
  } else if (name == "spawn") {
    WorldBossView& b = upsertWorldBoss(msg);
    burst(Burst::Spark, b.x, b.y - 60, 40, b.def->shotTint);
    if (dist(b.x, b.y, player->x, player->y) < 1200) shake(700, 0.012);
  } else if (name == "announce") {
    A::toast(msg.value("text", ""), "level", "", msg.value("sub", ""));
    sfx::roar();
  } else if (name == "attack") {
    worldBossAttack(msg);
  } else if (name == "shield") {
    auto it = worldBosses_.find(msg.value("id", ""));
    if (it != worldBosses_.end()) {
      auto& b = *it->second;
      b.shield = false;
      floatText(b.x, b.y - b.displayH() - 20, "BOND! SHIELD SHATTERED", rgb(0x9ff8ff), 30);
      burst(Burst::Spark, b.x, b.y - 70, 30, 0x9ff8ff);
      sfx::gate();
    }
  } else if (name == "immune") {
    if (now >= nextImmuneHint_) {
      nextImmuneHint_ = now + 6000;
      A::toast("The Bond Shield holds", "info", "", "Strike together with another hero to shatter it.");
    }
  } else if (name == "reward") {
    std::vector<std::string> share;
    if (msg.contains("shareWith") && msg["shareWith"].is_array())
      for (auto& u : msg["shareWith"])
        if (u.is_string()) share.push_back(u);
    A::worldBossReward(msg.value("id", ""), msg.value("exp", 0), msg.value("gems", 0), msg.value("shards", 0), msg.value("team", 1), share);
    burst(Burst::Spark, player->x, player->y - 40, 50, 0xffe08a);
  } else if (name == "defeated") {
    std::string id = msg.value("id", "");
    if (S().bot.on) {
      S().bot.defeatedAt = now;
      std::printf("COOP defeated %s\n", id.c_str()), std::fflush(stdout);
    }
    auto it = worldBosses_.find(id);
    if (it != worldBosses_.end()) {
      auto b = it->second;
      for (int i = 0; i < 12; i++) {
        timers.after(now, i * 90, [this, b, i] {
          burst(Burst::Puff, b->x + between(-70, 70), b->y - between(10, 130), 14, i % 2 ? 0xffffff : 0xff6a6a);
        });
      }
      b->tweens.add(&b->alpha, 0, 1200, now).done = [b] { b->dead = true; };
      fading_.push_back(b);
      worldBosses_.erase(it);
    }
    updateWorldBossBar();  // the loop may be paused by a level-up pick
    std::string team;
    if (msg.contains("team"))
      for (auto& n : msg["team"]) team += (team.empty() ? "" : ", ") + n.get<std::string>();
    const WorldBossDef* def = worldBossDef(id);
    A::toast(std::string(def ? def->name : "The beast") + " has fallen", "info", "", "Heroes: " + team);
  } else if (name == "despawn") {
    worldBosses_.erase(msg.value("id", ""));
    updateWorldBossBar();
    A::toast(msg.value("text", ""));
  } else if (name == "altar") {
    altar_ = AltarStatus{msg.value("count", 0), msg.value("needed", 2), msg.value("progress", 0.0), msg.value("sleeping", false), now};
  }
}

WorldBossView& WorldScene::upsertWorldBoss(const json& st) {
  std::string id = st.value("id", "");
  auto it = worldBosses_.find(id);
  if (it == worldBosses_.end()) {
    auto b = std::make_shared<WorldBossView>();
    b->id = id;
    b->def = worldBossDef(id);
    if (!b->def) b->def = &WORLD_BOSSES[0];
    b->x = b->tx = st.value("x", 0.0);
    b->y = b->ty = st.value("y", 0.0);
    it = worldBosses_.emplace(id, b).first;
  }
  auto& b = *it->second;
  b.tx = st.value("x", b.tx);
  b.ty = st.value("y", b.ty);
  b.hp = st.value("hp", 0.0);
  b.maxHp = st.value("maxHp", 1.0);
  b.shield = st.value("shield", true);
  return b;
}

/** Draws a boss attack and resolves it against this client's hero only. */
void WorldScene::worldBossAttack(const json& msg) {
  Player& p = *player;
  auto it = worldBosses_.find(msg.value("id", ""));
  if (it == worldBosses_.end() || dist(it->second->x, it->second->y, p.x, p.y) > 1400) return;
  // The server keeps old-scale numbers: convert to a level-WB_LEVEL enemy's hit.
  double atk = enemyStats(1, msg.value("atk", 0.0), 0, WB_LEVEL).atk;
  if (msg.value("kind", "") == "nova") {
    int count = msg.value("count", 16);
    for (int i = 0; i < count; i++) {
      double angle = msg.value("offset", 0.0) + (i * kPI * 2) / count;
      ShotOpts o{"orb", msg.value("speed", 230.0), atk};
      o.level = WB_LEVEL;
      o.tint = msg.value("tint", 0xffffffu);
      o.scale = 1.4;
      fireEnemyShot(msg.value("x", 0.0), msg.value("y", 0.0), angle, o);
    }
    return;
  }
  double delay = msg.value("delay", 900.0);
  if (!msg.contains("spots")) return;
  for (auto& spot : msg["spots"]) {
    double sx = spot.value("x", 0.0), sy = spot.value("y", 0.0), r = spot.value("r", 100.0);
    auto ring = telegraph(sx, sy, r, delay);
    ring->tweens.clear();
    ring->tweens.add(&ring->fillAlpha, 0.4, delay, now);
    ring->strokeAlpha = 0.9;
    timers.after(now, delay, [this, ring, sx, sy, r, atk] {
      ring->alive = false;
      shockwave(sx, sy, r);
      burst(Burst::Puff, sx, sy, 16, 0x9d9585);
      sfx::stomp();
      if (dist(sx, sy, player->x, player->y) <= r + 8) player->hurt(*this, atk, sx, sy, WB_LEVEL);
    });
  }
}

void WorldScene::updateWorldBossBar() {
  WorldBossView* near = nullptr;
  double best = WORLD_BOSS_BAR_RANGE;
  for (auto& [id, b] : worldBosses_) {
    double d = dist(b->x, b->y, player->x, player->y);
    if (d < best) best = d, near = b.get();
  }
  if (!near) return A::setWorldBossBar(std::nullopt);
  A::setWorldBossBar(WorldBossBar{near->id, near->def->name, near->def->title, near->hp, near->maxHp, near->shield});
}

// ------------------------------------------------------------------ projectiles

void WorldScene::fireEnemyShot(double x, double y, double angle, const ShotOpts& o) {
  Projectile s;
  s.tex = o.texture;
  s.x = x, s.y = y;
  s.vx = std::cos(angle) * o.speed;
  s.vy = std::sin(angle) * o.speed;
  s.atk = o.atk;
  s.level = o.level;
  s.element = o.element;
  s.tint = o.tint;
  s.color = o.tint.value_or(0xffffff);
  s.spin = o.spin;
  s.scale = o.scale;
  s.status = o.status;
  s.expiresAt = now + 4000;
  shots_.push_back(s);
}

/** power: damage as a multiple of Attack (x Magic). */
void WorldScene::firePlayerBolt(double x, double y, double dirX, double dirY, double power, uint32_t tint, double radius) {
  double base = std::atan2(dirY, dirX);
  // Twin Bolt splits every cast into a three-way fan.
  if (stats.has("twinBolt")) {
    for (double off : {0.0, -0.26, 0.26}) spawnBolt(x, y, base + off, power, tint, radius);
  } else {
    spawnBolt(x, y, base, power, tint, radius);
  }
}

void WorldScene::spawnBolt(double x, double y, double angle, double power, uint32_t tint, double radius) {
  Projectile b;
  b.tex = "orb";
  b.x = x, b.y = y;
  b.vx = std::cos(angle) * 540;
  b.vy = std::sin(angle) * 540;
  b.power = power;
  b.tint = tint;
  b.radius = radius;
  b.scale = radius > 0 ? 1.9 : 1.3;
  b.burn = nextBoltBurn, b.healPct = nextBoltHeal, b.physical = nextBoltPhysical;
  b.trail = true;
  b.expiresAt = now + 850;
  bolts_.push_back(b);
}

void WorldScene::updateProjectiles() {
  double dt = dtMs / 1000;
  Player& p = *player;
  RectF hurtbox{p.x - 14, p.y - 70, 28, 66};
  // Projectiles fly at chest height, so test the tile just below them.
  auto solidAt = [&](double x, double y) {
    int t = tileAt((int)std::floor(x / TS), (int)std::floor(y / TS));
    return t < 0 || (isSolidTile(t) && !isWaterId(t) && t != T::lava);
  };

  std::vector<Projectile> keep;
  for (auto& s : shots_) {
    s.advance(dt);
    if (now > s.expiresAt || solidAt(s.x, s.y + 10)) {
      burst(Burst::Puff, s.x, s.y, 5, 0xcfcfcf);
      continue;
    }
    if (hurtbox.contains(s.x, s.y) && !p.isInvulnerable(now)) {
      if (p.hurt(*this, s.atk, s.x - s.vx, s.y - s.vy, s.level, s.element) > 0) {
        heroStatusFrom(s.element);
        if (!s.status.empty()) A::heroBuff(s.status, s.status == "slow" ? 2500 : 4000);
      }
      burst(Burst::Spark, s.x, s.y, 6, s.color);
      continue;
    }
    keep.push_back(s);
  }
  shots_.swap(keep);

  keep.clear();
  static const uint32_t TRAIL[] = {0x9ac4ff, 0x7a5cff, 0xffffff};
  for (size_t i = 0; i < bolts_.size(); i++) {
    Projectile b = bolts_[i];
    b.advance(dt);
    // trail: one puff every ~16 ms
    for (double t = 0; t < dtMs; t += 16) particles_.trail(b.x, b.y, TRAIL[between(0, 2)]);
    std::optional<Target> hit;
    for (auto& m : targets())
      if (m.bounds().contains(b.x, b.y)) {
        hit = m;
        break;
      }
    if (hit && b.radius <= 0) {
      damageEnemy(*hit, b.physical ? stats["atk"] * b.power : stats["matk"] * b.power * stats["magic"],
                  b.physical ? DamageSource::Melee : DamageSource::Bolt, b.x - b.vx, b.y - b.vy, 180);
      if (b.healPct > 0) A::heal(std::max(1.0, std::round(stats["maxHp"] * b.healPct)));
    }
    if (hit || now > b.expiresAt || solidAt(b.x, b.y + 20)) {
      burst(Burst::Spark, b.x, b.y, 10, b.tint.value_or(0x9ac4ff));
      if (b.radius > 0) {  // Fireball: bursts where it lands
        magicArea(b.x, b.y, b.radius, b.power, b.tint.value_or(0xff8a3a));
        if (hit && b.healPct > 0) A::heal(std::max(1.0, std::round(stats["maxHp"] * b.healPct)));
        if (b.burn > 0)  // Cinder Core: everything caught keeps burning
          for (auto& m : monsters_)
            if (m->active && !m->dead && dist(m->x, m->y - 20, b.x, b.y) <= b.radius) {
              m->statusUntil["burn"] = now + 4000;
              addDot(m.get(), stats["matk"] * b.burn, 4000, Fire, 0xff7a3a);
            }
        sfx::stomp();
      }
      continue;
    }
    keep.push_back(b);
  }
  bolts_.swap(keep);
}

// ------------------------------------------------------------------ loot

void WorldScene::dropLoot(const Drops& d, double x, double y, bool) {
  if (d.gemsMax > 0)
    for (int v : splitGems(between(d.gemsMin, d.gemsMax))) spawnPickup("gem", x, y, v);
  double boost = 1 + stats["dropBoost"];
  for (auto [kind, chance] : {std::pair<const char*, double>{"heart", d.heart}, {"potion", d.potion}, {"ether", d.ether},
                              {"shard", d.shard}, {"stamina", d.stamina}})
    if (chance > 0 && rnd() < chance * boost) spawnPickup(kind, x, y);
}

void WorldScene::dropGear(const ItemInst& item, double x, double y) {
  auto it = std::make_shared<Pickup>();
  it->kind = "gear";
  it->gear = item;
  it->x = x, it->y = y;
  it->t = &assets::tex("assets/items/icons/" + item.def().icon + ".png");
  it->scale = 34.0 / std::max(1, it->t->height);
  double w = 34, h = 34;
  it->bodyDX = -w / 2, it->bodyDY = -h / 2, it->bodyW = w, it->bodyH = h;
  it->spawnedAt = now;
  it->expiresAt = INFINITY;
  double a = rnd() * kPI * 2, sp = 90 + rnd() * 110;
  it->setVelocity(std::cos(a) * sp, std::sin(a) * sp);
  it->dragX = it->dragY = 420;
  pickups_.push_back(it);
  if (item.rarity >= 3) floatText(x, y - 40, item.rar().name + "!", rgb(item.rar().color), 22);
}

std::shared_ptr<Pickup> WorldScene::spawnPickup(const std::string& kind, double x, double y, int value, const std::string& itemId) {
  auto it = std::make_shared<Pickup>();
  it->kind = kind;
  it->value = value;
  it->itemId = itemId;
  it->x = x, it->y = y;
  if (kind == "item") {
    const Item* def = item(itemId);
    it->t = &assets::tex(def ? def->icon : "");
    it->scale = 44.0 / std::max(1, it->t->height);
  } else {
    it->t = &assets::sprite(kind == "gem" ? gemTexture(value) : kind);
  }
  double w = it->t->width * it->scale, h = it->t->height * it->scale;
  it->bodyDX = -w / 2, it->bodyDY = -h / 2, it->bodyW = w, it->bodyH = h;
  it->spawnedAt = now;
  it->expiresAt = kind == "item" ? INFINITY : now + 25000;
  double a = rnd() * kPI * 2;
  double sp = 90 + rnd() * 130;
  it->setVelocity(std::cos(a) * sp, std::sin(a) * sp);
  it->dragX = it->dragY = 420;
  pickups_.push_back(it);
  return it;
}

void WorldScene::updatePickups() {
  Player& p = *player;
  double magnet = stats["magnet"];
  for (auto& it : pickups_) {
    if (!it->active) continue;
    if (now > it->expiresAt) {
      it->active = false;
      continue;
    }
    if (it->expiresAt - now < 5000) it->alpha = (int)std::floor(now / 120) % 2 ? 0.3 : 1;
    if (now - it->spawnedAt > 400 && p.mode != "dead" && dist(it->x, it->y, p.x, p.y - 20) < magnet) {
      double a = angleTo(it->x, it->y, p.x, p.y - 20);
      it->setVelocity(std::cos(a) * 380, std::sin(a) * 380);
    }
  }
}

void WorldScene::collect(Pickup& it) {
  if (!it.active || now - it.spawnedAt < 400 || player->mode == "dead") return;
  double x = it.x, y = it.y;
  if (it.kind == "gem") {
    int value = (int)std::lround(it.value * (1 + stats["gemBoost"]));
    A::addCurrency("gold", value);
    sfx::gem();
    floatText(x, y - 10, "+" + std::to_string(value), rgb(gemColor(it.value)), 20);
  } else if (it.kind == "heart") {
    A::heal(std::ceil(stats["maxHp"] * 0.12));
    sfx::heart();
    floatText(x, y - 10, "+HP", rgb(0xff8a9a), 20);
  } else if (it.kind == "shard") {
    A::addCurrency("shards", 1);
    sfx::coin();
    floatText(x, y - 10, "+1 shard", rgb(0xd6a8ff), 20);
  } else if (it.kind == "potion" || it.kind == "ether" || it.kind == "stamina") {
    A::addConsumable(it.kind);
    sfx::coin();
    uint32_t c = it.kind == "potion" ? 0xff8a9a : it.kind == "ether" ? 0x8ab8ff : 0x9be36a;
    floatText(x, y - 10, "+" + consumable(it.kind).name, rgb(c), 20);
  } else if (it.kind == "gear" && it.gear && A::autoSalvages(*it.gear)) {
    A::gainSalvage(*it.gear);  // auto-salvage (Gear tab setting)
    sfx::coin();
    floatText(x, y - 10, "Salvaged " + itemName(*it.gear), rgb(0xb8a8ff), 18);
  } else if (it.kind == "gear" && it.gear) {
    if (!A::addItem(*it.gear)) {
      if (now - it.spawnedAt > 3000) A::toast("Your bag is full");
      it.spawnedAt = now;  // try again in a moment
      return;
    }
    sfx::chest();
    floatText(x, y - 10, itemName(*it.gear), rgb(it.gear->rar().color), 20);
  } else if (it.kind == "item") {
    if (!it.itemId.empty()) A::grantItem(it.itemId);
    sfx::chest();
  }
  it.active = false;
}

void WorldScene::onCut(double x, double y) {
  sfx::cut();
  A::recordCut();
  burst(Burst::Leaf, x, y, 10, 0x7cc65a);
  double r = rnd();
  if (r < 0.14) spawnPickup("gem", x, y, rnd() < 0.15 ? 5 : 1);
  else if (r < 0.2) spawnPickup("heart", x, y);
}

// ------------------------------------------------------------------ interaction

std::string WorldScene::findInteractable(Chest** chest) {
  const Player& p = *player;
  double px = p.x, py = p.y - 12;
  for (auto& c : chests_) {
    if (!c.opened && dist(px, py, c.x, c.y) < 64) {
      if (chest) *chest = &c;
      return "chest";
    }
  }
  if (dist(px, py, world.shrineX * TS + TS / 2, world.shrineY * TS + TS / 2) < 70) return "shrine";
  if (dist(px, py, totemX_, totemY_ - 12) < 100) return "rush";
  for (const auto& cfg : BOSS_SITES) {
    if (cfg.sealedUntil.empty() || A::bossDefeated(S(), cfg.sealedUntil)) continue;
    auto [dx, dy] = cfg.doors[0];
    if (dist(px, py, dx * TS + TS, dy * TS + TS) < 110) return "seal";
  }
  int tx = (int)std::floor(px / TS), ty = (int)std::floor(py / TS);
  if (tx >= ALTAR[0] && tx <= ALTAR[2] && ty >= ALTAR[1] && ty <= ALTAR[3]) return "altar";
  const WorldBossDef& ec = *worldBossDef("eclipse");
  if (!worldBosses_.count("eclipse") && std::hypot(tx - ec.siteX, ty - ec.siteY) < 4) return "eclipse";
  return "";
}

std::string WorldScene::altarPrompt() {
  if (worldBosses_.count("bound")) return "The Colossus is awake. Fight together!";
  if (!net_ || !net_->online()) return "The Altar of Binding needs two heroes. Play online with a friend to wake what sleeps below.";
  if (!altar_ || now - altar_->at > 600) return "Altar of Binding · waiting for another hero…";
  if (altar_->sleeping) return "The chains are still settling. The Colossus will stir again later.";
  if (altar_->count < altar_->needed)
    return "Altar of Binding · " + std::to_string(altar_->count) + "/" + std::to_string(altar_->needed) +
           " heroes. Call an ally to stand with you.";
  return "The chains tremble… " + std::to_string((int)std::lround(altar_->progress * 100)) + "%";
}

void WorldScene::updatePrompt() {
  if (player->mode == "dead") return A::setPrompt("");
  std::string t = findInteractable(nullptr);
  if (t == "altar") return A::setPrompt(altarPrompt());
  if (t == "chest") return A::setPrompt("E · Open the chest");
  if (t == "rush") {
    if (rift_.active) return A::setPrompt("The Rift holds. Slay, then face its Guardian!");
    return A::setPrompt(rush_.active ? "The shadows are upon you. Hold out!"
                                     : "E · Proving Grounds  (EXP Rush · balance arena · Rifts)");
  }
  if (t == "shrine") return A::setPrompt("E · Pray at the shrine  (heal · save · shop)");
  if (t == "seal") return A::setPrompt("A violet seal bars the way. Defeat the Warden of the Ruins to the east.");
  if (t == "eclipse") return A::setPrompt("Scorched glass in the sand… something vast fell here. It returns under a Blood Moon.");
  A::setPrompt("");
}

void WorldScene::interact() {
  if (player->mode == "dead") return;
  Chest* c = nullptr;
  std::string t = findInteractable(&c);
  if (t == "chest" && c) {
    c->opened = true;
    A::openChest(c->cfg.id, c->cfg.loot);
    burst(Burst::Spark, c->x, c->y - 10, 18, 0xffe08a);
    const Loot& loot = c->cfg.loot;
    std::string gear = !loot.item.empty() || !loot.gear.empty() ? "assets/items/icons/essence.png" : "";
    const Texture2D& icon = !gear.empty() ? assets::tex(gear)
                                          : assets::sprite(loot.shards ? "shard" : loot.potion ? "potion" : "gem_blue");
    auto img = addImage(icon, c->x, c->y - 20);
    img->depth = FX_DEPTH;
    img->scale = (!gear.empty() ? 44.0 : 30.0) / std::max(1, icon.height);
    img->tweens.add(&img->y, c->y - 70, 600, now).curve = ease::backOut;
    img->tweens.add(&img->alpha, 0, 400, now, 1400).done = [img] { img->alive = false; };
  } else if (t == "rush") {
    if (!rush_.active && !rift_.active) A::openOverlay(Overlay::Rush);
  } else if (t == "shrine") {
    A::prayAtShrine();
    burst(Burst::Spark, player->x, player->y - 40, 20, 0x9fe8ff);
  }
}

void WorldScene::respawnTick() {
  returnBosses();
  std::map<std::string, int> counts;
  for (auto& m : monsters_) {
    if (m->isBoss || m->dead || !m->active) continue;
    auto* mon = static_cast<Monster*>(m.get());
    counts[mon->zone + ":" + mon->type]++;
  }
  const Player& p = *player;
  for (const auto& zone : SPAWN_ZONES) {
    for (const auto& [type, quota] : zone.monsters) {
      if (counts[std::string(zone.id) + ":" + type] >= quota) continue;
      for (int i = 0; i < 20; i++) {
        int tx, ty;
        randomTileIn(zone.rect, rnd, tx, ty);
        double x = tx * TS + TS / 2, y = ty * TS + TS - 6;
        if (!world.walkable(tx, ty) || solidTile(tx, ty)) continue;
        if (rush_arena::FENCE.contains(tx, ty)) continue;  // the arena belongs to the shadows
        if (dist(x, y, p.x, p.y) < 560) continue;
        spawnMonster(type, x, y, zone.id);
        return;  // one per tick keeps the world from refilling instantly
      }
    }
  }
}

// ------------------------------------------------------------------ EXP Rush

void WorldScene::setRushGate(bool closed) {
  for (int x = rush_arena::GATE_X0; x <= rush_arena::GATE_X1; x++) world.ids[rush_arena::GATE_Y][x] = closed ? RUSH_GATE : (int)T::grass;
  miniDirty_ = true;
}

void WorldScene::startRush(const std::string& tierId) {
  if (rush_.active || rift_.active || player->mode == "dead") return;
  if (arena_.active) stopArena();
  const RushTier& tier = rushTier(tierId);
  const Stats st = A::getStats();
  const double m = tier.statMult;

  // Shadows copy the hero as they are right now, scaled by the tier.
  MonsterDef d = MONSTERS.at("shadow");
  d.hp = std::max(1.0, std::round(st["maxHp"] * m));
  d.atk = std::max(1.0, st["atk"] * m * SHADOW_CONTACT);  // contact damage
  d.def = st["def"] * m;
  d.level = S().hero.level;
  d.speed = std::max(70.0, st["speed"] * m);

  rush_ = RushRun{};
  rush_.active = true;
  rush_.tier = tier.id;
  rush_.shade = d;
  rush_.shadeHp = d.hp;
  rush_.base = A::rushBaseExp(S().hero.level);
  rush_.endsAt = now + RUSH_DURATION_MS;
  rush_.nextSpawn = now + 900;

  // Anything that wandered in leaves; the gate seals behind the hero.
  const RectF inside{rush_arena::INSIDE.x0 * TS, rush_arena::INSIDE.y0 * TS, (rush_arena::INSIDE.x1 - rush_arena::INSIDE.x0 + 1) * TS,
                     (rush_arena::INSIDE.y1 - rush_arena::INSIDE.y0 + 1) * TS};
  for (auto& mon : monsters_) {
    if (mon->isBoss || !mon->active || !inside.contains(mon->x, mon->y - 4)) continue;
    burst(Burst::Puff, mon->x, mon->y - 20, 8, 0xd6d0e6);
    mon->active = false;
  }
  RectF pb = player->body();
  if (!(inside.contains(pb.left(), pb.top()) && inside.contains(pb.right(), pb.bottom()))) {
    player->x = totemX_ - TS * 1.5;
    player->y = totemY_ + TS * 0.5;
  }
  setRushGate(true);
  shots_.clear();
  computeRushHud();
  A::toast("EXP Rush · " + tier.label, "level", "", "Last 2:00 against your shadows. Slays and damage fill the meter.");
  sfx::gate();
  sfx::roar();
  shake(400, 0.008);
  burst(Burst::Spark, totemX_, totemY_ - 50, 30, 0x8a4bff);
}

void WorldScene::computeRushHud() {
  if (!rush_.active) return;
  const RushTier& tier = rushTier(rush_.tier);
  RushHud h;
  h.tier = rush_.tier;
  h.msLeft = std::max(0.0, rush_.endsAt - now);
  h.kills = rush_.kills;
  h.damage = rush_.damage;
  double perKill = rush_.base * tier.expMult;
  h.killExp = rush_.kills * perKill;
  h.damageExp = rush_.damage / rush_.shadeHp * perKill * RUSH_DAMAGE_SHARE;
  h.slayMult = 1 + std::min(rush_.kills, RUSH_SLAY_BONUS_CAP) * RUSH_SLAY_BONUS;
  h.meter = std::round((h.killExp + h.damageExp) * h.slayMult);
  S().rush = h;
}

void WorldScene::spawnShade() {
  const auto& in = rush_arena::INSIDE;
  int tx = 0, ty = 0;
  double x = 0, y = 0;
  for (int i = 0; i < 24; i++) {
    randomTileIn(in, rnd, tx, ty);
    x = tx * TS + TS / 2, y = ty * TS + TS - 6;
    if (solidTile(tx, ty) || dist(x, y, totemX_, totemY_) < 60) continue;
    if (dist(x, y, player->x, player->y) >= 220) break;
  }
  auto shade = std::make_shared<Shade>(*this, x, y, *player->ch, rush_.shade, rush_.tier == "hard");
  shade->alpha = 0;
  shade->tweens.add(&shade->alpha, 1, 400, now);
  burst(Burst::Puff, x, y - 30, 14, 0x2a2040);
  monsters_.push_back(shade);
}

void WorldScene::updateRush() {
  if (!rush_.active) return;
  int alive = 0;
  for (auto& m : monsters_)
    if (m->active && !m->dead && dynamic_cast<Shade*>(m.get())) alive++;
  if (alive < rushTier(rush_.tier).maxAlive && now >= rush_.nextSpawn) {
    spawnShade();
    rush_.nextSpawn = now + 650;
  }
  computeRushHud();
  if (now >= rush_.endsAt) endRush(true);
}

void WorldScene::endRush(bool cleared) {
  if (!rush_.active) return;
  computeRushHud();
  RushHud run = *S().rush;
  rush_.active = false;
  for (auto& m : monsters_) {
    if (!m->active || !dynamic_cast<Shade*>(m.get())) continue;
    burst(Burst::Puff, m->x, m->y - 30, 12, 0x2a2040);
    m->active = false;
  }
  shots_.clear();
  setRushGate(false);
  if (cleared) {
    burst(Burst::Spark, player->x, player->y - 40, 40, 0xffe08a);
    floatText(player->x, player->y - 110, "RUSH CLEARED!", rgb(0xffe08a), 34);
  } else {
    // No death penalty: the totem pulls the hero out, fully healed.
    Stats st = A::getStats();
    A::heal(st["maxHp"]);
    A::restoreMp(st["maxMp"]);
    Player& p = *player;
    p.mode = "idle";
    p.endPose();
    p.tweens.clear();
    p.alpha = 1;
    p.tint.reset();
    p.bodyEnabled = true;
    p.setVelocity(0, 0);
    p.invulnUntil = now + 2500;
    p.x = (rush_arena::GATE_X1) * TS;
    p.y = (rush_arena::GATE_Y - 1) * TS + TS - 6;
    burst(Burst::Spark, p.x, p.y - 40, 24, 0x9fe8ff);
  }
  A::finishRush(run, cleared);
}

void WorldScene::rushFallen() {
  if (!rush_.active) return;
  sfx::death();
  shake(300, 0.01);
  endRush(false);
}

// ------------------------------------------------------------------ Rifts (phase 10)

void WorldScene::clearArena() {
  const RectF inside{rush_arena::INSIDE.x0 * TS, rush_arena::INSIDE.y0 * TS, (rush_arena::INSIDE.x1 - rush_arena::INSIDE.x0 + 1) * TS,
                     (rush_arena::INSIDE.y1 - rush_arena::INSIDE.y0 + 1) * TS};
  for (auto& mon : monsters_) {
    if (mon->isBoss || !mon->active || !inside.contains(mon->x, mon->y - 4)) continue;
    burst(Burst::Puff, mon->x, mon->y - 20, 8, 0xd6d0e6);
    mon->active = false;
  }
  RectF pb = player->body();
  if (!(inside.contains(pb.left(), pb.top()) && inside.contains(pb.right(), pb.bottom()))) {
    player->x = totemX_ - TS * 1.5;
    player->y = totemY_ + TS * 0.5;
  }
}

void WorldScene::startRift(int tier) {
  if (rift_.active || rush_.active || player->mode == "dead") return;
  if (S().hero.level < rift::LEVEL && !S().dev) {
    A::toast("The Rift won't open", "info", "", "Rifts open at hero level 100.");
    return;
  }
  tier = std::clamp(tier, 1, rift::unlockedTier(S()));
  if (arena_.active) stopArena();
  clearArena();
  rift_ = {};
  rift_.active = true;
  rift_.tier = tier;
  rift_.startedAt = now;
  rift_.endsAt = now + rift::TIME_MS;
  rift_.nextSpawn = now + 900;
  setRushGate(true);
  shots_.clear();
  A::toast("Rift · Tier " + std::to_string(tier), "level", "",
           "Slay " + std::to_string(rift::KILL_GOAL) + " to call the Guardian. " + std::string(elementName(elementFromId(rift::element(tier)))) + " rules this Rift.");
  sfx::gate();
  sfx::roar();
  shake(400, 0.008);
  burst(Burst::Spark, totemX_, totemY_ - 50, 30, elementColor(elementFromId(rift::element(tier))));
}

void WorldScene::spawnRiftMonster(bool guardian) {
  static const char* TYPES[] = {"brute", "cutthroat", "acolyte", "lantern", "mender", "plague", "boneimp"};
  const auto& in = rush_arena::INSIDE;
  int tx = 0, ty = 0;
  double x = 0, y = 0;
  for (int i = 0; i < 24; i++) {
    randomTileIn(in, rnd, tx, ty);
    x = tx * TS + TS / 2, y = ty * TS + TS - 6;
    if (solidTile(tx, ty) || dist(x, y, totemX_, totemY_) < 60) continue;
    if (dist(x, y, player->x, player->y) >= 220) break;
  }
  int T = rift_.tier;
  std::string type = guardian ? "brute" : TYPES[between(0, 6)];
  auto m = spawnMonsterAt(type, x, y, "rift", rift::LEVEL, guardian || rnd() < 0.12);
  if (!m) return;
  MonsterDef& d = m->def;
  double hpK = rift::hpMul(T), atkK = rift::atkMul(T);
  if (guardian) {
    MonsterDef b = bossAt("golem", rift::LEVEL, 0);
    d.name = "Rift Guardian", d.role = "boss", d.def = b.def, d.poise = b.poise;
    d.hp = b.hp * 0.45;  // about 90 s at your own level: a run's finale, not a full boss fight
    d.atk *= 1.2;
    m->scale = 2;
    m->bodyDX *= 2, m->bodyDY *= 2, m->bodyW *= 2, m->bodyH *= 2;
    rift_.guardian = m;
    rift_.guardianUp = true;
    floatText(x, y - 150, "RIFT GUARDIAN", rgb(0xff8a3a), 30);
    sfx::roar();
    shake(300, 0.01);
  }
  d.hp = std::round(d.hp * hpK), d.atk = std::round(d.atk * atkK);
  if (d.hasRanged) d.ranged.atk = std::round(d.ranged.atk * atkK);
  d.element = rift::element(T);
  m->maxHp = m->hp = d.hp;
  m->alpha = 0;
  m->tweens.add(&m->alpha, 1, 400, now);
  burst(Burst::Puff, x, y - 30, 14, 0x2a2040);
}

void WorldScene::updateRift() {
  if (!rift_.active) return;
  auto& r = rift_;
  if (!r.guardianUp) {
    int alive = 0;
    for (auto& m : monsters_)
      if (m->active && !m->dead && !m->isBoss && static_cast<Monster*>(m.get())->zone == "rift") alive++;
    if (alive < rift::MAX_ALIVE && now >= r.nextSpawn && r.kills + alive < rift::KILL_GOAL) {
      spawnRiftMonster(false);
      r.nextSpawn = now + 700;
    }
    if (r.kills >= rift::KILL_GOAL) spawnRiftMonster(true);
  }
  RiftHud h;
  h.tier = r.tier, h.kills = r.kills, h.goal = rift::KILL_GOAL, h.msLeft = std::max(0.0, r.endsAt - now);
  h.element = rift::element(r.tier), h.guardian = r.guardianUp;
  if (auto g = r.guardian.lock()) h.guardianHp = g->hp, h.guardianMax = g->maxHp;
  S().rift = h;
  if (now >= r.endsAt) endRift(false);
}

void WorldScene::riftKilled(Monster* m) {
  if (!rift_.active) return;
  auto g = rift_.guardian.lock();
  if (g && g.get() == m) {
    // The Guardian: Legendary or better, with a chance of Mythic and (tier 5+) Primordial.
    for (int k = 0; k < 2; k++) {
      DropCtx ctx;
      ctx.level = rift::LEVEL, ctx.source = "boss", ctx.element = rift::element(rift_.tier), ctx.mainJob = S().hero.build.mainJob, ctx.discovered = S().discovered;
      ctx.minRarity = k == 0 ? (rnd() < rift::primordialChance(rift_.tier) ? 6 : rnd() < rift::mythicChance(rift_.tier) ? 5 : 4) : 3;
      dropGear(rollItem(ctx), m->x + (k ? 40 : -40), m->y - 30);
    }
    endRift(true);
    return;
  }
  rift_.kills++;
}

void WorldScene::endRift(bool cleared) {
  if (!rift_.active) return;
  rift_.active = false;
  double secs = (now - rift_.startedAt) / 1000;
  for (auto& m : monsters_) {
    if (!m->active || m->isBoss || static_cast<Monster*>(m.get())->zone != "rift") continue;
    burst(Burst::Puff, m->x, m->y - 30, 12, 0x2a2040);
    m->active = false;
  }
  shots_.clear();
  setRushGate(false);
  S().rift.reset();
  if (cleared) {
    burst(Burst::Spark, player->x, player->y - 40, 40, 0xffe08a);
    floatText(player->x, player->y - 110, "RIFT CLEARED!", rgb(0xffe08a), 34);
  } else {
    Stats st = A::getStats();
    A::heal(st["maxHp"]);
    A::restoreMp(st["maxMp"]);
    Player& p = *player;
    if (p.mode == "dead" || S().hero.hp <= 1) {
      p.mode = "idle";
      p.endPose();
      p.tweens.clear();
      p.alpha = 1;
      p.tint.reset();
      p.bodyEnabled = true;
      p.setVelocity(0, 0);
    }
    p.invulnUntil = now + 2500;
    p.x = (rush_arena::GATE_X1) * TS;
    p.y = (rush_arena::GATE_Y - 1) * TS + TS - 6;
    burst(Burst::Spark, p.x, p.y - 40, 24, 0x9fe8ff);
  }
  A::riftFinished(rift_.tier, cleared, rift_.kills, secs);
}

void WorldScene::riftFallen() {
  if (!rift_.active) return;
  sfx::death();
  shake(300, 0.01);
  endRift(false);
}

// ------------------------------------------------------------------ balance arena (phase 10)

void WorldScene::startArena() {
  if (rift_.active || rush_.active) return;
  stopArena();
  clearArena();
  arena_ = {};
  arena_.active = true;
  static const std::pair<const char*, const char*> ROLES[] = {{"brute", "brute"},  {"cutthroat", "skirmisher"}, {"acolyte", "caster"},
                                                              {"lantern", "summoner"}, {"mender", "healer"},     {"plague", "disruptor"},
                                                              {"boneimp", "minion"}};
  int L = S().hero.level;
  double x0 = (rush_arena::INSIDE.x0 + 1.5) * TS, x1 = (rush_arena::INSIDE.x1 - 0.5) * TS;
  double y = (rush_arena::INSIDE.y1 - 1) * TS + TS - 6;  // a row near the bottom fence, below the totem
  for (int i = 0; i < 7; i++) {
    MonsterDef d = monsterAt(ROLES[i].first, L);
    d.name = std::string("Dummy · ") + role(ROLES[i].second).name;
    d.hp = 1e9, d.atk = 0, d.poise = 1e9, d.drops = Drops{}, d.element = "";
    double x = x0 + (x1 - x0) * i / 6.0;
    auto m = std::make_shared<Monster>(*this, x, y, ROLES[i].first, "test", d);
    m->immovable = true;
    m->aimX = m->x, m->aimY = m->y;
    monsters_.push_back(m);
    arena_.dummies.push_back(m);
    arena_.lastHp[m.get()] = m->hp;
    burst(Burst::Puff, x, y - 30, 10, 0xd6d0e6);
  }
  arena_.lastHeroHp = S().hero.hp;
  A::toast("Balance arena", "info", "", "A dummy of each role, at your level. Hit them: the meter compares you with your Class target.");
}

void WorldScene::stopArena() {
  if (!arena_.active) return;
  for (auto& w : arena_.dummies)
    if (auto m = w.lock()) {
      burst(Burst::Puff, m->x, m->y - 30, 10, 0xd6d0e6);
      m->active = false;
    }
  arena_ = {};
  S().arena.reset();
}

void WorldScene::updateArena() {
  if (!arena_.active) return;
  auto& a = arena_;
  auto& s = S();
  // damage dealt: HP every dummy lost since last frame (hits, skills, reactions, damage over time)
  double defHit = 0;
  for (auto& w : a.dummies) {
    auto m = w.lock();
    if (!m || !m->active) continue;
    double lost = a.lastHp[m.get()] - m->hp;
    if (lost > 0) {
      if (a.firstHit == 0) a.firstHit = now;
      a.dealt.push_back({now, lost});
      a.total += lost;
      defHit = m->def.def;
    }
    if (m->hp < 1e8) m->hp = m->maxHp;  // never dies
    a.lastHp[m.get()] = m->hp;
  }
  while (!a.dealt.empty() && now - a.dealt.front().first > 10000) a.dealt.pop_front();
  // the strikers: the balance test's stream, a brute's hit every 1.1 s, Physical and Fire in turn
  if (a.strikers) {
    if (now >= a.nextStrike && player->mode != "dead") {
      a.nextStrike = now + 1100;
      a.strikes++;
      double atk = monsterAt("brute", s.hero.level).atk;
      double got = player->hurt(*this, atk, player->x, player->y + 1, s.hero.level, a.strikes % 2 ? Physical : Fire);
      player->setVelocity(0, 0);  // no knockback: the hero stays where they stand
      a.taken.push_back({now, got});
      a.takenTotal += got;
    }
    if (player->mode != "dead") {  // keep the hero standing: the meter measures, it doesn't kill
      Stats st = A::getStats();
      if (s.hero.hp < st["maxHp"] * 0.25) s.hero.hp = st["maxHp"];
    }
  }
  a.lastHeroHp = s.hero.hp;
  while (!a.taken.empty() && now - a.taken.front().first > 20000) a.taken.pop_front();

  ArenaHud h;
  std::string cls = jobClass(s.hero.build.mainJob);
  auto tg = balance::classTarget(cls);
  double win = a.dealt.empty() ? 0 : std::min(10.0, std::max(1.0, (now - std::max(a.firstHit, now - 10000)) / 1000));
  double sum10 = 0;
  for (auto& [t, v] : a.dealt) sum10 += v;
  h.dps10 = win > 0 ? sum10 / win : 0;
  h.secs = a.firstHit > 0 ? (now - a.firstHit) / 1000 : 0;
  h.total = a.total;
  h.dpsAll = h.secs > 1 ? a.total / h.secs : 0;
  double def = defHit > 0 ? defHit : averageHero().at("def") * levelCurve(s.hero.level);
  static double lastDef = 0;
  if (defHit > 0) lastDef = defHit;
  if (lastDef > 0) def = lastDef;
  h.target = refDps(s.hero.level, def) * balance::DPS_CAL * tg.first;
  h.strikers = a.strikers;
  double tw = a.strikers ? std::min(20.0, std::max(1.0, (now - a.strikeStart) / 1000)) : 0, tsum = 0;
  for (auto& [t, v] : a.taken) tsum += v;
  h.takenPerSec = tw > 0 ? tsum / tw : 0;
  Stats st = A::getStats();
  h.timeToDie = h.takenPerSec > 0 ? st["maxHp"] / h.takenPerSec : 0;
  h.survTarget = balance::REF_SURVIVAL_S * tg.second;
  h.cls = cls;
  S().arena = h;
}

// ------------------------------------------------------------------ Recall

std::string WorldScene::recallBlocked() const {
  if (rush_.active) return "The rush totem's seal holds you here";
  if (rift_.active) return "The Rift holds you here";
  for (auto& b : bosses_)
    if (b->engaged && !b->dead) return "The arena's doors hold you here";
  return "";
}

void WorldScene::finishRecall() {
  Player& p = *player;
  burst(Burst::Spark, p.x, p.y - 40, 24, 0x9fe8ff);
  p.x = world.startX * TS;
  p.y = world.startY * TS;
  p.setVelocity(0, 0);
  p.readyRecall = now + RECALL_COOLDOWN_MS;
  A::setCooldown("recall", A::now() + RECALL_COOLDOWN_MS, RECALL_COOLDOWN_MS);
  camX_ = clampd(p.x - VIEW_W / 2.0, 0, world.width * TS - VIEW_W);
  camY_ = clampd(p.y - 38 - VIEW_H / 2.0, 0, world.height * TS - VIEW_H);
  flash(300, Color{170, 235, 255, 255});
  burst(Burst::Spark, p.x, p.y - 40, 30, 0x9fe8ff);
  sfx::shrine();
  A::setRegion(regionAt((int)std::floor(p.x / TS), (int)std::floor((p.y - 10) / TS)));
}

// ------------------------------------------------------------------ minimap

void WorldScene::initMinimap() {
  // One pixel per tile, coloured with the average of that tile's art.
  Image tiles = LoadImage((assets::root() + "/assets/generated/tiles.png").c_str());
  int count = (tiles.width / TILE_SIZE) * (tiles.height / TILE_SIZE);
  tileColors_.assign((size_t)std::max(count, RUSH_GATE + 1), DARKGRAY);
  if (tiles.data) {
    ImageFormat(&tiles, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
    Color* px = (Color*)tiles.data;
    for (int id = 0; id < count; id++) {
      int ox = id % TILESET_COLUMNS * TILE_SIZE, oy = id / TILESET_COLUMNS * TILE_SIZE;
      long r = 0, g = 0, b = 0, n = 0;
      for (int y = 0; y < TILE_SIZE; y += 3)
        for (int x = 0; x < TILE_SIZE; x += 3) {
          Color c = px[(oy + y) * tiles.width + ox + x];
          if (c.a < 128) continue;
          r += c.r, g += c.g, b += c.b, n++;
        }
      if (n) tileColors_[(size_t)id] = Color{(unsigned char)(r / n), (unsigned char)(g / n), (unsigned char)(b / n), 255};
    }
    UnloadImage(tiles);
  }
  miniPixels_.assign((size_t)(world.width * world.height), BLACK);
  Image img = GenImageColor(world.width, world.height, BLACK);
  miniTex_ = LoadTextureFromImage(img);
  UnloadImage(img);
  SetTextureFilter(miniTex_, TEXTURE_FILTER_POINT);
  miniDirty_ = true;
  updateMinimap();
}

void WorldScene::updateMinimap() {
  if (!miniDirty_ || now < nextMini_ || !miniTex_.id) return;
  miniDirty_ = false;
  nextMini_ = now + 250;
  for (int y = 0; y < world.height; y++)
    for (int x = 0; x < world.width; x++) {
      int id = world.ids[y][x];
      miniPixels_[(size_t)(y * world.width + x)] = id >= 0 && id < (int)tileColors_.size() ? tileColors_[(size_t)id] : BLACK;
    }
  UpdateTexture(miniTex_, miniPixels_.data());
}

void WorldScene::drawMinimap(Rectangle r, bool big) const {
  float k = std::min(r.width / world.width, r.height / world.height);  // UI px per tile
  float w = world.width * k, h = world.height * k;
  float ox = r.x + (r.width - w) / 2, oy = r.y + (r.height - h) / 2;
  DrawRectangleRec({ox - 2, oy - 2, w + 4, h + 4}, Color{10, 12, 16, 235});
  DrawTexturePro(miniTex_, {0, 0, (float)world.width, (float)world.height}, {ox, oy, w, h}, {0, 0}, 0, WHITE);
  DrawRectangleLinesEx({ox - 2, oy - 2, w + 4, h + 4}, 2, Color{88, 98, 122, 255});
  auto P = [&](double wx, double wy) { return Vector2{(float)(ox + wx / TS * k), (float)(oy + wy / TS * k)}; };
  float dot = std::max(2.f, k * 0.9f);
  float t = (float)GetTime();

  if (big) {
    // Region names, larger areas first; a name that would overlap one already drawn is skipped.
    std::vector<const Region*> order;
    for (const auto& rg : REGIONS) order.push_back(&rg);
    auto area = [](const Region* r) { return (r->rect.x1 - r->rect.x0 + 1) * (r->rect.y1 - r->rect.y0 + 1); };
    std::stable_sort(order.begin(), order.end(), [&](auto* a, auto* b) { return area(a) > area(b); });
    std::vector<Rectangle> used;
    float size = std::max(14.f, k * 2.2f);
    for (const Region* rg : order) {
      Vector2 c = P((rg->rect.x0 + rg->rect.x1 + 1) / 2.0 * TS, (rg->rect.y0 + rg->rect.y1 + 1) / 2.0 * TS);
      TextStyle st{FontKind::Body, size, Color{255, 255, 255, 215}, Align::Center, 1.5f};
      float tw = measureText(rg->name, st).x;
      Rectangle box{c.x - tw / 2 - 4, c.y - 10, tw + 8, size + 4};
      if (std::any_of(used.begin(), used.end(), [&](const Rectangle& u) { return CheckCollisionRecs(u, box); })) continue;
      used.push_back(box);
      drawText(rg->name, c.x, c.y - 8, st);
    }
  }
  // landmarks
  Vector2 sh = P(world.shrineX * TS + TS / 2, world.shrineY * TS + TS / 2);
  DrawPoly(sh, 4, dot * 1.4f, 45, Color{159, 232, 255, 255});
  Vector2 to = P(totemX_, totemY_ - 20);
  DrawPoly(to, 4, dot * 1.3f, 0, rush_.active ? Color{255, 90, 120, 255} : Color{176, 120, 255, 255});
  for (const auto& c : chests_)
    if (!c.opened) DrawRectangleV({P(c.x, c.y).x - dot * 0.7f, P(c.x, c.y).y - dot * 0.7f}, {dot * 1.4f, dot * 1.4f}, Color{255, 208, 90, 255});
  for (const auto& b : bosses_)
    if (b->active && !b->dead) {
      Vector2 c = P(b->x, b->y - 20);
      DrawCircleV(c, dot * 1.3f, Color{20, 0, 0, 255});
      DrawCircleV(c, dot, b->engaged ? Color{255, 80, 80, 255} : Color{214, 60, 74, 255});
    }
  for (const auto& [id, b] : worldBosses_) {
    Vector2 c = P(b->x, b->y);
    DrawCircleV(c, dot * (2.2f + 0.4f * std::sin(t * 5)), Color{255, 59, 74, 200});
  }
  if (net_)
    for (const auto& [id, g] : net_->ghosts) DrawCircleV(P(g.x, g.y), dot, Color{127, 176, 255, 255});
  // the hero: an arrow pointing where they face
  const Dir& d = dirOf(player->facing);
  Vector2 c = P(player->x, player->y - 10);
  float a = (float)d.angle, s = dot * 2.2f;
  Vector2 tip{c.x + std::cos(a) * s, c.y + std::sin(a) * s};
  Vector2 l{c.x + std::cos(a + 2.5f) * s * 0.8f, c.y + std::sin(a + 2.5f) * s * 0.8f};
  Vector2 rr{c.x + std::cos(a - 2.5f) * s * 0.8f, c.y + std::sin(a - 2.5f) * s * 0.8f};
  DrawCircleV(c, s * 0.9f, Color{0, 0, 0, 140});
  DrawTriangle(tip, rr, l, WHITE);
  DrawTriangle(tip, l, rr, WHITE);
}

// ------------------------------------------------------------------ fx

void WorldScene::floatText(double x, double y, const std::string& text, Color color, float size) {
  texts_.push_back({text, x, y, y, 1, color, size, now});
}

void WorldScene::shockwave(double x, double y, double radius) {
  auto ring = std::make_shared<FxRing>();
  ring->x = x, ring->y = y, ring->radius = 10, ring->depth = 3;
  ring->stroke = rgb(0xffe0a0);
  ring->strokeWidth = 5;
  ring->tweens.add(&ring->scale, radius / 10, 380, now).curve = ease::cubicOut;
  ring->tweens.add(&ring->alpha, 0, 380, now).done = [ring] { ring->alive = false; };
  rings_.push_back(ring);
}

std::shared_ptr<FxRing> WorldScene::telegraph(double x, double y, double radius, double windupMs) {
  auto ring = std::make_shared<FxRing>();
  ring->x = x, ring->y = y, ring->radius = radius, ring->depth = 2;
  ring->fill = rgb(0xff3b3b);
  ring->fillAlpha = 0.12;
  ring->stroke = rgb(0xff5a5a);
  ring->strokeWidth = 3;
  ring->strokeAlpha = 0.8;
  ring->tweens.add(&ring->fillAlpha, 0.38, windupMs, now);
  rings_.push_back(ring);
  return ring;
}

std::shared_ptr<FxImage> WorldScene::addImage(const Texture2D& t, double x, double y) {
  auto img = std::make_shared<FxImage>();
  img->tex = &t;
  img->frameW = t.width;
  img->frameH = t.height;
  img->x = x, img->y = y;
  images_.push_back(img);
  return img;
}

void WorldScene::shake(double ms, double intensity) {
  // Trauma model (game-feel): hits add trauma, the offset is trauma^2 times smooth noise and it
  // decays in real time. The old Phaser-style call (duration, fraction of the view) maps onto it:
  // 0.012 of the view for 400 ms or more is a full-strength hit.
  double amount = std::clamp(intensity / 0.012, 0.0, 1.0) * std::clamp(ms / 400.0, 0.35, 1.0);
  if (trauma_ <= 0) shakeReal_ = GetTime();
  trauma_ = std::min(1.0, trauma_ + amount);
}

void WorldScene::hitStop(double ms) {
  // Local feel only: never in co-op (the server's clock keeps running) or in scripted tests.
  if (ms <= 0 || !S().settings.hitStop || (net_ && net_->online()) || S().bot.on || ttk_.active) return;
  double real = GetTime() * 1000;
  if (real < hitStopEnded_ + 150 && real >= hitStopUntil_) return;  // a short gap between stops, so kill chains don't crawl
  hitStopUntil_ = std::max(hitStopUntil_, real + std::min(ms, 150.0));
  hitStopEnded_ = hitStopUntil_;
}

void WorldScene::flash(double ms, Color c) {
  double real = GetTime() * 1000;
  bool bright = c.r + c.g + c.b > 60;  // fades to black are not flashes
  if (bright) {
    // WCAG 2.3.1: at most three bright flashes a second; "reduce flashing" turns them into a faint tint.
    if (real < flashUntil_ - flashDur_ + 333 && flashColor_.r + flashColor_.g + flashColor_.b > 60) return;
    if (S().settings.reduceFlash) c.a = 70;
    else c.a = 200;
  }
  flashUntil_ = real + ms;  // real time: a paused scene must not stay faded
  flashDur_ = ms;
  flashColor_ = c;
}

void WorldScene::levelUpFx() {
  Player& p = *player;
  burst(Burst::Spark, p.x, p.y - 40, 40, 0xffe08a);
  floatText(p.x, p.y - 96, "LEVEL UP!", rgb(0xffe08a), 38);
  flash(260, Color{255, 236, 170, 255});
}

void WorldScene::updateCamera() {
  double W = world.width * TS, H = world.height * TS;
  // Look-ahead (camera-systems): lead a little toward where the hero is heading, eased so turns don't whip.
  double sp = std::hypot(player->vx, player->vy);
  double goalX = 0, goalY = 0;
  if (sp > 20 && player->mode == "move") goalX = player->vx / sp * 56, goalY = player->vy / sp * 36;
  double kl = 1 - std::exp(-2.5 * dtMs / 1000.0);
  leadX_ += (goalX - leadX_) * kl;
  leadY_ += (goalY - leadY_) * kl;
  double tx = clampd(player->x + leadX_ - VIEW_W / 2.0, 0, W - VIEW_W);
  double ty = clampd(player->y + leadY_ - 38 - VIEW_H / 2.0, 0, H - VIEW_H);
  double k = 1 - std::pow(1 - 0.14, dtMs / (1000.0 / 60));
  camX_ += (tx - camX_) * k;
  camY_ += (ty - camY_) * k;
  // Shake: decays on the real clock so it settles even while the world is frozen by a hit-stop.
  double real = GetTime();
  double rdt = std::clamp(real - shakeReal_, 0.0, 0.1);
  shakeReal_ = real;
  trauma_ = std::max(0.0, trauma_ - 1.5 * rdt);
  double strength = std::clamp(S().settings.shake, 0.0, 1.0);
  if (trauma_ > 0 && strength > 0) {
    shakeT_ += rdt * 30;
    double amt = trauma_ * trauma_ * strength;
    shakeOffset_ = {(float)(std::sin(shakeT_ * 1.7) * 0.016 * VIEW_W * amt + std::sin(shakeT_ * 4.1) * 3 * amt),
                    (float)(std::sin(shakeT_ * 2.3) * 0.016 * VIEW_H * amt + std::sin(shakeT_ * 3.7) * 3 * amt)};
  } else {
    shakeOffset_ = {0, 0};
  }
}

// ------------------------------------------------------------------ drawing

void WorldScene::draw() {
  ClearBackground(rgb(0x0b0d12));
  Camera2D cam{};
  cam.target = {(float)std::round(camX_ + shakeOffset_.x), (float)std::round(camY_ + shakeOffset_.y)};
  cam.zoom = 1;
  BeginMode2D(cam);

  // terrain
  const Texture2D& tiles = assets::tex("assets/generated/tiles.png");
  int x0 = std::max(0, (int)std::floor(cam.target.x / TS)), x1 = std::min(world.width - 1, (int)((cam.target.x + VIEW_W) / TS));
  int y0 = std::max(0, (int)std::floor(cam.target.y / TS)), y1 = std::min(world.height - 1, (int)((cam.target.y + VIEW_H) / TS));
  for (int ty = y0; ty <= y1; ty++) {
    for (int tx = x0; tx <= x1; tx++) {
      int id = world.ids[ty][tx];
      Rectangle src{(float)(id % TILESET_COLUMNS * TILE_SIZE), (float)(id / TILESET_COLUMNS * TILE_SIZE), (float)TILE_SIZE, (float)TILE_SIZE};
      DrawTextureRec(tiles, src, {(float)(tx * TS), (float)(ty * TS)}, WHITE);
    }
  }

  // everything else, sorted by depth (y for things standing on the ground)
  struct Item { double depth; int seq; std::function<void()> fn; };
  std::vector<Item> items;
  int seq = 0;
  auto add = [&](double depth, std::function<void()> fn) { items.push_back({depth, seq++, std::move(fn)}); };
  double viewL = cam.target.x - 200, viewR = cam.target.x + VIEW_W + 200, viewT = cam.target.y - 200, viewB = cam.target.y + VIEW_H + 300;
  auto visible = [&](double x, double y) { return x > viewL && x < viewR && y > viewT && y < viewB; };

  Player& p = *player;
  add(1, [&p] {
    const Texture2D& t = assets::sprite("shadow");
    drawFrame(t, 0, t.width, t.height, (float)p.x, (float)(p.y - 2), 0.5f, 0.5f, 0.9f, 0.9f, 0, WHITE);
  });
  add(p.y, [&p] { p.draw(true, false); });
  add(p.y + 0.5, [&p] { p.draw(false, true); });

  for (auto& r : rings_) {
    auto ring = r;
    add(ring->depth, [ring] {
      float rad = (float)(ring->radius * ring->scale);
      if (ring->fillAlpha > 0) DrawCircleV({(float)ring->x, (float)ring->y}, rad, withAlpha(ring->fill, (float)(ring->fillAlpha * ring->alpha)));
      if (ring->strokeWidth > 0)
        DrawRing({(float)ring->x, (float)ring->y}, rad - (float)ring->strokeWidth / 2, rad + (float)ring->strokeWidth / 2, 0, 360, 64,
                 withAlpha(ring->stroke, (float)(ring->strokeAlpha * ring->alpha)));
    });
  }
  {
    double n = now;
    bool active = rush_.active;
    double tx = totemX_, ty = totemY_;
    add(1, [tx, ty] {
      const Texture2D& t = assets::sprite("shadow");
      drawFrame(t, 0, t.width, t.height, (float)tx, (float)(ty - 2), 0.5f, 0.5f, 1.2f, 1.2f, 0, WHITE);
    });
    add(ty, [tx, ty, n, active] {
      int fr = active ? 1 : (int)std::floor(n / 600) % 2;
      drawFrame(assets::sprite("totem"), fr, 48, 72, (float)tx, (float)ty, 0.5f, 1, 1, 1, 0, WHITE);
      if (active) {
        float r = 30 + 4 * (float)std::sin(n / 150);
        DrawRing({(float)tx, (float)(ty - 36)}, r - 1.5f, r + 1.5f, 0, 360, 40, Color{176, 120, 255, 140});
      }
    });
  }
  if (p.charging || p.mode == "channel") {
    add(2, [&p, this] {
      if (p.charging) {
        float lv = (float)p.chargeLevel;
        Color c = p.chargeFull ? Color{255, 224, 138, 255} : Color{255, 255, 255, 255};
        float r = 22 + 18 * lv + (p.chargeFull ? 2 * (float)std::sin(now / 60) : 0);
        DrawRing({(float)p.x, (float)(p.y - 4)}, r - 2, r + 1, 0, 360 * lv, 48, withAlpha(c, 0.85f));
      } else {
        float k = (float)clampd(1 - (p.modeUntil - now) / RECALL_CHANNEL_MS, 0, 1);
        DrawRing({(float)p.x, (float)(p.y - 4)}, 30, 34, 0, 360 * k, 48, Color{159, 232, 255, 220});
      }
    });
  }
  for (auto& c : chests_) {
    if (!visible(c.x, c.y)) continue;
    Chest* cp = &c;
    add(c.y - TS / 2 + TS - 4, [cp] { cp->draw(); });
  }
  for (auto& m : monsters_) {
    if (!m->active || (!visible(m->x, m->y) && !m->isBoss)) continue;
    Enemy* e = m.get();
    add(1, [e] {
      Color c = withAlpha(WHITE, (float)e->alpha);
      const Texture2D& t = assets::sprite("shadow");
      drawFrame(t, 0, t.width, t.height, (float)e->x, (float)(e->y + e->hover - 2), 0.5f, 0.5f, (float)e->shadowSX, (float)e->shadowSY, 0, c);
    });
    double n = now;
    add(e->y + e->hover, [e, n] { e->draw(n); });
  }
  for (auto& it : pickups_) {
    if (!visible(it->x, it->y)) continue;
    Pickup* pk = it.get();
    add(pk->y, [pk] { pk->draw(); });
  }
  auto drawWorldBoss = [&](WorldBossView* b) {
    double n = now;
    add(1, [b] {
      const Texture2D& t = assets::sprite("shadow");
      drawFrame(t, 0, t.width, t.height, (float)b->x, (float)(b->y - 4), 0.5f, 0.5f, 6, 3, 0, withAlpha(WHITE, (float)b->alpha));
    });
    add(b->y, [b, n] { b->draw(n); });
    if (b->shield && !b->dead)
      add(b->y + 1, [b, n] {
        float r = 85 * (float)(1 + std::sin(n / 200) * 0.03);
        Vector2 c{(float)b->x, (float)(b->y - 70)};
        DrawCircleV(c, r, withAlpha(rgb(0x6ff5ff), 0.08f));
        DrawRing(c, r - 1.5f, r + 1.5f, 0, 360, 64, withAlpha(rgb(0x9ff8ff), 0.7f));
      });
    add(b->y + 2, [b] {
      TextStyle st{FontKind::Body, 20, withAlpha(rgb(0xffd0d4), (float)b->alpha), Align::Center, 2};
      drawText(b->def->name, (float)b->x, (float)(b->y - 144 - 6 - 20), st);
    });
  };
  for (auto& [id, b] : worldBosses_) drawWorldBoss(b.get());
  for (auto& b : fading_) drawWorldBoss(b.get());

  if (net_) {
    for (auto& [id, g] : net_->ghosts) {
      Ghost* gp = &g;
      // older clients send no body: theirs follows the Class
      const Character& gc = heroCharacter(g.characterId, bodyOption(g.body) ? g.body : g.cls);
      add(g.y, [gp, &gc] {
        int fr = gc.sprite.rows.count(gp->dir) ? gc.sprite.rows.at(gp->dir) : 0;
        if (gp->moving) fr += (int)std::floor(gp->animClock * 10 / 1000) % gc.sprite.framesPerDir;
        drawFrame(assets::tex(gc.sprite.url), fr, gc.sprite.frameWidth, gc.sprite.frameHeight, (float)gp->x, (float)gp->y, 0.5f, 1,
                  (float)gc.sprite.scale, (float)gc.sprite.scale, 0, withAlpha(WHITE, gp->dead ? 0.35f : 0.8f));
      });
      add(100001, [gp, &gc] {
        TextStyle st{FontKind::Body, 18, rgb(0xcfe3ff), Align::Center, 1.5f};
        drawText(gp->name + " · Lv." + std::to_string(gp->level), (float)gp->x,
                 (float)(gp->y - gc.sprite.frameHeight * gc.sprite.scale - 2 - 18), st);
      });
    }
  }

  for (auto& i : images_) {
    FxImage* img = i.get();
    add(img->depth, [img] {
      float sy = (float)(img->scaleY > 0 ? img->scaleY : img->scale);
      drawFrame(*img->tex, img->frame, img->frameW, img->frameH, (float)img->x, (float)img->y, (float)img->ox, (float)img->oy,
                (float)img->scale, sy, (float)img->rotation, withAlpha(img->tint, (float)img->alpha), img->flipX);
    });
  }
  add(FX_DEPTH, [this] {
    for (auto& s : shots_) s.draw();
    for (auto& b : bolts_) b.draw();
  });
  add(FX_DEPTH + 5, [this] { particles_.draw(); });
  add(FX_DEPTH + 10, [this] {
    for (auto& t : texts_) {
      TextStyle st{FontKind::Body, t.size, withAlpha(t.color, (float)t.alpha), Align::Center, 2, 0, withAlpha(BLACK, (float)t.alpha)};
      drawText(t.text, (float)t.x, (float)(t.y - t.size / 2), st);
    }
  });

  std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.depth < b.depth; });
  for (auto& it : items) it.fn();
  EndMode2D();

  double real = GetTime() * 1000;
  if (real < flashUntil_) {
    float a = (float)((flashUntil_ - real) / flashDur_) * (flashColor_.a / 255.0f);
    DrawRectangle(0, 0, VIEW_W, VIEW_H, withAlpha(flashColor_, a));
  }
}

// ------------------------------------------------------------------ elements and statuses (phase 4)

static bool listHas(const std::string& list, const char* id) {
  size_t start = 0;
  while (start <= list.size()) {
    size_t end = list.find(',', start);
    if (end == std::string::npos) end = list.size();
    if (list.compare(start, end - start, id) == 0) return true;
    start = end + 1;
  }
  return false;
}

double WorldScene::affinity(const Enemy* e, int element) const {
  if (!e || element < 0) return 1;
  const char* id = elementId((El)element);
  if (listHas(e->def.weak, id)) return 1.3;
  if (listHas(e->def.resist, id)) return 0.7;
  return 1;
}

void WorldScene::reactionHit(Enemy* e, double amount, int element, uint32_t color) {
  if (!e || e->dead || amount <= 0) return;
  (void)color;
  reactionElement_ = element;
  damageEnemy(Target{e, nullptr}, amount, DamageSource::Reaction, e->x, e->y, 0, 0);
}

void WorldScene::addDot(Enemy* e, double total, double ms, int element, uint32_t color) {
  int ticks = std::max(1, (int)std::round(ms / 500));
  e->dots.push_back({total / ticks, now + ms, now + 500, color, element});
}

void WorldScene::applyControl(Enemy* e, const std::string& status, double ms, double buildAmount) {
  double rb = stats["reactBonus"];
  ms *= 1 + rb;
  if (!e->isBoss) {
    e->statusUntil[status] = std::max(e->statusUntil[status], now + ms);
    if (status == "freeze" || status == "stun" || status == "root") e->setVelocity(0, 0);
    return;
  }
  // Bosses: the status fills a bar; a full bar triggers it and hardens the next one (x1.5 for 30 s).
  double need = 100 * (now < e->buildupHardUntil[status] ? 1.5 : 1);
  double& bar = e->buildup[status];
  bar += buildAmount * (1 + rb);
  if (bar < need) return;
  bar = 0;
  e->buildupHardUntil[status] = now + 30000;
  if (status == "stun") {
    // Interrupt and heavy Poise damage instead of a long stun.
    e->addPoise(e->def.poise * 0.5, now);
    e->staggerUntil = std::max(e->staggerUntil, now + 600);
    floatText(e->x, e->y - e->displayH() - 44, "INTERRUPT", rgb(0xf0e070), 26);
  } else {
    e->statusUntil[status] = now + std::min(ms, 1500.0);
    e->setVelocity(0, 0);
    floatText(e->x, e->y - e->displayH() - 44, status == "freeze" ? "FROZEN" : "ROOTED", rgb(0xaee8ff), 26);
  }
}

void WorldScene::applyReaction(Enemy* e, const Reaction& r, El trigger, El aura) {
  double rb = stats["reactBonus"];
  double base = std::max(stats["atk"], stats["matk"] * stats["magic"]) * (1 + rb) *
                (elemSet4(trigger) || elemSet4(aura) ? 1.2 : 1);
  double top = e->y - e->displayH() - 40;
  floatText(e->x, top, r.name, rgb(r.color), 26);
  burst(Burst::Spark, e->x, e->y - e->displayH() / 2, 14, r.color);
  // Element Shards (phase 6): a reaction sometimes crystallises one of the triggering element
  if (trigger != Physical && e->def.level > 0 && rnd() < 0.05) A::addMat(std::string("shard_") + elementId(trigger));
  El aspect = trigger == Light || trigger == Dark ? trigger : aura;
  const std::string& flavour = heroEls.native == aspect ? heroEls.nativeFlavour : heroEls.subFlavour;
  if (S().dev) logDamage("reaction:" + r.id + " [" + elementName(aura) + "<-" + elementName(trigger) + "]", base, 1, 1, 0, 1, 1, r.value, 0);

  if (r.id == "magma") {
    e->statusUntil["burn"] = now + 4000;
    addDot(e, base * r.value, 4000, Fire, r.color);
  } else if (r.id == "scorch") {
    e->statusUntil["burn"] = now + 5000;
    addDot(e, base * r.value * 5, 5000, Fire, r.color);
    // spreads to the 2 nearest foes
    std::vector<std::pair<double, Enemy*>> near;
    for (auto& o : monsters_)
      if (o.get() != e && o->active && !o->dead && dist(o->x, o->y, e->x, e->y) < 200)
        near.push_back({dist(o->x, o->y, e->x, e->y), o.get()});
    std::sort(near.begin(), near.end(), [](auto& a, auto& b) { return a.first < b.first; });
    for (size_t i = 0; i < near.size() && i < 2; i++) {
      near[i].second->statusUntil["burn"] = now + 5000;
      addDot(near[i].second, base * r.value * 5, 5000, Fire, r.color);
    }
  } else if (r.id == "tempest") {
    e->statusUntil["shock"] = now + 2000;
    reactionHit(e, base * r.value, Lightning, r.color);
    int jumps = 0;
    for (auto& o : monsters_) {
      if (jumps >= 4) break;
      if (o.get() == e || !o->active || o->dead || dist(o->x, o->y, e->x, e->y) > 220) continue;
      jumps++;
      burst(Burst::Spark, o->x, o->y - o->displayH() / 2, 8, r.color);
      o->statusUntil["shock"] = now + 2000;
      reactionHit(o.get(), base * r.value, Lightning, r.color);
    }
  } else if (r.id == "blast") {
    auto self = e->shared_from_this();
    auto ring = telegraph(e->x, e->y - 10, 60, 1000);
    timers.after(now, 1000, [this, self, ring, amount = base * r.value, c = r.color] {
      ring->alive = false;
      if (self->dead || !self->active) return;
      shake(100, 0.006);
      self->statusUntil["break"] = now + 6000;
      self->defDownPct = 0.2;
      reactionHit(self.get(), amount, Earth, c);
    });
  } else if (r.id == "frost") {
    e->statusUntil["chill"] = now + 4000;
    e->slowPct = std::max(e->slowPct, 0.3);
    if (now > e->frostUntil) e->frostStacks = 0;
    e->frostStacks++;
    e->frostUntil = now + 4000;
    if (e->frostStacks >= 3) {
      e->frostStacks = 0;
      applyControl(e, "freeze", 1500, 50);
    }
  } else if (r.id == "verdant") {
    applyControl(e, "root", 2000, 40);
    A::heal(std::round(base * r.value));
    floatText(player->x, player->y - 100, "+" + fmtInt(base * r.value), rgb(0x7ee07a), 22);
  } else if (r.id == "magnet") {
    for (auto& o : monsters_) {
      if (o.get() == e || !o->active || o->dead || o->isBoss) continue;
      double d = dist(o->x, o->y, e->x, e->y);
      if (d > 220 || d < 20) continue;
      double a = angleTo(o->x, o->y, e->x, e->y);
      o->setVelocity(std::cos(a) * d * 2.5, std::sin(a) * d * 2.5);
      o->staggerUntil = now + 400;
    }
    applyControl(e, "root", 600, 20);
    reactionHit(e, base * r.value, Wind, r.color);
  } else if (r.id == "static") {
    applyControl(e, "stun", e->isBoss ? 300 : 800, 50);
    A::heroBuff("haste", 5000);
  } else if (r.id == "radiant") {
    double amt = base * (r.value + (flavour == "astral" ? 0.4 : 0));
    reactionHit(e, amt, Light, r.color);
    if (flavour == "divinity") A::heal(std::round(amt * 0.5));
    if (flavour == "yang") A::heroBuff("attackup", 5000);
  } else if (r.id == "corrupt") {
    e->statusUntil["curse"] = now + 4000;
    addDot(e, base * r.value, 4000, Dark, r.color);
    if (flavour == "void") e->statusUntil["resdown"] = now + 6000, e->resDownPct = 0.15;
    if (flavour == "blood") A::heal(std::round(base * r.value * 0.3));
    if (flavour == "yin") e->statusUntil["slow"] = now + 4000, e->slowPct = std::max(e->slowPct, 0.2);
  } else if (r.id == "twilight") {
    flash(160, rgb(r.color));
    reactionHit(e, base * r.value, Dark, r.color);
  } else if (r.id == "shatter") {
    e->statusUntil.erase("freeze");
    reactionHit(e, base * r.value, Physical, r.color);
  }
}

void WorldScene::tickStatuses(Enemy* e) {
  for (size_t i = 0; i < e->dots.size();) {
    auto& d = e->dots[i];
    if (now >= d.next) {
      d.next += 500;
      Enemy::Dot copy = d;
      reactionHit(e, copy.perTick, copy.element, copy.color);
      if (e->dead) return;
    }
    if (now >= e->dots[i].until) e->dots.erase(e->dots.begin() + i);
    else i++;
  }
  if (!e->has("chill", now) && !e->has("slow", now)) e->slowPct = 0;
}

void WorldScene::heroStatusFrom(int element) {
  if (rnd() > 0.35) return;
  switch (element) {
    case Fire: A::heroBuff("burn", 3000); break;
    case Water: A::heroBuff("chill", 3000); break;
    case Earth: A::heroBuff("slow", 2000); break;
    case Dark: A::heroBuff("weaken", 5000); break;
    default: break;
  }
}

void WorldScene::spawnDummy() {
  auto d = spawnMonster("dummy", player->x + 110, player->y, "test");
  A::toast("Training dummy", "info", "", "F3 / F4 cycle Main / Sub element, F5 runs every reaction.");
  (void)d;
}

void WorldScene::devCycleElement(bool sub) {
  int& v = sub ? devSub : devNative;
  if (v < -1) v = sub ? -1 : 0;
  else v = v + 1 >= EL_COUNT ? (sub ? -1 : 0) : v + 1;
  heroEls = heroElements(S().hero.build);
  A::toast(std::string("Test elements: ") + elementName(heroEls.native) + " + " +
           (heroEls.sub != NoEl ? elementName(heroEls.sub) : heroEls.resonance > 0 ? "resonance" : "none"));
}

void WorldScene::reactionSelfTest() {
  auto d = spawnMonster("dummy", player->x + 140, player->y + 60, "test");
  int savedN = devNative, savedS = devSub;
  for (int a = 0; a < EL_COUNT; a++)
    for (int b = -1; b < EL_COUNT; b++) {
      devNative = a, devSub = b;
      heroEls = heroElements(S().hero.build);
      d->aura = -1, d->reactReadyAt = 0, d->twilightReadyAt = 0, d->statusUntil.clear(), d->frostStacks = 0;
      for (int k = 0; k < 4; k++) {  // a few hits: aura, then reactions (and frost stacks to a freeze)
        d->reactReadyAt = 0;
        damageEnemy(Target{d.get(), nullptr}, stats["atk"], DamageSource::Melee, player->x, player->y, 0, 0);
      }
      if (d->has("freeze", now)) {
        devNative = Physical, devSub = -1;
        heroEls = heroElements(S().hero.build);
        d->reactReadyAt = 0;
        damageEnemy(Target{d.get(), nullptr}, stats["atk"], DamageSource::Melee, player->x, player->y, 0, 0);
      }
    }
  devNative = savedN, devSub = savedS;
  heroEls = heroElements(S().hero.build);
  A::toast("Reaction self-test done", "info", "", "See damage_log.csv");
}

bool WorldScene::elemSet4(int element) const {
  if (element <= 0) return false;
  for (auto& sd : itemData().sets)
    if (sd.family == "elemental" && sd.element == elementId((El)element)) return stats.has("set4:" + sd.id);
  return false;
}

// ------------------------------------------------------------------ time-to-kill test (phase 7)

void WorldScene::startTtkTest(const std::string& job) {
  ttk_ = {};
  ttk_.active = true;
  ttk_.job = job;
  static const std::vector<std::pair<std::string, std::string>> TYPES = {
      {"brute", "brute"},   {"cutthroat", "skirmisher"}, {"acolyte", "caster"},  {"lantern", "summoner"},
      {"mender", "healer"}, {"plague", "disruptor"},     {"boneimp", "minion"}};
  for (int L : {1, 25, 50, 100}) {
    for (auto& [type, roleId] : TYPES) ttk_.cases.push_back({L, type, roleId, false, false, role(roleId).ttk});
    ttk_.cases.push_back({L, "brute", "elite brute", true, false, role("brute").ttk * ELITE_HP});
    ttk_.cases.push_back({L, "brute", "boss", false, true, role("boss").ttk});
  }
  ttk_.rows.push_back(
      "job,level,target,role_ttk_s,measured_s,in_range,enemy_hp,enemy_def,hero_hp,hero_atk,hero_matk,hit_pct_of_hero_hp,timeout");
  // clear the area: the test runs alone
  for (auto& m : monsters_)
    if (!m->isBoss) m->active = false;
  ttk_.nextAt = now + 500;
}

static constexpr double BALANCE_DPS_SECS = 40, BALANCE_SURV_SECS = 80;

void WorldScene::startBalanceTest(int level, const std::string& only) {
  ttk_ = {};
  ttk_.active = true, ttk_.balance = true;
  ttk_.job = "balance_" + std::to_string(level);
  for (auto& jb : jobs().jobs) {
    if (!only.empty() && jb.id != only) continue;
    TtkCase d{level, "brute", "damage", false, false, BALANCE_DPS_SECS, "dps", jb.id};
    TtkCase v{level, "brute", "survival", false, false, BALANCE_SURV_SECS, "surv", jb.id};
    ttk_.cases.push_back(d), ttk_.cases.push_back(v);
  }
  for (auto& m : monsters_)
    if (!m->isBoss) m->active = false;
  ttk_.nextAt = now + 500;
}

void WorldScene::ttkStep() {
  auto& t = ttk_;
  if (t.idx >= t.cases.size()) return;
  auto e = t.target.lock();
  const TtkCase& c = t.cases[t.idx];
  if (c.kind != "ttk" && e && e->active) {  // balance case: runs for a fixed time
    auto& s = S();
    if (c.kind == "surv") {
      // A brute-sized hit every 1.1 s (just past the hero's 1 s grace after a hit), physical and Fire in turn,
      // through the full hit order (dodge, block, Defense or Resistance, barrier). Count what got through,
      // then top the hero up so it never dies.
      Stats st = A::getStats();
      if (now >= t.nextHit) {
        t.nextHit = now + 1100;
        t.hits++;
        player->hurt(*this, t.hitAtk, player->x, player->y + 1, c.level, t.hits % 2 ? Physical : Fire);
        player->setVelocity(0, 0);
      }
      if (s.hero.hp < t.lastHp) t.taken += t.lastHp - s.hero.hp;
      s.hero.hp = st["maxHp"], t.lastHp = s.hero.hp;
      S().ultGauge = 0;
    }
    if (now - t.spawnedAt < c.target * 1000) return;
    double secs = (now - t.spawnedAt) / 1000;
    Stats st = A::getStats();
    if (c.kind == "dps") {
      t.dps[c.job] = (e->maxHp - e->hp) / secs;
    } else {
      double perSec = t.taken / secs;
      t.surv[c.job] = perSec > 0 ? st["maxHp"] / perSec : 9999;  // seconds to die under that stream
    }
    std::printf("BALANCE %s %s %.1f\n", c.job.c_str(), c.kind.c_str(), c.kind == "dps" ? t.dps[c.job] : t.surv[c.job]);
    std::fflush(stdout);
    e->active = false;
    if (auto e2 = t.target2.lock()) e2->active = false;
    t.target.reset(), t.target2.reset();
    t.idx++;
    t.nextAt = now + 300;
    if (t.idx >= t.cases.size()) balanceFinish();
    return;
  }
  if (e && e->active && !e->dead) {
    if (now - t.spawnedAt > c.target * 5 * 1000) {  // give up at 5x the target
      e->active = false;
      ttkFinish((now - t.spawnedAt) / 1000, true);
    }
    return;
  }
  if (now < t.nextAt) return;
  auto& s = S();
  if (t.balance) {
    if (t.job != c.job || t.level != c.level) {
      referenceLoadout(s, c.job, c.level);
      A::refreshKit();
      t.level = c.level;
    }
    t.job = c.job;
  } else if (t.level != c.level) {
    referenceLoadout(s, t.job, c.level);
    t.level = c.level;
  }
  Stats st = A::getStats();
  s.hero.hp = st["maxHp"], s.hero.mp = st["maxMp"];
  S().ultGauge = 0;
  if (t.balance) {
    s.heroStatus = {};
    player->ch = &heroCharacter(s);
    bool rangedHero = st["hasWeapon"] > 0 ? st["weaponRanged"] > 0 : player->ch->rangedBasic;
    double avgDef = std::round(averageHero().at("def") * levelCurve(c.level));
    auto spawnAt = [&](const std::string& type, double x, bool attacks) {
      MonsterDef d = monsterAt(type, c.level);
      d.hp = 1e10, d.def = avgDef, d.poise = 1e9;
      if (!attacks) d.atk = 0;
      d.drops = Drops{};
      d.element = "";
      auto m = std::make_shared<Monster>(*this, x, player->y, type, attacks ? "balance" : "test", d);
      m->immovable = true;
      m->aimX = m->x, m->aimY = m->y;
      monsters_.push_back(m);
      return m;
    };
    if (c.kind == "dps") {
      auto m = spawnAt("brute", player->x + (rangedHero ? 170 : 62), false);
      if (!rangedHero) m->x = player->x + 36 + m->displayW() * 0.3;
      t.target = m;
    } else {
      auto m = spawnAt("brute", player->x + 90, false);  // the scripted attacker (it stands; the test deals its hits)
      t.target = m;
      t.hitAtk = monsterAt("brute", c.level).atk;
      t.taken = 0, t.lastHp = s.hero.hp, t.hits = 0, t.nextHit = now + 200;
      s.hero.barrier = 0;
    }
    t.spawnedAt = now;
    return;
  }
  // the target stands just in front of the hero (casters: a little further), facing right
  bool ranged = st["hasWeapon"] > 0 ? st["weaponRanged"] > 0 : player->ch->rangedBasic;
  double tx = player->x + (ranged ? 170 : 62), ty = player->y;
  MonsterDef d = monsterAt(c.type, c.level, c.elite);
  if (c.boss) {
    MonsterDef b = bossAt("golem", c.level, 0);
    d.hp = b.hp, d.def = b.def, d.atk = b.atk, d.level = b.level, d.poise = b.poise, d.role = "boss";
  }
  auto m = std::make_shared<Monster>(*this, tx, ty, c.type, "test", d);
  if (c.boss) {
    m->scale = 2;
    m->bodyDX *= 2, m->bodyDY *= 2, m->bodyW *= 2, m->bodyH *= 2;
  }
  if (!ranged) m->x = player->x + 36 + m->displayW() * 0.3;  // within reach, edge to edge
  m->immovable = true;
  m->aimX = m->x, m->aimY = m->y;
  monsters_.push_back(m);
  t.target = m;
  t.spawnedAt = now;
}

void WorldScene::ttkKilled(Enemy* e) {
  auto t = ttk_.target.lock();
  if (t && t.get() == e) ttkFinish((now - ttk_.spawnedAt) / 1000, false);
}

void WorldScene::ttkFinish(double secs, bool timeout) {
  auto& t = ttk_;
  const TtkCase& c = t.cases[t.idx];
  Stats st = A::getStats();
  auto e = t.target.lock();
  double hp = e ? e->maxHp : 0, def = e ? e->def.def : 0, atk = e ? e->def.atk : 0;
  double hitPct = st["maxHp"] > 0 ? atk * mitigation(st["def"], c.level) / st["maxHp"] * 100 : 0;
  double lo = 2, hi = 4;  // core systems doc: normal enemies 2-4 s, Elites 15-25 s, bosses 2-4 min
  if (c.elite) lo = 15, hi = 25;
  if (c.boss) lo = 120, hi = 240;
  char buf[400];
  std::snprintf(buf, sizeof buf, "%s,%d,%s,%.1f,%.2f,%s,%.0f,%.0f,%.0f,%.0f,%.0f,%.1f,%s", t.job.c_str(), c.level, c.label.c_str(),
                c.target, secs, secs >= lo && secs <= hi ? "yes" : "no", hp, def, st["maxHp"], st["atk"], st["matk"], hitPct,
                timeout ? "yes" : "no");
  t.rows.push_back(buf);
  std::printf("TTK %s\n", buf);
  std::fflush(stdout);
  t.target.reset();
  t.idx++;
  t.nextAt = now + 300;
  if (t.idx >= t.cases.size()) {
    std::ofstream f(A::saveDir() + "/ttk_" + t.job + ".csv");
    for (auto& r : t.rows) f << r << "\n";
    t.active = false;
    t.done = true;
  }
}

void WorldScene::balanceFinish() {
  auto& t = ttk_;
  double avgD = 0, avgS = 0;
  for (auto& [j, v] : t.dps) avgD += v / t.dps.size();
  for (auto& [j, v] : t.surv) avgS += v / t.surv.size();
  std::map<std::string, std::vector<std::string>> byClass;
  for (auto& jb : jobs().jobs) byClass[jobClass(jb.id)].push_back(jb.id);
  std::vector<std::string> rows = {"job,class,hidden,dps,damage_index,damage_target,survival_s,survival_index,survival_target"};
  int L = t.cases.empty() ? 100 : t.cases[0].level;
  for (auto& jb : jobs().jobs) {
    if (!t.dps.count(jb.id)) continue;
    auto tg = balance::classTarget(jobClass(jb.id));
    char buf[300];
    std::snprintf(buf, sizeof buf, "%s,%s,%s,%.0f,%.3f,%.2f,%.2f,%.3f,%.2f", jb.id.c_str(), jobClass(jb.id).c_str(),
                  jb.hidden ? "yes" : "no", t.dps[jb.id], t.dps[jb.id] / avgD, tg.first, t.surv[jb.id], t.surv[jb.id] / avgS,
                  tg.second);
    rows.push_back(buf);
  }
  rows.push_back("");
  rows.push_back("class,jobs,damage_index,damage_target,damage_off_pct,survival_index,survival_target,survival_off_pct,pass");
  bool all = true;
  for (auto& [cls, ids] : byClass) {
    double d = 0, v = 0;
    int n = 0;
    for (auto& id : ids) n += t.dps.count(id);
    if (!n) continue;
    for (auto& id : ids)
      if (t.dps.count(id)) d += t.dps[id] / avgD / n, v += t.surv[id] / avgS / n;
    auto tg = balance::classTarget(cls);
    double offD = (d / tg.first - 1) * 100, offS = (v / tg.second - 1) * 100;
    bool pass = std::abs(offD) <= 10 && std::abs(offS) <= 10;
    all = all && pass;
    char buf[300];
    std::snprintf(buf, sizeof buf, "%s,%d,%.3f,%.2f,%+.1f,%.3f,%.2f,%+.1f,%s", cls.c_str(), n, d, tg.first, offD, v,
                  tg.second, offS, pass ? "yes" : "no");
    rows.push_back(buf);
    std::printf("BALANCE class %s\n", buf);
  }
  char buf[200];
  std::snprintf(buf, sizeof buf, "average dps %.0f vs reference %.0f (x%.2f); average survival %.1f s; level %d; %s", avgD,
                refDps(L, averageHero().at("def") * levelCurve(L)), avgD / refDps(L, averageHero().at("def") * levelCurve(L)), avgS, L,
                all ? "ALL CLASSES PASS" : "SOME CLASSES FAIL");
  rows.push_back(buf);
  std::printf("BALANCE %s\n", buf);
  std::fflush(stdout);
  std::ofstream f(A::saveDir() + "/" + t.job.substr(0, 0) + "balance_" + std::to_string(L) + ".csv");
  for (auto& r : rows) f << r << "\n";
  t.active = false;
  t.done = true;
}

PlayerInput WorldScene::ttkInput() {
  PlayerInput in{};
  if (ttk_.idx < ttk_.cases.size() && ttk_.cases[ttk_.idx].kind == "surv") return in;  // survival: stand and take it
  player->facing = "right";
  in.attackPressed = true;
  in.special = S().hero.mp >= player->ch->special.mpCost;  // skills whenever they are ready and MP allows
  in.ultimate = S().ultGauge >= 100;
  return in;
}

// ------------------------------------------------------------------ --bot (phase 9 co-op test)

PlayerInput WorldScene::botInput() {
  PlayerInput in{};
  auto& s = S();
  auto& bot = s.bot;
  const WorldBossDef& eclipse = *worldBossDef("eclipse");
  double siteX = eclipse.siteX * TS + TS / 2, siteY = eclipse.siteY * TS + TS / 2;
  if (!bot.warped) {  // start beside the Eclipse Titan's site
    bot.warped = true;
    player->x = siteX + between(-160, 160), player->y = siteY + 240 + between(-40, 40);
    camX_ = clampd(player->x - VIEW_W / 2.0, 0, world.width * TS - VIEW_W);
    camY_ = clampd(player->y - 38 - VIEW_H / 2.0, 0, world.height * TS - VIEW_H);
  }
  if (!net_ || !net_->online()) return in;
  // party: the lead invites everyone; the others accept
  if (bot.lead && now >= bot.nextInvite && net_->party.members.size() < (size_t)coop::PARTY_MAX) {
    bot.nextInvite = now + 2000;
    for (auto& [id, g] : net_->ghosts)
      if (!(net_->party.id && g.party == net_->party.id)) net_->invite(id);
  }
  for (auto [from, name] : std::map<std::string, std::string>(net_->invites)) net_->answerInvite(from, true);
  for (auto [from, name] : std::map<std::string, std::string>(net_->tradeAsks)) net_->answerTrade(from, true);
  if (net_->trade.open && net_->trade.myGold == 0) {  // the bot offers its first item (if it can) and 10 gold
    json items = json::array();
    if (!s.pack.empty() && A::tradeBlockFor(s.pack.front(), net_->trade.withLevel, net_->trade.withUid).empty())
      items.push_back(itemToJson(s.pack.front()));
    s.wallet["gold"] = std::max(s.wallet["gold"], 10);
    net_->offer(items, 10);
  }
  // ...and confirms once the other side has offered something and the lock is over
  if (net_->trade.open && !net_->trade.myConfirm && (!net_->trade.theirs.empty() || net_->trade.theirGold > 0) &&
      NetClient::clockSec() > net_->trade.lockedUntil + 0.3 && now >= bot.nextInvite) {
    bot.nextInvite = now + 1000;
    net_->confirmTrade();
  }
  if (bot.lead && !bot.summoned && net_->party.members.size() >= (size_t)coop::PARTY_MAX && worldBosses_.empty()) {
    bot.summoned = true;
    std::printf("COOP party of %zu ready: summoning the Eclipse Titan\n", net_->party.members.size()), std::fflush(stdout);
    net_->debugSummon("eclipse");
  }
  if (bot.defeatedAt > 0 && now - bot.defeatedAt > 6000) A::quitGame();
  if (worldBosses_.empty()) return in;
  auto& b = *worldBosses_.begin()->second;
  // keep a fighting distance on the boss's row, facing it
  bool ranged = stats["hasWeapon"] > 0 ? stats["weaponRanged"] > 0 : player->ch->rangedBasic;
  double range = ranged ? 230 : 75;
  double side = player->x < b.x ? -1 : 1;
  double gx = b.x + side * range, gy = b.y - 30;
  double dx = gx - player->x, dy = gy - player->y;
  if (std::abs(dx) > 18) (dx > 0 ? in.right : in.left) = true;
  if (std::abs(dy) > 14) (dy > 0 ? in.down : in.up) = true;
  bool inPlace = std::abs(dx) < 40 && std::abs(dy) < 40;
  if (inPlace) {
    player->facing = side < 0 ? "right" : "left";
    in.left = in.right = in.up = in.down = false;
    in.attackPressed = true;
    in.special = s.hero.mp >= player->ch->special.mpCost;
    in.ultimate = s.ultGauge >= 100;
  }
  if (s.hero.hp < stats["maxHp"] * 0.45 && s.bag["potion"] > 0 && s.flaskHealLeft <= 0) A::useConsumable("potion");
  return in;
}

}  // namespace hc
