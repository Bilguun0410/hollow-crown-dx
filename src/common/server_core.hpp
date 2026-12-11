#pragma once
// The multiplayer hub (port of server.js + server/world-bosses.js).
// Tracks who is online and where, relays positions, and runs the hidden
// co-op world bosses authoritatively. Used by the dedicated server and by the
// game's "Host" option, which runs it on a background thread.
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "common/net.hpp"
#include "common/rules.hpp"

namespace hc {

class Server {
 public:
  using Log = std::function<void(const std::string&)>;

  /** dev: allow clients to summon world bosses without their conditions. */
  explicit Server(bool dev = false, Log log = nullptr);
  ~Server();

  bool start(int port, std::string& err);
  /** One iteration: wait up to timeoutMs for traffic, handle it, run due ticks. */
  void poll(int timeoutMs);
  /** Runs poll() until stop() is called (thread-safe). */
  void run();
  void stop() { stopping_ = true; }
  int playerCount() const { return (int)players_.size(); }

 private:
  struct Player {
    std::string id;
    net::Conn conn;
    double x = 0, y = 0;
    std::string dir = "down", name = "Wanderer", characterId;
    bool moving = false, dead = false, active = false;
    int level = 1;
  };
  struct Boss {
    const WorldBossDef* def;
    double homeX, homeY, x, y, hp;
    int maxHp;
    int64_t shieldDownUntil = 0, nextAttack = 0, lastSeenHeroAt = 0;
    int attackIndex = 0;
    std::map<std::string, int64_t> hits, lastHitAt;  // player id -> time
    std::map<std::string, int64_t> damage;           // player id -> total damage
    std::string targetId;
  };

  net::json playerView(const Player& p) const;
  net::json bossView(const Boss& b, int64_t now) const;
  void broadcast(const net::json& msg, const Player* except = nullptr);
  void sendTo(const std::string& id, const net::json& msg);
  void onMessage(Player& p, const net::json& msg);
  void onDisconnect(const std::string& id);
  std::vector<Player*> heroes();
  bool available(const std::string& id, int64_t now) const;

  void tick(int64_t now);
  void spawn(const WorldBossDef& def);
  void checkConditions(int64_t now);
  void step(Boss& b, int64_t now);
  void attack(Boss& b, const std::vector<Player*>& nearby, const Player& target, bool enraged);
  void hit(Player& p, const net::json& msg);
  void defeat(Boss& b, int64_t now);

  bool dev_;
  Log log_;
  net::Listener listener_;
  std::map<std::string, std::unique_ptr<Player>> players_;
  std::map<std::string, Boss> alive_;
  std::map<std::string, int64_t> cooldownUntil_;
  int64_t nextBloodMoon_ = 0, altarSince_ = 0, nextTick_ = 0;
  int nextId_ = 1;
  std::atomic<bool> stopping_{false};
};

}  // namespace hc
