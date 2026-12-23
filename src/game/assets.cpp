#include "game/assets.hpp"

#include <cmath>
#include <filesystem>
#include <map>
#include <set>
#include <vector>

#include "common/rules.hpp"

namespace fs = std::filesystem;

namespace hc {

const SpriteDef& spriteDef(const std::string& name) {
  static const std::map<std::string, SpriteDef> DEFS = {
      {"slime_green", {16, 16, 2}}, {"slime_red", {16, 16, 2}}, {"bat", {16, 16, 2}},    {"skeleton", {16, 16, 2}},
      {"scorpion", {16, 16, 2}},    {"imp", {16, 16, 2}},       {"wolf", {16, 16, 2}},   {"wisp", {16, 16, 2}},
      {"golem", {32, 32, 2}},       {"wraith", {32, 32, 2}},    {"pyre", {32, 32, 2}},   {"rime", {32, 32, 2}},
      {"titan", {48, 48, 2}},       {"colossus", {48, 48, 2}},  {"chest", {16, 16, 2}},  {"slash", {16, 16, 1}},
      {"orb", {8, 8, 1}},           {"boulder", {8, 8, 1}},     {"bone", {8, 8, 1}},     {"heart", {8, 8, 1}},
      {"gem_green", {8, 8, 1}},     {"gem_blue", {8, 8, 1}},    {"gem_red", {8, 8, 1}},  {"shard", {8, 8, 1}},
      {"potion", {8, 8, 1}},        {"ether", {8, 8, 1}},       {"shadow", {16, 6, 1}},  {"spark", {5, 5, 1}},
      {"px", {2, 2, 1}},          {"stamina", {8, 8, 1}},     {"totem", {16, 24, 2}},
  };
  static const SpriteDef none{1, 1, 1};
  auto it = DEFS.find(name);
  return it == DEFS.end() ? none : it->second;
}

namespace assets {

namespace {
std::string rootDir;  // folder that contains "assets/"
std::map<std::string, Texture2D> textures;
Texture2D missing{};
Font fontBody{}, fontPixel{}, fontSymbol{};
Shader fill{};

const char* FILL_FS = R"(#version 330
in vec2 fragTexCoord;
in vec4 fragColor;
uniform sampler2D texture0;
uniform vec4 colDiffuse;
out vec4 finalColor;
void main() {
  vec4 t = texture(texture0, fragTexCoord);
  finalColor = vec4(fragColor.rgb, t.a * fragColor.a);
}
)";

// Pixel art stays crisp; painted art (portraits, gear icons) is smoothed.
bool isPixelArt(const std::string& p) {
  for (const char* k : {"generated/", "sprites/", "anims/", "characters/bodies/", "/walk.png", "/run.png", "/idle.png", "/attack.png", "/die.png"})
    if (p.find(k) != std::string::npos) return true;
  return false;
}

std::vector<int> codepoints(const std::string& extra, bool latin) {
  std::set<int> cps;
  if (latin)
    for (int c = 32; c < 256; c++) cps.insert(c);
  const char* s = extra.c_str();
  while (*s) {
    int n = 0;
    int cp = GetCodepointNext(s, &n);
    cps.insert(cp);
    s += n;
  }
  return {cps.begin(), cps.end()};
}

const char* EXTRA = "·…—–’‘“”•→←↑↓×✕★☆✦☠♥◆⚔⛨»✧✎☾≋✚✺☘◈◠◇≫✠◐⇶♜◎⋔↻❂♨♛✪☀❀◉";

Font loadFont(const std::string& file, int size, const std::string& extra, bool latin) {
  auto cps = codepoints(extra, latin);
  Font f = LoadFontEx((rootDir + "/assets/fonts/" + file).c_str(), size, cps.data(), (int)cps.size());
  if (f.texture.id == 0) f = GetFontDefault();
  GenTextureMipmaps(&f.texture);
  SetTextureFilter(f.texture, TEXTURE_FILTER_TRILINEAR);
  return f;
}

bool hasGlyph(const Font& f, int cp) {
  int i = GetGlyphIndex(f, cp);
  // Codepoints the font file lacks still get an entry, but with no advance or pixels.
  return f.glyphs && f.glyphs[i].value == cp && (cp == ' ' || f.glyphs[i].advanceX > 0 || f.recs[i].width > 0);
}

const Font& fontFor(FontKind k) { return k == FontKind::Pixel ? fontPixel : fontBody; }
}  // namespace

const std::string& root() { return rootDir; }

bool init() {
  std::vector<fs::path> candidates = {fs::path(GetApplicationDirectory()), fs::current_path(),
                                      fs::path(GetApplicationDirectory()) / "..", fs::path(GetApplicationDirectory()) / "../.."};
  for (auto& c : candidates) {
    std::error_code ec;
    if (fs::exists(c / "assets" / "generated" / "tiles.png", ec)) {
      rootDir = fs::weakly_canonical(c, ec).string();
      break;
    }
  }
  if (rootDir.empty()) return false;

  Image img = GenImageColor(2, 2, MAGENTA);
  missing = LoadTextureFromImage(img);
  UnloadImage(img);

  fontBody = loadFont("VT323-Regular.ttf", 48, EXTRA, true);
  fontPixel = loadFont("Silkscreen-Regular.ttf", 40, EXTRA, true);
  fontSymbol = loadFont("FreeSerif.ttf", 56, EXTRA, false);
  fill = LoadShaderFromMemory(nullptr, FILL_FS);
  return true;
}

void shutdown() {
  for (auto& [p, t] : textures) UnloadTexture(t);
  textures.clear();
  UnloadTexture(missing);
  UnloadFont(fontBody);
  UnloadFont(fontPixel);
  UnloadFont(fontSymbol);
  UnloadShader(fill);
}

void put(const std::string& key, Texture2D t) {
  auto it = textures.find(key);
  if (it != textures.end() && it->second.id != t.id) UnloadTexture(it->second);
  SetTextureFilter(t, TEXTURE_FILTER_POINT);
  SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
  textures[key] = t;
}

const Texture2D& tex(const std::string& path) {
  auto it = textures.find(path);
  if (it != textures.end()) return it->second;
  std::string full = rootDir + "/" + path;
  Texture2D t = FileExists(full.c_str()) ? LoadTexture(full.c_str()) : Texture2D{};
  if (t.id == 0) {
    static std::set<std::string> warned;  // once per path: the magenta placeholder is drawn instead
    if (warned.insert(path).second) TraceLog(LOG_WARNING, "ASSET missing: %s", path.c_str());
    return missing;
  }
  if (isPixelArt(path)) {
    SetTextureFilter(t, TEXTURE_FILTER_POINT);
  } else {
    GenTextureMipmaps(&t);
    SetTextureFilter(t, TEXTURE_FILTER_TRILINEAR);
  }
  SetTextureWrap(t, TEXTURE_WRAP_CLAMP);
  return textures[path] = t;
}

const Texture2D& sprite(const std::string& name) { return tex("assets/generated/" + name + ".png"); }

Shader& fillShader() { return fill; }

// Exposed to the text helpers below.
const Font& font(FontKind k) { return fontFor(k); }
const Font& symbols() { return fontSymbol; }
bool glyph(const Font& f, int cp) { return hasGlyph(f, cp); }

}  // namespace assets

