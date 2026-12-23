// Title screen, menu (hero / passives / inventory / achievements), shrine
// shop, perk picker, game over and victory screens.
#include <cctype>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include <set>

#include "game/build.hpp"
#include "game/data.hpp"
#include "game/economy.hpp"
#include "game/elements.hpp"
#include "game/enemies.hpp"
#include "game/net_client.hpp"
#include "game/sfx.hpp"
#include "game/state.hpp"
#include "game/progression.hpp"
#include "game/endgame.hpp"
#include "common/coop_rules.hpp"
#include "game/ui.hpp"
#include "game/util.hpp"

namespace hc::ui {

namespace {

Color mix(Color a, Color b, float t) {
  return Color{(unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t), (unsigned char)(a.b + (b.b - a.b) * t), 255};
}

std::string thousands(int v) {
  std::string t = std::to_string(std::abs(v));
  for (int i = (int)t.size() - 3; i > 0; i -= 3) t.insert((size_t)i, ",");
  return v < 0 ? "-" + t : t;
}
std::string capWord(std::string w) {
  if (!w.empty()) w[0] = (char)std::toupper((unsigned char)w[0]);
  return w;
}
std::string upper(std::string s) {
  for (auto& c : s) c = (char)std::toupper((unsigned char)c);
  return s;
}

std::string fmtPct(double p) {
  char buf[16];
  std::snprintf(buf, sizeof buf, p < 0.1 ? "%.1f%%" : "%.0f%%", p * 100);
  return buf;
}

/** A small rounded label ("Attack +3"); returns its width. */
float chip(float x, float y, const std::string& text, bool draw = true) {
  TextStyle st{FontKind::Body, 17, col::silver};
  float w = measureText(text, st).x + 14;
  if (draw) {
    DrawRectangleRounded({x, y, w, 22}, 0.3f, 4, col::panel2);
    DrawRectangleRoundedLinesEx({x, y, w, 22}, 0.3f, 4, 1, col::line);
    drawText(text, x + 7, y + 2, st);
  }
  return w;
}

/** Flowing chips; returns the height used. */
float chips(float x, float y, float maxW, const std::vector<std::string>& items) {
  float cx = x, cy = y;
  for (auto& t : items) {
    float w = chip(0, 0, t, false);
    if (cx > x && cx + w > x + maxW) cx = x, cy += 26;
    chip(cx, cy, t);
    cx += w + 6;
  }
  return items.empty() ? 0 : cy - y + 26;
}

bool closeButton(Rectangle win) {
  Rectangle r{win.x + win.width - 44, win.y + 10, 32, 30};
  return button(r, "✕", true, false, 14);
}

Rectangle centeredWindow(float w, float h) {
  w = std::min(w, F().w - 40);
  h = std::min(h, F().h - 40);
  return {(F().w - w) / 2, (F().h - h) / 2, w, h};
}

/** Clicking the dimmed backdrop outside a window closes the overlay. */
void closeOnBackdrop(Rectangle win) {
  if (F().clicked && !hovered(win)) {
    F().clicked = false;
    A::closeOverlay();
  }
}

void price(float& x, float y, const std::vector<std::pair<std::string, int>>& cost) {
  for (auto& [cur, n] : cost) {
    drawFit(assets::tex(hc::currency(cur).icon), {x, y + 2, 20, 20});
    drawText(std::to_string(n), x + 24, y, {FontKind::Body, 22, col::text});
    x += 24 + measureText(std::to_string(n), {FontKind::Body, 22}).x + 10;
  }
}

float priceWidth(const std::vector<std::pair<std::string, int>>& cost) {
  float w = 0;
  for (auto& [cur, n] : cost) w += 24 + measureText(std::to_string(n), {FontKind::Body, 22}).x + 10;
  return w;
}

bool affordable(const std::vector<std::pair<std::string, int>>& cost) {
  for (auto& [cur, n] : cost)
    if (S().wallet[cur] < n) return false;
  return true;
}

// ------------------------------------------------------------------ passive card

/** Draws a passive card; returns true when clicked (if clickable). */
bool passiveCard(Rectangle r, const std::string& id, int rank, int hotkey, bool clickable) {
  const Passive* p = passive(id);
  if (!p) return false;
  const Rarity& rar = rarity(p->rarity);
  Color rc = rgb(rar.color);
  bool hot = clickable && hovered(r);
  if (hot) F().wantsPointer = true;
  bool glow = p->rarity == "legendary" || p->rarity == "mythic";
  if (glow || hot) {
    float pulse = glow ? (float)(0.5 + 0.5 * std::sin(GetTime() * kPI / 1.6)) : 0.6f;
    for (int i = 1; i <= 4; i++)
      DrawRectangleRoundedLinesEx({r.x - i * 2.f, r.y - i * 2.f, r.width + i * 4.f, r.height + i * 4.f}, 0.06f, 6, 2,
                                  withAlpha(rc, (0.22f - i * 0.045f) * (0.6f + pulse)));
  }
  float lift = hot ? -3 : 0;
  r.y += lift;
  DrawRectangleRounded(r, 0.06f, 6, mix(rgb(0x11141b), rc, 0.18f));
  DrawRectangleRoundedLinesEx(r, 0.06f, 6, 2, rc);
  float cx = r.x + r.width / 2;
  if (hotkey > 0) {
    Rectangle hk{r.x + 8, r.y + 8, 22, 22};
    DrawRectangleRec(hk, withAlpha(BLACK, 0.5f));
    DrawRectangleLinesEx(hk, 1, rc);
    drawText(std::to_string(hotkey), hk.x + 11, hk.y + 1, {FontKind::Body, 20, col::text, Align::Center});
  }
  drawText(upper(rar.label), cx, r.y + 12, {FontKind::Pixel, 10, rc, Align::Center});
  drawText(p->icon, cx, r.y + 30, {FontKind::Body, 40, rc, Align::Center, 0, 0});
  drawText(p->name, cx, r.y + 82, {FontKind::Pixel, 13, col::text, Align::Center});
  drawTextWrapped(p->desc, r.x + 12, r.y + 104, r.width - 24, {FontKind::Body, 18, col::silver, Align::Center}, 0);
  float pipW = 10, gap = 5, total = p->max * pipW + (p->max - 1) * gap;
  for (int i = 0; i < p->max; i++) {
    Rectangle pip{cx - total / 2 + i * (pipW + gap), r.y + r.height - 20, pipW, pipW};
    if (i < rank) DrawRectangleRec(pip, rc);
    DrawRectangleLinesEx(pip, 2, rc);
  }
  return clickable && clickedIn({r.x, r.y - lift, r.width, r.height});
}

/** Hair style, hair colour and skin tone for the portrait, in a column `w` wide. Returns the height used. */
float portraitControls(float x, float y, float w, Look& look) {
  const LookData& LD = looks();
  float y0 = y;
  int si = 0, n = (int)LD.styles.size();
  for (int i = 0; i < n; i++)
    if (LD.styles[i].id == look.hair) si = i;
  drawText("HAIR", x, y, {FontKind::Pixel, 10, col::muted});
  if (button({x, y + 14, 28, 26}, "<", true, false, 12)) look.hair = LD.styles[(si + n - 1) % n].id;
  drawText(LD.styles[si].label, x + w / 2, y + 16, {FontKind::Body, 19, col::text, Align::Center});
  if (button({x + w - 28, y + 14, 28, 26}, ">", true, false, 12)) look.hair = LD.styles[(si + 1) % n].id;
  y += 50;
  auto swatches = [&](const char* title, const std::vector<LookOption>& opts, std::string& value) {
    drawText(title, x, y, {FontKind::Pixel, 10, col::muted});
    float sw = std::min(20.f, (w - 3 * (opts.size() - 1)) / opts.size());
    for (size_t i = 0; i < opts.size(); i++) {
      Rectangle r{x + i * (sw + 3), y + 14, sw, sw};
      Color c{opts[i].rgb[0], opts[i].rgb[1], opts[i].rgb[2], 255};
      DrawRectangleRec(r, c);
      bool sel = opts[i].id == value;
      DrawRectangleLinesEx(r, sel ? 2 : 1, sel ? col::expHi : hovered(r) ? col::lineHi : col::line);
      if (hovered(r)) F().wantsPointer = true;
      if (clickedIn(r)) value = opts[i].id;
    }
    for (auto& o : opts)
      if (o.id == value) drawText(o.label, x + w, y - 2, {FontKind::Body, 16, col::silver, Align::Right});
    y += 42;
  };
  swatches("HAIR DYE", LD.dyes, look.dye);
  swatches("SKIN", LD.skins, look.skin);
  return y - y0;
}

void portraitFrame(const Look& look, const std::string& bodyId, Rectangle r) {
  DrawRectangleRec(r, rgb(0x0d1016));
  drawPortrait(look, bodyId, {r.x + 2, r.y + 2, r.width - 4, r.height - 4});
  DrawRectangleLinesEx(r, 2, col::line);
}

}  // namespace

// ------------------------------------------------------------------ title screen

TitleChoice titleScreen(NetClient* net) {
  static std::string characterId = DEFAULT_CHARACTER;
  static std::string jobId = DEFAULT_CHARACTER;
  static Look look;  // the Shadowblade job uses the Shadowblade kit
  static std::string name = character(DEFAULT_CHARACTER).defaultName;
  static bool nameFocused = false, addrFocused = false, confirming = false;
  static TitleChoice::Online online = TitleChoice::Online::Solo;
  static std::string address;
  static bool init = false;
  auto& s = S();
  if (!init) {
    init = true;
    address = s.settings.server;
    if (!address.empty()) online = TitleChoice::Online::Join;
  }
  const Character& ch = character(characterId);
  float W = F().w, H = F().h;
  TitleChoice out;

  auto makeChoice = [&](TitleChoice::Kind kind) {
    out.kind = kind;
    out.name = name;
    out.characterId = characterId;
    out.mainJob = jobId;
    out.look = look;
    out.online = online;
    out.address = address;
  };
  auto start = [&] {
    if (s.hasSave) confirming = true;
    else makeChoice(TitleChoice::NewGame);
  };

  // backdrop
  drawCover(assets::tex("assets/background.png"), {0, 0, W, H}, 0.5f);
  DrawRectangleGradientV(0, 0, (int)W, (int)H, withAlpha(rgb(0x0b0d12), 0.35f), withAlpha(rgb(0x0b0d12), 0.85f));

  float innerW = 800;
  float x0 = (W - innerW) / 2;
  float y0 = std::max(24.f, H / 2 - 300);
  drawText("Hollow Crown", W / 2, y0, {FontKind::Pixel, 52, col::text, Align::Center, 0, 4});
  drawText("A tale of moss, bone and shadow", W / 2, y0 + 64, {FontKind::Body, 26, col::silver, Align::Center, 0, 2});

  // ---- main job select: Class > Archetype > Job
  const JobData& JD = jobs();
  const JobDef* job = JD.job(jobId);
  if (!job && !JD.jobs.empty()) job = &JD.jobs.front(), jobId = job->id;
  const ArchetypeDef* arch = job ? JD.archetype(job->archetype) : nullptr;
  std::string classId = arch ? arch->classId : "";
  const float CARD_H = 122;
  Rectangle hp{x0, y0 + 110, 476, 382 + CARD_H - 24};
  panel(hp);
  heading("Choose your character", hp.x + 16, hp.y + 14);
  {
    size_t hiddenLooks = 0;
    for (auto& bo : bodies()) hiddenLooks += !bo.jobId.empty();
    drawText(std::to_string(hiddenLooks) + " more to discover", hp.x + hp.width - 16, hp.y + 11, {FontKind::Body, 17, col::muted, Align::Right});
  }
  auto pickJob = [&](const JobDef* jb) {
    if (!jb || jb->id == jobId) return;
    // Swap in the kit's default name unless the player typed their own.
    if (name == character(ch.id).defaultName) name = character(jb->kit).defaultName;
    jobId = jb->id;
    characterId = jb->kit;
  };
  float bw = (hp.width - 32 - 3 * 6) / 4;
  for (size_t i = 0; i < JD.classes.size(); i++) {
    const ClassDef& c = JD.classes[i];
    Rectangle r{hp.x + 16 + i * (bw + 6), hp.y + 36, bw, CARD_H};
    bool on = c.id == classId, hot = hovered(r);
    if (hot) F().wantsPointer = true;
    DrawRectangleRec(r, on ? rgb(0x22304a) : hot ? rgb(0x1c222e) : rgb(0x12151c));
    DrawRectangleLinesEx(r, 2, on ? col::expHi : hot ? col::lineHi : col::line);
    DrawEllipse((int)(r.x + bw / 2), (int)(r.y + CARD_H - 28), 22, 5, withAlpha(BLACK, 0.4f));
    drawBody(c.id, r.x + bw / 2, r.y + CARD_H - 24, 1, GetTime() * 1000, on, on || hot ? WHITE : rgb(0xb4b8c4));
    drawText(c.name, r.x + bw / 2, r.y + CARD_H - 19, {FontKind::Pixel, 12, on ? col::text : col::silver, Align::Center});
    if (clickedIn(r) && !on) {
      auto as = JD.archetypesOf(c.id);
      if (!as.empty()) {
        auto js = JD.jobsOf(as.front()->id);
        if (!js.empty()) pickJob(js.front());
      }
    }
  }
  auto archs = JD.archetypesOf(classId);
  for (size_t i = 0; i < archs.size() && i < 4; i++) {
    Rectangle r{hp.x + 16 + i * (bw + 6), hp.y + 42 + CARD_H, bw, 28};
    if (button(r, archs[i]->name, true, arch && archs[i]->id == arch->id, 10) && archs[i] != arch) {
      auto js = JD.jobsOf(archs[i]->id);
      if (!js.empty()) pickJob(js.front());
    }
  }
  auto js = arch ? JD.jobsOf(arch->id) : std::vector<const JobDef*>{};
  float jw = (hp.width - 32 - 6) / 2;
  for (size_t i = 0; i < js.size() && i < 2; i++) {
    Rectangle r{hp.x + 16 + i * (jw + 6), hp.y + 76 + CARD_H, jw, 34};
    if (button(r, js[i]->name, true, js[i]->id == jobId, 14)) pickJob(js[i]);
  }
  float dy = hp.y + 118 + CARD_H;
  if (job) {
    const ClassDef* cd = JD.cls(classId);
    float ix = hp.x + 16;
    drawText(jobPath(jobId), ix, dy, {FontKind::Pixel, 12, col::expHi});
    drawText(cd ? cd->role : "", ix, dy + 20, {FontKind::Body, 19, col::muted});
    drawText("Element: " + elementLabel(*job), ix, dy + 42, {FontKind::Body, 19, col::text});
    dy += 64;
    std::string aff = "Affinity: ";
    for (size_t i = 0; i < 2; i++) {
      for (auto& ad : JD.attributes)
        if (ad.id == job->affinity[i]) aff += ad.name;
      if (!i) aff += " & ";
    }
    drawText(aff + " (+20% from each point)", hp.x + 16, dy, {FontKind::Body, 19, col::text});
    dy += 22;
    {
      const Character& kit = character(job->kit);
      bool own = kit.className == job->name;
      drawText(own && !kit.skillLine.empty() ? kit.skillLine
                                             : "Has two hidden evolutions. Uses the " + kit.className + " kit for now.",
               hp.x + 16, dy, {FontKind::Body, 17, own ? col::expHi : col::muted});
    }
    dy += 28;
    // stat shape: class weights + archetype shift (all classes share the same total)
    std::map<std::string, double> w = cd ? cd->w : std::map<std::string, double>{};
    if (arch) {
      w[arch->from] -= 0.1;
      w[arch->to] += 0.1;
    }
    struct SB { const char* k; const char* label; };
    const SB rows[] = {{"hp", "HP"}, {"def", "DEF"}, {"res", "RES"}, {"atk", "ATK"}, {"matk", "MATK"}, {"mp", "MP"}, {"agility", "AGI"}};
    int n = 0;
    for (const SB& sb : rows) {
      double v = w.count(sb.k) ? w[sb.k] : 0;
      if (std::string(sb.k) == "agility" && v <= 0) continue;
      float bx = hp.x + 16 + (n % 2) * 222, by = dy + (n / 2) * 20;
      drawText(sb.label, bx, by, {FontKind::Pixel, 11, col::silver});
      Rectangle tr{bx + 50, by + 3, 150, 8};
      DrawRectangleRec(tr, rgb(0x0a0c10));
      DrawRectangleRec({tr.x, tr.y, (float)(tr.width * std::min(v, 1.6) / 1.6), tr.height}, v >= 1.15 ? col::expHi : col::exp);
      n++;
    }
    dy += ((n + 1) / 2) * 20 + 10;
  }
  float ny = hp.y + hp.height - 42;
  drawText("NAME", hp.x + 16, ny + 9, {FontKind::Pixel, 12, col::muted});
  std::string before = name;
  textInput({hp.x + 70, ny, hp.width - 86, 34}, name, nameFocused, 14);
  if (nameFocused)
    for (int k : F().keys)
      if (k == KEY_ENTER || k == KEY_KP_ENTER) start();

  // ---- right column
  float rx = x0 + 494, ry = y0 + 110, rw = 306;
  if (s.hasSave) {
    std::string label = "Continue · " + s.savedName;
    if (const JobDef* sj = jobs().job(s.savedJob)) label += " (" + sj->name + ")";
    if (button({rx, ry, rw, 46}, label, true, true, 13)) makeChoice(TitleChoice::Continue);
    ry += 56;
  }
  if (button({rx, ry, rw, 46}, "New game", true, !s.hasSave, 14)) start();
  ry += 60;

  Rectangle op{rx, ry, rw, online == TitleChoice::Online::Solo ? 92.f : 136.f};
  panel(op);
  heading("Play", op.x + 14, op.y + 12);
  const char* modes[] = {"Solo", "Join", "Host"};
  for (int i = 0; i < 3; i++) {
    Rectangle b{op.x + 14 + i * 94.f, op.y + 34, 88, 32};
    bool on = (int)online == i;
    if (button(b, modes[i], true, on, 13)) online = (TitleChoice::Online)i;
  }
  if (online == TitleChoice::Online::Solo) {
    drawText("Hidden co-op bosses need a friend.", op.x + 14, op.y + 70, {FontKind::Body, 17, col::muted});
  } else if (online == TitleChoice::Online::Join) {
    textInput({op.x + 14, op.y + 76, op.width - 28, 32}, address, addrFocused, 64, "host:port (e.g. 192.168.1.5)");
    drawText("Default port " + std::to_string(DEFAULT_PORT), op.x + 14, op.y + 112, {FontKind::Body, 16, col::muted});
  } else {
    drawTextWrapped("Runs a server here. Friends choose Join and enter this computer's IP (port " + std::to_string(DEFAULT_PORT) + ").",
                    op.x + 14, op.y + 74, op.width - 28, {FontKind::Body, 17, col::muted}, 0);
  }
  ry += op.height + 12;
  if (net && net->status() == NetClient::Status::Failed && !net->error().empty())
    drawText("Last attempt: " + net->error(), rx, ry - 6, {FontKind::Body, 16, col::hpHi});

  // ---- portrait: the face under the helmet
  Rectangle help{rx, ry + 10, rw, 176};
  if (looks().ok()) {
    panel(help);
    heading("Portrait", help.x + 14, help.y + 12);
    Rectangle pv{help.x + 14, help.y + 36, 112, 112};
    portraitFrame(look, classId, pv);
    drawText("Under the helmet", pv.x + pv.width / 2, pv.y + pv.height + 5, {FontKind::Body, 16, col::muted, Align::Center});
    float lx = pv.x + pv.width + 14;
    portraitControls(lx, help.y + 36, help.x + help.width - 14 - lx, look);
  } else {
    help.height = 116;
    panel(help);
    std::string special = character(characterId).special.name;
    for (auto& c : special) c = (char)std::tolower((unsigned char)c);
    drawText("WASD move · Shift sprint", help.x + 14, help.y + 12, {FontKind::Body, 19, col::text});
    drawText("J slash (hold: charge) · K " + special, help.x + 14, help.y + 36, {FontKind::Body, 19, col::text});
    drawText("L dash · H recall · U ult · N map", help.x + 14, help.y + 60, {FontKind::Body, 19, col::text});
    drawText("Slay monsters, loot chests, fell the bosses.", help.x + 14, help.y + 86, {FontKind::Body, 17, col::muted});
  }
  if (!confirming && button({rx, help.y + help.height + 12, rw, 40}, "Quit game", true, false, 13)) A::quitGame();

  // ---- overwrite confirmation (window.confirm in the web version)
  if (confirming) {
    overlayDim(0.6f);
    Rectangle win = centeredWindow(440, 170);
    panel(win, 1);
    drawTextWrapped("Start over? This replaces " + s.savedName + "'s saved journey.", win.x + 24, win.y + 26, win.width - 48,
                    {FontKind::Body, 24, col::text, Align::Center}, 2);
    if (button({win.x + win.width / 2 - 170, win.y + win.height - 62, 160, 40}, "Cancel")) confirming = false;
    if (button({win.x + win.width / 2 + 10, win.y + win.height - 62, 160, 40}, "Start over", true, true)) {
      confirming = false;
      makeChoice(TitleChoice::NewGame);
    }
    for (int k : F().keys)
      if (k == KEY_ESCAPE) confirming = false;
    out.kind = out.kind == TitleChoice::None ? TitleChoice::None : out.kind;
  }
  if (out.kind != TitleChoice::None) {
    nameFocused = addrFocused = false;
    sfx::coin();
  }
  return out;
}

// ------------------------------------------------------------------ menu

namespace {

/** Hero tab, left: the body in play, the looks found so far, and the portrait. Returns the height used. */
float looksColumn(Rectangle b) {
  auto& s = S();
  if (!looks().ok()) {
    drawFit(assets::tex(character(s.hero.characterId).art.fullbody), {b.x, b.y, b.width, 420});
    return 420;
  }
  const std::string& mainJob = s.hero.build.mainJob;
  Look look = s.hero.look;
  std::string worn = bodyFor(mainJob, look);
  float y = b.y;
  Rectangle stage{b.x, y, b.width, 186};
  DrawRectangleRec(stage, rgb(0x12151c));
  DrawRectangleLinesEx(stage, 2, col::line);
  DrawEllipse((int)(b.x + b.width / 2), (int)(y + stage.height - 16), 36, 8, withAlpha(BLACK, 0.4f));
  drawBody(worn, b.x + b.width / 2, y + stage.height - 10, 1.6f, GetTime() * 1000);
  y += stage.height + 12;

  // the Class body, then every skin; the ones not found yet are silhouettes
  Look plain;
  plain.body = "class";
  std::string classBody = bodyFor(mainJob, plain), natural = bodyFor(mainJob, Look{});
  std::vector<const BodyOption*> tiles = {bodyOption(classBody)};
  int found = 0, skins = 0;
  for (auto& o : bodies())
    if (!o.jobId.empty()) tiles.push_back(&o), skins++, found += bodyKnown(s, o);
  heading("Looks · " + std::to_string(found) + " / " + std::to_string(skins) + " found", b.x, y);
  y += 20;
  const int cols = 4;
  float cell = (b.width - (cols - 1) * 4) / cols;
  const BodyOption* shown = bodyOption(worn);
  for (size_t i = 0; i < tiles.size(); i++) {
    const BodyOption* o = tiles[i];
    if (!o) continue;
    Rectangle r{b.x + (i % cols) * (cell + 4), y + (i / cols) * (cell + 4), cell, cell};
    bool known = bodyKnown(s, *o), on = o->id == worn, hot = hovered(r);
    DrawRectangleRec(r, on ? rgb(0x22304a) : known ? rgb(0x12151c) : rgb(0x333c4e));
    drawHelmet(o->id, {r.x + 2, r.y + 2, r.width - 4, r.height - 4}, known ? WHITE : rgb(0x05060a));
    if (!known) drawText("?", r.x + cell / 2, r.y + cell / 2 - 7, {FontKind::Pixel, 14, col::muted, Align::Center});
    DrawRectangleLinesEx(r, on ? 2 : 1, on ? col::expHi : hot ? col::lineHi : col::line);
    if (hot) shown = o;
    if (known && hot) F().wantsPointer = true;
    if (known && clickedIn(r)) look.body = o->id == natural ? "" : o->id == classBody ? "class" : o->id;
  }
  y += ((tiles.size() + cols - 1) / cols) * (cell + 4) + 4;
  if (shown) {
    const JobDef* j = jobs().job(shown->jobId);
    bool known = bodyKnown(s, *shown);
    drawText(known ? shown->label : "Not found yet", b.x, y, {FontKind::Body, 19, known ? col::text : col::muted});
    // room for the longest hint, so the page doesn't move under the mouse
    drawTextWrapped(!j ? "Your Class armour." : known ? "Wear it with any job." : "\"" + j->discover.hint + "\"", b.x, y + 20, b.width,
                    {FontKind::Body, 16, col::muted}, 0);
  }
  y += 62;

  heading("Portrait", b.x, y);
  y += 20;
  portraitFrame(look, worn, {b.x + (b.width - 112) / 2, y, 112, 112});
  y += 122;
  y += portraitControls(b.x, y, b.width, look);
  if (look.body != s.hero.look.body || !look.sameFace(s.hero.look)) {
    s.hero.look = look;
    A::saveSoon();
  }
  return y - b.y;
}

float heroTab(Rectangle b) {
  auto& s = S();
  const Character& ch = character(s.hero.characterId);
  Stats st = A::getStats(s);
  const Hero& hero = s.hero;
  bool maxed = hero.level >= A::MAX_LEVEL;

  float colA = std::min(170.f, b.width * 0.2f), colC = std::min(240.f, b.width * 0.3f);
  float colB = b.width - colA - colC - 40;
  float leftH = looksColumn({b.x, b.y, colA, b.height});

  float x = b.x + colA + 20, y = b.y;
  drawText(hero.name, x, y, {FontKind::Pixel, 22, col::text});
  y += 30;
  const JobData& JD = jobs();
  const Build& bd = hero.build;
  const JobDef* mj = JD.job(bd.mainJob);
  drawText((mj ? mj->name : ch.className) + " · Level " + std::to_string(hero.level), x, y, {FontKind::Body, 20, col::muted});
  y += 26;
  if (maxed) {  // phase 10: past level 100 the bar fills Paragon levels
    auto& sp = S().paragon;
    bar("exp", {x, y + 6, colB - 130, 8}, sp.exp, paragon::expToNext(sp.level), "", false);
    drawText("Paragon " + std::to_string(sp.level), x + colB - 122, y, {FontKind::Body, 18, col::expHi});
  } else {
    bar("exp", {x, y + 6, colB - 130, 8}, hero.exp, A::expToNext(hero.level), "", false);
    drawText(std::to_string((long long)hero.exp) + " / " + std::to_string(A::expToNext(hero.level)) + " EXP", x + colB - 122, y,
             {FontKind::Body, 18, col::silver});
  }
  y += 30;

  // ---- jobs
  heading("Jobs", x, y);
  y += 22;
  auto jobLine = [&](const std::string& label, const std::string& id) {
    drawText(label, x, y + 2, {FontKind::Pixel, 11, col::muted});
    if (const JobDef* jb = JD.job(id)) {
      auto it = bd.jobLevels.find(id);
      JobProgress jp = it != bd.jobLevels.end() ? it->second : JobProgress{};
      std::string tn = jobTierName(bd, id);
      std::string path = jobPath(id) + (tn != jb->name ? " (" + tn + ")" : std::string());
      float size = 20;
      while (size > 14 && measureText(path, {FontKind::Body, size}).x > colB - 80) size -= 1;  // long evolved names
      drawText(path, x + 70, y + (20 - size) / 2, {FontKind::Body, size, col::text});
      y += 21;
      drawText(elementLabel(*jb) + " · " + tierName(jp.tier) + " job Lv. " + std::to_string(jp.level) + "/" + std::to_string(JOB_MAX_LEVEL), x + 70, y,
               {FontKind::Body, 18, col::muted});
    } else {
      drawText("None (adds skills & traits, earns 50% EXP)", x + 70, y, {FontKind::Body, 19, col::muted});
    }
    y += 24;
  };
  jobLine("MAIN", bd.mainJob);
  jobLine("SUB", bd.subJob);
  if (hero.level < SUBJOB_LEVEL) {
    drawText("Sub-Job slot opens at level " + std::to_string(SUBJOB_LEVEL) + ".", x + 70, y, {FontKind::Body, 18, col::muted});
    y += 24;
  } else {
    // cycle through every job except the Main Job
    std::vector<std::string> options = {""};
    for (auto& jb : JD.jobs)
      if (jb.id != bd.mainJob && jobKnown(s, jb.id)) options.push_back(jb.id);
    int cur = 0;
    for (size_t i = 0; i < options.size(); i++)
      if (options[i] == bd.subJob) cur = (int)i;
    int n = (int)options.size();
    if (button({x + 70, y, 40, 28}, "<", true, false, 13)) A::setSubJob(options[(cur + n - 1) % n]);
    if (button({x + 116, y, 40, 28}, ">", true, false, 13)) A::setSubJob(options[(cur + 1) % n]);
    if (!bd.subJob.empty() && button({x + 162, y, 70, 28}, "Clear", true, false, 11)) A::setSubJob("");
    y += 36;
  }

  // ---- attributes
  int unspent = A::unspentPoints();
  heading("Attributes · " + std::to_string(unspent) + " to spend", x, y);
  if (A::canRespec()) {
    if (button({x + colB - 110, y - 4, 110, 24}, "Reset (free)", true, false, 10)) A::resetAttributes();
  } else {
    Cost rc = econ::respecCost(s.hero.level, s.respecs);
    std::string label = "Reset (" + thousands(rc[0].second) + " gold)";
    float bw = measureText(label, {FontKind::Body, 15}).x + 24;
    if (button({x + colB - bw, y - 4, bw, 24}, label, A::canPay(rc), false, 10)) A::paidRespec();
  }
  y += 24;
  std::string hoverDesc;
  for (auto& ad : JD.attributes) {
    auto it = bd.attrs.find(ad.id);
    int pts = it != bd.attrs.end() ? it->second : 0;
    bool affinity = mj && (mj->affinity[0] == ad.id || mj->affinity[1] == ad.id);
    drawText(ad.name, x, y + 4, {FontKind::Body, 20, affinity ? col::expHi : col::text});
    if (button({x + 96, y, 26, 26}, "-", A::canRespec() && pts > 0, false, 13)) A::allocate(ad.id, -1);
    drawText(std::to_string(pts), x + 144, y + 4, {FontKind::Body, 20, col::text, Align::Center});
    bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
    if (button({x + 166, y, 26, 26}, "+", unspent > 0, unspent > 0, 13)) A::allocate(ad.id, shift ? 5 : 1);
    char eff[24];
    std::snprintf(eff, sizeof eff, "= %.0f", effectivePoints(bd, ad.id, hero.level));
    drawText(eff, x + 202, y + 4, {FontKind::Body, 18, col::muted});
    if (hovered({x, y, colB, 28})) hoverDesc = ad.name + ": " + ad.desc;
    y += 29;
  }
  y += drawTextWrapped(hoverDesc.empty() ? "Gold names get +20% from the job's affinity. Shift-click adds 5. Points count half past 100 "
                                           "and a quarter past 300. Hover a row for what it does."
                                         : hoverDesc,
                       x, y, colB, {FontKind::Body, 17, hoverDesc.empty() ? col::muted : col::silver}, 0) + 2;
  if (!A::canRespec()) {
    drawText("Respec was free up to level " + std::to_string(FREE_RESPEC_LEVEL) + "; now a full reset costs Gold.", x, y,
             {FontKind::Body, 16, col::muted});
    y += 18;
  }
  y += 8;

  // ---- stats (the build's real numbers; combat uses a scaled bridge until phase 3)
  heading("Stats", x, y);
  y += 22;
  BuildStats b2 = A::buildStats();
  char buf[64];
  auto pct = [&](double v) { std::snprintf(buf, sizeof buf, "%.1f%%", v * 100); return std::string(buf); };
  auto num = [&](double v) { std::snprintf(buf, sizeof buf, "%.0f", v); return std::string(buf); };
  std::vector<std::pair<std::string, std::string>> cells = {
      {"Max HP", num(b2.hp)},          {"Max MP", num(b2.mp)},
      {"Attack", num(b2.atk)},         {"Magic Atk", num(b2.matk)},
      {"Defense", num(b2.def)},        {"Resistance", num(b2.res)},
      {"Crit", pct(b2.critRate)},      {"Crit Dmg", pct(b2.critDmg)},
      {"Atk speed", "+" + pct(b2.atkSpeed)}, {"Dodge", pct(b2.dodge)},
      {"Cooldowns", "-" + pct(b2.cdr)}, {"Stamina", num(b2.stamina)},
      {"Barrier/Heal", "+" + pct(b2.barrierHeal)}, {"Block power", pct(b2.blockPower)}};
  float half = colB / 2;
  for (size_t i = 0; i < cells.size(); i++) {
    float cx2 = x + (i % 2) * half, cy2 = y + (i / 2) * 22;
    drawText(cells[i].first, cx2, cy2, {FontKind::Body, 19, col::muted});
    drawText(cells[i].second, cx2 + 120, cy2, {FontKind::Body, 19, col::text});
  }
  y += ((cells.size() + 1) / 2) * 22 + 4;
  std::vector<std::string> bonuses;
  for (const char* k : {"expBoost", "gemBoost", "dropBoost", "lifesteal", "hpRegen", "mpRegen", "mpOnKill", "dodge", "thorns", "reach",
                        "dashCdr", "sprintMult", "luck"})
    if (st[k] > 0) bonuses.push_back(std::string(statLabel(k)) + " " + formatStat(k, st[k]));
  y += 6;
  y += chips(x, y, colB, bonuses);
  y += 10;
  heading("Journal", x, y);
  y += 22;
  auto line = [&](const std::string& t, bool muted = false) {
    drawText(t, x + (muted ? 14 : 0), y, {FontKind::Body, 20, muted ? col::muted : col::text});
    y += 22;
  };
  line("Monsters defeated: " + std::to_string(s.counters.totalKills));
  for (auto& [type, n] : s.counters.kills) {
    auto it = MONSTERS.find(type);
    line((it != MONSTERS.end() ? it->second.name : type) + ": " + std::to_string(n), true);
  }
  line("Grass & bushes cut: " + std::to_string(s.counters.cut));
  line("Gems collected: " + std::to_string(s.counters.gemsEarned));
  line("Bosses felled: " + std::to_string(s.world.bossesDefeated.size()) + " / " + std::to_string(BOSS_TYPES.size()));
  int wb = 0;
  for (auto& [id, n] : s.counters.worldBossKills) wb += n;
  line("Hidden bosses felled: " + std::to_string(wb));
  int rushes = 0;
  for (auto& [t, n] : s.counters.rushClears) rushes += n;
  line("EXP Rushes lasted: " + std::to_string(rushes) + "  (best " + std::to_string(s.counters.rushBest) + " EXP)");
  line("Times fallen: " + std::to_string(s.counters.deaths));

  float cx = b.x + b.width - colC, cy = b.y;
  heading("Controls", cx, cy);
  cy += 24;
  std::string sp = ch.special.name + " (" + std::to_string(ch.special.mpCost) + " MP)";
  std::vector<std::pair<std::string, std::string>> rows = {
      {"WASD / Arrows", "Move"}, {"J / Space", "Sword slash (cuts grass)"},
      {"Hold J, release", ch.charged.name + " (charged strike)"}, {"K", sp},
      {"U", ch.ult.name + " (full gauge): " + ch.ult.desc}, {"H", "Recall to the shrine (45 s cooldown)"},
      {"Shift (hold)", "Sprint (uses stamina)"}, {"L", "Dash (brief invulnerability)"},
      {"E", "Chests, shrine, rush totem"}, {"1 / 2 / 3", "Potion Flask / Mana Tonic / Stamina Draught"},
      {"N", "World map"}, {"Tab / I", "This menu"}, {"M", "Toggle sound"}, {"F11", "Fullscreen"}};
  for (auto& [k, v] : rows) {
    drawText(k, cx, cy, {FontKind::Pixel, 11, col::expHi});
    cy += 16;
    cy += drawTextWrapped(v, cx, cy, colC, {FontKind::Body, 19, col::text}, 0) + 6;
  }
  return std::max({leftH, y - b.y, cy - b.y}) + 10;
}

float passivesTab(Rectangle b) {
  auto& s = S();
  float x = b.x, y = b.y;
  drawText("Offer odds per card:", x, y, {FontKind::Body, 20, col::muted});
  float ox = x + measureText("Offer odds per card:", {FontKind::Body, 20}).x + 12;
  for (auto& [r, p] : A::rarityOdds(s)) {
    std::string t = rarity(r).label + " " + fmtPct(p);
    drawText(t, ox, y, {FontKind::Body, 20, rgb(rarity(r).color)});
    ox += measureText(t, {FontKind::Body, 20}).x + 14;
  }
  y += 34;
  std::vector<std::pair<std::string, int>> owned;
  int learned = 0;
  for (auto& [id, rank] : s.passives)
    if (passive(id) && rank > 0) owned.push_back({id, rank}), learned += rank;
  std::stable_sort(owned.begin(), owned.end(), [](auto& a, auto& c) {
    return rarityIndex(passive(a.first)->rarity) > rarityIndex(passive(c.first)->rarity);
  });
  heading("Learned · " + std::to_string(learned) + (learned == 1 ? " rank" : " ranks"), x, y);
  y += 24;
  if (owned.empty()) {
    y += drawTextWrapped("Each level up lets you choose one of three passive skills. Rarer tiers hold stronger and stranger powers.", x, y,
                         b.width, {FontKind::Body, 20, col::muted}, 0);
  }
  float cw = 188, chh = 172, gap = 12;
  int cols = std::max(1, (int)((b.width + gap) / (cw + gap)));
  for (size_t i = 0; i < owned.size(); i++) {
    float cx = x + (i % cols) * (cw + gap);
    float cy = y + (i / cols) * (chh + gap) + 6;
    passiveCard({cx, cy, cw, chh}, owned[i].first, owned[i].second, 0, false);
  }
  if (!owned.empty()) y += ((owned.size() + cols - 1) / cols) * (chh + gap) + 6;
  return y - b.y + 10;
}

// ---- Gear tab (phase 5): worn items, bag, stash and an item tooltip drawn over everything.
struct GearTip {
  bool on = false;
  ItemInst item;
  Vector2 at{0, 0};
  bool compare = false;
};
GearTip gearTip;
bool showStash = false;

std::map<std::string, double> statSums(const ItemInst& it) {
  std::map<std::string, double> m = enhancedMain(it);
  for (auto& [k, v] : it.affixes) m[k] += v;
  return m;
}

void drawItemCell(Rectangle r, const ItemInst* it, bool usable, const char* emptyIcon) {
  bool hot = hovered(r);
  DrawRectangleRec(r, it ? rgb(0x1a1f2b) : rgb(0x0d1016));
  if (it) {
    Color c = rgb(it->rar().color);
    float in = std::round(r.width * 0.11f);  // the icon sits inside the frame art
    DrawRectangleRec({r.x + 2, r.y + 2, r.width - 4, r.height - 4}, withAlpha(c, 0.10f));
    drawFit(assets::tex("assets/items/icons/" + it->def().icon + ".png"), {r.x + in, r.y + in, r.width - 2 * in, r.height - 2 * in},
            withAlpha(WHITE, usable ? 1.f : 0.35f));
    drawFit(assets::tex("assets/items/frame_" + it->rar().id + ".png"), r);
    if (hot) DrawRectangleLinesEx(r, 2, WHITE);
    if (!usable) DrawLineEx({r.x + 4, r.y + r.height - 4}, {r.x + r.width - 4, r.y + 4}, 2, withAlpha(col::hp, 0.8f));
    if (it->enhance > 0)
      drawText("+" + std::to_string(it->enhance), r.x + r.width - 7, r.y + 7, {FontKind::Pixel, 10, col::expHi, Align::Right, 0, 1});
    for (size_t i = 0; i < it->runes.size(); i++) {
      Vector2 c2{r.x + 11 + i * 10.f, r.y + r.height - 11};
      if (it->runes[i].empty()) DrawCircleLinesV(c2, 3.5f, col::silver);
      else DrawCircleV(c2, 4, rgb(elementColor(elementFromId(it->runes[i]))));
    }
  } else {
    if (emptyIcon) drawFit(assets::tex(emptyIcon), {r.x + 8, r.y + 8, r.width - 16, r.height - 16}, withAlpha(WHITE, 0.25f));
    DrawRectangleLinesEx(r, 2, hot ? col::lineHi : col::line);
  }
  if (hot && it) {
    F().wantsPointer = true;
    gearTip.on = true;
    gearTip.item = *it;
    gearTip.at = {r.x + r.width + 8, r.y};
  }
}

float inventoryTab(Rectangle b) {
  auto& s = S();
  gearTip = {};
  const Build& build = s.hero.build;
  float lw = 262, x = b.x, y = b.y;
  heading("Equipped", x, y);
  y += 22;
  static const char* SLOTS[] = {"mainhand", "offhand", "head", "body", "hands", "feet", "amulet", "ring", "relic"};
  static const char* EMPTY[] = {"assets/items/slot_main_hand.png", "assets/items/slot_off_hand.png", "assets/items/slot_head.png",
                                "assets/items/slot_body.png",      "assets/items/slot_hands.png",    "assets/items/slot_feet.png",
                                "assets/items/slot_amulet.png",    "assets/items/slot_ring.png",     "assets/generated/chest.png"};
  float cell = 78, gap = 8;
  const ItemInst* weapon = A::wornIn("mainhand");
  for (int i = 0; i < 9; i++) {
    Rectangle r{x + (i % 3) * (cell + gap), y + (i / 3) * (cell + 18 + gap), cell, cell};
    drawText(upper(slotName(SLOTS[i])), r.x + cell / 2, r.y + cell + 2, {FontKind::Pixel, 8, col::muted, Align::Center});
    const ItemInst* it = A::wornIn(SLOTS[i]);
    bool twoHanded = i == 1 && !it && weapon && weapon->def().hands == 2;
    drawItemCell(r, it, it ? canEquip(*it, build) : true, twoHanded ? nullptr : EMPTY[i]);
    if (twoHanded) drawText("2H", r.x + cell / 2, r.y + cell / 2 - 10, {FontKind::Pixel, 12, col::muted, Align::Center});
    if (it && clickedIn(r)) A::unequipSlot(SLOTS[i]);
  }
  y += 3 * (cell + 18 + gap) + 4;
  heading("Wallet", x, y);
  y += 22;
  currency(x, y, "gold", s.wallet["gold"]);
  currency(x + 130, y, "essence", s.wallet["essence"]);
  y += 32;
  currency(x, y, "seals", s.wallet["seals"]);
  currency(x + 130, y, "shards", s.wallet["shards"]);
  y += 32;
  {
    float sx = x;
    int shown = 0;
    for (const char* e : {"fire", "water", "wind", "lightning", "earth", "light", "dark"}) {
      int n = s.mats[econ::shardKey(e)];
      if (!n) continue;
      if (shown && shown % 4 == 0) sx = x, y += 26;
      drawFit(assets::tex(std::string("assets/icons/el_") + e + ".png"), {sx, y, 20, 20});
      drawText(std::to_string(n), sx + 24, y, {FontKind::Body, 17, col::text});
      sx += 66, shown++;
    }
    if (!shown) drawText("No Element Shards yet", x, y, {FontKind::Body, 16, col::muted});
    y += 30;
  }
  heading("Satchel", x, y);
  y += 22;
  for (const auto& c : CONSUMABLES) {
    drawFit(assets::tex(c.icon), {x, y + 2, 26, 26});
    std::string n = std::to_string(s.bag[c.id]);
    if (c.id == "potion") n += "/" + std::to_string(s.flaskMax);
    if (c.id == "ether") n += "/" + std::to_string(econ::TONIC_MAX);
    drawText(c.name + " " + n, x + 34, y + 4, {FontKind::Body, 19, col::text});
    if (button({x + lw - 56, y + 1, 52, 28}, "Use", s.bag[c.id] > 0, false, 11)) A::useConsumable(c.id);
    y += 34;
  }
  for (const auto& e : elixirs()) {
    if (s.bag[e.id] <= 0) continue;
    drawFit(assets::tex("assets/items/icons/elixir.png"), {x, y + 2, 26, 26});
    drawText(e.name + " ×" + std::to_string(s.bag[e.id]), x + 34, y + 4, {FontKind::Body, 18, col::text});
    if (button({x + lw - 56, y + 1, 52, 28}, "Drink", true, false, 10)) A::drinkElixir(e.id);
    y += 34;
  }
  if (const ElixirDef* e = elixir(s.elixir); e && s.elixirUntil > A::now()) {
    int mins = (int)((s.elixirUntil - A::now()) / 60000) + 1;
    drawText(e->name + ": " + std::to_string(mins) + " min left", x, y + 2, {FontKind::Body, 16, col::good});
    y += 26;
  }
  float leftH = y - b.y;

  // ---- bag / stash
  float rx = b.x + lw + 24, rw = b.width - lw - 24, gy = b.y;
  std::string bagLabel = "Bag " + std::to_string(s.pack.size()) + "/" + std::to_string(A::PACK_SIZE);
  std::string stashLabel = "Stash " + std::to_string(s.stash.size()) + "/" + std::to_string(A::stashSize());
  if (button({rx, gy, 130, 28}, bagLabel, true, !showStash, 11)) showStash = false;
  if (button({rx + 136, gy, 150, 28}, stashLabel, true, showStash, 11)) showStash = true;
  if (button({rx + rw - 170, gy, 170, 28}, s.lootFilter ? "Filter: usable only" : "Filter: show all", true, s.lootFilter, 10))
    s.lootFilter = !s.lootFilter;
  gy += 38;
  drawText(showStash ? "Click: take to bag" : "Click: equip · Right-click: to stash · Alt+click: salvage · Shift+click: drop", rx, gy,
           {FontKind::Body, 16, col::muted});
  gy += 24;
  auto& list = showStash ? s.stash : s.pack;
  int cols = 10;
  float c2 = std::floor((rw - (cols - 1) * 4) / cols);
  int shown = 0;
  int capacity = showStash ? A::stashSize() : A::PACK_SIZE;
  std::vector<int> visible;
  for (int i = 0; i < (int)list.size(); i++)
    if (!s.lootFilter || canEquip(list[i], build)) visible.push_back(i);
  int cells = std::max((int)visible.size(), showStash ? (int)((visible.size() + cols) / cols * cols) : capacity);
  int action = -1;
  enum { None, Equip, ToStash, Drop, Take, Salvage } act = None;
  for (int k = 0; k < cells; k++) {
    Rectangle r{rx + (k % cols) * (c2 + 4), gy + (k / cols) * (c2 + 4), c2, c2};
    if (k < (int)visible.size()) {
      int idx = visible[k];
      const ItemInst& it = list[idx];
      drawItemCell(r, &it, canEquip(it, build), nullptr);
      if (hovered(r)) gearTip.compare = !showStash || true;
      if (clickedIn(r)) {
        action = idx;
        act = showStash ? Take
              : (IsKeyDown(KEY_LEFT_ALT) || IsKeyDown(KEY_RIGHT_ALT))     ? Salvage
              : (IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT)) ? Drop
                                                                          : Equip;
      } else if (hovered(r) && IsMouseButtonPressed(MOUSE_BUTTON_RIGHT)) {
        action = idx;
        act = showStash ? Take : ToStash;
      }
    } else {
      drawItemCell(r, nullptr, true, nullptr);
    }
    shown++;
  }
  if (action >= 0) {
    if (act == Equip) A::equipFromPack(action);
    if (act == ToStash) A::packToStash(action);
    if (act == Drop) A::discardFromPack(action);
    if (act == Take) A::stashToPack(action);
    if (act == Salvage) A::salvageItem(list[action].uid);
  }
  gy += ((cells + cols - 1) / cols) * (c2 + 4) + 8;
  if (s.lootFilter && visible.size() < list.size())
    drawText(std::to_string(list.size() - visible.size()) + " hidden by the filter", rx, gy, {FontKind::Body, 16, col::muted});
  gy += 24;
  return std::max(leftH, gy - b.y) + 10;
}

/** The item tooltip, drawn after the scroll area so nothing clips it. */
void drawGearTip() {
  if (!gearTip.on) return;
  auto& s = S();
  const ItemInst& it = gearTip.item;
  const ItemBase& b = it.def();
  const RarityDef& r = it.rar();
  struct Line { std::string text; Color c; float size; };
  std::vector<Line> lines;
  lines.push_back({itemName(it), rgb(r.color), 22});
  std::string kind = r.name + " " + slotName(b.slot);
  if (b.weapon()) kind += b.hands == 2 ? " · two-handed" : " · one-handed";
  if (!b.weight.empty()) kind += " · " + b.weight;
  lines.push_back({kind + " · Item Lv " + std::to_string(it.ilvl), col::muted, 16});
  std::string why;
  if (!canEquip(it, s.hero.build, &why)) lines.push_back({why, col::hpHi, 17});
  else if (!lockText(it).empty()) lines.push_back({lockText(it), col::silver, 16});
  if (canEquip(it, s.hero.build) && !proficient(it, s.hero.build))
    lines.push_back({b.weight.empty() ? "Not proficient: -30% Attack from it"
                                      : b.weight == "heavy" ? "Too heavy: -10% attack speed, -5% move speed"
                                                            : "Too heavy: -5% attack speed",
                     rgb(0xffb050), 16});
  if (b.weapon()) {
    std::string a = b.attribute;
    if (!a.empty()) a[0] = (char)std::toupper(a[0]);
    lines.push_back({std::string(b.ranged() ? "Ranged" : "Melee") + " basic attack · +0.5 per " + a, col::muted, 16});
  }
  for (auto& [k, v] : enhancedMain(it)) lines.push_back({statValue(k, v) + " " + statName(k), col::text, 18});
  for (auto& [k, v] : it.affixes) lines.push_back({statValue(k, v) + " " + statName(k), rgb(0x8ab8ff), 18});
  for (auto& r2 : it.runes)
    lines.push_back({r2.empty() ? "◇ Empty socket"
                                : "◆ " + capWord(r2) + " Rune: +6% " + capWord(r2) + (b.weapon() ? " Damage" : " Resistance"),
                     r2.empty() ? col::muted : rgb(elementColor(elementFromId(r2))), 16});
  if (const UniqueDef* u = itemData().unique(it.unique)) lines.push_back({u->text, rgb(0xffb050), 17});
  if (const RelicDef* rl = itemData().relic(it.relic)) lines.push_back({rl->text, rgb(0xffb050), 17});
  if (const SetDef* sd = itemData().set(it.set)) {
    int n = 0;
    for (auto& [slot, w] : s.worn) n += w.set == sd->id ? 1 : 0;
    lines.push_back({sd->name + " (" + std::to_string(n) + "/4 worn)", col::good, 17});
    lines.push_back({"(2) " + sd->two, n >= 2 ? col::good : col::muted, 16});
    lines.push_back({"(4) " + sd->four, n >= 4 ? col::good : col::muted, 16});
  }
  lines.push_back({"Salvage " + std::to_string(econ::salvageEssence(it)) + " Essence · Sell " + std::to_string(econ::sellPrice(it)) + " Gold",
                   col::muted, 15});
  // compare with what is worn in that slot
  const ItemInst* worn = A::wornIn(b.slot);
  if (worn && worn->uid != it.uid) {
    lines.push_back({"Compared to " + itemName(*worn) + ":", col::muted, 16});
    auto a = statSums(it), w = statSums(*worn);
    std::set<std::string> keys;
    for (auto& [k, v] : a) keys.insert(k);
    for (auto& [k, v] : w) keys.insert(k);
    for (auto& k : keys) {
      double d = a[k] - w[k];
      if (std::fabs(d) < 1e-6) continue;
      lines.push_back({statValue(k, d) + " " + statName(k), d > 0 ? col::good : col::hpHi, 16});
    }
  }
  float w = 260, h = 16;
  for (auto& l : lines) {
    w = std::max(w, measureText(l.text, {FontKind::Body, l.size}).x + 22);
    h += l.size + 4;
  }
  w = std::min(w, 460.f);
  float x = gearTip.at.x, y = gearTip.at.y;
  if (x + w > F().w - 8) x = gearTip.at.x - w - 100;
  if (y + h > F().h - 8) y = F().h - 8 - h;
  panel({x, y, w, h}, 0.98f);
  DrawRectangleLinesEx({x, y, w, h}, 2, rgb(r.color));
  float ty = y + 8;
  for (auto& l : lines) {
    drawText(l.text, x + 10, ty, {FontKind::Body, l.size, l.c});
    ty += l.size + 4;
  }
}

/** Jobs (phase 8): every job by Class and Archetype, switching, evolution, hidden jobs, Titles. */
float jobsTab(Rectangle b) {
  auto& s = S();
  const JobData& JD = jobs();
  const Build& bd = s.hero.build;
  float x = b.x, y = b.y, w = b.width;
  drawText(s.nearShrine ? "At the shrine: switching your Main Job is free." : "Switch your Main Job at any shrine. Sub-Job: anywhere, from level 10.",
           x, y, {FontKind::Body, 19, s.nearShrine ? col::good : col::muted});
  y += 26;
  // ---- Synergy Titles and Fusion
  heading("Synergy Titles", x, y);
  y += 22;
  const SynergyDef* now = activeSynergy(bd);
  for (auto& sy : JD.synergies) {
    bool found = s.titles.count(sy.id) > 0;
    Color c = now == &sy ? col::expHi : found ? col::text : col::muted;
    std::string a = JD.archetype(sy.a) ? JD.archetype(sy.a)->name : sy.a, bb = JD.archetype(sy.b) ? JD.archetype(sy.b)->name : sy.b;
    drawText(found ? sy.name + (now == &sy ? "  (active)" : "") : "??? (a hidden Main + Sub pair)", x + 10, y, {FontKind::Body, 19, c});
    if (found) drawText(a + " + " + bb + " · " + sy.text, x + 260, y, {FontKind::Body, 18, col::muted});
    y += 22;
  }
  if (fusionActive(bd))
    drawText("Ascendant Fusion: " + fusionName(bd.mainJob, bd.subJob) + " (hold J) · Apex Title \"" + fusionTitle(bd.mainJob, bd.subJob) + "\"",
             x + 10, y, {FontKind::Body, 19, col::violet});
  else
    drawText("Ascendant Fusion: make both Main and Sub Ascendant at job Lv. 50.", x + 10, y, {FontKind::Body, 18, col::muted});
  y += 30;

  for (auto& cls : JD.classes) {
    heading(cls.name + " · " + cls.role, x, y);
    y += 24;
    for (const ArchetypeDef* a : JD.archetypesOf(cls.id, true)) {
      for (const JobDef* jb : JD.jobsOf(a->id)) {
        Rectangle r{x, y, w, 44};
        bool known = jobKnown(s, jb->id);
        bool isMain = jb->id == bd.mainJob, isSub = jb->id == bd.subJob;
        DrawRectangleRec(r, isMain ? rgb(0x2a2412) : isSub ? rgb(0x161f2e) : rgb(0x12151c));
        DrawRectangleLinesEx(r, 1, isMain ? col::exp : col::line);
        float tx = r.x + 10;
        if (!known) {
          double p = discoverProgress(s, *jb);
          drawText("??? · " + a->name, tx, r.y + 4, {FontKind::Pixel, 12, col::muted});
          drawText("\"" + jb->discover.hint + "\"", tx, r.y + 22, {FontKind::Body, 18, col::silver});
          if (p >= 0.5) drawText(jb->discover.text, tx + 300, r.y + 22, {FontKind::Body, 17, col::muted});
          bar("exp", {r.x + w - 190, r.y + 18, 170, 8}, p, 1, "", false);
          y += 50;
          continue;
        }
        auto it = bd.jobLevels.find(jb->id);
        JobProgress jp = it != bd.jobLevels.end() ? it->second : JobProgress{};
        bool tried = it != bd.jobLevels.end();
        std::string title = jobTierName(bd, jb->id);
        drawText(title, tx, r.y + 4, {FontKind::Pixel, 12, jp.tier >= 2 ? col::violet : jp.tier == 1 ? col::expHi : col::text});
        std::string line = a->name + " · " + elementLabel(*jb);
        if (tried) line += " · " + tierName(jp.tier) + " Lv. " + std::to_string(jp.level) + "/" + std::to_string(JOB_MAX_LEVEL);
        if (jb->hidden) line += " · discovered";
        drawText(line, tx, r.y + 22, {FontKind::Body, 18, col::muted});
        float bx = r.x + w - 8;
        auto btn = [&](const std::string& label, bool enabled, bool primary) {
          float bw2 = measureText(label, {FontKind::Body, 15}).x + 22;
          bx -= bw2 + 6;
          return button({bx, r.y + 8, bw2, 28}, label, enabled, primary, 10);
        };
        if (isMain) {
          btn("Main", false, true);
        } else if (btn("Main", s.nearShrine, false)) {
          A::setMainJob(jb->id);
        }
        if (isSub) {
          if (btn("Clear Sub", true, false)) A::setSubJob("");
        } else if (!isMain && btn("Sub", s.hero.level >= SUBJOB_LEVEL, false)) {
          A::setSubJob(jb->id);
        }
        std::string why;
        if (jp.tier == 0 && tried) {
          if (canAwaken(s, jb->id, false)) {
            if (btn("Awaken: " + jb->awakened, true, true)) A::evolveJob(jb->id, false);
          }
          if (jb->feat.set() && canAwaken(s, jb->id, true)) {
            if (btn("Feat: " + jb->featAwakened, true, true)) A::evolveJob(jb->id, true);
          }
          if (!canAwaken(s, jb->id, false, &why))
            drawText("Awakened: " + why, bx - 8, r.y + 4, {FontKind::Body, 16, col::muted, Align::Right});
        } else if (jp.tier == 1) {
          if (canAscend(s, jb->id, &why)) {
            if (btn("Ascend", true, true)) A::evolveJob(jb->id, false);
          } else {
            drawText("Ascendant: " + why, bx - 8, r.y + 4, {FontKind::Body, 16, col::muted, Align::Right});
          }
        }
        y += 50;
      }
    }
    y += 8;
  }
  return y - b.y;
}

float achievementsTab(Rectangle b) {
  auto& s = S();
  int done = 0;
  for (auto& a : ACHIEVEMENTS) done += s.achievements.count(a.id) ? 1 : 0;
  drawText(std::to_string(done) + " / " + std::to_string(ACHIEVEMENTS.size()) + " unlocked", b.x, b.y, {FontKind::Pixel, 14, col::expHi});
  float y = b.y + 30, gap = 10;
  float cw = (b.width - gap) / 2, chh = 78;
  for (size_t i = 0; i < ACHIEVEMENTS.size(); i++) {
    const auto& a = ACHIEVEMENTS[i];
    bool unlocked = s.achievements.count(a.id) > 0;
    auto [cur, goal] = a.progress(s);
    Rectangle r{b.x + (i % 2) * (cw + gap), y + (i / 2) * (chh + gap), cw, chh};
    DrawRectangleRec(r, unlocked ? rgb(0x2a2412) : rgb(0x12151c));
    DrawRectangleLinesEx(r, 2, unlocked ? col::exp : col::line);
    drawText(unlocked ? "★" : "☆", r.x + 22, r.y + 18, {FontKind::Body, 34, unlocked ? col::expHi : col::muted, Align::Center});
    float tx = r.x + 46, tw = r.width - 46 - 50;
    drawText(a.name, tx, r.y + 8, {FontKind::Pixel, 12, unlocked ? col::expHi : col::text});
    float dh = drawTextWrapped(a.desc, tx, r.y + 26, tw, {FontKind::Body, 17, col::muted}, 0);
    if (!unlocked && goal > 1) {
      double c = std::min(cur, goal);
      bar("exp", {tx, r.y + 30 + dh, tw - 60, 8}, c, goal, "", false);
      drawText(std::to_string((int)c) + "/" + std::to_string((int)goal), tx + tw - 54, r.y + 24 + dh, {FontKind::Body, 17, col::silver});
    }
    drawText("+" + std::to_string(a.reward), r.x + r.width - 10, r.y + 8, {FontKind::Body, 18, col::expHi, Align::Right});
  }
  return 30 + ((ACHIEVEMENTS.size() + 1) / 2) * (chh + gap) + 10;
}

float paragonTab(Rectangle b) {
  auto& s = S();
  float x = b.x, y = b.y, w = b.width;
  if (s.hero.level < HERO_MAX_LEVEL) {
    drawTextWrapped("The Paragon board opens at hero level 100. After that, EXP fills Paragon levels: each gives a point for "
                    "one of seven stats (+0.5% each, up to +25% per stat). The board is full at Paragon 350; later levels give titles.",
                    x, y, w, {FontKind::Body, 20, col::muted}, 0);
    return 80;
  }
  heading("Paragon " + std::to_string(s.paragon.level) +
              (paragon::titleFor(s.paragon.level).empty() ? "" : "  ·  " + paragon::titleFor(s.paragon.level)),
          x, y);
  y += 28;
  double need = paragon::expToNext(s.paragon.level);
  Rectangle bar{x, y, w, 14};
  DrawRectangleRec(bar, rgb(0x0b0d12));
  DrawRectangleRec({bar.x, bar.y, (float)(bar.width * std::clamp(s.paragon.exp / need, 0.0, 1.0)), bar.height}, col::exp);
  DrawRectangleLinesEx(bar, 1, col::line);
  y += 20;
  drawText(thousands((int)s.paragon.exp) + " / " + thousands((int)need) + " EXP to the next Paragon level", x, y,
           {FontKind::Body, 18, col::muted});
  int un = paragon::unspent(s);
  drawText(std::to_string(un) + " point" + (un == 1 ? "" : "s") + " to spend", x + w, y, {FontKind::Body, 19, un ? col::expHi : col::muted, Align::Right});
  y += 34;
  for (auto& st : paragon::stats()) {
    Rectangle r{x, y, w, 44};
    DrawRectangleRec(r, rgb(0x12151c));
    DrawRectangleLinesEx(r, 1, col::line);
    int n = s.paragon.pts.count(st.id) ? s.paragon.pts.at(st.id) : 0;
    drawText(st.name, r.x + 12, r.y + 4, {FontKind::Pixel, 12, col::text});
    drawText(st.text, r.x + 12, r.y + 22, {FontKind::Body, 17, col::muted});
    Rectangle pb{r.x + 300, r.y + 15, w - 300 - 200, 14};
    DrawRectangleRec(pb, rgb(0x0b0d12));
    DrawRectangleRec({pb.x, pb.y, pb.width * n / (float)paragon::CAP, pb.height}, n >= paragon::CAP ? col::good : col::exp);
    DrawRectangleLinesEx(pb, 1, col::line);
    char buf[48];
    std::snprintf(buf, sizeof buf, "%d / %d  (+%.1f%%)", n, paragon::CAP, n * paragon::PER_POINT * 100);
    drawText(buf, r.x + w - 70, r.y + 12, {FontKind::Body, 18, col::text, Align::Right});
    if (button({r.x + w - 58, r.y + 7, 48, 30}, "+", un > 0 && n < paragon::CAP, false, 14)) A::paragonSpend(st.id);
    y += 50;
  }
  y += 6;
  if (button({x, y, 170, 32}, "Reset the board", paragon::spent(s) > 0, false, 11)) A::paragonReset();
  drawText("Resetting is free.", x + 184, y + 6, {FontKind::Body, 17, col::muted});
  return y + 40 - b.y;
}

// Options (game-feel / game-ui-ux / audio-design): sound, comfort and controls. Changes save at once.
float optionsTab(Rectangle b) {
  auto& s = S();
  auto& o = s.settings;
  float x = b.x, y = b.y, lx = x + 410;
  auto label = [&](const char* name, const char* hint) {
    drawText(name, x, y + 4, {FontKind::Pixel, 12, col::text});
    if (hint && *hint) drawText(hint, x, y + 24, {FontKind::Body, 16, col::muted});
  };
  auto steps = [&](double& v, bool zeroIsOff) {  // Off / 25 / 50 / 75 / 100 %
    float bx = lx;
    for (int i = 0; i <= 4; i++) {
      double val = i / 4.0;
      std::string t = i == 0 && zeroIsOff ? "Off" : std::to_string(i * 25) + "%";
      bool on = std::abs(v - val) < 0.01;
      if (button({bx, y, 70, 32}, t, true, on, 11) && !on) {
        v = val;
        A::saveSoon();
      }
      bx += 76;
    }
  };
  auto toggle = [&](bool& v) {
    if (button({lx, y, 90, 32}, v ? "On" : "Off", true, v, 11)) {
      v = !v;
      A::saveSoon();
    }
  };

  heading("Sound", x, y);
  y += 28;
  label("Sound", "M toggles it anywhere");
  if (button({lx, y, 90, 32}, o.muted ? "Off" : "On", true, !o.muted, 11)) A::toggleMute();
  y += 54;
  label("Volume", "");
  double vol = o.volume;
  steps(o.volume, true);
  if (vol != o.volume) sfx::setVolume(o.volume), sfx::coin();
  y += 62;

  heading("Comfort", x, y);
  y += 28;
  label("Screen shake", "How hard hits shake the view");
  steps(o.shake, true);
  y += 54;
  label("Reduce flashing", "Bright full-screen flashes become a faint tint");
  toggle(o.reduceFlash);
  y += 54;
  label("Hit pause", "A split-second freeze on crits, breaks and kills");
  toggle(o.hitStop);
  y += 62;

  heading("Controls", x, y);
  y += 28;
  static const std::pair<const char*, const char*> ROWS[] = {
      {"Move", "WASD / arrows · left stick"},
      {"Slash (hold to charge)", "J / Space · A"},
      {"Special", "K · X"},
      {"Dash", "L · B"},
      {"Interact", "E · Y"},
      {"Ultimate", "U · RB"},
      {"Recall", "H · LB"},
      {"Sprint", "Shift · LT / RT / L3"},
      {"Tonic / Ether / Draught", "1 2 3 · D-pad left / up / right"},
      {"Pick a passive, reroll", "1-3, R · D-pad, D-pad down"},
      {"World map", "N · Back"},
      {"Menu", "Esc / Tab · Start"},
  };
  for (auto& [act, keys] : ROWS) {
    drawText(act, x, y, {FontKind::Body, 19, col::silver});
    drawText(keys, x + 300, y, {FontKind::Body, 19, col::text});
    y += 26;
  }
  drawText("Menus use the mouse.", x, y + 6, {FontKind::Body, 17, col::muted});
  return y + 34 - b.y;
}

}  // namespace

