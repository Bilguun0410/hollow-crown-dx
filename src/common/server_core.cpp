#include "common/server_core.hpp"

#include <algorithm>
#include <cmath>
#include <random>

namespace hc {

namespace R = wb_rules;
using net::json;

namespace {
std::mt19937& rng() {
  static std::mt19937 r{std::random_device{}()};
  return r;
}
double rand01() { return std::uniform_real_distribution<double>(0, 1)(rng()); }
const char* DIRS[] = {"up", "down", "left", "right"};
}  // namespace

Server::Server(bool dev, Log log) : dev_(dev), log_(std::move(log)) {
  nextBloodMoon_ = net::nowMs() + R::bloodMoonEveryMs;
}

Server::~Server() { listener_.close(); }

bool Server::start(int port, std::string& err) {
  if (!listener_.listen(port, err)) return false;
  if (log_) log_("Hollow Crown server listening on port " + std::to_string(port) + (dev_ ? " (dev)" : ""));
  return true;
}

void Server::run() {
  while (!stopping_) poll(25);
  for (auto& [id, p] : players_) p->conn.close();
  players_.clear();
  listener_.close();
}

// ------------------------------------------------------------------ plumbing

json Server::playerView(const Player& p) const {
  return {{"id", p.id}, {"x", p.x}, {"y", p.y}, {"dir", p.dir}, {"moving", p.moving}, {"dead", p.dead},
          {"name", p.name}, {"level", p.level}, {"characterId", p.characterId}, {"active", p.active}};
}

void Server::broadcast(const json& msg, const Player* except) {
  for (auto& [id, p] : players_)
    if (p.get() != except) p->conn.send(msg);
}

void Server::sendTo(const std::string& id, const json& msg) {
  auto it = players_.find(id);
  if (it != players_.end()) it->second->conn.send(msg);
}

std::vector<Server::Player*> Server::heroes() {
  std::vector<Player*> out;
  for (auto& [id, p] : players_)
    if (p->active && !p->dead) out.push_back(p.get());
  return out;
}

bool Server::available(const std::string& id, int64_t now) const {
  auto cd = cooldownUntil_.find(id);
  return !alive_.count(id) && now >= (cd == cooldownUntil_.end() ? 0 : cd->second);
}

void Server::poll(int timeoutMs) {
  std::vector<net::sock_t> socks{listener_.socket()};
  for (auto& [id, p] : players_) socks.push_back(p->conn.socket());
  int64_t now = net::nowMs();
  int wait = std::max<int>(0, std::min<int64_t>(timeoutMs, nextTick_ - now));
  net::waitReadable(socks, wait);

  // New connections: send them the current world.
  for (net::sock_t s; (s = listener_.accept()) != net::BAD_SOCK;) {
    auto p = std::make_unique<Player>();
    p->id = "p" + std::to_string(nextId_++);
    p->conn = net::Conn(s);
    json all = json::object();
    for (auto& [id, other] : players_) all[id] = playerView(*other);
    p->conn.send({{"t", "init"}, {"id", p->id}, {"players", all}});
    json list = json::array();
    for (auto& [id, b] : alive_) list.push_back(bossView(b, net::nowMs()));
    p->conn.send({{"t", "wb:state"}, {"list", list}});
    if (log_) log_("player connected: " + p->id);
    players_[p->id] = std::move(p);
  }

  std::vector<std::string> gone;
  for (auto& [id, p] : players_) {
    std::vector<json> msgs;
    p->conn.pump(msgs);
    for (auto& m : msgs) onMessage(*p, m);
    if (!p->conn.open()) gone.push_back(id);
  }
  for (auto& id : gone) onDisconnect(id);

  now = net::nowMs();
  if (now >= nextTick_) {
    nextTick_ = now + R::tickMs;
    tick(now);
  }
  for (auto& [id, p] : players_) p->conn.flush();
}

void Server::onDisconnect(const std::string& id) {
  if (log_) log_("player disconnected: " + id);
  players_.erase(id);
  for (auto& [bid, b] : alive_) b.hits.erase(id);
  broadcast({{"t", "playerLeft"}, {"id", id}});
}

void Server::onMessage(Player& p, const json& msg) {
  std::string t = msg.value("t", "");
  if (t == "move") {
    if (!msg.contains("x") || !msg["x"].is_number() || !msg.contains("y") || !msg["y"].is_number()) return;
    double x = msg["x"], y = msg["y"];
    if (!std::isfinite(x) || !std::isfinite(y)) return;
    bool wasActive = p.active;
    p.x = x;
    p.y = y;
    std::string dir = msg.value("dir", "down");
    p.dir = std::find(std::begin(DIRS), std::end(DIRS), dir) != std::end(DIRS) ? dir : "down";
    p.moving = msg.value("moving", false);
    p.dead = msg.value("dead", false);
    p.name = msg.value("name", std::string("Wanderer")).substr(0, 14);
    p.level = std::clamp(msg.value("level", 1), 1, 999);
    p.characterId = msg.value("characterId", std::string()).substr(0, 32);
    p.active = true;
    json view = playerView(p);
    view["t"] = wasActive ? "playerMoved" : "playerJoined";
    broadcast(view, &p);
  } else if (t == "wb:hit") {
    hit(p, msg);
  } else if (t == "wb:debugSummon" && dev_) {
    auto* def = worldBossDef(msg.value("id", ""));
    if (def && !alive_.count(def->id)) spawn(*def);
  }
}

// ------------------------------------------------------------------ world bosses

json Server::bossView(const Boss& b, int64_t now) const {
  return {{"id", b.def->id}, {"x", std::lround(b.x)}, {"y", std::lround(b.y)}, {"hp", std::max<long>(0, std::lround(b.hp))},
          {"maxHp", b.maxHp}, {"shield", now >= b.shieldDownUntil}, {"target", b.targetId}};
}

void Server::spawn(const WorldBossDef& def) {
  int64_t now = net::nowMs();
  Boss b;
  b.def = &def;
  b.homeX = b.x = def.siteX * TILE_SIZE + TILE_SIZE / 2.0;
  b.homeY = b.y = def.siteY * TILE_SIZE + TILE_SIZE / 2.0;
  b.maxHp = worldBossHp(def, (int)heroes().size());
  b.hp = b.maxHp;
  b.nextAttack = now + 3000;
  b.lastSeenHeroAt = now;
  alive_[def.id] = b;
  json view = bossView(b, now);
  view["t"] = "wb:spawn";
  broadcast(view);
  broadcast({{"t", "wb:announce"}, {"id", def.id}, {"text", std::string(def.name) + " has awoken!"}, {"sub", def.title}});
  if (log_) log_(std::string("world boss spawned: ") + def.id);
}

void Server::checkConditions(int64_t now) {
  // Blood Moon: on a timer, but only when there is a team to face it.
  if (now >= nextBloodMoon_) {
    if (available("eclipse", now) && (int)heroes().size() >= R::bloodMoonMinHeroes) {
      broadcast({{"t", "wb:announce"}, {"id", "eclipse"}, {"text", "The Blood Moon rises…"}, {"sub", "Something vast stirs in the Ashen Wastes."}});
      spawn(*worldBossDef("eclipse"));
      nextBloodMoon_ = now + R::bloodMoonEveryMs;
    } else {
      nextBloodMoon_ = now + R::bloodMoonRetryMs;
    }
  }

  // Altar of Binding: enough heroes standing on it together, long enough.
  std::vector<Player*> onAltar;
  for (Player* p : heroes()) {
    int tx = (int)std::floor(p->x / TILE_SIZE);
    int ty = (int)std::floor((p->y - 4) / TILE_SIZE);
    if (tx >= ALTAR[0] && tx <= ALTAR[2] && ty >= ALTAR[1] && ty <= ALTAR[3]) onAltar.push_back(p);
  }
  bool ready = (int)onAltar.size() >= R::altarMinHeroes && available("bound", now);
  altarSince_ = ready ? (altarSince_ ? altarSince_ : now) : 0;
  double progress = ready ? std::min(1.0, double(now - altarSince_) / R::altarHoldMs) : 0;
  for (Player* p : onAltar) {
    p->conn.send({{"t", "wb:altar"}, {"count", onAltar.size()}, {"needed", R::altarMinHeroes}, {"progress", progress},
                  {"sleeping", !available("bound", now)}});
  }
  if (ready && progress >= 1) {
    altarSince_ = 0;
    spawn(*worldBossDef("bound"));
  }
}

void Server::step(Boss& b, int64_t now) {
  const auto& def = *b.def;
  std::vector<Player*> nearby;
  for (Player* p : heroes())
    if (std::hypot(p->x - b.homeX, p->y - b.homeY) <= def.leash + 500) nearby.push_back(p);
  if (!nearby.empty()) {
    b.lastSeenHeroAt = now;
  } else if (now - b.lastSeenHeroAt > R::idleDespawnMs) {
    std::string id = def.id;
    broadcast({{"t", "wb:despawn"}, {"id", id}, {"text", std::string(def.name) + " fades from the world…"}});
    alive_.erase(id);  // `b` is gone after this
    return;
  }

  Player* target = nullptr;
  double best = INFINITY;
  for (Player* p : nearby) {
    double d = std::hypot(p->x - b.x, p->y - b.y);
    if (d < best) best = d, target = p;
  }
  b.targetId = target ? target->id : "";

  bool enraged = b.hp < b.maxHp * 0.5;
  double dt = R::tickMs / 1000.0;
  bool chase = target && best > 110;
  if (chase || !target) {
    double gx = chase ? target->x : b.homeX, gy = chase ? target->y : b.homeY;
    double a = std::atan2(gy - b.y, gx - b.x);
    double speed = def.speed * (enraged ? 1.3 : 1);
    if (std::hypot(gx - b.x, gy - b.y) > 1) {
      b.x += std::cos(a) * speed * dt;
      b.y += std::sin(a) * speed * dt;
    }
  }
  double dx = b.x - b.homeX, dy = b.y - b.homeY, d = std::hypot(dx, dy);
  if (d > def.leash) {
    b.x = b.homeX + dx / d * def.leash;
    b.y = b.homeY + dy / d * def.leash;
  }

  if (target && now >= b.nextAttack) {
    attack(b, nearby, *target, enraged);
    b.nextAttack = now + (enraged ? 1700 : 2400);
  }
}

void Server::attack(Boss& b, const std::vector<Player*>& nearby, const Player& target, bool enraged) {
  const auto& def = *b.def;
  static const char* KINDS[] = {"slam", "nova", "meteor"};
  std::string kind = KINDS[b.attackIndex++ % 3];
  auto jitter = [] { return (rand01() - 0.5) * 80; };
  json msg = {{"t", "wb:attack"}, {"id", def.id}, {"kind", kind}};
  if (kind == "slam") {
    msg["delay"] = 900;
    msg["atk"] = def.atk * 1.3;
    msg["spots"] = json::array({{{"x", target.x}, {"y", target.y}, {"r", 150}}});
  } else if (kind == "meteor") {
    json spots = json::array();
    for (Player* p : nearby) spots.push_back({{"x", p->x + jitter()}, {"y", p->y + jitter()}, {"r", 110}});
    for (int i = 0; i < (enraged ? 4 : 2); i++) spots.push_back({{"x", b.x + jitter() * 4}, {"y", b.y + jitter() * 3}, {"r", 110}});
    msg["delay"] = 1100;
    msg["atk"] = def.atk * 1.1;
    msg["spots"] = spots;
  } else {
    msg["x"] = b.x;
    msg["y"] = b.y - 70;
    msg["count"] = enraged ? 22 : 16;
    msg["speed"] = 230;
    msg["offset"] = rand01() * kPI;
    msg["atk"] = def.atk * 0.7;
    msg["tint"] = def.shotTint;
  }
  broadcast(msg);
}

void Server::hit(Player& p, const json& msg) {
  auto it = alive_.find(msg.value("id", ""));
  if (it == alive_.end() || !p.active || !msg.contains("dmg") || !msg["dmg"].is_number()) return;
  Boss& b = it->second;
  double dmg = msg["dmg"];
  if (!std::isfinite(dmg) || dmg <= 0) return;
  int64_t now = net::nowMs();
  auto last = b.lastHitAt.find(p.id);
  if (last != b.lastHitAt.end() && now - last->second < R::minHitIntervalMs) return;
  b.lastHitAt[p.id] = now;

  // The Bond: two different heroes hitting within the window drops the shield.
  b.hits[p.id] = now;
  int recent = 0;
  for (auto& [id, t] : b.hits)
    if (now - t <= R::bondWindowMs) recent++;
  if (now >= b.shieldDownUntil && recent >= 2) {
    b.shieldDownUntil = now + R::shieldDownMs;
    broadcast({{"t", "wb:shield"}, {"id", b.def->id}, {"down", true}, {"ms", R::shieldDownMs}});
  }
  if (now >= b.shieldDownUntil) {
    p.conn.send({{"t", "wb:immune"}, {"id", b.def->id}});
    return;
  }

  int amount = std::min((int)std::lround(dmg), R::maxHitDamage);
  b.hp -= amount;
  b.damage[p.id] += amount;
  if (b.hp <= 0) defeat(b, now);
}

void Server::defeat(Boss& b, int64_t now) {
  const auto& def = *b.def;
  std::string id = def.id;
  cooldownUntil_[id] = now + R::cooldownMs;
  std::vector<std::string> team;
  json names = json::array();
  for (auto& [sid, dmg] : b.damage) {
    auto it = players_.find(sid);
    if (it == players_.end()) continue;
    team.push_back(sid);
    names.push_back(it->second->name);
  }
  for (auto& sid : team) {
    sendTo(sid, {{"t", "wb:reward"}, {"id", id}, {"exp", def.exp}, {"gems", def.gems}, {"shards", def.shards}, {"team", team.size()}});
  }
  broadcast({{"t", "wb:defeated"}, {"id", id}, {"x", b.x}, {"y", b.y}, {"team", names}});
  if (log_) log_("world boss defeated: " + id);
  alive_.erase(id);
}

void Server::tick(int64_t now) {
  checkConditions(now);
  std::vector<std::string> ids;
  for (auto& [id, b] : alive_) ids.push_back(id);
  for (auto& id : ids) {
    auto it = alive_.find(id);
    if (it != alive_.end()) step(it->second, now);
  }
  if (!alive_.empty()) {
    json list = json::array();
    for (auto& [id, b] : alive_) list.push_back(bossView(b, now));
    broadcast({{"t", "wb:state"}, {"list", list}});
  }
}

}  // namespace hc