// ------------------------------------------------------------------ drawing

void drawFrame(const Texture2D& t, int frame, int frameW, int frameH, float x, float y, float ox, float oy, float sx,
               float sy, float rotation, Color tint, bool flipX) {
  int cols = std::max(1, t.width / frameW);
  Rectangle src{(float)((frame % cols) * frameW), (float)((frame / cols) * frameH), (float)frameW, (float)frameH};
  if (flipX) src.width = -src.width;
  float w = frameW * sx, h = frameH * sy;
  Rectangle dst{x, y, w, h};
  DrawTexturePro(t, src, dst, Vector2{ox * w, oy * h}, rotation * RAD2DEG, tint);
}

void drawFit(const Texture2D& t, Rectangle box, Color tint) {
  if (!t.width || !t.height) return;
  float s = std::min(box.width / t.width, box.height / t.height);
  float w = t.width * s, h = t.height * s;
  DrawTexturePro(t, {0, 0, (float)t.width, (float)t.height}, {box.x + (box.width - w) / 2, box.y + (box.height - h) / 2, w, h},
                 {0, 0}, 0, tint);
}

void drawCover(const Texture2D& t, Rectangle box, float focusY, Color tint) {
  if (!t.width || !t.height) return;
  float s = std::max(box.width / t.width, box.height / t.height);
  float sw = box.width / s, sh = box.height / s;
  Rectangle src{(t.width - sw) / 2, (t.height - sh) * focusY, sw, sh};
  DrawTexturePro(t, src, box, {0, 0}, 0, tint);
}