void menu() {
  auto& s = S();
  overlayDim(0.55f);
  Rectangle win = centeredWindow(880, 600);
  panel(win, 0.97f);
  static const std::pair<const char*, const char*> TABS[] = {{"hero", "Hero"}, {"jobs", "Jobs"}, {"paragon", "Paragon"}, {"passives", "Passives"}, {"inventory", "Gear"}, {"achievements", "Achievements"}, {"options", "Options"}};
  float tx = win.x + 14;
  for (auto& [id, label] : TABS) {
    float w = measureText(label, {FontKind::Pixel, 13}).x + 28;
    if (button({tx, win.y + 12, w, 32}, label, true, s.menuTab == id, 13)) s.menuTab = id;
    tx += w + 6;
  }
  if (closeButton(win)) A::closeOverlay();
  DrawRectangle((int)win.x + 2, (int)win.y + 54, (int)win.width - 4, 2, col::line);
  Rectangle body{win.x + 18, win.y + 66, win.width - 36, win.height - 66 - 48};
  std::string id = "menu-" + s.menuTab;
  beginScroll(id, body);
  Rectangle content{body.x, body.y, body.width - 10, body.height};
  float h = 0;
  if (s.menuTab == "hero") h = heroTab(content);
  else if (s.menuTab == "jobs") h = jobsTab(content);
  else if (s.menuTab == "paragon") h = paragonTab(content);
  else if (s.menuTab == "passives") h = passivesTab(content);
  else if (s.menuTab == "inventory") h = inventoryTab(content);
  else if (s.menuTab == "options") h = optionsTab(content);
  else h = achievementsTab(content);
  endScroll(h);
  if (s.menuTab == "inventory") drawGearTip();
  drawText("Esc / Tab to close · game is paused", win.x + win.width / 2, win.y + win.height - 26, {FontKind::Body, 17, col::muted, Align::Center});
  // Your journey is saved either way.
  if (button({win.x + 14, win.y + win.height - 36, 130, 28}, "Main menu", true, false, 11)) return A::returnToTitle();
  if (button({win.x + win.width - 144, win.y + win.height - 36, 130, 28}, "Quit game", true, false, 11)) return A::quitGame();
  closeOnBackdrop(win);
}


