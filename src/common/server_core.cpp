#include "common/server_core.hpp"

#include "common/coop_rules.hpp"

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
  return {{"id", p.id},       {"x", p.x},         {"y", p.y},         {"dir", p.dir},     {"moving", p.moving},
          {"dead", p.dead},   {"name", p.name},   {"level", p.level}, {"characterId", p.characterId},
          {"active", p.active}, {"hp", p.hp},     {"maxHp", p.maxHp}, {"party", p.party}, {"cls", p.cls},     {"body", p.body}};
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

Server::Player* Server::byId(const std::string& id) {
  auto it = players_.find(id);
  return it == players_.end() ? nullptr : it->second.get();
}

void Server::onDisconnect(const std::string& id) {
  if (log_) log_("player disconnected: " + id);
  if (Player* p = byId(id)) {
    if (p->trade) closeTrade(p->trade, "The other player left");
    leaveParty(*p);
  }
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
    p.uid = msg.value("uid", p.uid).substr(0, 40);
    p.cls = msg.value("cls", std::string()).substr(0, 12);
    p.body = msg.value("body", std::string()).substr(0, 24);
    if (msg.contains("hp") && msg["hp"].is_number()) p.hp = std::max(0.0, msg["hp"].get<double>());
    if (msg.contains("maxHp") && msg["maxHp"].is_number()) p.maxHp = std::max(0.0, msg["maxHp"].get<double>());
    p.active = true;
    json view = playerView(p);
    view["t"] = wasActive ? "playerMoved" : "playerJoined";
    broadcast(view, &p);
  } else if (t == "wb:hit") {
    hit(p, msg);
  } else if (t == "wb:taunt" || t == "wb:heal") {
    // Taunt: the boss focuses you for 4 s. Healing adds threat on every boss you're fighting.
    int64_t now = net::nowMs();
    for (auto& [id, b] : alive_) {
      if (std::hypot(p.x - b.x, p.y - b.y) > b.def->leash + 400) continue;
      if (t == "wb:taunt") {
        b.tauntBy = p.id, b.tauntUntil = now + coop::TAUNT_MS;
        b.threat[p.id] += 500;
      } else {
        double amount = msg.value("amount", 0.0);
        if (std::isfinite(amount) && amount > 0) b.threat[p.id] += std::min(amount, 20000.0) * coop::HEAL_THREAT;
      }
    }
  } else if (t.rfind("party:", 0) == 0) {
    partyMsg(p, t, msg);
  } else if (t.rfind("trade:", 0) == 0) {
    tradeMsg(p, t, msg);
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

  // Threat table: a live taunt wins; otherwise the top threat, with 10% stickiness for the current target;
  // nobody with threat yet: the nearest hero.
  Player* target = nullptr;
  Player* current = nullptr;
  Player* nearest = nullptr;
  double nearD = INFINITY, top = 0;
  for (Player* p : nearby) {
    double d = std::hypot(p->x - b.x, p->y - b.y);
    if (d < nearD) nearD = d, nearest = p;
    if (p->id == b.targetId) current = p;
  }
  for (Player* p : nearby) {
    if (now < b.tauntUntil && p->id == b.tauntBy) { target = p; break; }
    double th = b.threat.count(p->id) ? b.threat[p->id] : 0;
    if (th > top) top = th, target = p;
  }
  if (target && current && target != current && !(now < b.tauntUntil && target->id == b.tauntBy)) {
    double cur = b.threat.count(current->id) ? b.threat[current->id] : 0;
    if (top < cur * coop::THREAT_STICKY) target = current;
  }
  if (!target) target = nearest;
  if (target && target->id != b.targetId && log_)
    log_("threat: " + std::string(def.id) + " targets " + target->name + " (" + target->cls + ", threat " +
         std::to_string((long)(b.threat.count(target->id) ? b.threat[target->id] : 0)) + ")");
  b.targetId = target ? target->id : "";
  double best = target ? std::hypot(target->x - b.x, target->y - b.y) : INFINITY;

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
  double mul = msg.value("threat", 1.0);
  if (!std::isfinite(mul)) mul = 1;
  b.threat[p.id] += amount * std::clamp(mul, 0.5, coop::TANK_THREAT);
  if (b.hp <= 0) defeat(b, now);
}

