#include "game/net_client.hpp"

#include <cmath>

#include "common/server_core.hpp"
#include "game/entities.hpp"
#include "game/state.hpp"
#include "game/progression.hpp"
#include "raylib.h"

namespace hc {

using net::json;

NetClient::NetClient() = default;
NetClient::~NetClient() { disconnect(); }

double NetClient::clockSec() { return GetTime(); }

void NetClient::connect(const std::string& address) {
  disconnect();
  address_ = address;
  error_.clear();
  status_ = Status::Connecting;
  std::string host;
  int port;
  net::splitAddress(address, host, port, DEFAULT_PORT);
  connector_ = std::thread([this, host, port] {
    std::string err;
    net::sock_t s = net::connectTo(host, port, 4000, err);
    std::lock_guard<std::mutex> lock(mu_);
    pendingSock_ = s;
    pendingErr_ = err;
  });
}

bool NetClient::host(int port, std::string& err, bool dev) {
  disconnect();
  auto server = std::make_unique<Server>(dev);
  if (!server->start(port, err)) return false;
  server_ = std::move(server);
  serverThread_ = std::thread([s = server_.get()] { s->run(); });
  connect("127.0.0.1:" + std::to_string(port));
  address_ = "hosting on port " + std::to_string(port);
  return true;
}

void NetClient::disconnect() {
  if (connector_.joinable()) connector_.join();
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (pendingSock_ != net::BAD_SOCK) net::Conn closeIt(pendingSock_);
    pendingSock_ = net::BAD_SOCK;
  }
  conn_.close();
  ghosts.clear();
  party = PartyView{};
  invites.clear(), tradeAsks.clear();
  trade = TradeView{};
  id_.clear();
  lastMsg_.clear();
  if (server_) {
    server_->stop();
    if (serverThread_.joinable()) serverThread_.join();
    server_.reset();
  }
  status_ = Status::Offline;
}

std::string NetClient::statusText() const {
  switch (status_.load()) {
    case Status::Connecting: return "Connecting to " + address_ + "…";
    case Status::Online: {
      int others = (int)ghosts.size();
      std::string who = others == 0 ? "no one else here yet" : std::to_string(others) + (others == 1 ? " other hero" : " other heroes");
      return "Online · " + who;
    }
    case Status::Failed: return "Offline · " + error_;
    default: return "";
  }
}

void NetClient::finishConnect() {
  std::lock_guard<std::mutex> lock(mu_);
  if (status_ != Status::Connecting) return;
  if (pendingSock_ == net::BAD_SOCK && pendingErr_.empty()) return;  // still trying
  if (connector_.joinable()) connector_.join();
  if (pendingSock_ == net::BAD_SOCK) {
    error_ = pendingErr_;
    status_ = Status::Failed;
  } else {
    conn_ = net::Conn(pendingSock_);
    pendingSock_ = net::BAD_SOCK;
    status_ = Status::Online;
  }
  pendingErr_.clear();
}

void NetClient::upsert(const json& p) {
  std::string id = p.value("id", "");
  if (id.empty() || id == id_ || !p.value("active", true)) return;
  auto [it, fresh] = ghosts.try_emplace(id);
  Ghost& g = it->second;
  g.id = id;
  double x = p.value("x", 0.0), y = p.value("y", 0.0);
  if (fresh) g.x = x, g.y = y;
  g.tx = x, g.ty = y;
  g.dir = p.value("dir", std::string("down"));
  g.moving = p.value("moving", false);
  g.dead = p.value("dead", false);
  g.name = p.value("name", std::string("Wanderer"));
  g.level = p.value("level", 1);
  g.characterId = p.value("characterId", std::string(DEFAULT_CHARACTER));
  g.cls = p.value("cls", std::string());
  g.body = p.value("body", std::string());
  g.party = p.value("party", 0);
  g.hp = p.value("hp", 0.0), g.maxHp = p.value("maxHp", 0.0);
  // keep the party HUD live between party:update messages
  for (auto& m : party.members)
    if (m.id == id) m.hp = g.hp, m.maxHp = g.maxHp, m.level = g.level, m.dead = g.dead;
}

void NetClient::send(const json& msg) {
  if (!online()) return;
  conn_.send(msg);
  conn_.flush();
}

void NetClient::answerInvite(const std::string& from, bool yes) {
  invites.erase(from);
  send({{"t", yes ? "party:accept" : "party:decline"}, {"from", from}});
}
void NetClient::answerTrade(const std::string& from, bool yes) {
  tradeAsks.erase(from);
  send({{"t", yes ? "trade:accept" : "trade:decline"}, {"from", from}});
}