// ------------------------------------------------------------------ discovered job reveal (phase 8)

void reveal() {
  auto& s = S();
  const JobDef* jb = jobs().job(s.revealJob);
  if (!jb) return A::closeOverlay();
  overlayDim(0.82f);
  const ArchetypeDef* arch = jobs().archetype(jb->archetype);
  const BodyOption* skin = arch ? bodyOption(arch->id) : nullptr;
  Rectangle win = centeredWindow(620, skin ? 560 : 360);
  panel(win, 0.98f);
  float cx = win.x + win.width / 2, y = win.y + 30;
  if (skin) {
    DrawEllipse((int)cx, (int)y + 144, 34, 8, withAlpha(BLACK, 0.45f));
    drawBody(skin->id, cx, y + 150, 1.5f, GetTime() * 1000, true);
    y += 158;
  }
  drawText(skin ? "NEW JOB AND LOOK DISCOVERED" : "NEW JOB DISCOVERED", cx, y, {FontKind::Pixel, 16, col::expHi, Align::Center, 0, 3});
  y += 40;
  drawText(jb->name, cx, y, {FontKind::Pixel, 40, col::text, Align::Center});
  y += 58;
  drawText(jobPath(jb->id), cx, y, {FontKind::Body, 21, col::silver, Align::Center});
  y += 28;
  drawText("\"" + jb->discover.hint + "\" · " + elementLabel(*jb), cx, y, {FontKind::Body, 20, col::muted, Align::Center});
  y += 26;
  drawText("Evolves into " + jb->awakened + ", then " + jb->ascendant, cx, y, {FontKind::Body, 18, col::muted, Align::Center});
  y += 22;
  drawText("Ascendant feat: " + jb->ascFeat.hint, cx, y, {FontKind::Body, 18, col::muted, Align::Center});
  y += 26;
  drawText("Skills: " + jb->skills[0] + " · " + jb->skills[1] + " · " + jb->skills[2], cx, y, {FontKind::Body, 19, col::text, Align::Center});
  if (const ItemBase* wpn = exclusiveWeapon(jb->id)) {
    y += 26;
    drawText("Exclusive weapon: " + wpn->name + ", yours now", cx, y, {FontKind::Body, 19, col::expHi, Align::Center});
  }
  bool isMain = s.hero.build.mainJob == jb->id;
  if (!isMain && button({cx - 250, win.y + win.height - 64, 290, 40}, "Become a " + jb->name + " now (free)", true, true, 13)) {
    A::setMainJob(jb->id, true);
    A::closeOverlay();
  }
  if (button({cx + 60, win.y + win.height - 64, 190, 40}, isMain ? "Continue" : "Later", true, false, 13)) A::closeOverlay();
}