void Server::defeat(Boss& b, int64_t now) {
  const auto& def = *b.def;
  std::string id = def.id;
  cooldownUntil_[id] = now + R::cooldownMs;
  std::vector<std::string> team;
  json names = json::array();
  std::string summary;
  for (auto& [sid, dmg] : b.damage) {
    auto it = players_.find(sid);
    if (it == players_.end()) continue;
    team.push_back(sid);
    names.push_back(it->second->name);
    summary += " " + it->second->name + "=" + std::to_string(dmg) + "dmg/" + std::to_string((long)b.threat[sid]) + "threat";
  }
  // Personal loot: every hero rolls their own. Each drop can go to a party member who was there
  // (same party, in the team) for 2 hours.
  for (auto& sid : team) {
    Player* me = byId(sid);
    json shareWith = json::array();
    for (auto& other : team) {
      Player* o = byId(other);
      if (o && o != me && me->party && o->party == me->party && !o->uid.empty()) shareWith.push_back(o->uid);
    }
    sendTo(sid, {{"t", "wb:reward"}, {"id", id}, {"exp", def.exp}, {"gems", def.gems}, {"shards", def.shards},
                 {"team", team.size()}, {"shareWith", shareWith}});
  }
  if (log_) log_("world boss " + id + " damage/threat:" + summary);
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

// ------------------------------------------------------------------ parties (phase 9)

void Server::sendParty(int partyId) {
  auto it = parties_.find(partyId);
  if (it == parties_.end()) return;
  json members = json::array();
  for (auto& id : it->second.members)
    if (Player* m = byId(id)) members.push_back(playerView(*m));
  for (auto& id : it->second.members) sendTo(id, {{"t", "party:update"}, {"party", partyId}, {"leader", it->second.leader}, {"members", members}});
}

void Server::leaveParty(Player& p) {
  if (!p.party) return;
  int pid = p.party;
  p.party = 0;
  p.conn.send({{"t", "party:update"}, {"party", 0}, {"members", json::array()}});
  auto it = parties_.find(pid);
  if (it == parties_.end()) return;
  auto& m = it->second.members;
  m.erase(std::remove(m.begin(), m.end(), p.id), m.end());
  if (m.size() <= 1) {  // a party of one is no party
    for (auto& id : m)
      if (Player* o = byId(id)) {
        o->party = 0;
        o->conn.send({{"t", "party:update"}, {"party", 0}, {"members", json::array()}});
      }
    parties_.erase(it);
    return;
  }
  if (it->second.leader == p.id) it->second.leader = m.front();
  sendParty(pid);
}

void Server::partyMsg(Player& p, const std::string& t, const json& msg) {
  Player* other = byId(msg.value("to", msg.value("from", std::string())));
  if (t == "party:invite" && other && other != &p) {
    if (p.party && parties_[p.party].members.size() >= (size_t)coop::PARTY_MAX) return p.conn.send({{"t", "notice"}, {"text", "Your party is full (4)"}});
    if (other->party && other->party == p.party) return;
    other->invitedBy.insert(p.id);
    other->conn.send({{"t", "party:invited"}, {"from", p.id}, {"name", p.name}});
    p.conn.send({{"t", "notice"}, {"text", "Invited " + other->name + " to your party"}});
  } else if (t == "party:accept" && other && p.invitedBy.count(other->id)) {
    p.invitedBy.erase(other->id);
    if (p.party) leaveParty(p);
    if (!other->party) {
      int id = nextParty_++;
      parties_[id] = {id, other->id, {other->id}};
      other->party = id;
    }
    Party& party = parties_[other->party];
    if (party.members.size() >= (size_t)coop::PARTY_MAX) return p.conn.send({{"t", "notice"}, {"text", "That party is full (4)"}});
    party.members.push_back(p.id);
    p.party = party.id;
    if (log_) log_("party " + std::to_string(party.id) + ": " + p.name + " joined (" + std::to_string(party.members.size()) + ")");
    sendParty(party.id);
  } else if (t == "party:decline" && other) {
    p.invitedBy.erase(other->id);
    other->conn.send({{"t", "notice"}, {"text", p.name + " declined"}});
  } else if (t == "party:leave") {
    leaveParty(p);
  }
}

// ------------------------------------------------------------------ trades (phase 9)

void Server::sendTrade(const Trade& tr, int64_t now) {
  int64_t lockedFor = std::max<int64_t>(0, tr.lastChange + coop::TRADE_LOCK_MS - now);
  auto side = [](const TradeSide& s) { return json{{"id", s.id}, {"items", s.items}, {"gold", s.gold}, {"confirmed", s.confirmed}}; };
  for (const TradeSide* me : {&tr.a, &tr.b}) {
    const TradeSide& them = me == &tr.a ? tr.b : tr.a;
    sendTo(me->id, {{"t", "trade:state"}, {"trade", tr.id}, {"mine", side(*me)}, {"theirs", side(them)}, {"lockedMs", lockedFor}});
  }
}

void Server::closeTrade(int tradeId, const std::string& reason) {
  auto it = trades_.find(tradeId);
  if (it == trades_.end()) return;
  for (auto* s : {&it->second.a, &it->second.b})
    if (Player* p = byId(s->id)) {
      p->trade = 0;
      p->conn.send({{"t", "trade:closed"}, {"reason", reason}});
    }
  trades_.erase(it);
}

void Server::tradeMsg(Player& p, const std::string& t, const json& msg) {
  int64_t now = net::nowMs();
  Player* other = byId(msg.value("to", msg.value("from", std::string())));
  auto refuse = [&](const std::string& why) { p.conn.send({{"t", "trade:refused"}, {"reason", why}}); };
  if (t == "trade:request" && other && other != &p) {
    if (p.level < coop::TRADE_MIN_LEVEL) return refuse("Trading unlocks at level 20");
    if (other->level < coop::TRADE_MIN_LEVEL) return refuse(other->name + " is below level 20");
    if (p.trade || other->trade) return refuse("Already trading");
    other->tradeAskedBy.insert(p.id);
    other->conn.send({{"t", "trade:requested"}, {"from", p.id}, {"name", p.name}});
  } else if (t == "trade:accept" && other && p.tradeAskedBy.count(other->id)) {
    p.tradeAskedBy.erase(other->id);
    if (p.trade || other->trade) return refuse("Already trading");
    if (p.level < coop::TRADE_MIN_LEVEL || other->level < coop::TRADE_MIN_LEVEL) return refuse("Trading unlocks at level 20");
    Trade tr;
    tr.id = nextTrade_++;
    tr.a.id = other->id, tr.b.id = p.id;
    tr.lastChange = now;
    trades_[tr.id] = tr;
    p.trade = other->trade = tr.id;
    for (Player* x : {&p, other}) x->conn.send({{"t", "trade:open"}, {"trade", tr.id}, {"with", x == &p ? other->id : p.id},
                                                {"name", x == &p ? other->name : p.name}, {"withUid", x == &p ? other->uid : p.uid},
                                                {"withLevel", x == &p ? other->level : p.level}});
    sendTrade(trades_[tr.id], now);
  } else if (t == "trade:decline" && other) {
    p.tradeAskedBy.erase(other->id);
    other->conn.send({{"t", "trade:closed"}, {"reason", p.name + " declined"}});
  } else if (t == "trade:offer" || t == "trade:confirm" || t == "trade:cancel") {
    auto it = trades_.find(p.trade);
    if (it == trades_.end()) return;
    Trade& tr = it->second;
    TradeSide& me = tr.a.id == p.id ? tr.a : tr.b;
    TradeSide& them = tr.a.id == p.id ? tr.b : tr.a;
    Player* partner = byId(them.id);
    if (!partner) return closeTrade(tr.id, "The other player left");
    if (t == "trade:cancel") return closeTrade(tr.id, p.name + " cancelled");
    if (t == "trade:offer") {
      json items = msg.value("items", json::array());
      if (!items.is_array() || items.size() > (size_t)coop::TRADE_MAX_ITEMS) return refuse("Too many items");
      for (auto& it2 : items) {
        if (!it2.is_object()) return refuse("Bad item");
        std::string why = coop::tradeBlock(it2, partner->level, partner->uid, now);
        if (!why.empty()) return refuse(why);
      }
      int gold = std::max(0, msg.value("gold", 0));
      me.items = items, me.gold = gold;
      me.confirmed = them.confirmed = false;  // any change clears both confirmations...
      tr.lastChange = now;                    // ...and locks the window for 3 s
      return sendTrade(tr, now);
    }
    // confirm
    if (now < tr.lastChange + coop::TRADE_LOCK_MS) {
      refuse("The window is locked for 3 s after a change");
      return sendTrade(tr, now);
    }
    me.confirmed = true;
    if (!them.confirmed) return sendTrade(tr, now);
    // both confirmed: each side gets the other's offer
    for (TradeSide* s : {&tr.a, &tr.b}) {
      TradeSide& o = s == &tr.a ? tr.b : tr.a;
      sendTo(s->id, {{"t", "trade:done"}, {"gave", s->items}, {"gaveGold", s->gold}, {"got", o.items}, {"gotGold", o.gold}});
    }
    if (log_) {  // trades are logged on the server
      auto list = [](const json& items) {
        std::string out;
        for (auto& i : items) out += " " + i.value("base", std::string("?")) + "(r" + std::to_string(i.value("rarity", 0)) + ")";
        return out;
      };
      Player* pa = byId(tr.a.id);
      Player* pb = byId(tr.b.id);
      log_("trade " + std::to_string(tr.id) + ": " + (pa ? pa->name : "?") + " gave" + list(tr.a.items) + " +" + std::to_string(tr.a.gold) +
           "g; " + (pb ? pb->name : "?") + " gave" + list(tr.b.items) + " +" + std::to_string(tr.b.gold) + "g");
    }
    for (auto* s : {&tr.a, &tr.b})
      if (Player* x = byId(s->id)) x->trade = 0;
    trades_.erase(it);
  }
}

}  // namespace hc
