#include "game/net_client.hpp"

#include <cmath>

#include "common/server_core.hpp"
#include "game/entities.hpp"
#include "game/state.hpp"

namespace hc {

using net::json;

NetClient::NetClient() = default;
NetClient::~NetClient() { disconnect(); }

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
              {"characterId", p.ch->id}};
  std::string key = msg.dump();
  if (key != lastMsg_) {
    conn_.send(msg);
    conn_.flush();
    lastMsg_ = key;
  }
}

void NetClient::hitWorldBoss(const std::string& id, double dmg) {
  if (!online()) return;
  conn_.send({{"t", "wb:hit"}, {"id", id}, {"dmg", dmg}});
  conn_.flush();
}

void NetClient::debugSummon(const std::string& id) {
  if (!online()) return;
  conn_.send({{"t", "wb:debugSummon"}, {"id", id}});
  conn_.flush();
}

}  // namespace hc