// ------------------------------------------------------------------ shop

void shop() {
  auto& s = S();
  overlayDim(0.55f);
  Rectangle win = centeredWindow(640, 600);
  panel(win, 0.97f);
  drawText("Shrine of Echoes", win.x + 20, win.y + 18, {FontKind::Pixel, 18, col::text});
  if (closeButton(win)) A::closeOverlay();
  DrawRectangle((int)win.x + 2, (int)win.y + 54, (int)win.width - 4, 2, col::line);
  Rectangle body{win.x + 20, win.y + 64, win.width - 40, win.height - 64 - 34};
  beginScroll("shop", body);
  float x = body.x, y = body.y, w = body.width - 12;
  y += drawTextWrapped("Your wounds close and your journey is recorded. The shrine accepts offerings.", x, y, w,
                       {FontKind::Body, 20, rgb(0x9fe8ff)}, 0) + 8;
  currency(x, y, "gold", s.wallet["gold"]);
  currency(x + 150, y, "essence", s.wallet["essence"]);
  currency(x + 300, y, "shards", s.wallet["shards"]);
  if (button({x + w - 170, y - 4, 170, 32}, "Open the Forge", true, true, 12)) A::openForge();
  if (button({x + w - 350, y - 4, 170, 32}, "Change jobs", true, false, 12)) A::openOverlay(Overlay::Menu, "jobs");
  y += 40;

  auto row = [&](const ShopEntry& e) {
    auto p = shopPrice(e, s.purchases[e.id]);
    bool isItem = e.kind == "consumable";
    Rectangle r{x, y, w, 56};
    DrawRectangleRec(r, rgb(0x12151c));
    DrawRectangleLinesEx(r, 1, col::line);
    if (isItem) drawFit(assets::tex(consumable(e.item).icon), {r.x + 10, r.y + 12, 32, 32});
    else if (e.kind == "upgrade")
      drawFit(assets::tex(e.stat == "flask" ? "assets/items/icons/potion_flask.png" : "assets/generated/chest.png"), {r.x + 10, r.y + 12, 32, 32});
    else drawText("✦", r.x + 26, r.y + 12, {FontKind::Body, 30, col::violet, Align::Center});
    float pw = priceWidth(p);
    float tw = r.width - 52 - pw - 96;
    std::string name = isItem ? consumable(e.item).name : e.name;
    bool upgrade = e.kind == "upgrade";
    bool maxed = upgrade && s.purchases[e.id] >= (int)e.amount;
    std::string desc = isItem ? consumable(e.item).desc + " You carry " + std::to_string(s.bag[e.item]) + "."
                       : upgrade ? (e.stat == "flask" ? "Potion Flask holds one more charge (now " + std::to_string(s.flaskMax) + ")."
                                                      : "Stash holds 50 more items (now " + std::to_string(A::stashSize()) + ").")
                                 : "Permanently +" + formatStat(e.stat, e.amount).substr(1) + " " + statLabel(e.stat) + ". Bought " +
                                       std::to_string(s.purchases[e.id]) + "×.";
    drawText(name, r.x + 52, r.y + 6, {FontKind::Body, 21, col::text});
    drawTextWrapped(desc, r.x + 52, r.y + 28, tw, {FontKind::Body, 17, col::muted}, 0);
    float px = r.x + r.width - 96 - pw;
    if (!maxed) price(px, r.y + 16, p);
    if (button({r.x + r.width - 86, r.y + 13, 76, 30}, maxed ? "Max" : "Buy", !maxed && affordable(p), false, 12)) A::buy(e.id);
    y += 62;
  };
  heading("Supplies", x, y);
  y += 22;
  for (auto& e : SHOP)
    if (e.kind == "consumable" || e.kind == "upgrade") row(e);
  y += 6;
  heading("Blessings", x, y);
  y += 22;
  for (auto& e : SHOP)
    if (e.kind == "blessing") row(e);

  // Defeated bosses can be called back early; each return is one tier stronger.
  if (!s.world.bossesDefeated.empty()) {
    y += 6;
    heading("Rematch", x, y);
    y += 22;
    bool canPay = affordable(REMATCH_COST);
    for (auto& id : s.world.bossesDefeated) {
      int tier = A::bossTier(s, id);
      bool present = A::bossPresent(s, id);
      auto ret = s.world.bossReturnsAt.find(id);
      int64_t at = ret == s.world.bossReturnsAt.end() ? 0 : ret->second;
      int mins = std::max<int>(1, (int)std::ceil((at - A::now()) / 60000.0));
      MonsterDef next = bossAt(id, bossLevel(id) + 2 * tier, tier);
      Rectangle r{x, y, w, 56};
      DrawRectangleRec(r, rgb(0x12151c));
      DrawRectangleLinesEx(r, 1, col::line);
      drawText("☠", r.x + 26, r.y + 12, {FontKind::Body, 30, col::hpHi, Align::Center});
      std::string name = BOSS_TYPES.at(id).name;
      drawText(name, r.x + 52, r.y + 6, {FontKind::Body, 21, col::text});
      drawText("· Empowered ★" + std::to_string(tier), r.x + 58 + measureText(name, {FontKind::Body, 21}).x, r.y + 8,
               {FontKind::Body, 17, col::muted});
      std::string info = (present ? std::string("Awaits you in its lair.") : "Returns on its own in ~" + std::to_string(mins) + " min.") + " " +
                         std::to_string((int)next.hp) + " HP · " + std::to_string((int)next.exp) + " EXP";
      drawText(info, r.x + 52, r.y + 30, {FontKind::Body, 17, col::muted});
      if (!present) {
        float px = r.x + r.width - 96 - priceWidth(REMATCH_COST);
        price(px, r.y + 16, REMATCH_COST);
      }
      if (button({r.x + r.width - 86, r.y + 13, 76, 30}, present ? "Waiting" : "Summon", !present && canPay, false, 11)) A::summonBoss(id);
      y += 62;
    }
  }
  endScroll(y - body.y + 10);
  drawText("Esc to leave · your flask and tonic were refilled", win.x + win.width / 2, win.y + win.height - 26,
           {FontKind::Body, 17, col::muted, Align::Center});
  closeOnBackdrop(win);
}

