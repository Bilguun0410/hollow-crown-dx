#include "game/look.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>

#include <nlohmann/json.hpp>

#include "game/assets.hpp"
#include "game/data.hpp"

namespace hc {

using json = nlohmann::json;

namespace {

const char* DIR = "assets/characters/hero";

struct ClipInfo { int perDir = 1; double fps = 10; bool loop = true; std::vector<std::string> rows; };
struct Meta {
  int fw = 0, fh = 0;
  double feetW = 22, feetH = 12, feetX = 0, feetY = 0;
  std::map<std::string, ClipInfo> clips;
  std::array<double, 3> skinRef{214, 160, 124};
};

Meta& meta() {
  static Meta m;
  return m;
}

std::string label(std::string id) {
  for (auto& c : id)
    if (c == '_') c = ' ';
  if (!id.empty()) id[0] = (char)std::toupper((unsigned char)id[0]);
  return id;
}

LookData load() {
  LookData d;
  std::ifstream f((std::filesystem::path(assets::root()) / DIR / "cosmetics.json").string());
  json j = f ? json::parse(f, nullptr, false) : json();
  if (!j.is_object()) return d;
  Meta& m = meta();
  m.fw = j["frame"][0];
  m.fh = j["frame"][1];
  m.feetW = j["feet"]["width"];
  m.feetH = j["feet"]["height"];
  m.feetX = j["feet"]["offsetX"];
  m.feetY = j["feet"]["offsetY"];
  for (auto& [name, c] : j["clips"].items()) {
    ClipInfo ci;
    ci.perDir = c["framesPerDir"];
    ci.fps = c["fps"];
    ci.loop = c["loop"];
    for (auto& r : c["rows"]) ci.rows.push_back(r);
    m.clips[name] = ci;
  }
  if (j.contains("skinRef")) m.skinRef = {j["skinRef"][0], j["skinRef"][1], j["skinRef"][2]};
  for (auto& s : j["styles"]) d.styles.push_back({s, label(s), {}});
  auto colours = [&](const char* key, std::vector<LookOption>& into) {
    // keep the file's order (json objects are sorted): read the raw dump order
    for (auto& [k, v] : j[key].items()) into.push_back({k, label(k), {v[0], v[1], v[2]}});
  };
  colours("dyes", d.dyes);
  colours("skins", d.skins);
  // skins light to dark
  auto lumOf = [](const LookOption& o) { return o.rgb[0] * 0.299 + o.rgb[1] * 0.587 + o.rgb[2] * 0.114; };
  std::sort(d.skins.begin(), d.skins.end(), [&](auto& a, auto& b) { return lumOf(a) > lumOf(b); });
  return d;
}

// ---- recolouring (port of tools/cosmetics.py)

using RGB = std::array<double, 3>;

std::array<RGB, 7> ramp(const std::array<unsigned char, 3>& base) {
  RGB b{(double)base[0], (double)base[1], (double)base[2]}, cool{22, 18, 40}, warm{255, 244, 228};
  std::array<RGB, 7> out{};
  for (int i = 0; i < 7; i++) {
    double t = i / 6.0;
    for (int c = 0; c < 3; c++) {
      double v;
      if (t < 0.6) {
        double k = t / 0.6;
        v = (cool[c] * (1 - k) + b[c] * k) * (0.6 + 0.4 * k);
      } else {
        double k = (t - 0.6) / 0.4;
        v = b[c] * (1 - 0.5 * k) + warm[c] * 0.5 * k;
      }
      out[i][c] = std::clamp(v, 0.0, 255.0);
    }
  }
  return out;
}

RGB mapRamp(double l, const std::array<RGB, 7>& r) {
  double f = std::clamp(l, 0.0, 1.0) * 6;
  int i0 = std::clamp((int)std::floor(f), 0, 6), i1 = std::min(i0 + 1, 6);
  double fr = f - i0;
  return {r[i0][0] * (1 - fr) + r[i1][0] * fr, r[i0][1] * (1 - fr) + r[i1][1] * fr, r[i0][2] * (1 - fr) + r[i1][2] * fr};
}

double lum(double r, double g, double b) { return r * 0.299 + g * 0.587 + b * 0.114; }

bool isSkin(const Color& p) {
  double r = p.r / 255.0, g = p.g / 255.0, b = p.b / 255.0;
  double mx = std::max({r, g, b}), mn = std::min({r, g, b}), s = (mx - mn) / (mx + 1e-6);
  return r > g && g >= b * 0.95 && s > 0.15 && s < 0.75 && mx > 0.25 && (r - b) > 0.10;
}

const LookOption* find(const std::vector<LookOption>& v, const std::string& id) {
  for (auto& o : v)
    if (o.id == id) return &o;
  return v.empty() ? nullptr : &v.front();
}

/** Dye hair pixels (alpha 254) and re-tone skin pixels; makes the sheet fully opaque. */
void recolour(Image& img, const Look& look) {
  const LookData& L = looks();
  auto hairRamp = ramp(find(L.dyes, look.dye)->rgb);
  auto skinRamp = ramp(find(L.skins, look.skin)->rgb);
  const RGB& ref = meta().skinRef;
  double refL = lum(ref[0], ref[1], ref[2]);
  ImageFormat(&img, PIXELFORMAT_UNCOMPRESSED_R8G8B8A8);
  Color* px = (Color*)img.data;
  for (int i = 0; i < img.width * img.height; i++) {
    Color& p = px[i];
    if (p.a == 0) continue;
    RGB c;
    if (p.a == 254) {
      c = mapRamp(p.r / 255.0 * 0.92 + 0.04, hairRamp);
    } else if (isSkin(p)) {
      c = mapRamp(std::clamp(lum(p.r, p.g, p.b) / refL * 0.62, 0.0, 1.0), skinRamp);
    } else {
      p.a = 255;
      continue;
    }
    p = {(unsigned char)std::lround(c[0]), (unsigned char)std::lround(c[1]), (unsigned char)std::lround(c[2]), 255};
  }
}

/** Loads, recolours and registers every clip of `look` under gen/hero/<slot>/<clip>.png. */
bool buildSheets(const Look& look, const std::string& slot, const std::string& only = "") {
  bool any = false;
  for (auto& [clip, ci] : meta().clips) {
    if (!only.empty() && clip != only) continue;
    std::string path = assets::root() + "/" + DIR + "/" + look.hair + "/" + clip + ".png";
    if (!FileExists(path.c_str())) continue;
    Image img = LoadImage(path.c_str());
    if (!img.data) continue;
    recolour(img, look);
    assets::put("gen/hero/" + slot + "/" + clip + ".png", LoadTextureFromImage(img));
    UnloadImage(img);
    any = true;
  }
  return any;
}

SheetAnim clipAnim(const std::string& slot, const std::string& clip) {
  auto it = meta().clips.find(clip);
  if (it == meta().clips.end()) return {};
  const ClipInfo& ci = it->second;
  SheetAnim a;
  a.url = "gen/hero/" + slot + "/" + clip + ".png";
  a.frameWidth = meta().fw;
  a.frameHeight = meta().fh;
  a.framesPerDir = ci.perDir;
  a.fps = ci.fps;
  a.loop = ci.loop;
  for (size_t r = 0; r < ci.rows.size(); r++) a.rows[ci.rows[r]] = (int)r * ci.perDir;
  // clips with only a "down" row (die) face down whatever the facing
  for (const char* d : {"down", "left", "right", "up"})
    if (!a.rows.count(d)) a.rows[d] = 0;
  return a;
}

}  // namespace

const LookData& looks() {
  static LookData d = load();
  return d;
}

Look validLook(Look l) {
  const LookData& L = looks();
  if (!L.ok()) return l;
  auto fix = [](std::string& v, const std::vector<LookOption>& opts, const std::string& def) {
    for (auto& o : opts)
      if (o.id == v) return;
    v = def;
  };
  Look d;
  fix(l.hair, L.styles, d.hair);
  fix(l.dye, L.dyes, d.dye);
  fix(l.skin, L.skins, d.skin);
  return l;
}

const Character& heroCharacter(const std::string& kitId, const Look& rawLook) {
  static Character built;
  static std::string builtKit;
  static Look builtLook;
  static bool have = false;
  const Character& kit = character(kitId);
  if (!looks().ok()) return kit;
  Look look = validLook(rawLook);
  if (have && builtKit == kit.id && builtLook == look) return built;
  if (!buildSheets(look, "player")) return kit;
  Character c = kit;
  SheetAnim walk = clipAnim("player", "walk");
  c.sprite.url = walk.url;
  c.sprite.frameWidth = walk.frameWidth;
  c.sprite.frameHeight = walk.frameHeight;
  c.sprite.scale = 1;
  c.sprite.framesPerDir = walk.framesPerDir;
  c.sprite.rows = walk.rows;
  c.sprite.body = {meta().feetW, meta().feetH, meta().feetX, meta().feetY};
  c.run = clipAnim("player", "run");
  c.idle = clipAnim("player", "idle");
  c.attackAnim = clipAnim("player", "attack");
  c.skillAnim = clipAnim("player", "skill");
  c.hurtAnim = clipAnim("player", "hurt");
  c.dieAnim = clipAnim("player", "die");
  built = c;
  builtKit = kit.id;
  builtLook = look;
  have = true;
  return built;
}

void drawLookPreview(const Look& rawLook, float x, float y, float scale, double timeMs) {
  static Look shown;
  static bool have = false;
  if (!looks().ok()) return;
  Look look = validLook(rawLook);
  if (!have || !(shown == look)) {
    if (!buildSheets(look, "preview", "walk")) return;
    shown = look;
    have = true;
  }
  SheetAnim walk = clipAnim("preview", "walk");
  int frame = walk.rows["down"] + (int)std::floor(timeMs * 6 / 1000) % walk.framesPerDir;
  drawFrame(assets::tex(walk.url), frame, walk.frameWidth, walk.frameHeight, x, y, 0.5f, 1, scale, scale, 0, WHITE);
}

}  // namespace hc