void NetClient::poll(const WorldBossHandler& onWorldBoss) {
  if (status_ == Status::Connecting) finishConnect();
  if (status_ != Status::Online) return;
  std::vector<json> msgs;
  conn_.pump(msgs);
  for (auto& m : msgs) {
    std::string t = m.value("t", "");
    if (t == "init") {
      id_ = m.value("id", "");
      if (m.contains("players"))
        for (auto& [k, p] : m["players"].items()) upsert(p);
    } else if (t == "playerJoined" || t == "playerMoved") {
      upsert(m);
    } else if (t == "playerLeft") {
      ghosts.erase(m.value("id", ""));
    } else if (t.rfind("wb:", 0) == 0) {
      if (onWorldBoss) onWorldBoss(t.substr(3), m);
    } else if (t == "notice") {
      A::toast(m.value("text", ""));
    } else if (t == "party:invited") {
      invites[m.value("from", "")] = m.value("name", "");
      A::toast(m.value("name", "") + " invites you to a party", "info", "", "P · Party & trade");
    } else if (t == "party:update") {
      party = PartyView{};
      party.id = m.value("party", 0);
      party.leader = m.value("leader", "");
      if (m.contains("members"))
        for (auto& x : m["members"])
          party.members.push_back({x.value("id", ""), x.value("name", ""), x.value("cls", ""), x.value("characterId", ""),
                                   x.value("level", 1), x.value("hp", 0.0), x.value("maxHp", 0.0), x.value("dead", false)});
      if (S().dev) std::printf("COOP party %d members %zu\n", party.id, party.members.size()), std::fflush(stdout);
    } else if (t == "trade:requested") {
      tradeAsks[m.value("from", "")] = m.value("name", "");
      A::toast(m.value("name", "") + " wants to trade", "info", "", "P · Party & trade");
    } else if (t == "trade:open") {
      trade = TradeView{};
      trade.open = true;
      trade.with = m.value("with", ""), trade.withName = m.value("name", ""), trade.withUid = m.value("withUid", "");
      trade.withLevel = m.value("withLevel", 1);
      if (onTradeOpen) onTradeOpen();
    } else if (t == "trade:state") {
      auto side = [](const json& s, json& items, int& gold, bool& ok) {
        items = s.value("items", json::array()), gold = s.value("gold", 0), ok = s.value("confirmed", false);
      };
      side(m.value("mine", json::object()), trade.mine, trade.myGold, trade.myConfirm);
      side(m.value("theirs", json::object()), trade.theirs, trade.theirGold, trade.theirConfirm);
      trade.lockedUntil = clockSec() + m.value("lockedMs", 0) / 1000.0;
    } else if (t == "trade:refused") {
      trade.note = m.value("reason", "");
      A::toast("Trade: " + trade.note);
      if (S().dev) std::printf("COOP trade refused: %s\n", trade.note.c_str()), std::fflush(stdout);
    } else if (t == "trade:closed") {
      trade.open = false;
      A::toast("Trade closed", "info", "", m.value("reason", ""));
      if (S().dev) std::printf("COOP trade closed: %s\n", m.value("reason", "").c_str()), std::fflush(stdout);
    } else if (t == "trade:done") {
      trade.open = false;
      A::applyTrade(m.value("gave", json::array()), m.value("gaveGold", 0), m.value("got", json::array()), m.value("gotGold", 0));
      if (S().dev) std::printf("COOP trade done: gave %zu got %zu\n", m.value("gave", json::array()).size(), m.value("got", json::array()).size()), std::fflush(stdout);
    }
  }
  conn_.flush();
  if (!conn_.open()) {
    error_ = "lost connection";
    status_ = Status::Failed;
    ghosts.clear();
    if (onWorldBoss) onWorldBoss("state", json{{"list", json::array()}});
  }
}

void NetClient::update(double now, double dtMs, const Player& p, const GameState& s) {
  double k = 1 - std::pow(0.75, dtMs / (1000.0 / 60));
  for (auto& [id, g] : ghosts) {
    g.x += (g.tx - g.x) * k;
    g.y += (g.ty - g.y) * k;
    if (g.moving) g.animClock += dtMs;
    else g.animClock = 0;
  }
  if (status_ != Status::Online || now - lastSent_ < 100) return;
  lastSent_ = now;
  json msg = {{"t", "move"},
              {"x", std::lround(p.x)},
              {"y", std::lround(p.y)},
              {"dir", p.facing},
              {"moving", p.mode == "move" || p.mode == "dash"},
              {"dead", p.mode == "dead"},
              {"name", s.hero.name},
              {"level", s.hero.level},
              {"characterId", p.ch->id},
              {"uid", A::accountId()},
              {"hp", std::lround(s.hero.hp)},
              {"maxHp", std::lround(A::getStats(s)["maxHp"])},
              {"cls", jobClass(s.hero.build.mainJob)},
              {"body", bodyFor(s.hero.build.mainJob, s.hero.look)}};
  std::string key = msg.dump();
  if (key != lastMsg_) {
    conn_.send(msg);
    conn_.flush();
    lastMsg_ = key;
  }
}

void NetClient::hitWorldBoss(const std::string& id, double dmg, double threatMul) {
  if (!online()) return;
  conn_.send({{"t", "wb:hit"}, {"id", id}, {"dmg", dmg}, {"threat", threatMul}});
  conn_.flush();
}

void NetClient::debugSummon(const std::string& id) {
  if (!online()) return;
  conn_.send({{"t", "wb:debugSummon"}, {"id", id}});
  conn_.flush();
}

}  // namespace hc
