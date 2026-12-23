// Co-op rules self-test (phase 9): runs the server in-process and talks to it as
// three players over real sockets. Checks the trading rules from the core systems doc:
// level 20, item level + 10, account-bound, Mythic party sharing (2 h), trade-once
// Epic/Legendary, the 3 s lock, and party size.
//   coop-test   -> prints PASS/FAIL per check, exit code 1 on any failure
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "common/coop_rules.hpp"
#include "common/net.hpp"
#include "common/server_core.hpp"

using net::json;
namespace coop = hc::coop;

namespace {
int fails = 0;
void check(bool ok, const std::string& what) {
  std::printf("%s  %s\n", ok ? "PASS" : "FAIL", what.c_str());
  if (!ok) fails++;
}

struct Client {
  std::string name, uid, id;
  int level;
  net::Conn conn;
  std::vector<json> inbox;
  Client(const std::string& n, const std::string& u, int lv, int port) : name(n), uid(u), level(lv) {
    std::string err;
    conn = net::Conn(net::connectTo("127.0.0.1", port, 2000, err));
    send({{"t", "move"}, {"x", 100}, {"y", 100}, {"name", name}, {"level", level}, {"uid", uid}, {"characterId", "paladin"}, {"cls", "tank"}, {"body", "dragoon"}});
  }
  void send(const json& m) { conn.send(m), conn.flush(); }
  void pump(int ms = 150) {
    auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < until) {
      conn.pump(inbox);
      conn.flush();
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    for (auto& m : inbox)
      if (m.value("t", "") == "init") id = m.value("id", "");
  }
  /** The last message of type t since the last clear, or null. */
  json last(const std::string& t) {
    json out;
    for (auto& m : inbox)
      if (m.value("t", "") == t) out = m;
    return out;
  }
  void clear() { inbox.clear(); }
};

json item(int rarity, int ilvl, json extra = json::object()) {
  json j = {{"uid", 1000 + rarity * 100 + ilvl}, {"base", "sword"}, {"rarity", rarity}, {"ilvl", ilvl}, {"relic", ""}};
  for (auto& [k, v] : extra.items()) j[k] = v;
  return j;
}
}  // namespace