// ------------------------------------------------------------------ perk picker

void perkPicker() {
  auto& s = S();
  overlayDim(0.72f);
  float W = F().w, H = F().h;
  float cw = 212, chh = 260, gap = 18;
  int n = (int)s.perkOffer.size();
  float total = n * cw + (n - 1) * gap;
  float y = std::max(20.f, H / 2 - 230);
  drawText("LEVEL " + std::to_string(s.hero.level), W / 2, y, {FontKind::Pixel, 13, col::expHi, Align::Center});
  drawText("Choose a passive skill", W / 2, y + 22, {FontKind::Pixel, 28, col::text, Align::Center, 0, 3});
  std::string hint = (s.pendingPerks > 1 ? std::to_string(s.pendingPerks) + " picks waiting · " : "") + "press 1 – 3 or click a card";
  drawText(hint, W / 2, y + 62, {FontKind::Body, 20, col::muted, Align::Center});
  std::vector<std::string> offer = s.perkOffer;  // picking changes the offer
  for (int i = 0; i < n; i++) {
    Rectangle r{W / 2 - total / 2 + i * (cw + gap), y + 98, cw, chh};
    auto it = s.passives.find(offer[(size_t)i]);
    if (passiveCard(r, offer[(size_t)i], it == s.passives.end() ? 0 : it->second, i + 1, true)) {
      A::choosePerk(offer[(size_t)i]);
      return;
    }
  }
  auto [cur, cost] = REROLL_COST[0];
  std::string label = "Reroll (R) · " + std::to_string(cost);
  float bw = measureText(label, {FontKind::Pixel, 12}).x + 60;
  Rectangle rb{W / 2 - bw / 2, y + 98 + chh + 24, bw, 34};
  if (button(rb, "", s.wallet[cur] >= cost, false, 12)) A::rerollPerks();
  drawText(label, rb.x + 14, rb.y + 10, {FontKind::Pixel, 12, s.wallet[cur] >= cost ? col::text : col::muted});
  drawFit(assets::tex(hc::currency(cur).icon), {rb.x + rb.width - 34, rb.y + 7, 20, 20});
}

// ------------------------------------------------------------------ EXP Rush

namespace {

void arenaSetup(Rectangle win, float x, float y, float w) {
  auto& s = S();
  TextStyle rule{FontKind::Body, 19, col::silver};
  for (const std::string& r :
       {std::string("• Seven training dummies, one of each enemy role, at your level with that role's Defense. They never fight back."),
        std::string("• The meter shows your damage per second over the last 10 s, and compares it with your Class's target "
                    "for that dummy's Defense (the numbers the balance test checks at level 100)."),
        std::string("• Strikers on: a brute-sized hit every 1.1 s, Physical and Fire in turn. The meter shows how long you would "
                    "last, against your Class's survival target. You can't die here.")})
    y += drawTextWrapped(r, x, y, w, rule, 0) + 6;
  y += 10;
  std::string cls = jobClass(s.hero.build.mainJob);
  auto tg = balance::classTarget(cls);
  char buf[160];
  std::snprintf(buf, sizeof buf, "Your Class: %s · damage target x%.2f of the average hero · survival target x%.2f", (cls.empty() ? cls : std::string(1, (char)std::toupper((unsigned char)cls[0])) + cls.substr(1)).c_str(),
                tg.first, tg.second);
  drawText(buf, x, y, {FontKind::Body, 19, col::text});
  y += 26;
  drawText("Targets assume Rare gear of your level and no passives or Paragon: better gear should beat them.", x, y,
           {FontKind::Body, 17, col::muted});
  y += 36;
  bool open = s.arena.has_value();
  if (button({x, y, 240, 40}, open ? "Close the arena" : "Open the arena", true, !open, 13)) {
    if (events().arena) events().arena(open ? "close" : "open");
    A::closeOverlay();
    return;
  }
  if (open && button({x + 256, y, 240, 40}, s.arena->strikers ? "Strikers off" : "Strikers on", true, false, 13)) {
    if (events().arena) events().arena("strike");
    A::closeOverlay();
    return;
  }
  closeOnBackdrop(win);
}

void riftSetup(Rectangle win, float x, float y, float w) {
  auto& s = S();
  TextStyle rule{FontKind::Body, 19, col::silver};
  for (const std::string& r :
       {std::string("• Rifts open at hero level 100. Enemies are level 100; each tier makes them 17% tougher and 10% harder-hitting."),
        std::string("• Slay 40, then defeat the Rift Guardian, all within 5:00. Falling ends the run with no death penalty."),
        std::string("• Gear here can be Mythic. The Guardian always drops Legendary or better, and from tier 5 it can drop Primordial."),
        std::string("• Each tier favours one element: its enemies and its Elemental sets. The first clear of every 5th tier gives a Job Seal.")})
    y += drawTextWrapped(r, x, y, w, rule, 0) + 6;
  y += 8;
  bool ready = s.hero.level >= rift::LEVEL || s.dev;
  int top = rift::unlockedTier(s);
  static int pick = 0;
  if (pick < 1 || pick > top) pick = top;
  char buf[200];
  std::snprintf(buf, sizeof buf, "Highest tier cleared: %d · Paragon %d", s.riftBest, s.paragon.level);
  drawText(buf, x, y, {FontKind::Body, 19, col::text});
  y += 34;
  if (button({x, y, 44, 40}, "<", true, false, 14) && pick > 1) pick--;
  drawText("Tier " + std::to_string(pick), x + 120, y + 8, {FontKind::Pixel, 18, col::expHi, Align::Center});
  if (button({x + 196, y, 44, 40}, ">", true, false, 14) && pick < top) pick++;
  std::string el = elementName(elementFromId(rift::element(pick)));
  std::snprintf(buf, sizeof buf, "%s Rift · enemy HP x%.2f, hits x%.2f · Mythic %d%% per drop · Primordial %d%% from the Guardian",
                el.c_str(), rift::hpMul(pick), rift::atkMul(pick), (int)std::lround(rift::mythicChance(pick) * 100),
                (int)std::lround(rift::primordialChance(pick) * 100));
  drawTextWrapped(buf, x + 260, y + 2, w - 260, {FontKind::Body, 18, rgb(elementColor(elementFromId(rift::element(pick))))}, 0);
  y += 60;
  if (!ready) drawText("Reach hero level 100 to open a Rift.", x, y + 8, {FontKind::Body, 19, col::hpHi});
  else if (button({x, y, 240, 40}, "Open the Rift", true, true, 13)) {
    A::closeOverlay();
    if (events().startRift) events().startRift(pick);
    return;
  }
  closeOnBackdrop(win);
}

}  // namespace

