#pragma once
// The built hero's appearance: hair style, hair dye and skin tone on the
// average body (Gemini sheets, exported by tools/export_game_sheets.py into
// assets/characters/hero/). Sheets are dyed and toned once at load time.
#include <array>
#include <string>
#include <vector>

namespace hc {

struct Character;

struct Look {
  std::string hair = "spiky", dye = "silver", skin = "light";
  bool operator==(const Look& o) const { return hair == o.hair && dye == o.dye && skin == o.skin; }
};

struct LookOption { std::string id, label; std::array<unsigned char, 3> rgb{}; };
struct LookData {
  std::vector<LookOption> styles, dyes, skins;
  bool ok() const { return !styles.empty(); }
};
const LookData& looks();
/** Keeps known ids, replaces unknown ones with the defaults. */
Look validLook(Look l);

/**
 * The hero as the world plays it: the kit's skills and stats with the built
 * body's animations, dyed and toned for `look`. Rebuilt only when either changes.
 * Falls back to the kit character if the hero sheets are missing.
 */
const Character& heroCharacter(const std::string& kitId, const Look& look);

/** Draws one frame of the dressed idle (facing down) with its feet at (x, y). */
void drawLookPreview(const Look& look, float x, float y, float scale, double timeMs);

}  // namespace hc
