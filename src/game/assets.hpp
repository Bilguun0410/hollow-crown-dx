#pragma once
// Textures, fonts and drawing helpers on top of raylib.
#include <algorithm>
#include <cstdint>
#include <string>

#include "raylib.h"

namespace hc {

/** Procedurally generated sprite strips (assets/generated): frames of w x h art px, upscaled x3. */
struct SpriteDef { int w, h, frames; };
const SpriteDef& spriteDef(const std::string& name);

namespace assets {

bool init();  // finds the assets folder, loads fonts and shaders
void shutdown();
const std::string& root();

/** Cached texture by path relative to the assets root's parent ("assets/..."). */
const Texture2D& tex(const std::string& path);
/** Generated sprite strip by name ("slime_green", "orb", ...). */
const Texture2D& sprite(const std::string& name);
Shader& fillShader();  // draws a texture's shape in a flat colour (hit flash)
/** Registers a texture made at runtime under `key` (unloads one already there). Pixel-art filtering. */
void put(const std::string& key, Texture2D t);

}  // namespace assets

// ------------------------------------------------------------------ drawing

inline Color rgb(uint32_t hex, float alpha = 1.f) {
  return Color{(unsigned char)((hex >> 16) & 255), (unsigned char)((hex >> 8) & 255), (unsigned char)(hex & 255),
               (unsigned char)(alpha * 255)};
}
inline Color withAlpha(Color c, float a) {
  c.a = (unsigned char)(std::max(0.f, std::min(1.f, a)) * 255);
  return c;
}

/**
 * Draws frame `frame` of a sheet laid out in rows of frameW x frameH cells,
 * anchored at (x, y) by origin (ox, oy in 0..1), like a Phaser sprite.
 */
void drawFrame(const Texture2D& t, int frame, int frameW, int frameH, float x, float y, float ox, float oy,
               float sx, float sy, float rotation, Color tint, bool flipX = false);
/** Whole texture scaled to fit a box (keeps aspect), centred. */
void drawFit(const Texture2D& t, Rectangle box, Color tint = WHITE);
/** Whole texture covering a box (crops), with a vertical focus point 0..1. */
void drawCover(const Texture2D& t, Rectangle box, float focusY = 0.5f, Color tint = WHITE);

enum class FontKind { Body, Pixel };
enum class Align { Left, Center, Right };

struct TextStyle {
  FontKind font = FontKind::Body;
  float size = 20;
  Color color = WHITE;
  Align align = Align::Left;
  float stroke = 0;   // outline thickness (black)
  float shadow = 0;   // drop shadow offset (black)
  Color strokeColor = BLACK;
  float spacing = 0;
};

Vector2 measureText(const std::string& text, const TextStyle& st);
/** Draws UTF-8 text; glyphs the main font lacks fall back to a symbol font. */
void drawText(const std::string& text, float x, float y, const TextStyle& st);
/** Word-wraps to maxWidth; returns the height used. */
float drawTextWrapped(const std::string& text, float x, float y, float maxWidth, const TextStyle& st, float lineGap = 2,
                      bool draw = true);

}  // namespace hc