void rushSetup() {
  auto& s = S();
  overlayDim(0.6f);
  Rectangle win = centeredWindow(780, 560);
  panel(win, 0.97f);
  float x = win.x + 22, y = win.y + 18, w = win.width - 44;
  drawText("Proving Grounds", x, y, {FontKind::Pixel, 18, rgb(0xc8a8ff)});
  if (closeButton(win)) A::closeOverlay();
  {  // phase 10: the totem also opens the balance arena and the Rifts
    static const std::pair<const char*, const char*> TABS[] = {{"rush", "EXP Rush"}, {"arena", "Balance arena"}, {"rift", "Rifts"}};
    float tx = x + 250;
    for (auto& [id, label] : TABS) {
      float bw = measureText(label, {FontKind::Pixel, 12}).x + 26;
      if (button({tx, y - 6, bw, 30}, label, true, s.groundsTab == id, 12)) s.groundsTab = id;
      tx += bw + 6;
    }
  }
  y += 38;
  if (s.groundsTab == "arena") return arenaSetup(win, x, y, w);
  if (s.groundsTab == "rift") return riftSetup(win, x, y, w);
  TextStyle rule{FontKind::Body, 19, col::silver};
  const double base = A::rushBaseExp(s.hero.level);
  for (const std::string& r :
       {std::string("• Last 2:00 against shadows of yourself. The gate seals until the time is up."),
        std::string("• Slain shadows drop nothing: their EXP goes into the rush meter."),
        std::string("• Meter = (slays × EXP per slay + damage bonus) × slay bonus. Every shadow-HP of damage you deal adds 25% "
                    "of a slay; each slay adds +1% (up to +50%)."),
        std::string("• Last the full time and the meter pays out × the clear multiplier. Fall and it pays × 0.25, with no death penalty.")})
    y += drawTextWrapped(r, x, y, w, rule, 0) + 4;
  y += 8;

  Stats st = A::getStats(s);
  float gap = 14, cw = (w - 2 * gap) / 3, chh = win.y + win.height - 64 - y;
  for (size_t i = 0; i < RUSH_TIERS.size(); i++) {
    const RushTier& t = RUSH_TIERS[i];
    Rectangle c{x + i * (cw + gap), y, cw, chh};
    Color tc = rgb(t.color);
    DrawRectangleRec(c, mix(rgb(0x11141b), tc, 0.12f));
    DrawRectangleLinesEx(c, 2, tc);
    float cy = c.y + 12, cx = c.x + 14, tw = c.width - 28;
    drawText(upper(t.label), c.x + c.width / 2, cy, {FontKind::Pixel, 16, tc, Align::Center});
    cy += 30;
    char buf[128];
    std::snprintf(buf, sizeof buf, "Shadows copy %d%% of your stats", (int)std::lround(t.statMult * 100));
    cy += drawTextWrapped(buf, cx, cy, tw, {FontKind::Body, 18, col::text}, 0) + 6;
    auto row = [&](const std::string& k, const std::string& v, Color vc = col::text) {
      drawText(k, cx, cy, {FontKind::Body, 18, col::muted});
      drawText(v, cx + tw, cy, {FontKind::Body, 18, vc, Align::Right});
      cy += 21;
    };
    row("HP", std::to_string((int)std::round(st["maxHp"] * t.statMult)));
    row("Hits for", std::to_string((int)std::max(1.0, std::round(st["atk"] * t.statMult * SHADOW_CONTACT))));
    row("Speed", std::to_string((int)std::max(70.0, st["speed"] * t.statMult)));
    row("At once", std::to_string(t.maxAlive) + (t.id == "hard" ? " + orbs" : ""));
    cy += 6;
    row("EXP per slay", std::to_string((int)std::round(base * t.expMult)), col::expHi);
    char m[32];
    std::snprintf(m, sizeof m, "×%.1f", t.clearMult);
    row("Clear payout", m, col::good);
    std::snprintf(m, sizeof m, "×%.2f", t.fallMult);
    row("Fall payout", m, col::hpHi);
    if (button({c.x + 14, c.y + c.height - 48, c.width - 28, 36}, "Start " + t.label, true, t.id == "normal", 13)) {
      A::closeOverlay();
      if (events().startRush) events().startRush(t.id);
      return;
    }
  }
  drawText("Shadows are built from your stats when the rush starts. Level " + std::to_string(s.hero.level) +
               ": " + std::to_string((int)std::round(base)) + " base EXP per slay.",
           win.x + win.width / 2, win.y + win.height - 34, {FontKind::Body, 17, col::muted, Align::Center});
  closeOnBackdrop(win);
}

void rushResult() {
  auto& s = S();
  if (!s.rushResult) return A::closeOverlay();
  const RushResult& r = *s.rushResult;
  const RushTier& t = rushTier(r.run.tier);
  overlayDim(0.65f);
  Rectangle win = centeredWindow(520, 470);
  panel(win, 0.97f);
  float x = win.x + 28, y = win.y + 22, w = win.width - 56;
  drawText(r.cleared ? "Rush cleared!" : "You fell in the rush", win.x + win.width / 2, y,
           {FontKind::Pixel, 22, r.cleared ? col::expHi : col::hpHi, Align::Center, 0, 2});
  y += 34;
  drawText("EXP Rush · " + t.label, win.x + win.width / 2, y, {FontKind::Body, 20, rgb(t.color), Align::Center});
  y += 34;
  auto row = [&](const std::string& k, const std::string& v, Color vc = col::text, float size = 20) {
    drawText(k, x, y, {FontKind::Body, size, col::muted});
    drawText(v, x + w, y, {FontKind::Body, size, vc, Align::Right});
    y += size + 5;
  };
  char buf[64];
  row("Shadows slain", std::to_string(r.run.kills));
  row("Damage dealt", std::to_string((int)r.run.damage));
  row("Slay EXP", std::to_string((int)std::round(r.run.killExp)));
  row("Damage EXP", std::to_string((int)std::round(r.run.damageExp)));
  std::snprintf(buf, sizeof buf, "×%.2f", r.run.slayMult);
  row("Slay bonus", buf);
  DrawRectangle((int)x, (int)y, (int)w, 1, col::line);
  y += 8;
  row("Rush meter", std::to_string((int)r.run.meter), col::expHi);
  std::snprintf(buf, sizeof buf, "×%.2f", r.mult);
  row(r.cleared ? "Clear multiplier" : "Fall multiplier", buf, r.cleared ? col::good : col::hpHi);
  DrawRectangle((int)x, (int)y, (int)w, 1, col::line);
  y += 8;
  row("EXP gained", "+" + std::to_string((int)r.gained), col::expHi, 26);
  if (r.levelsGained > 0) row("Levels gained", "+" + std::to_string(r.levelsGained), col::good);
  if (!r.cleared) drawText("No death penalty: the totem carried you out, fully healed.", win.x + win.width / 2, y + 4,
                           {FontKind::Body, 18, col::muted, Align::Center});
  if (button({win.x + win.width / 2 - 110, win.y + win.height - 62, 220, 42}, "Continue", true, true)) A::closeOverlay();
}

// ------------------------------------------------------------------ game over & victory

void gameOver() {
  auto& s = S();
  const Character& ch = character(s.hero.characterId);
  float W = F().w, H = F().h;
  DrawRectangleGradientV(0, 0, (int)W, (int)H, withAlpha(rgb(0x2a0508), 0.75f), withAlpha(rgb(0x05060a), 0.9f));
  int penalty = (int)std::floor(s.wallet["gold"] * 0.1);
  float y = H / 2 - 150;
  const Texture2D& die = assets::tex(ch.die.url);
  drawFrame(die, 0, die.width, die.height, W / 2, y + 90, 0.5f, 1, 2, 2, 0, WHITE);
  drawText("You have fallen", W / 2, y + 110, {FontKind::Pixel, 34, col::hpHi, Align::Center, 0, 3});
  std::string msg = "The shrine's light calls you back" + (penalty ? " — it asks " + std::to_string(penalty) + " gold in return" : std::string()) + ".";
  drawText(msg, W / 2, y + 162, {FontKind::Body, 22, col::muted, Align::Center});
  if (button({W / 2 - 110, y + 204, 220, 46}, "Rise again", true, true, 15)) A::respawn();
  drawText("Enter", W / 2, y + 258, {FontKind::Body, 17, col::muted, Align::Center});
}

void victory() {
  auto& s = S();
  overlayDim(0.6f);
  Rectangle win = centeredWindow(540, 380);
  panel(win, 0.97f);
  float x = win.x + 28, y = win.y + 26, w = win.width - 56;
  drawText("The Hollow Crown shatters", win.x + win.width / 2, y, {FontKind::Pixel, 22, col::expHi, Align::Center});
  y += 40;
  y += drawTextWrapped("The sanctum falls silent. " + s.hero.name + ", the land is yours to wander.", x, y, w, {FontKind::Body, 22, col::text}, 0) + 10;
  int done = 0;
  for (auto& a : ACHIEVEMENTS) done += s.achievements.count(a.id) ? 1 : 0;
  for (const std::string& line : {"Level " + std::to_string(s.hero.level), std::to_string(s.counters.totalKills) + " monsters defeated",
                                  std::to_string(s.counters.gemsEarned) + " gems collected",
                                  std::to_string(done) + " / " + std::to_string(ACHIEVEMENTS.size()) + " achievements"}) {
    drawText("• " + line, x + 8, y, {FontKind::Body, 21, col::text});
    y += 24;
  }
  y += 8;
  y += drawTextWrapped("This is the end of the main quest. Keep exploring to finish your achievements.", x, y, w, {FontKind::Body, 18, col::muted}, 0);
  if (button({win.x + win.width / 2 - 120, win.y + win.height - 66, 240, 44}, "Keep exploring", true, true)) A::closeOverlay();
}


// ------------------------------------------------------------------ forge (phase 6)

