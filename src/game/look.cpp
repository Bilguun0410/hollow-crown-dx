#include "game/look.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <map>

#include <nlohmann/json.hpp>

#include "game/assets.hpp"
#include "game/build.hpp"
#include "game/data.hpp"
#include "game/progression.hpp"
#include "game/state.hpp"

namespace hc {

using json = nlohmann::json;

namespace {

const char* DIR = "assets/characters/hero";
const std::string BODY_DIR = "assets/characters/bodies/";

struct ClipInfo { int perDir = 1; double fps = 10; bool loop = true; std::vector<std::string> rows; };
struct Meta {
  int fw = 0, fh = 0;
  double feetW = 22, feetH = 12, feetX = 0, feetY = 0;
  std::map<std::string, ClipInfo> clips;
  std::array<double, 3> skinRef{214, 160, 124};
  std::map<std::string, std::vector<std::array<float, 4>>> hands;  // clip -> per frame: main x,y, off x,y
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
  if (j.contains("hands") && j["hands"].is_object())  // tools/gen_hand_anchors.py
    for (auto& [name, frames] : j["hands"].items())
      for (auto& h : frames)
        if (h.is_array() && h.size() == 4) m.hands[name].push_back({h[0].get<float>(), h[1].get<float>(), h[2].get<float>(), h[3].get<float>()});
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

/** Loads, recolours and registers the portrait's face sheets under gen/face/<clip>.png. */
bool buildFace(const Look& look) {
  for (const char* clip : {"idle", "attack", "hurt"}) {
    std::string path = assets::root() + "/" + DIR + "/" + look.hair + "/" + clip + ".png";
    if (!FileExists(path.c_str())) return false;
    Image img = LoadImage(path.c_str());
    if (!img.data) return false;
    recolour(img, look);
    assets::put(std::string("gen/face/") + clip + ".png", LoadTextureFromImage(img));
    UnloadImage(img);
  }
  return true;
}

SheetAnim clipAnim(const std::string& bodyId, const std::string& clip) {
  auto it = meta().clips.find(clip);
  if (it == meta().clips.end()) return {};
  const ClipInfo& ci = it->second;
  SheetAnim a;
  a.url = BODY_DIR + bodyId + "/" + clip + ".png";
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

bool heroHand(const std::string& sheetUrl, int frame, bool main, float& dx, float& dy) {
  if (sheetUrl.rfind(BODY_DIR, 0) != 0) return false;
  size_t slash = sheetUrl.rfind('/'), dot = sheetUrl.rfind('.');
  if (slash == std::string::npos || dot == std::string::npos || dot < slash) return false;
  looks();  // loads the metadata
  auto it = meta().hands.find(sheetUrl.substr(slash + 1, dot - slash - 1));
  if (it == meta().hands.end() || frame < 0 || frame >= (int)it->second.size()) return false;
  const auto& h = it->second[(size_t)frame];
  dx = main ? h[0] : h[2];
  dy = main ? h[1] : h[3];
  return true;
}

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
  if (l.body != "class") {  // Class bodies are never picked by id: they follow the job
    const BodyOption* b = bodyOption(l.body);
    if (!b || b->jobId.empty()) l.body.clear();
  }
  return l;
}

const std::vector<BodyOption>& bodies() {
  static const std::vector<BodyOption> list = [] {
    std::vector<BodyOption> v;
    const JobData& J = jobs();
    for (auto& c : J.classes) v.push_back({c.id, c.name, ""});
    for (auto& a : J.archetypes)
      if (a.hidden)
        for (auto* j : J.jobsOf(a.id)) v.push_back({a.id, j->name, j->id});
    return v;
  }();
  return list;
}

const BodyOption* bodyOption(const std::string& id) {
  for (auto& b : bodies())
    if (b.id == id) return &b;
  return nullptr;
}

bool bodyKnown(const GameState& s, const BodyOption& b) { return b.jobId.empty() || s.discovered.count(b.jobId) > 0; }

std::string bodyFor(const std::string& mainJob, const Look& look) {
  if (look.body != "class" && bodyOption(look.body)) return look.body;
  const JobDef* j = jobs().job(mainJob);
  const ArchetypeDef* a = j ? jobs().archetype(j->archetype) : nullptr;
  if (!a) return "fighter";
  return a->hidden && look.body.empty() ? a->id : a->classId;
}

const Character& heroCharacter(const std::string& kitId, const std::string& bodyId) {
  static std::map<std::pair<std::string, std::string>, Character> built;  // nodes stay put: callers keep references
  const Character& kit = character(kitId);
  auto key = std::make_pair(kit.id, bodyId);
  if (auto it = built.find(key); it != built.end()) return it->second;
  if (!looks().ok() || !bodyOption(bodyId) || !FileExists((assets::root() + "/" + BODY_DIR + bodyId + "/walk.png").c_str())) return kit;
  Character c = kit;
  SheetAnim walk = clipAnim(bodyId, "walk");
  c.sprite.url = walk.url;
  c.sprite.frameWidth = walk.frameWidth;
  c.sprite.frameHeight = walk.frameHeight;
  c.sprite.scale = 1;
  c.sprite.framesPerDir = walk.framesPerDir;
  c.sprite.rows = walk.rows;
  c.sprite.body = {meta().feetW, meta().feetH, meta().feetX, meta().feetY};
  c.run = clipAnim(bodyId, "run");
  c.idle = clipAnim(bodyId, "idle");
  c.attackAnim = clipAnim(bodyId, "attack");
  c.skillAnim = clipAnim(bodyId, "skill");
  c.hurtAnim = clipAnim(bodyId, "hurt");
  c.dieAnim = clipAnim(bodyId, "die");
  return built.emplace(key, std::move(c)).first->second;
}

const Character& heroCharacter(const GameState& s) {
  return heroCharacter(s.hero.characterId, bodyFor(s.hero.build.mainJob, s.hero.look));
}

void drawBody(const std::string& bodyId, float x, float y, float scale, double timeMs, bool walking, Color tint) {
  if (!looks().ok()) return;
  SheetAnim a = clipAnim(bodyId, walking ? "walk" : "idle");
  if (!a.has()) return;
  int frame = a.rows["down"] + (int)std::floor(timeMs * (walking ? 6 : a.fps) / 1000) % a.framesPerDir;
  drawFrame(assets::tex(a.url), frame, a.frameWidth, a.frameHeight, x, y, 0.5f, 1, scale, scale, 0, tint);
}

void drawHelmet(const std::string& bodyId, Rectangle box, Color tint) {
  if (!looks().ok()) return;
  const float side = 52;  // sheet pixels around the head, room for horns and hats
  DrawTexturePro(assets::tex(BODY_DIR + bodyId + "/idle.png"), {meta().fw / 2.f - side / 2, 14, side, side}, box, {0, 0}, 0, tint);
}

void drawPortrait(const Look& rawLook, const std::string& bodyId, Rectangle box, Mood mood) {
  static Look shown;
  static bool have = false;
  if (!looks().ok()) return;
  Look look = validLook(rawLook);
  if (!have || !shown.sameFace(look)) {
    if (!buildFace(look)) return;
    shown = look;
    have = true;
  }
  // the first "down" frame of each clip; `top` is where the head starts in it
  struct Face { const char* clip; float cx, top; };
  static const Face FACES[] = {{"idle", 75.5f, 29}, {"attack", 74.5f, 37}, {"hurt", 76.5f, 36}};
  const Face& f = FACES[(int)mood];
  const float side = 44;
  Rectangle src{f.cx - side / 2, f.top, side, side};
  DrawTexturePro(assets::tex(std::string("gen/face/") + f.clip + ".png"), src, box, {0, 0}, 0, WHITE);
  src.x += (float)((int)mood * meta().fw);
  DrawTexturePro(assets::tex(BODY_DIR + bodyId + "/bust.png"), src, box, {0, 0}, 0, WHITE);
}

}  // namespace hc
