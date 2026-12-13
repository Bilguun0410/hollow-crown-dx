#pragma once
// Co-op rules shared by the game and the server (phase 9, core systems doc):
// parties, threat and trading. The server enforces them; the game uses the
// same checks to grey out what can't be offered.
#include <cstdint>
#include <string>

#include <nlohmann/json.hpp>

namespace hc::coop {

constexpr int PARTY_MAX = 4;
constexpr int TRADE_MIN_LEVEL = 20;            // trading unlocks at character level 20
constexpr int TRADE_ILVL_OVER = 10;            // receive gear up to your level + 10
constexpr int64_t TRADE_LOCK_MS = 3000;        // the window locks for 3 s after any change
constexpr int64_t SHARE_WINDOW_MS = 2LL * 60 * 60 * 1000;  // party loot sharing: 2 hours
constexpr int TRADE_MAX_ITEMS = 12;
constexpr double TANK_THREAT = 3.0;            // Tank skills add x3 threat
constexpr double HEAL_THREAT = 0.5;            // healing adds half its amount as threat
constexpr int64_t TAUNT_MS = 4000;             // Taunt forces focus for 4 s
constexpr double THREAT_STICKY = 1.1;          // a new target needs 10% more threat than the current one

// Rarity indexes (items.json): 0 Common, 1 Uncommon, 2 Rare, 3 Epic, 4 Legendary, 5 Mythic, 6 Primordial
constexpr int EPIC = 3, LEGENDARY = 4, MYTHIC = 5, PRIMORDIAL = 6;

/**
 * Why `item` (itemToJson) can't go to a player of `toLevel` whose account id is `toUid`,
 * or "" if it can. Party sharing: for 2 hours after it dropped, any drop except
 * account-bound ones can go to a party member who was there when it dropped.
 */
inline std::string tradeBlock(const nlohmann::json& item, int toLevel, const std::string& toUid, int64_t now) {
  int rarity = item.value("rarity", 0);
  if (rarity >= PRIMORDIAL || !item.value("relic", std::string()).empty()) return "Account-bound";
  if (item.value("ilvl", 1) > toLevel + TRADE_ILVL_OVER) return "Item level too high for them (their level + 10)";
  bool shared = false;
  int64_t dropped = item.value("droppedAt", (int64_t)0);
  if (dropped > 0 && now - dropped < SHARE_WINDOW_MS && item.contains("sharedWith") && item["sharedWith"].is_array())
    for (auto& u : item["sharedWith"])
      if (u.is_string() && u.get<std::string>() == toUid) shared = true;
  if (shared) return "";
  if (rarity >= MYTHIC) return "Bound when it dropped (party members only, for 2 hours)";
  if (item.value("bound", false)) return "Bound to you";
  return "";
}

/** After a trade: Epic and Legendary are tradeable once, then bound to the new owner. */
inline bool bindsOnTrade(int rarity) { return rarity == EPIC || rarity == LEGENDARY; }

}  // namespace hc::coop