namespace {
const char* RUNE_ELEMENTS[] = {"fire", "water", "wind", "lightning", "earth", "light", "dark"};
std::string costIcon(const std::string& key) {
  if (key.rfind("shard_", 0) == 0 || key.rfind("rune_", 0) == 0) return "assets/icons/el_" + key.substr(key.find('_') + 1) + ".png";
  if (key == "anyShard") return "assets/items/icons/shard.png";
  return hc::currency(key).icon;
}
/** A cost line; amounts you can't pay are red (not for a `gain`). Returns its width. */
float costLine(float x, float y, const Cost& cost, bool draw = true, bool gain = false) {
  float x0 = x;
  for (auto& [k, n] : cost) {
    std::string t = thousands(n);
    if (draw) {
      drawFit(assets::tex(costIcon(k)), {x, y + 2, 20, 20});
      drawText(t, x + 24, y, {FontKind::Body, 20, gain || A::holding(k) >= n ? col::text : col::hpHi});
    }
    x += 24 + measureText(t, {FontKind::Body, 20}).x + 12;
  }
  return x - x0;
}

struct ForgeUi {
  std::string tab = "enhance";
  int64_t sel = 0;
  std::vector<int64_t> picks;  // transmute, salvage
  int64_t anchor = 0;          // last item clicked: Shift+click picks from here
  std::string craftSlot = "mainhand", craftBase;
  int craftRarity = 2;
  std::string note;
  Color noteColor = WHITE;
} forgeUi;

const ItemInst* findHeld(int64_t uid, bool* worn = nullptr) {
  auto& s = S();
  for (auto& [slot, it] : s.worn)
    if (it.uid == uid) {
      if (worn) *worn = true;
      return &it;
    }
  for (auto& it : s.pack)
    if (it.uid == uid) {
      if (worn) *worn = false;
      return &it;
    }
  return nullptr;
}

void forgeNote(const std::string& t, Color c = col::text) { forgeUi.note = t, forgeUi.noteColor = c; }

/**
 * Worn items then the bag as a grid; click selects. With `maxPicks` a click adds to or
 * removes from `picks` instead, and Shift+click adds everything since the last click.
 * Returns the height used.
 */
float itemPicker(Rectangle area, bool bagOnly, size_t maxPicks = 0) {
  auto& s = S();
  auto& f = forgeUi;
  const Build& build = s.hero.build;
  float x = area.x, y = area.y, cell = 58, gap = 6;
  int cols = std::max(1, (int)((area.width + gap) / (cell + gap)));
  auto grid = [&](const std::vector<const ItemInst*>& items) {
    for (size_t k = 0; k < items.size(); k++) {
      Rectangle r{x + (k % cols) * (cell + gap), y + (k / cols) * (cell + gap), cell, cell};
      const ItemInst* it = items[k];
      drawItemCell(r, it, canEquip(*it, build), nullptr);
      bool chosen = maxPicks ? std::count(f.picks.begin(), f.picks.end(), it->uid) > 0 : f.sel == it->uid;
      if (chosen) DrawRectangleLinesEx({r.x - 2, r.y - 2, r.width + 4, r.height + 4}, 3, col::expHi);
      if (clickedIn(r)) {
        f.note.clear();
        auto from = std::find_if(items.begin(), items.end(), [&](const ItemInst* i) { return i->uid == f.anchor; });
        bool shift = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        if (!maxPicks) {
          f.sel = it->uid;
        } else if (shift && from != items.end()) {
          size_t a = (size_t)(from - items.begin());
          for (size_t i = std::min(a, k); i <= std::max(a, k) && f.picks.size() < maxPicks; i++)
            if (!std::count(f.picks.begin(), f.picks.end(), items[i]->uid)) f.picks.push_back(items[i]->uid);
        } else if (chosen) {
          f.picks.erase(std::remove(f.picks.begin(), f.picks.end(), it->uid), f.picks.end());
        } else if (f.picks.size() < maxPicks) {
          f.picks.push_back(it->uid);
        }
        f.anchor = it->uid;
      }
    }
    y += ((items.size() + cols - 1) / cols) * (cell + gap) + 6;
  };
  if (!bagOnly) {
    heading("Worn", x, y);
    y += 22;
    std::vector<const ItemInst*> w;
    for (auto& [slot, it] : s.worn) w.push_back(&it);
    grid(w);
  }
  heading("Bag", x, y);
  y += 22;
  std::vector<const ItemInst*> b;
  for (auto& it : s.pack) b.push_back(&it);
  if (b.empty()) {
    drawText("Your bag is empty.", x, y, {FontKind::Body, 17, col::muted});
    y += 24;
  }
  grid(b);
  return y - area.y;
}

/** What salvaging an item gives, added to `into` (Essence first, then shards and Runes). */
void addSalvageYield(const ItemInst& it, Cost& into) {
  auto add = [&](const std::string& key, int n) {
    for (auto& [k, have] : into)
      if (k == key) {
        have += n;
        return;
      }
    into.push_back({key, n});
  };
  add("essence", econ::salvageEssence(it));
  for (auto& [el, n] : econ::salvageShards(it)) add(econ::shardKey(el), n);
  for (auto& rune : it.runes)
    if (!rune.empty()) add(econ::runeKey(rune), 1);
}

/** The right-hand panel for several items picked on the Salvage tab. */
void salvagePicksPanel(Rectangle r) {
  auto& f = forgeUi;
  float x = r.x, y = r.y, w = r.width;
  Cost yield;
  std::map<int, int> byRarity;
  int gold = 0, enhanced = 0, special = 0;
  for (int64_t uid : f.picks) {
    const ItemInst* it = findHeld(uid);
    if (!it) continue;
    addSalvageYield(*it, yield);
    gold += econ::sellPrice(*it);
    byRarity[it->rarity]++;
    enhanced += it->enhance > 0;
    special += !it->set.empty() || !it->relic.empty();
  }
  std::string count = std::to_string(f.picks.size());
  drawText(count + " items picked", x, y, {FontKind::Body, 22, col::text});
  if (button({x + w - 76, y - 2, 76, 28}, "Clear", true, false, 10)) {
    f.picks.clear();
    return;
  }
  y += 32;
  float rx = x;
  for (auto it = byRarity.rbegin(); it != byRarity.rend(); ++it) {  // best first
    const RarityDef& rd = itemData().rarities[(size_t)it->first];
    std::string t = std::to_string(it->second) + " " + rd.name;
    float tw = measureText(t, {FontKind::Body, 17}).x;
    if (rx > x && rx + tw > x + w) rx = x, y += 20;
    drawText(t, rx, y, {FontKind::Body, 17, rgb(rd.color)});
    rx += tw + 14;
  }
  y += 24;
  if (enhanced || special) {
    std::string t = "Includes ";
    if (enhanced) t += std::to_string(enhanced) + " enhanced";
    if (special) t += (enhanced ? " and " : "") + std::to_string(special) + " set or Relic";
    drawText(t + ".", x, y, {FontKind::Body, 17, rgb(0xffb050)});
    y += 24;
  }
  drawText("Salvage gives:", x, y + 2, {FontKind::Body, 17, col::muted});
  y += 24;
  float cx = x;
  for (auto& part : yield) {
    float cw = costLine(0, 0, {part}, false);
    if (cx > x && cx + cw > x + w) cx = x, y += 26;
    costLine(cx, y, {part}, true, true);
    cx += cw;
  }
  y += 32;
  float half = (w - 8) / 2;
  if (button({x, y, half, 36}, "Salvage " + count, true, true, 12)) {
    int n = A::salvageItems(f.picks);
    f.picks.clear();
    forgeNote("Salvaged " + std::to_string(n) + " items.", col::good);
    return;
  }
  if (button({x + half + 8, y, half, 36}, "Sell: " + thousands(gold) + " G", true, false, 12)) {
    int n = 0;
    for (int64_t uid : f.picks) n += A::sellItem(uid);
    f.picks.clear();
    forgeNote("Sold " + std::to_string(n) + " items.", col::good);
  }
}

/** The right-hand panel for one item. */
void itemPanel(Rectangle r) {
  auto& f = forgeUi;
  bool worn = false;
  const ItemInst* it = findHeld(f.sel, &worn);
  float x = r.x, y = r.y, w = r.width;
  if (!it) {
    drawTextWrapped(f.tab == "salvage" ? "Click items to pick them; pick as many as you like. Shift+click picks everything in between."
                                       : "Pick an item on the left.",
                    x, y, w, {FontKind::Body, 19, col::muted}, 0);
    return;
  }
  drawText(itemName(*it), x, y, {FontKind::Body, 22, rgb(it->rar().color)});
  y += 26;
  drawText(it->rar().name + " " + slotName(it->def().slot) + " · Item Lv " + std::to_string(it->ilvl) + (worn ? " · worn" : ""), x, y,
           {FontKind::Body, 16, col::muted});
  y += 28;
  if (f.tab == "enhance") {
    auto now = enhancedMain(*it);
    ItemInst next = *it;
    next.enhance = std::min(econ::ENHANCE_MAX, it->enhance + 1);
    auto after = enhancedMain(next);
    for (auto& [k, v] : now) {
      std::string line = statValue(k, v) + " " + statName(k);
      drawText(line, x, y, {FontKind::Body, 18, col::text});
      if (it->enhance < econ::ENHANCE_MAX && after[k] != v)
        drawText("→ " + statValue(k, after[k]), x + w - 4, y, {FontKind::Body, 18, col::good, Align::Right});
      y += 24;
    }
    y += 8;
    if (it->enhance >= econ::ENHANCE_MAX) {
      drawText("Fully enhanced (+10).", x, y, {FontKind::Body, 19, col::expHi});
      y += 30;
    } else {
      double ch = econ::enhanceChance(it->enhance);
      drawText("+" + std::to_string(it->enhance) + " → +" + std::to_string(it->enhance + 1) + " · " +
                   std::to_string((int)std::lround(ch * 100)) + "% chance",
               x, y, {FontKind::Body, 19, ch < 1 ? rgb(0xffb050) : col::text});
      y += 26;
      if (ch < 1) {
        drawText("A failure keeps the item and its level.", x, y, {FontKind::Body, 16, col::muted});
        y += 22;
      }
      Cost c = econ::enhanceCost(*it);
      costLine(x, y, c);
      y += 32;
      if (button({x, y, w, 40}, "Enhance", A::canPay(c), true, 14)) {
        int res = A::enhanceItem(it->uid);
        if (res == 1) forgeNote("Success! Now +" + std::to_string(findHeld(f.sel)->enhance) + ".", col::good);
        if (res == 0) forgeNote("The metal resisted. Materials spent, level kept.", col::hpHi);
      }
      y += 50;
    }
  } else if (f.tab == "reforge") {
    if (it->affixes.empty()) {
      drawTextWrapped("No affixes to reforge. Uncommon and better items have them.", x, y, w, {FontKind::Body, 18, col::muted}, 0);
      y += 50;
    } else {
      Cost c = econ::reforgeCost(*it);
      drawText("Re-roll one affix into a different stat:", x, y, {FontKind::Body, 17, col::muted});
      y += 26;
      for (size_t i = 0; i < it->affixes.size(); i++) {
        auto& [k, v] = it->affixes[i];
        drawText(statValue(k, v) + " " + statName(k), x, y + 4, {FontKind::Body, 18, rgb(0x8ab8ff)});
        if (button({x + w - 92, y, 92, 30}, "Reforge", A::canPay(c), false, 11)) {
          if (A::reforgeItem(it->uid, i)) {
            auto& a = findHeld(f.sel)->affixes[i];
            forgeNote("New affix: " + statValue(a.first, a.second) + " " + statName(a.first), col::good);
          }
        }
        y += 36;
      }
      y += 4;
      drawText("Cost (doubles each time):", x, y, {FontKind::Body, 16, col::muted});
      y += 22;
      costLine(x, y, c);
      y += 34;
    }
  } else if (f.tab == "sockets") {
    int mx = econ::maxSockets(*it);
    drawText("Sockets " + std::to_string(it->runes.size()) + " / " + std::to_string(mx), x, y, {FontKind::Body, 19, col::text});
    y += 28;
    bool weapon = it->def().weapon();
    for (size_t i = 0; i < it->runes.size(); i++) {
      const std::string& r2 = it->runes[i];
      Rectangle sr{x, y, 36, 36};
      DrawRectangleRec(sr, rgb(0x0d1016));
      DrawRectangleLinesEx(sr, 2, col::lineHi);
      if (!r2.empty()) drawFit(assets::tex("assets/icons/el_" + r2 + ".png"), {x + 4, y + 4, 28, 28});
      drawText(r2.empty() ? "Empty" : capWord(r2) + " Rune: +6% " + capWord(r2) + (weapon ? " Damage" : " Resistance"), x + 44, y + 7,
               {FontKind::Body, 17, r2.empty() ? col::muted : col::text});
      y += 40;
      // rune buttons
      float bx = x + 44;
      for (const char* e : RUNE_ELEMENTS) {
        int have = A::holding(econ::runeKey(e));
        if (have <= 0) continue;
        Rectangle br{bx, y, 34, 34};
        if (button(br, "", true, false, 10)) {
          if (A::socketRune(it->uid, i, e)) forgeNote(capWord(e) + " Rune set.", col::good);
        }
        drawFit(assets::tex(std::string("assets/icons/el_") + e + ".png"), {bx + 5, y + 5, 24, 24});
        drawText(std::to_string(have), bx + 30, y + 18, {FontKind::Pixel, 9, col::expHi, Align::Right});
        bx += 38;
      }
      if (bx > x + 44) y += 40;
    }
    if ((int)it->runes.size() < mx) {
      Cost c = econ::socketCost(*it);
      costLine(x, y, c);
      y += 30;
      if (button({x, y, w, 36}, "Add a socket", A::canPay(c), true, 13)) A::addSocket(it->uid);
      y += 46;
    }
    drawTextWrapped("Craft Runes on the Runes tab. A new Rune replaces (shatters) the old one. Two Runes whose elements react add +5% reaction damage.",
                    x, y, w, {FontKind::Body, 16, col::muted}, 0);
  } else if (f.tab == "salvage") {
    if (worn) {
      drawTextWrapped("Take it off first to salvage or sell it.", x, y, w, {FontKind::Body, 18, col::muted}, 0);
      return;
    }
    Cost yield;
    addSalvageYield(*it, yield);
    drawText("Salvage gives:", x, y, {FontKind::Body, 17, col::muted});
    y += 24;
    costLine(x, y, yield, true, true);
    y += 30;
    if (button({x, y, w, 36}, "Salvage", true, true, 13)) {
      A::salvageItem(it->uid);
      f.sel = 0;
      forgeNote("Salvaged.", col::good);
      return;
    }
    y += 50;
    drawText("Or sell it for:", x, y, {FontKind::Body, 17, col::muted});
    y += 24;
    costLine(x, y, {{"gold", econ::sellPrice(*it)}}, true, true);
    y += 30;
    if (button({x, y, w, 36}, "Sell", true, false, 13)) {
      A::sellItem(it->uid);
      f.sel = 0;
      forgeNote("Sold.", col::good);
      return;
    }
  }
}
}  // namespace

