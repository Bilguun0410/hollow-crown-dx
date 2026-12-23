#pragma once
// The hero's appearance, in two parts:
//  * the body the world plays: a helmeted one per Class, plus a skin per hidden
//    Archetype, worn once its job is discovered (tools/gen_class_bodies.py);
//  * the portrait: the face under the helmet, with its hair style, dye and skin
//    tone (assets/characters/hero/, dyed and toned once when they change).
#include <array>
#include <string>
#include <vector>

#include "raylib.h"

namespace hc {

struct Character;
struct GameState;

struct Look {
  std::string hair = "spiky", dye = "silver", skin = "light";
  std::string body;  // "": follows the Main Job; "class": always the Class body; else a discovered skin's id
  bool sameFace(const Look& o) const { return hair == o.hair && dye == o.dye && skin == o.skin; }
};

struct LookOption { std::string id, label; std::array<unsigned char, 3> rgb{}; };
struct LookData {
  std::vector<LookOption> styles, dyes, skins;
  bool ok() const { return !styles.empty(); }
};
const LookData& looks();
/** Keeps known ids, replaces unknown ones with the defaults. */
Look validLook(Look l);

/** A body: a Class's (jobId empty) or a skin that comes with discovering `jobId`. */
struct BodyOption { std::string id, label, jobId; };
/** The 4 Class bodies, then the 6 discoverable skins. */
const std::vector<BodyOption>& bodies();
const BodyOption* bodyOption(const std::string& id);
bool bodyKnown(const GameState& s, const BodyOption& b);
/** The body this Main Job and look come out as. */
std::string bodyFor(const std::string& mainJob, const Look& look);

/**
 * The hero as the world plays it: the kit's skills and stats with a body's
 * animations. Falls back to the kit character if the body's sheets are missing.
 */
const Character& heroCharacter(const std::string& kitId, const std::string& bodyId);
/** This game's hero. */
const Character& heroCharacter(const GameState& s);

/**
 * Where a hand is in one frame of a body's sheet, relative to the feet point
 * (from cosmetics.json "hands"). `main`: the weapon hand. False for other sheets.
 */
bool heroHand(const std::string& sheetUrl, int frame, bool main, float& dx, float& dy);

/** Draws a body facing us with its feet at (x, y); `walking` steps on the spot. */
void drawBody(const std::string& bodyId, float x, float y, float scale, double timeMs, bool walking = false, Color tint = WHITE);
/** Just the helmet, filling a square box. */
void drawHelmet(const std::string& bodyId, Rectangle box, Color tint = WHITE);

enum class Mood { Calm, Fierce, Hurt };
/** The face under the helmet in the body's armour, filling a square box. */
void drawPortrait(const Look& look, const std::string& bodyId, Rectangle box, Mood mood = Mood::Calm);

}  // namespace hc