namespace {

struct Run {
  const Font* font;
  int cp;
};

template <class Fn>
float walkGlyphs(const std::string& text, const TextStyle& st, Fn fn) {
  const Font& main = assets::font(st.font);
  const Font& sym = assets::symbols();
  float x = 0;
  const char* s = text.c_str();
  while (*s) {
    int n = 0;
    int cp = GetCodepointNext(s, &n);
    s += n;
    const Font* f = assets::glyph(main, cp) || !assets::glyph(sym, cp) ? &main : &sym;
    float scale = st.size / (float)f->baseSize;
    // Symbols are drawn a touch smaller so they sit on the pixel font's line.
    if (f == &sym) scale *= 0.85f;
    int gi = GetGlyphIndex(*f, cp);
    float adv = (f->glyphs[gi].advanceX ? f->glyphs[gi].advanceX : f->recs[gi].width) * scale;
    fn(*f, cp, x, scale, f == &sym);
    x += adv + st.spacing;
  }
  return x;
}

}  // namespace

Vector2 measureText(const std::string& text, const TextStyle& st) {
  float w = walkGlyphs(text, st, [](const Font&, int, float, float, bool) {});
  return {w, st.size};
}

void drawText(const std::string& text, float x, float y, const TextStyle& st) {
  float w = measureText(text, st).x;
  if (st.align == Align::Center) x -= w / 2;
  else if (st.align == Align::Right) x -= w;
  auto pass = [&](float dx, float dy, Color c) {
    walkGlyphs(text, st, [&](const Font& f, int cp, float gx, float scale, bool sym) {
      float yoff = sym ? st.size * 0.12f : 0;
      DrawTextCodepoint(f, cp, {x + gx + dx, y + dy + yoff}, f.baseSize * scale, c);
    });
  };
  Color k = withAlpha(st.strokeColor, st.color.a / 255.f);
  if (st.shadow > 0) pass(st.shadow, st.shadow, k);
  if (st.stroke > 0) {
    float s = st.stroke;
    for (int i = 0; i < 8; i++) {
      float a = i * kPI / 4;
      pass(std::cos(a) * s, std::sin(a) * s, k);
    }
  }
  pass(0, 0, st.color);
}

float drawTextWrapped(const std::string& text, float x, float y, float maxWidth, const TextStyle& st, float lineGap, bool draw) {
  std::vector<std::string> lines;
  std::string line, word;
  auto flushWord = [&] {
    if (word.empty()) return;
    std::string cand = line.empty() ? word : line + " " + word;
    if (!line.empty() && measureText(cand, st).x > maxWidth) {
      lines.push_back(line);
      line = word;
    } else {
      line = cand;
    }
    word.clear();
  };
  for (char c : text) {
    if (c == ' ') flushWord();
    else if (c == '\n') {
      flushWord();
      lines.push_back(line);
      line.clear();
    } else word += c;
  }
  flushWord();
  if (!line.empty()) lines.push_back(line);
  float lh = st.size + lineGap;
  if (draw) {
    for (size_t i = 0; i < lines.size(); i++) {
      float lx = x;
      if (st.align == Align::Center) lx = x + maxWidth / 2;
      else if (st.align == Align::Right) lx = x + maxWidth;
      drawText(lines[i], lx, y + i * lh, st);
    }
  }
  return lines.size() * lh;
}

}  // namespace hc