void forge() {
  auto& s = S();
  auto& f = forgeUi;
  overlayDim(0.6f);
  Rectangle win = centeredWindow(1040, 680);
  panel(win, 0.97f);
  drawText("The Forge", win.x + 20, win.y + 16, {FontKind::Pixel, 18, col::text});
  if (closeButton(win)) A::closeOverlay();
  if (button({win.x + win.width - 190, win.y + 10, 136, 30}, "← Shrine", true, false, 11)) A::openOverlay(Overlay::Shop);
  // wallet and pouch
  float wx = win.x + 210, wy = win.y + 16;
  for (const char* c : {"gold", "essence", "seals"}) {
    currency(wx, wy, c, s.wallet[c], 22);
    wx += 40 + measureText(thousands(s.wallet[c]), {FontKind::Body, 20}).x + 26;
  }
  float sx = win.x + 20, sy = win.y + 50;
  drawText("Shards", sx, sy + 3, {FontKind::Body, 16, col::muted});
  sx += 58;
  for (const char* e : RUNE_ELEMENTS) {
    drawFit(assets::tex(std::string("assets/icons/el_") + e + ".png"), {sx, sy, 22, 22});
    std::string t = std::to_string(s.mats[econ::shardKey(e)]);
    int runes = s.mats[econ::runeKey(e)];
    if (runes) t += " · " + std::to_string(runes) + "R";
    drawText(t, sx + 26, sy + 2, {FontKind::Body, 17, col::text});
    sx += 26 + measureText(t, {FontKind::Body, 17}).x + 18;
  }
  DrawRectangle((int)win.x + 2, (int)win.y + 80, (int)win.width - 4, 2, col::line);

  // tabs
  struct T { const char* id; const char* label; };
  static const T TABS[] = {{"enhance", "Enhance"}, {"reforge", "Reforge"},     {"sockets", "Sockets"}, {"salvage", "Salvage"},
                           {"craft", "Craft"},     {"transmute", "Transmute"}, {"runes", "Runes"},     {"elixirs", "Elixirs"}};
  float tx = win.x + 16, ty = win.y + 94;
  for (auto& t : TABS) {
    if (button({tx, ty, 140, 36}, t.label, true, f.tab == t.id, 12)) f.tab = t.id, f.note.clear(), f.picks.clear(), f.anchor = 0;
    ty += 42;
  }
  Rectangle body{win.x + 172, win.y + 94, win.width - 188, win.height - 94 - 40};
  bool itemTab = f.tab == "enhance" || f.tab == "reforge" || f.tab == "sockets" || f.tab == "salvage";
  if (itemTab) {
    float pw = 360;
    Rectangle list{body.x, body.y, body.width - pw - 20, body.height};
    beginScroll("forge-items", list);
    bool salvage = f.tab == "salvage";
    if (salvage)  // forget picks that left the bag (sold, equipped or stashed elsewhere)
      f.picks.erase(std::remove_if(f.picks.begin(), f.picks.end(),
                                   [](int64_t uid) {
                                     bool worn = false;
                                     return !findHeld(uid, &worn) || worn;
                                   }),
                    f.picks.end());
    float h = itemPicker({list.x, list.y, list.width - 14, list.height}, salvage, salvage ? s.pack.size() : 0);
    endScroll(h + 10);
    if (salvage) f.sel = f.picks.size() == 1 ? f.picks[0] : 0;
    Rectangle side{body.x + body.width - pw, body.y, pw, body.height};
    DrawRectangleRec({side.x - 10, side.y - 4, side.width + 10, side.height + 4}, rgb(0x12151c));
    Rectangle inner{side.x, side.y + 4, side.width - 10, side.height - 8};
    if (salvage && f.picks.size() > 1) salvagePicksPanel(inner);
    else itemPanel(inner);
    if (f.tab == "salvage") {
      // bulk salvage and the auto-salvage setting
      float bw = side.width - 10, by = side.y + side.height - 178, gap = 6, cw = (bw - 2 * gap) / 3;
      drawText("Auto-salvage pickups of these rarities:", side.x, by, {FontKind::Body, 16, col::muted});
      by += 24;
      for (int r = 0; r <= A::AUTO_SALVAGE_MAX; r++) {
        const RarityDef& rd = itemData().rarities[(size_t)r];
        Rectangle b{side.x + (r % 3) * (cw + gap), by + (r / 3) * 38, cw, 30};
        bool on = s.autoSalvage >> r & 1;
        if (button(b, rd.name, true, on, 10)) s.autoSalvage ^= 1 << r, A::saveSoon();
        DrawRectangleRec({b.x, b.y + b.height + 1, b.width, 3}, withAlpha(rgb(rd.color), on ? 1.f : 0.35f));
      }
      by += 78;
      drawTextWrapped("Set pieces, Relics and Primordial gear are always kept. The bag button also keeps enhanced items.", side.x, by, bw,
                      {FontKind::Body, 15, col::muted}, 0);
      int n = A::bagSalvageCount();
      if (button({side.x, side.y + side.height - 38, bw, 34},
                 !s.autoSalvage ? "Pick rarities to salvage" : "Salvage " + std::to_string(n) + " from bag", n > 0, false, 11)) {
        n = A::salvageBag();
        forgeNote("Salvaged " + std::to_string(n) + (n == 1 ? " item." : " items."), col::good);
      }
    }
  } else if (f.tab == "craft") {
    float x = body.x, y = body.y, w = body.width;
    drawTextWrapped("Craft a piece at your level, in any rarity. Epic and above also need Job Seals (from bosses).", x, y, w,
                    {FontKind::Body, 17, col::muted}, 0);
    y += 30;
    float bx = x;
    for (auto& [id, label] : itemData().slots) {
      if (id == "relic") continue;
      float bw = measureText(label, {FontKind::Body, 16}).x + 24;
      if (button({bx, y, bw, 30}, label, true, f.craftSlot == id, 10)) f.craftSlot = id, f.craftBase.clear();
      bx += bw + 6;
    }
    y += 42;
    float cell = 52, gap = 8;
    int k = 0;
    int cols = (int)((w - 300) / (cell + 120 + gap));
    cols = std::max(1, cols);
    Rectangle gridArea{x, y, w - 300, body.y + body.height - y};
    beginScroll("forge-craft", gridArea);
    for (auto& b : itemData().bases) {
      if (b.slot != f.craftSlot || !b.drops || !itemFindable(b, s.discovered)) continue;
      Rectangle r{x + (k % cols) * (cell + 120 + gap), y + (k / cols) * (cell + gap), cell + 120, cell};
      ItemInst probe = makeItem(b.id, f.craftRarity, s.hero.level);
      bool usable = canEquip(probe, s.hero.build);
      DrawRectangleRec(r, f.craftBase == b.id ? rgb(0x2a2f3d) : rgb(0x12151c));
      DrawRectangleLinesEx(r, 2, f.craftBase == b.id ? col::expHi : hovered(r) ? col::lineHi : col::line);
      drawFit(assets::tex("assets/items/icons/" + b.icon + ".png"), {r.x + 5, r.y + 5, cell - 10, cell - 10},
              withAlpha(WHITE, usable ? 1.f : 0.35f));
      drawText(b.name, r.x + cell + 2, r.y + 8, {FontKind::Body, 17, usable ? col::text : col::muted});
      std::string lk = lockText(probe);
      drawText(lk.empty() ? "Anyone" : lk.substr(0, 18), r.x + cell + 2, r.y + 28, {FontKind::Body, 14, col::muted});
      if (clickedIn(r)) f.craftBase = b.id;
      k++;
    }
    endScroll(((k + cols - 1) / cols) * (cell + gap) + 12);
    float rx = x + w - 280;
    float ry = body.y + 72;
    DrawRectangleRec({rx - 10, ry - 6, 290, 334}, rgb(0x12151c));
    drawText("Rarity", rx, ry, {FontKind::Body, 16, col::muted});
    ry += 24;
    const auto& R = itemData().rarities;
    for (int r = 0; r < (int)R.size(); r++) {
      Rectangle b{rx + (r % 2) * 138, ry + (r / 2) * 40, 132, 30};
      if (button(b, R[(size_t)r].name, true, f.craftRarity == r, 11)) f.craftRarity = r;
      DrawRectangleRec({b.x, b.y + b.height + 1, b.width, 3}, withAlpha(rgb(R[(size_t)r].color), f.craftRarity == r ? 1.f : 0.35f));
    }
    ry += 40 * (((float)R.size() + 1) / 2) + 8;
    int needLevel = R[(size_t)f.craftRarity].minLevel;
    bool unlocked = s.hero.level >= needLevel;
    Cost c = econ::craftCost(f.craftRarity, s.hero.level);
    costLine(rx, ry, c);
    ry += 34;
    const ItemBase* cb = itemData().base(f.craftBase);
    drawText(cb ? cb->name + " · Item Lv " + std::to_string(s.hero.level) : "Pick a base", rx, ry, {FontKind::Body, 17, col::text});
    ry += 30;
    if (button({rx, ry, 270, 40}, unlocked ? "Craft" : "Needs level " + std::to_string(needLevel), unlocked && cb && A::canPay(c) && (int)s.pack.size() < A::PACK_SIZE, true, 14))
      A::craftItem(f.craftBase, f.craftRarity);
  } else if (f.tab == "transmute") {
    float pw = 320;
    Rectangle list{body.x, body.y, body.width - pw - 20, body.height};
    beginScroll("forge-trans", list);
    float h = itemPicker({list.x, list.y, list.width - 14, list.height}, true, 3);
    endScroll(h + 10);
    float x = body.x + body.width - pw, y = body.y + 4;
    y += drawTextWrapped("Pick 3 items of the same rarity from your bag. They become 1 random item of the next rarity (up to Primordial), at the "
                         "highest Item Lv of the three.",
                         x, y, pw - 10, {FontKind::Body, 17, col::muted}, 0) + 14;
    std::vector<const ItemInst*> in;
    for (auto uid : f.picks)
      if (auto* it = findHeld(uid)) in.push_back(it);
    bool same = in.size() == 3;
    int ilvl = 1;
    for (auto* it : in) {
      same = same && it->rarity == in[0]->rarity && it->relic.empty();
      ilvl = std::max(ilvl, it->ilvl);
    }
    drawText(std::to_string(in.size()) + " / 3 picked", x, y, {FontKind::Body, 19, col::text});
    y += 30;
    const auto& R = itemData().rarities;
    const RarityDef* next = same && in[0]->rarity + 1 < (int)R.size() ? &R[(size_t)in[0]->rarity + 1] : nullptr;
    bool ok = next && ilvl >= next->minLevel;
    if (in.size() == 3 && !same) drawText("They must share a rarity, and Relics can't be used.", x, y, {FontKind::Body, 17, col::hpHi});
    else if (same && !next) drawText("Primordial is the highest rarity.", x, y, {FontKind::Body, 17, col::hpHi});
    else if (same && !ok)
      drawText(next->name + " needs an item of Item Lv " + std::to_string(next->minLevel) + ".", x, y, {FontKind::Body, 17, col::hpHi});
    else if (ok) {
      Cost c = econ::transmuteCost(in[0]->rarity, ilvl);
      costLine(x, y, c);
      y += 32;
      if (button({x, y, pw - 10, 40}, "Transmute into " + next->name, A::canPay(c), true, 13)) {
        if (A::transmute(f.picks)) f.picks.clear();
      }
    }
  } else if (f.tab == "runes") {
    float x = body.x, y = body.y, w = body.width;
    y += drawTextWrapped("Runes go into sockets: +6% element Damage on a weapon, +6% element Resistance elsewhere. Shards drop from elemental "
                         "enemies, from reactions, and from salvaging elemental gear.",
                         x, y, w, {FontKind::Body, 17, col::muted}, 0) + 12;
    for (const char* e : RUNE_ELEMENTS) {
      Rectangle r{x, y, w, 52};
      DrawRectangleRec(r, rgb(0x12151c));
      DrawRectangleLinesEx(r, 1, col::line);
      drawFit(assets::tex(std::string("assets/icons/el_") + e + ".png"), {r.x + 10, r.y + 10, 32, 32});
      drawText(capWord(e) + " Rune", r.x + 54, r.y + 6, {FontKind::Body, 20, col::text});
      drawText("You have " + std::to_string(s.mats[econ::runeKey(e)]) + " · shards " + std::to_string(s.mats[econ::shardKey(e)]), r.x + 54,
               r.y + 28, {FontKind::Body, 16, col::muted});
      Cost c = econ::runeCost(e);
      float cw = costLine(0, 0, c, false);
      costLine(r.x + r.width - 110 - cw, r.y + 14, c);
      if (button({r.x + r.width - 96, r.y + 10, 86, 32}, "Craft", A::canPay(c), false, 11)) A::craftRune(e);
      y += 58;
    }
  } else if (f.tab == "elixirs") {
    float x = body.x, y = body.y, w = body.width;
    const ElixirDef* active = elixir(s.elixir);
    std::string act = "No elixir active. One at a time; a new one replaces the old.";
    if (active && s.elixirUntil > A::now()) {
      int secs = (int)((s.elixirUntil - A::now()) / 1000);
      char buf[16];
      std::snprintf(buf, sizeof buf, "%d:%02d", secs / 60, secs % 60);
      act = "Active: " + active->name + " · " + buf + " left";
    }
    drawText(act, x, y, {FontKind::Body, 18, active && s.elixirUntil > A::now() ? col::good : col::muted});
    y += 34;
    for (auto& e : elixirs()) {
      Rectangle r{x, y, w, 60};
      DrawRectangleRec(r, rgb(0x12151c));
      DrawRectangleLinesEx(r, 1, col::line);
      drawFit(assets::tex("assets/items/icons/elixir.png"), {r.x + 10, r.y + 12, 36, 36});
      drawText(e.name + " ×" + std::to_string(s.bag[e.id]), r.x + 56, r.y + 6, {FontKind::Body, 20, col::text});
      drawText(e.desc, r.x + 56, r.y + 32, {FontKind::Body, 16, col::muted});
      float cw = costLine(0, 0, e.cost, false);
      costLine(r.x + r.width - 200 - cw, r.y + 18, e.cost);
      if (button({r.x + r.width - 186, r.y + 14, 86, 32}, "Craft", A::canPay(e.cost), false, 11)) A::craftElixir(e.id);
      if (button({r.x + r.width - 94, r.y + 14, 84, 32}, "Drink", s.bag[e.id] > 0, true, 11)) A::drinkElixir(e.id);
      y += 66;
    }
  }
  if (!f.note.empty()) drawText(f.note, win.x + 180, win.y + win.height - 30, {FontKind::Body, 18, f.noteColor});
  drawText("Esc to leave", win.x + win.width - 20, win.y + win.height - 28, {FontKind::Body, 16, col::muted, Align::Right});
  drawGearTip();
  gearTip.on = false;
  closeOnBackdrop(win);
}

// ------------------------------------------------------------------ co-op: party and trade (phase 9)

void social(NetClient* net) {
  auto& s = S();
  overlayDim(0.55f);
  Rectangle win = centeredWindow(640, 520);
  panel(win, 0.97f);
  drawText("Party & trade", win.x + 20, win.y + 18, {FontKind::Pixel, 18, col::text});
  if (closeButton(win)) return A::closeOverlay();
  float x = win.x + 20, y = win.y + 60, w = win.width - 40;
  if (!net || !net->online()) {
    drawTextWrapped("Play online (Join or Host on the title screen) to form a party of up to 4 and trade.", x, y, w,
                    {FontKind::Body, 20, col::muted});
    closeOnBackdrop(win);
    return;
  }
  auto row = [&](const std::string& left, const std::string& right, Color c = col::text) {
    drawText(left, x + 8, y + 4, {FontKind::Body, 20, c});
    if (!right.empty()) drawText(right, x + 250, y + 4, {FontKind::Body, 18, col::muted});
  };
  // ---- party
  heading("Party · " + std::to_string(std::max<size_t>(1, net->party.members.size())) + " / " + std::to_string(coop::PARTY_MAX), x, y);
  y += 24;
  if (net->party.members.size() < 2) {
    drawText("No party yet: invite heroes below.", x + 8, y, {FontKind::Body, 19, col::muted});
    y += 28;
  } else {
    for (auto& m : net->party.members) {
      bool me = m.id == net->myId();
      row((m.id == net->party.leader ? "★ " : "") + m.name + (me ? " (you)" : ""),
          "Lv. " + std::to_string(m.level) + " · " + m.cls + " · HP " + std::to_string((int)m.hp) + "/" + std::to_string((int)m.maxHp));
      y += 26;
    }
    if (button({x + w - 130, y, 130, 28}, "Leave party", true, false, 11)) net->leaveParty();
    y += 36;
  }
  // ---- requests
  for (auto [from, name] : std::map<std::string, std::string>(net->invites)) {
    row(name + " invites you to a party", "");
    if (button({x + w - 200, y, 96, 28}, "Accept", true, true, 11)) net->answerInvite(from, true);
    if (button({x + w - 96, y, 96, 28}, "Decline", true, false, 11)) net->answerInvite(from, false);
    y += 34;
  }
  for (auto [from, name] : std::map<std::string, std::string>(net->tradeAsks)) {
    row(name + " wants to trade", "");
    if (button({x + w - 200, y, 96, 28}, "Accept", true, true, 11)) net->answerTrade(from, true);
    if (button({x + w - 96, y, 96, 28}, "Decline", true, false, 11)) net->answerTrade(from, false);
    y += 34;
  }
  // ---- everyone online
  y += 6;
  heading("Heroes online", x, y);
  y += 24;
  if (net->ghosts.empty()) drawText("No one else is here yet.", x + 8, y, {FontKind::Body, 19, col::muted});
  for (auto& [id, g] : net->ghosts) {
    bool same = net->party.id && g.party == net->party.id;
    row(g.name, "Lv. " + std::to_string(g.level) + (g.cls.empty() ? "" : " · " + g.cls) + (same ? " · in your party" : ""));
    bool canTrade = s.hero.level >= coop::TRADE_MIN_LEVEL && g.level >= coop::TRADE_MIN_LEVEL && !net->trade.open;
    if (button({x + w - 200, y, 96, 28}, "Invite", !same, false, 11)) net->invite(id);
    if (button({x + w - 96, y, 96, 28}, "Trade", canTrade, false, 11)) net->requestTrade(id);
    y += 32;
  }
  drawText("Trading unlocks at level 20 · P to close", win.x + win.width / 2, win.y + win.height - 28,
           {FontKind::Body, 17, col::muted, Align::Center});
  closeOnBackdrop(win);
}

void tradeWindow(NetClient* net) {
  using json = nlohmann::json;
  auto& s = S();
  if (!net || !net->trade.open) return A::closeOverlay();
  TradeView& tv = net->trade;
  gearTip = {};
  overlayDim(0.6f);
  Rectangle win = centeredWindow(880, 580);
  panel(win, 0.98f);
  drawText("Trade with " + tv.withName + " (Lv. " + std::to_string(tv.withLevel) + ")", win.x + 20, win.y + 18, {FontKind::Pixel, 16, col::text});
  float colW = (win.width - 60) / 2;
  float lx = win.x + 20, rx = lx + colW + 20, y0 = win.y + 56;
  // what I offer (by uid)
  std::set<int64_t> offered;
  for (auto& j : tv.mine) offered.insert(j.value("uid", (int64_t)0));
  auto sendOffer = [&](std::set<int64_t> uids, int gold) {
    json items = json::array();
    for (auto& it : s.pack)
      if (uids.count(it.uid)) items.push_back(itemToJson(it));
    gold = std::clamp(gold, 0, s.wallet["gold"]);
    net->offer(items, gold);
    tv.mine = items, tv.myGold = gold;  // show it now; the server's state follows
  };
  heading("Your offer · " + thousands(tv.myGold) + " gold" + (tv.myConfirm ? " · confirmed" : ""), lx, y0);
  heading("Their offer · " + thousands(tv.theirGold) + " gold" + (tv.theirConfirm ? " · confirmed" : ""), rx, y0);
  // their items
  float ty = y0 + 26;
  for (auto& j : tv.theirs) {
    ItemInst it = itemFromJson(j);
    drawItemCell({rx, ty, 40, 40}, &it, true, nullptr);
    std::string bindNote = coop::bindsOnTrade(it.rarity) ? " · binds to you" : "";
    drawText(itemName(it), rx + 48, ty + 2, {FontKind::Body, 19, rgb(it.rar().color)});
    drawText("ilvl " + std::to_string(it.ilvl) + bindNote, rx + 48, ty + 21, {FontKind::Body, 16, col::muted});
    ty += 46;
  }
  if (tv.theirs.empty()) drawText("Nothing yet", rx, ty, {FontKind::Body, 19, col::muted});
  // my pack: click to add or remove
  float gy = y0 + 26;
  drawText("Click items in your pack to offer them:", lx, gy, {FontKind::Body, 18, col::muted});
  gy += 24;
  float cell = 44, gap = 4;
  int cols = (int)((colW + gap) / (cell + gap));
  std::string hoverWhy;
  int i = 0;
  for (auto& it : s.pack) {
    if (i >= cols * 6) break;
    Rectangle r{lx + (i % cols) * (cell + gap), gy + (i / cols) * (cell + gap), cell, cell};
    std::string why = A::tradeBlockFor(it, tv.withLevel, tv.withUid);
    bool on = offered.count(it.uid) > 0;
    drawItemCell(r, &it, why.empty(), nullptr);
    if (on) {
      DrawRectangleLinesEx({r.x - 3, r.y - 3, r.width + 6, r.height + 6}, 3, col::expHi);
      drawText("OFFER", r.x + r.width / 2, r.y + r.height - 12, {FontKind::Pixel, 9, col::expHi, Align::Center, 0, 1});
    }
    if (hovered(r) && !why.empty()) hoverWhy = why;
    if (clickedIn(r) && why.empty()) {
      std::set<int64_t> next = offered;
      if (on) next.erase(it.uid);
      else if ((int)next.size() < coop::TRADE_MAX_ITEMS) next.insert(it.uid);
      sendOffer(next, tv.myGold);
    }
    i++;
  }
  float by = gy + 6 * (cell + gap) + 6;
  drawText("Gold: " + thousands(tv.myGold), lx, by + 4, {FontKind::Body, 20, col::expHi});
  float gx = lx + 150;
  for (int d : {-1000, -100, 100, 1000}) {
    std::string label = (d > 0 ? "+" : "") + std::to_string(d);
    if (button({gx, by, 70, 28}, label, true, false, 10)) sendOffer(offered, tv.myGold + d);
    gx += 76;
  }
  if (!hoverWhy.empty()) drawText("Can't offer: " + hoverWhy, lx, by + 36, {FontKind::Body, 18, col::hp});
  // footer: lock, confirm, cancel
  double lockLeft = tv.lockedUntil - NetClient::clockSec();
  float fy = win.y + win.height - 56;
  std::string status = lockLeft > 0 ? "Locked for " + std::to_string((int)std::ceil(lockLeft)) + " s after a change" : tv.note;
  drawText(status, lx, fy + 8, {FontKind::Body, 18, lockLeft > 0 ? col::exp : col::muted});
  if (button({win.x + win.width - 300, fy, 140, 36}, tv.myConfirm ? "Confirmed" : "Confirm", lockLeft <= 0 && !tv.myConfirm, true, 12))
    net->confirmTrade();
  if (button({win.x + win.width - 150, fy, 130, 36}, "Cancel", true, false, 12)) {
    net->cancelTrade();
    A::closeOverlay();
  }
  drawGearTip();
}

}  // namespace hc::ui