int main() {
  net::init();
  const int port = 3199;
  hc::Server server(false, [](const std::string& l) { std::printf("  [server] %s\n", l.c_str()); });
  std::string err;
  if (!server.start(port, err)) return std::printf("could not start: %s\n", err.c_str()), 1;
  std::thread th([&] { server.run(); });

  Client A("Alda", "uidA", 30, port), B("Bram", "uidB", 25, port), C("Cyra", "uidC", 10, port);
  for (int i = 0; i < 3; i++) A.pump(60), B.pump(60), C.pump(60);
  {
    A.clear();
    B.send({{"t", "move"}, {"x", 120}, {"y", 100}, {"name", "Bram"}, {"level", 25}, {"uid", "uidB"}, {"characterId", "paladin"}, {"cls", "tank"}, {"body", "dragoon"}});
    A.pump();
    check(A.last("playerMoved").value("body", "") == "dragoon", "other players receive the look a hero wears");
  }

  // ---- parties
  A.send({{"t", "party:invite"}, {"to", B.id}});
  B.pump();
  check(!B.last("party:invited").is_null(), "party invite reaches the other player");
  B.send({{"t", "party:accept"}, {"from", A.id}});
  A.pump(), B.pump();
  json pu = A.last("party:update");
  check(!pu.is_null() && pu["members"].size() == 2, "accepted invite: a party of 2");

  // ---- level 20 rule
  C.clear();
  C.send({{"t", "trade:request"}, {"to", A.id}});
  C.pump();
  check(!C.last("trade:refused").is_null(), "level 10 player can't trade (unlocks at 20)");

  // ---- open a trade A <-> B
  A.send({{"t", "trade:request"}, {"to", B.id}});
  B.pump();
  check(!B.last("trade:requested").is_null(), "trade request reaches the other player");
  B.send({{"t", "trade:accept"}, {"from", A.id}});
  A.pump(), B.pump();
  check(!A.last("trade:open").is_null() && !B.last("trade:open").is_null(), "both sides get the trade window");

  auto offer = [&](const json& it, const std::string& what, bool allowed) {
    A.clear(), B.clear();
    A.send({{"t", "trade:offer"}, {"items", json::array({it})}, {"gold", 0}});
    A.pump();
    bool refused = !A.last("trade:refused").is_null();
    check(refused != allowed, what + (refused ? " -> refused: " + A.last("trade:refused").value("reason", "") : " -> allowed"));
  };
  int64_t now = net::nowMs();
  offer(item(0, 30), "Common, ilvl 30 to a level 25 player", true);
  offer(item(2, 35), "Rare, ilvl 35 (their level + 10)", true);
  offer(item(2, 36), "Rare, ilvl 36 (over their level + 10)", false);
  offer(item(3, 30), "Epic, never traded", true);
  offer(item(3, 30, {{"bound", true}}), "Epic already traded once (bound)", false);
  offer(item(4, 30, {{"bound", true}}), "Legendary already traded once (bound)", false);
  offer(item(5, 30), "Mythic, no party share", false);
  offer(item(5, 30, {{"droppedAt", now}, {"sharedWith", {"uidB"}}}), "Mythic, B was in the party when it dropped", true);
  offer(item(5, 30, {{"droppedAt", now - 3 * 3600 * 1000LL}, {"sharedWith", {"uidB"}}}), "Mythic, shared drop 3 hours ago", false);
  offer(item(3, 30, {{"bound", true}, {"droppedAt", now}, {"sharedWith", {"uidB"}}}), "bound Epic inside the 2-hour party window", true);
  offer(item(6, 30, {{"droppedAt", now}, {"sharedWith", {"uidB"}}}), "Primordial (account-bound), even to the party", false);
  offer(item(3, 30, {{"relic", "halo_core"}}), "Relic / Job Core (account-bound)", false);

  // ---- the 3 s lock and the swap
  A.clear(), B.clear();
  json epic = item(3, 30);
  A.send({{"t", "trade:offer"}, {"items", json::array({epic})}, {"gold", 250}});
  B.send({{"t", "trade:offer"}, {"items", json::array({item(1, 20)})}, {"gold", 0}});
  A.pump(), B.pump();
  A.send({{"t", "trade:confirm"}});
  A.pump();
  check(!A.last("trade:refused").is_null(), "confirm right after a change is refused (3 s lock)");
  std::this_thread::sleep_for(std::chrono::milliseconds(coop::TRADE_LOCK_MS + 200));
  A.clear(), B.clear();
  A.send({{"t", "trade:confirm"}});
  A.pump();
  check(A.last("trade:done").is_null(), "one confirmation alone doesn't finish the trade");
  B.send({{"t", "trade:confirm"}});
  A.pump(), B.pump();
  json doneA = A.last("trade:done"), doneB = B.last("trade:done");
  check(!doneA.is_null() && !doneB.is_null(), "both confirmed after the lock: trade done");
  if (!doneB.is_null()) {
    check(doneB["got"].size() == 1 && doneB["got"][0]["rarity"] == 3 && doneB.value("gotGold", 0) == 250, "B gets A's Epic and 250 gold");
    check(doneA["got"].size() == 1 && doneA["got"][0]["rarity"] == 1, "A gets B's Uncommon");
    // B's game binds the Epic after this trade (applyTrade): it can't be traded again
    json received = doneB["got"][0];
    received["bound"] = coop::bindsOnTrade(received.value("rarity", 0));
    check(!coop::tradeBlock(received, 30, "uidA", net::nowMs()).empty(), "the received Epic is bound: no second trade");
  }

  // ---- party size: 4 at most
  Client D("Dain", "uidD", 30, port), E("Esme", "uidE", 30, port), F("Fenn", "uidF", 30, port);
  for (int i = 0; i < 3; i++) A.pump(60), D.pump(60), E.pump(60), F.pump(60);
  for (Client* x : {&C, &D, &E}) {
    A.send({{"t", "party:invite"}, {"to", x->id}});
    x->pump();
    x->send({{"t", "party:accept"}, {"from", A.id}});
    A.pump();
  }
  A.clear();
  A.send({{"t", "party:invite"}, {"to", F.id}});
  A.pump();
  json full = A.last("notice");
  check(!full.is_null() && full.value("text", "").find("full") != std::string::npos, "a 5th member is refused (party of 4)");

  server.stop();
  th.join();
  std::printf("%s: %d failed\n", fails ? "FAILED" : "ALL PASSED", fails);
  return fails ? 1 : 0;
}
