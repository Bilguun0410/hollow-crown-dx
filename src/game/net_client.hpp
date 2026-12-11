#pragma once
// Multiplayer client (port of net.js). Other connected heroes are drawn as
// "ghosts" walking the same world, and the server-run hidden bosses are
// relayed to the scene. Regular monsters and loot stay local to each player.
#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "common/net.hpp"

namespace hc {

class Server;
struct Player;
struct GameState;

struct Ghost {
  std::string id, name, characterId, dir = "down";
  double x = 0, y = 0, tx = 0, ty = 0, animClock = 0;
  bool moving = false, dead = false;
  int level = 1;
};

class NetClient {
 public:
  enum class Status { Offline, Connecting, Online, Failed };
  using WorldBossHandler = std::function<void(const std::string& name, const net::json& msg)>;

  NetClient();
  ~NetClient();
  /** Connects in the background to "host:port". */
  void connect(const std::string& address);
  /** Starts a server on this machine (background thread) and joins it. */
  bool host(int port, std::string& err, bool dev = false);
  void disconnect();

  Status status() const { return status_; }
  bool online() const { return status_ == Status::Online; }
  bool hosting() const { return server_ != nullptr; }
  const std::string& error() const { return error_; }
  const std::string& address() const { return address_; }
  std::string statusText() const;

  /** Reads incoming messages; world-boss events go to `onWorldBoss`. */
  void poll(const WorldBossHandler& onWorldBoss);
  /** Smooths ghosts and sends our hero's state (at most every 100 ms, only when it changed). */
  void update(double now, double dtMs, const Player& p, const GameState& s);
  void hitWorldBoss(const std::string& id, double dmg);
  void debugSummon(const std::string& id);

  std::map<std::string, Ghost> ghosts;

 private:
  void finishConnect();
  void upsert(const net::json& p);

  std::atomic<Status> status_{Status::Offline};
  std::string address_, error_, id_, lastMsg_;
  net::Conn conn_;
  std::thread connector_;
  std::mutex mu_;
  net::sock_t pendingSock_ = net::BAD_SOCK;
  std::string pendingErr_;
  double lastSent_ = -1e9;
  // in-process server when hosting
  std::unique_ptr<Server> server_;
  std::thread serverThread_;
};

}  // namespace hc
