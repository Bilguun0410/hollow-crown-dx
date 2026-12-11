// Title screen, menu (hero / passives / inventory / achievements), shrine
// shop, perk picker, game over and victory screens.
#include <cctype>
#include <cstdio>
#include <algorithm>
#include <cmath>

#include "game/data.hpp"
#include "game/net_client.hpp"
#include "game/sfx.hpp"
#include "game/state.hpp"
#include "game/ui.hpp"
#include "game/util.hpp"

namespace hc::ui {

namespace {

Color mix(Color a, Color b, float t) {
  return Color{(unsigned char)(a.r + (b.r - a.r) * t), (unsigned char)(a.g + (b.g - a.g) * t), (unsigned char)(a.b + (b.b - a.b) * t), 255};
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

}  // namespace

// ------------------------------------------------------------------ title screen

TitleChoice titleScreen(NetClient* net) {
  static std::string characterId = DEFAULT_CHARACTER;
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

  // ---- hero select (measure first so the panel hugs its content)
  const Character& cur = character(characterId);
  float descH = drawTextWrapped(cur.description, 0, 0, 476 - 32, {FontKind::Body, 20}, 0, false);
  float traitsH = 0;
  for (auto& t : cur.traits) traitsH += drawTextWrapped("• " + t, 0, 0, 476 - 244, {FontKind::Body, 19}, 0, false) + 2;
  float panelH = 154 + descH + 10 + std::max(80.f, traitsH) + 14 + 34 + 18;
  Rectangle hp{x0, y0 + 110, 476, panelH};
  panel(hp);
  heading("Choose your hero", hp.x + 16, hp.y + 14);
  float sx = hp.x + 16;
  for (const auto& c : CHARACTERS) {
    Rectangle r{sx, hp.y + 38, 100, 104};
    bool sel = c.id == characterId;
    bool hot = hovered(r);
    if (hot) F().wantsPointer = true;
    DrawRectangleRec(r, sel ? rgb(0x232a38) : rgb(0x0d1016));
    DrawRectangleLinesEx(r, 2, sel ? col::expHi : hot ? col::lineHi : col::line);
    BeginScissorMode((int)((r.x + 18) * F().scale), (int)((r.y + 8) * F().scale), (int)(64 * F().scale), (int)(64 * F().scale));
    drawCover(assets::tex(c.art.avatar), {r.x + 18, r.y + 8, 64, 64}, 0.2f);
    EndScissorMode();
    drawText(c.className, r.x + r.width / 2, r.y + 80, {FontKind::Pixel, 11, sel ? col::expHi : col::text, Align::Center});
    if (clickedIn(r) && c.id != characterId) {
      // Swap in the new hero's default name unless the player typed their own.
      if (name == ch.defaultName) name = c.defaultName;
      characterId = c.id;
    }
    sx += 108;
  }
  {
    Rectangle r{sx, hp.y + 38, 100, 104};
    DrawRectangleRec(r, withAlpha(rgb(0x0d1016), 0.6f));
    DrawRectangleLinesEx(r, 2, withAlpha(col::line, 0.6f));
    drawText("?", r.x + 50, r.y + 22, {FontKind::Pixel, 28, col::muted, Align::Center});
    drawText("Coming soon", r.x + 50, r.y + 80, {FontKind::Pixel, 10, col::muted, Align::Center});
  }
  float dy = hp.y + 154;
  dy += drawTextWrapped(cur.description, hp.x + 16, dy, hp.width - 32, {FontKind::Body, 20, col::muted}, 0) + 10;
  // stat comparison bars: [stat, label, value that fills the bar]
  struct SB { const char* k; const char* label; double full; };
  float by = dy;
  for (const SB& b : {SB{"maxHp", "HP", 200}, SB{"atk", "ATK", 20}, SB{"def", "DEF", 5}, SB{"speed", "SPD", 180}}) {
    double v = 0;
    for (auto& [k, val] : cur.baseStats)
      if (k == b.k) v = val;
    drawText(b.label, hp.x + 16, by, {FontKind::Pixel, 11, col::silver});
    Rectangle tr{hp.x + 60, by + 3, 150, 8};
    DrawRectangleRec(tr, rgb(0x0a0c10));
    DrawRectangleRec({tr.x, tr.y, (float)(tr.width * std::min(v, b.full) / b.full), tr.height}, col::exp);
    by += 20;
  }
  float ty = dy;
  for (auto& t : cur.traits) ty += drawTextWrapped("• " + t, hp.x + 228, ty, hp.width - 244, {FontKind::Body, 19, col::text}, 0) + 2;
  float ny = std::max(by, ty) + 14;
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
    if (!s.savedCharacter.empty()) label += " (" + character(s.savedCharacter).className + ")";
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

  Rectangle help{rx, ry + 10, rw, 116};
  panel(help);
  std::string special = cur.special.name;
  for (auto& c : special) c = (char)std::tolower((unsigned char)c);
  drawText("WASD move · Shift sprint", help.x + 14, help.y + 12, {FontKind::Body, 19, col::text});
  drawText("J slash (hold: charge) · K " + special, help.x + 14, help.y + 36, {FontKind::Body, 19, col::text});
  drawText("L dash · H recall · U ult · N map", help.x + 14, help.y + 60, {FontKind::Body, 19, col::text});
  drawText("Slay monsters, loot chests, fell the bosses.", help.x + 14, help.y + 86, {FontKind::Body, 17, col::muted});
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

std::string coreValue(const std::string& k, double v) {
  char buf[32];
  if (k == "critRate") std::snprintf(buf, sizeof buf, "%d%%", (int)std::lround(v * 100));
  else if (k == "critDmg") std::snprintf(buf, sizeof buf, "×%.2f", v);
  else std::snprintf(buf, sizeof buf, "%g", v);
  return buf;
}

float heroTab(Rectangle b) {
  auto& s = S();
  const Character& ch = character(s.hero.characterId);
  Stats st = A::getStats(s);
  const Hero& hero = s.hero;
  bool maxed = hero.level >= A::MAX_LEVEL;

  float colA = std::min(170.f, b.width * 0.2f), colC = std::min(240.f, b.width * 0.3f);
  float colB = b.width - colA - colC - 40;
  drawFit(assets::tex(ch.art.fullbody), {b.x, b.y, colA, 420});

  float x = b.x + colA + 20, y = b.y;
  drawText(hero.name, x, y, {FontKind::Pixel, 22, col::text});
  y += 30;
  drawText(ch.className + " · Level " + std::to_string(hero.level), x, y, {FontKind::Body, 20, col::muted});
  y += 26;
  bar("exp", {x, y + 6, colB - 130, 8}, maxed ? 1 : hero.exp, maxed ? 1 : A::expToNext(hero.level), "", false);
  drawText(maxed ? "MAX" : std::to_string((long long)hero.exp) + " / " + std::to_string(A::expToNext(hero.level)) + " EXP",
           x + colB - 122, y, {FontKind::Body, 18, col::silver});
  y += 28;
  for (const char* k : {"maxHp", "maxMp", "atk", "def", "speed", "stamina", "critRate", "critDmg"}) {
    drawText(statLabel(k), x, y, {FontKind::Body, 20, col::muted});
    drawText(coreValue(k, st[k]), x + 130, y, {FontKind::Body, 20, col::text});
    auto bl = s.blessings.find(k);
    if (bl != s.blessings.end() && bl->second)
      drawText("blessed " + formatStat(k, bl->second), x + 200, y, {FontKind::Body, 18, col::muted});
    y += 23;
  }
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
      {"E", "Chests, shrine, rush totem"}, {"1 / 2 / 3", "Red Tonic / Blue Ether / Stamina Draught"},
      {"N", "World map"}, {"Tab / I", "This menu"}, {"M", "Toggle sound"}, {"F11", "Fullscreen"}};
  for (auto& [k, v] : rows) {
    drawText(k, cx, cy, {FontKind::Pixel, 11, col::expHi});
    cy += 16;
    cy += drawTextWrapped(v, cx, cy, colC, {FontKind::Body, 19, col::text}, 0) + 6;
  }
  return std::max({420.f, y - b.y, cy - b.y}) + 10;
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

float inventoryTab(Rectangle b) {
  auto& s = S();
  auto slots = slotsFor(s.hero.characterId);
  float lw = std::floor(b.width * 0.46f), rx = b.x + lw + 24, rw = b.width - lw - 24;
  float x = b.x, y = b.y;
  heading("Equipment", x, y);
  y += 22;
  int cols = slots.size() > 5 ? 4 : 5;
  float gap = 8, cw = (lw - gap * (cols - 1)) / cols, chh = 84;
  for (size_t i = 0; i < slots.size(); i++) {
    Rectangle r{x + (i % cols) * (cw + gap), y + (i / cols) * (chh + gap), cw, chh};
    const std::string& id = s.equipment[slots[i]];
    bool hot = !id.empty() && hovered(r);
    if (hot) F().wantsPointer = true;
    DrawRectangleRec(r, id.empty() ? rgb(0x0d1016) : rgb(0x1a2030));
    DrawRectangleLinesEx(r, 2, hot ? col::hpHi : id.empty() ? col::line : col::lineHi);
    drawText(upper(slotLabel(slots[i])), r.x + r.width / 2, r.y + 5, {FontKind::Pixel, 9, col::muted, Align::Center});
    if (!id.empty()) drawFit(assets::tex(item(id)->icon), {r.x + 8, r.y + 22, r.width - 16, r.height - 28});
    else drawText("—", r.x + r.width / 2, r.y + 36, {FontKind::Body, 22, col::muted, Align::Center});
    if (!id.empty() && clickedIn(r)) A::unequip(slots[i]);
  }
  y += ((slots.size() + cols - 1) / cols) * (chh + gap) + 8;
  heading("Wallet", x, y);
  y += 22;
  currency(x, y, "gems", s.wallet["gems"]);
  currency(x + 150, y, "shards", s.wallet["shards"]);
  y += 38;
  heading("Satchel", x, y);
  y += 22;
  for (const auto& c : CONSUMABLES) {
    drawFit(assets::tex(c.icon), {x, y + 4, 30, 30});
    drawText(c.name, x + 40, y, {FontKind::Body, 20, col::text});
    drawText("×" + std::to_string(s.bag[c.id]), x + 44 + measureText(c.name, {FontKind::Body, 20}).x, y, {FontKind::Body, 20, col::muted});
    drawText(c.desc + " Hotkey " + c.hotkey + ".", x + 40, y + 20, {FontKind::Body, 17, col::muted});
    if (button({x + lw - 64, y + 4, 60, 30}, "Use", s.bag[c.id] > 0, false, 12)) A::useConsumable(c.id);
    y += 48;
  }
  float leftH = y - b.y;

  // found gear
  float gy = b.y;
  heading("Found gear", rx, gy);
  gy += 22;
  auto set = gearSet(s.hero.characterId);
  std::vector<std::string> owned;
  for (auto& id : s.owned)
    if (std::find(set.begin(), set.end(), id) != set.end()) owned.push_back(id);
  if (owned.empty())
    gy += drawTextWrapped("Nothing yet. Chests hide gear across the land, and bosses guard more.", rx, gy, rw, {FontKind::Body, 20, col::muted}, 0) + 6;
  for (auto& id : owned) {
    const Item* it = item(id);
    bool equipped = s.equipment[it->slot] == id;
    float textW = rw - 64 - 92;
    std::vector<std::string> stats;
    for (auto& [k, v] : it->stats) stats.push_back(std::string(statLabel(k)) + " " + formatStat(k, v));
    // measure
    float h = 22 + 26 * 1 + drawTextWrapped(it->desc, 0, 0, textW, {FontKind::Body, 17}, 0, false) + 18;
    Rectangle r{rx, gy, rw, std::max(h, 72.f)};
    DrawRectangleRec(r, equipped ? rgb(0x1d2636) : rgb(0x12151c));
    DrawRectangleLinesEx(r, 2, equipped ? col::mpHi : col::line);
    drawFit(assets::tex(it->icon), {r.x + 8, r.y + 10, 48, 52});
    float tx = r.x + 64, ty = r.y + 8;
    drawText(it->name, tx, ty, {FontKind::Body, 21, col::text});
    drawText("· " + std::string(slotLabel(it->slot)), tx + measureText(it->name, {FontKind::Body, 21}).x + 6, ty + 2,
             {FontKind::Body, 17, col::muted});
    ty += 24;
    ty += chips(tx, ty, textW, stats);
    drawTextWrapped(it->desc, tx, ty + 2, textW, {FontKind::Body, 17, col::muted}, 0);
    if (button({r.x + r.width - 88, r.y + r.height / 2 - 15, 80, 30}, equipped ? "Unequip" : "Equip", true, false, 11)) {
      if (equipped) A::unequip(it->slot);
      else A::equip(id);
    }
    gy += r.height + 8;
  }
  drawText(std::to_string(set.size() - owned.size()) + " more pieces of gear to discover.", rx, gy + 4, {FontKind::Body, 17, col::muted});
  gy += 28;
  return std::max(leftH, gy - b.y) + 10;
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

}  // namespace

void menu() {
  auto& s = S();
  overlayDim(0.55f);
  Rectangle win = centeredWindow(880, 600);
  panel(win, 0.97f);
  static const std::pair<const char*, const char*> TABS[] = {{"hero", "Hero"}, {"passives", "Passives"}, {"inventory", "Inventory"}, {"achievements", "Achievements"}};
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
  else if (s.menuTab == "passives") h = passivesTab(content);
  else if (s.menuTab == "inventory") h = inventoryTab(content);
  else h = achievementsTab(content);
  endScroll(h);
  drawText("Esc / Tab to close · game is paused", win.x + win.width / 2, win.y + win.height - 26, {FontKind::Body, 17, col::muted, Align::Center});
  // Your journey is saved either way.
  if (button({win.x + 14, win.y + win.height - 36, 130, 28}, "Main menu", true, false, 11)) return A::returnToTitle();
  if (button({win.x + win.width - 144, win.y + win.height - 36, 130, 28}, "Quit game", true, false, 11)) return A::quitGame();
  closeOnBackdrop(win);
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
  currency(x, y, "gems", s.wallet["gems"]);
  currency(x + 150, y, "shards", s.wallet["shards"]);
  y += 40;

  auto row = [&](const ShopEntry& e) {
    auto p = shopPrice(e, s.purchases[e.id]);
    bool isItem = e.kind == "consumable";
    Rectangle r{x, y, w, 56};
    DrawRectangleRec(r, rgb(0x12151c));
    DrawRectangleLinesEx(r, 1, col::line);
    if (isItem) drawFit(assets::tex(consumable(e.item).icon), {r.x + 10, r.y + 12, 32, 32});
    else drawText("✦", r.x + 26, r.y + 12, {FontKind::Body, 30, col::violet, Align::Center});
    float pw = priceWidth(p);
    float tw = r.width - 52 - pw - 96;
    std::string name = isItem ? consumable(e.item).name : e.name;
    std::string desc = isItem ? consumable(e.item).desc + " You carry " + std::to_string(s.bag[e.item]) + "."
                              : "Permanently +" + formatStat(e.stat, e.amount).substr(1) + " " + statLabel(e.stat) + ". Bought " +
                                    std::to_string(s.purchases[e.id]) + "×.";
    drawText(name, r.x + 52, r.y + 6, {FontKind::Body, 21, col::text});
    drawTextWrapped(desc, r.x + 52, r.y + 28, tw, {FontKind::Body, 17, col::muted}, 0);
    float px = r.x + r.width - 96 - pw;
    price(px, r.y + 16, p);
    if (button({r.x + r.width - 86, r.y + 13, 76, 30}, "Buy", affordable(p), false, 12)) A::buy(e.id);
    y += 62;
  };
  heading("Supplies", x, y);
  y += 22;
  for (auto& e : SHOP)
    if (e.kind == "consumable") row(e);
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
      MonsterDef next = bossForTier(id, tier);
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
  drawText("Esc to leave · soul shards drop from Bonewalkers and bosses", win.x + win.width / 2, win.y + win.height - 26,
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

void rushSetup() {
  auto& s = S();
  overlayDim(0.6f);
  Rectangle win = centeredWindow(780, 560);
  panel(win, 0.97f);
  float x = win.x + 22, y = win.y + 18, w = win.width - 44;
  drawText("EXP Rush · Proving Grounds", x, y, {FontKind::Pixel, 18, rgb(0xc8a8ff)});
  if (closeButton(win)) A::closeOverlay();
  y += 38;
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
  int penalty = (int)std::floor(s.wallet["gems"] * 0.1);
  float y = H / 2 - 150;
  const Texture2D& die = assets::tex(ch.die.url);
  drawFrame(die, 0, die.width, die.height, W / 2, y + 90, 0.5f, 1, 2, 2, 0, WHITE);
  drawText("You have fallen", W / 2, y + 110, {FontKind::Pixel, 34, col::hpHi, Align::Center, 0, 3});
  std::string msg = "The shrine's light calls you back" + (penalty ? " — it asks " + std::to_string(penalty) + " gems in return" : std::string()) + ".";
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

}  // namespace hc::ui
