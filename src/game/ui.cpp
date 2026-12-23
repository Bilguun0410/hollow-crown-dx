// Widgets, HUD, toasts and hotkeys.
#include "game/ui.hpp"

#include "game/elements.hpp"

#include <cctype>
#include <cstdio>
#include <algorithm>
#include <cmath>

#include "game/data.hpp"
#include "game/net_client.hpp"
#include "game/state.hpp"
#include "game/util.hpp"
#include "game/world.hpp"

namespace hc::ui {

Frame& F() {
  static Frame f;
  return f;
}

namespace {
struct ScrollState { float y = 0, contentH = 0; };
std::map<std::string, ScrollState> scrolls;
struct ActiveScroll { std::string id; Rectangle view; Vector2 savedMouse; };
std::vector<ActiveScroll> scrollStack;

Camera2D uiCamera(float extraY = 0) {
  Camera2D c{};
  c.offset = {F().offset.x, F().offset.y - extraY * F().scale};
  c.zoom = F().scale;
  return c;
}

std::string upperCase(std::string v) {
  for (auto& c : v) c = (char)std::toupper((unsigned char)c);
  return v;
}

std::string thousands(int v) {
  std::string s = std::to_string(std::abs(v));
  for (int i = (int)s.size() - 3; i > 0; i -= 3) s.insert((size_t)i, ",");
  return (v < 0 ? "-" : "") + s;
}
}  // namespace

void beginFrame(const std::vector<int>& keys) {
  Frame& f = F();
  float sw = (float)GetScreenWidth(), sh = (float)GetScreenHeight();
  f.scale = std::max(0.5f, std::min(sw / 960.f, sh / 640.f));
  f.w = sw / f.scale;
  f.h = sh / f.scale;
  f.offset = {0, 0};
  Vector2 m = GetMousePosition();
  f.mouse = {m.x / f.scale, m.y / f.scale};
  f.clicked = IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
  f.pressed = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
  f.wheel = GetMouseWheelMove();
  f.keys = keys;
  f.wantsPointer = false;
  BeginMode2D(uiCamera());
}

void endFrame() {
  EndMode2D();
  SetMouseCursor(F().wantsPointer ? MOUSE_CURSOR_POINTING_HAND : MOUSE_CURSOR_DEFAULT);
}

// ------------------------------------------------------------------ widgets

bool hovered(Rectangle r) { return CheckCollisionPointRec(F().mouse, r); }

bool clickedIn(Rectangle r) {
  bool hit = F().clicked && hovered(r);
  if (hit) F().clicked = false;  // one widget per click
  return hit;
}

void panel(Rectangle r, float alpha) {
  DrawRectangleRec({r.x + 2, r.y + 4, r.width, r.height}, withAlpha(BLACK, 0.45f * alpha));
  DrawRectangleRec(r, withAlpha(col::panel, alpha));
  DrawRectangleLinesEx(r, 2, col::line);
  DrawRectangleLinesEx({r.x + 2, r.y + 2, r.width - 4, r.height - 4}, 2, withAlpha(col::ink, alpha));
  DrawRectangleRec({r.x + 4, r.y + 4, r.width - 8, 2}, withAlpha(col::lineHi, 0.5f * alpha));
}

bool button(Rectangle r, const std::string& label, bool enabled, bool primary, float fontSize) {
  bool hot = enabled && hovered(r);
  if (hot) F().wantsPointer = true;
  Color bg = primary ? (hot ? rgb(0x5a8ad0) : col::steel) : (hot ? rgb(0x2a3140) : col::panel2);
  if (!enabled) bg = withAlpha(col::panel2, 0.6f);
  DrawRectangleRec(r, bg);
  DrawRectangleLinesEx(r, 2, primary ? rgb(0x7fb0ff) : col::lineHi);
  TextStyle st{FontKind::Pixel, fontSize, enabled ? col::text : col::muted, Align::Center};
  drawText(label, r.x + r.width / 2, r.y + (r.height - fontSize) / 2 - 1, st);
  return enabled && clickedIn(r);
}

void bar(const std::string& kind, Rectangle r, double value, double max, const std::string& label, bool numbers) {
  double pct = max > 0 ? clampd(value / max, 0, 1) : 0;
  DrawRectangleRec(r, rgb(0x0a0c10));
  Rectangle fill{r.x, r.y, (float)(r.width * pct), r.height};
  auto grad = [&](Color top, Color bottom) { DrawRectangleGradientV((int)fill.x, (int)fill.y, (int)std::ceil(fill.width), (int)fill.height, top, bottom); };
  if (kind == "hp") grad(col::hpHi, rgb(0x9a1f2e));
  else if (kind == "mp") grad(col::mpHi, rgb(0x1c46b0));
  else if (kind == "exp") grad(col::expHi, col::exp);
  else if (kind == "stamina") grad(rgb(0xb8f07a), rgb(0x5fb83a));
  else if (kind == "boss") grad(rgb(0xc58bff), rgb(0x4a1f96));
  else if (kind == "shielded") {
    BeginScissorMode((int)(fill.x * F().scale + F().offset.x), (int)(fill.y * F().scale + F().offset.y),
                     (int)(fill.width * F().scale), (int)(fill.height * F().scale));
    for (float x = fill.x - fill.height; x < fill.x + fill.width; x += 12) {
      DrawTriangle({x, fill.y + fill.height}, {x + 6 + fill.height, fill.y}, {x + fill.height, fill.y}, rgb(0x9ff8ff));
      DrawTriangle({x, fill.y + fill.height}, {x + 6, fill.y + fill.height}, {x + 6 + fill.height, fill.y}, rgb(0x9ff8ff));
      DrawTriangle({x + 6, fill.y + fill.height}, {x + 12 + fill.height, fill.y}, {x + 6 + fill.height, fill.y}, rgb(0x4ab8d6));
      DrawTriangle({x + 6, fill.y + fill.height}, {x + 12, fill.y + fill.height}, {x + 12 + fill.height, fill.y}, rgb(0x4ab8d6));
    }
    EndScissorMode();
    // scissor ends any scroll clip; restore it
    if (!scrollStack.empty()) {
      auto& v = scrollStack.back().view;
      BeginScissorMode((int)(v.x * F().scale), (int)(v.y * F().scale), (int)(v.width * F().scale), (int)(v.height * F().scale));
    }
  }
  DrawRectangleLinesEx({r.x - 1, r.y - 1, r.width + 2, r.height + 2}, 1, rgb(0x2a2f3c));
  if (numbers) {
    char buf[64];
    std::snprintf(buf, sizeof buf, "%s %d / %d", label.c_str(), (int)std::ceil(value), (int)std::round(max));
    drawText(buf, r.x + 6, r.y + (r.height - 17) / 2 - 1, {FontKind::Body, 17, WHITE, Align::Left, 0, 1});
  }
}

void currency(float x, float y, const std::string& id, int value, float size) {
  drawFit(assets::tex(hc::currency(id).icon), {x, y, size, size});
  drawText(thousands(value), x + size + 6, y + (size - size) / 2 - 1, {FontKind::Body, size, col::text});
}

void heading(const std::string& text, float x, float y) {
  std::string up = text;
  for (auto& c : up) c = (char)std::toupper((unsigned char)c);
  drawText(up, x, y, {FontKind::Pixel, 13, col::muted});
}

float textInput(Rectangle r, std::string& value, bool& focused, size_t maxLen, const std::string& placeholder) {
  if (F().clicked && hovered(r)) {
    focused = true;
    F().clicked = false;
  } else if (F().clicked && !hovered(r)) {
    focused = false;
  }
  if (hovered(r)) F().wantsPointer = true;
  if (focused) {
    for (int c; (c = GetCharPressed()) != 0;) {
      if (c >= 32 && value.size() < maxLen) {
        int n = 0;
        const char* utf8 = CodepointToUTF8(c, &n);
        value.append(utf8, (size_t)n);
      }
    }
    if (IsKeyPressed(KEY_BACKSPACE) || IsKeyPressedRepeat(KEY_BACKSPACE)) {
      while (!value.empty()) {
        unsigned char ch = (unsigned char)value.back();
        value.pop_back();
        if ((ch & 0xC0) != 0x80) break;  // removed a whole UTF-8 character
      }
    }
  }
  DrawRectangleRec(r, rgb(0x0d1016));
  DrawRectangleLinesEx(r, 2, focused ? col::mpHi : col::lineHi);
  TextStyle st{FontKind::Body, 22, value.empty() ? col::muted : col::text};
  float ty = r.y + (r.height - 22) / 2 - 1;
  drawText(value.empty() && !focused ? placeholder : value, r.x + 8, ty, st);
  if (focused && std::fmod(GetTime(), 1.0) < 0.55) {
    float cx = r.x + 8 + measureText(value, st).x + 1;
    DrawRectangle((int)cx, (int)(ty + 2), 2, 20, col::text);
  }
  return r.height;
}

void overlayDim(float alpha) { DrawRectangle(-10, -10, (int)F().w + 20, (int)F().h + 20, withAlpha(rgb(0x05060a), alpha)); }

void beginScroll(const std::string& id, Rectangle view) {
  ScrollState& s = scrolls[id];
  float maxY = std::max(0.f, s.contentH - view.height);
  if (hovered(view) && F().wheel != 0) {
    s.y -= F().wheel * 48;
  }
  s.y = std::clamp(s.y, 0.f, maxY);
  scrollStack.push_back({id, view, F().mouse});
  if (!hovered(view)) F().mouse = {-1e6f, -1e6f};
  F().mouse.y += s.y;
  EndMode2D();
  BeginScissorMode((int)(view.x * F().scale), (int)(view.y * F().scale), (int)std::ceil(view.width * F().scale),
                   (int)std::ceil(view.height * F().scale));
  BeginMode2D(uiCamera(s.y));
}

void endScroll(float contentH) {
  ActiveScroll a = scrollStack.back();
  scrollStack.pop_back();
  ScrollState& s = scrolls[a.id];
  s.contentH = contentH;
  EndMode2D();
  EndScissorMode();
  BeginMode2D(uiCamera());
  F().mouse = a.savedMouse;
  // scrollbar
  if (contentH > a.view.height) {
    float trackH = a.view.height;
    float thumbH = std::max(30.f, trackH * a.view.height / contentH);
    float t = s.y / (contentH - a.view.height);
    DrawRectangleRec({a.view.x + a.view.width - 6, a.view.y + (trackH - thumbH) * t, 5, thumbH}, withAlpha(GRAY, 0.5f));
  }
}

float scrollY(const std::string& id) { return scrolls[id].y; }

// ------------------------------------------------------------------ HUD

namespace {

std::string heroEmote(const GameState& s, const Stats& st) {
  if (s.emote != "neutral") return s.emote;
  if (s.hero.hp / st["maxHp"] < 0.3) return "critical";
  if (s.boss || s.worldBoss) return "angry";
  return "neutral";
}

void slot(Rectangle r, const std::string& hotkey, const Texture2D& icon, const Cooldown* cd, bool disabled,
          const std::string& sub, int count, bool showCount, const std::function<void()>& onClick, float gauge = -1,
          Color gaugeColor = WHITE, bool glow = false) {
  DrawRectangleRec(r, rgb(0x0d1016));
  if (gauge > 0) {  // fills from the bottom (ultimate gauge, charge)
    float h = (r.height - 4) * std::min(1.f, gauge);
    DrawRectangleRec({r.x + 2, r.y + r.height - 2 - h, r.width - 4, h}, withAlpha(gaugeColor, 0.35f));
  }
  DrawRectangleLinesEx(r, 2, glow ? withAlpha(gaugeColor, 0.6f + 0.4f * (float)std::sin(GetTime() * 6)) : col::line);
  drawFit(icon, {r.x + (r.width - 34) / 2, r.y + (r.height - 38) / 2, 34, 38}, withAlpha(WHITE, disabled ? 0.35f : 1));
  if (cd) {
    int64_t remaining = cd->readyAt - A::now();
    if (remaining > 0 && cd->duration > 0) {
      float k = std::min(1.f, (float)remaining / cd->duration);
      float h = (r.height - 4) * k;
      DrawRectangleRec({r.x + 2, r.y + r.height - 2 - h, r.width - 4, h}, withAlpha(BLACK, 0.65f));
    }
  }
  drawText(hotkey, r.x + 4, r.y + 1, {FontKind::Body, 16, col::silver, Align::Left, 0, 1});
  if (showCount) drawText("×" + std::to_string(count), r.x + r.width - 4, r.y + r.height - 18, {FontKind::Body, 16, WHITE, Align::Right, 0, 1});
  if (!sub.empty()) drawText(sub, r.x + r.width - 4, r.y + r.height - 18, {FontKind::Body, 16, col::mpHi, Align::Right, 0, 1});
  if (onClick && hovered(r)) F().wantsPointer = true;
  if (onClick && clickedIn(r)) onClick();
}

void bossBar(float cx, float y, float w, const std::string& name, const std::string& title, const std::string& extra, Color extraColor,
             const std::string& kind, double hp, double maxHp, Color nameColor) {
  TextStyle ns{FontKind::Pixel, 16, nameColor, Align::Center, 0, 2};
  drawText(name, cx, y, ns);
  TextStyle ts{FontKind::Body, 20, col::muted, Align::Center, 0, 2};
  float tw = measureText(title, ts).x, ew = measureText(extra, ts).x;
  float barY = y + 44;
  if (tw + ew <= w + 40) {
    float lx = cx - (tw + ew) / 2;
    drawText(title, lx, y + 20, {FontKind::Body, 20, col::muted, Align::Left, 0, 2});
    if (!extra.empty()) drawText(extra, lx + tw, y + 20, {FontKind::Body, 20, extraColor, Align::Left, 0, 2});
  } else {  // too wide for one line: put the status under the title
    drawText(title, cx, y + 20, {FontKind::Body, 20, col::muted, Align::Center, 0, 2});
    drawText(extra, cx, y + 40, {FontKind::Body, 20, extraColor, Align::Center, 0, 2});
    barY += 20;
  }
  bar(kind, {cx - w / 2, barY, w, 16}, hp, maxHp, "", false);
}

}  // namespace

void hud(NetClient* net, const WorldScene* scene) {
  auto& s = S();
  Stats st = A::getStats(s);
  const Character& ch = character(s.hero.characterId);
  const Hero& hero = s.hero;
  bool maxed = hero.level >= A::MAX_LEVEL;
  float W = F().w, H = F().h;

  // ---- hero card (top left)
  Rectangle card{14, 14, std::min(340.f, W - 28), 96};
  panel(card);
  Vector2 c{card.x + 8 + 34, card.y + 8 + 34};
  BeginScissorMode((int)((c.x - 34) * F().scale), (int)((c.y - 34) * F().scale), (int)(68 * F().scale), (int)(68 * F().scale));
  DrawRectangle((int)c.x - 34, (int)c.y - 34, 68, 68, rgb(0x0a0c10));
  std::string emo = heroEmote(s, st);
  Mood mood = emo == "hurt" || emo == "critical" ? Mood::Hurt : emo == "angry" || emo == "serious" ? Mood::Fierce : Mood::Calm;
  drawPortrait(s.hero.look, bodyFor(hero.build.mainJob, s.hero.look), {c.x - 34, c.y - 34, 68, 68}, mood);
  EndScissorMode();
  // round the portrait off (masking ring clipped to the card)
  BeginScissorMode((int)((card.x + 2) * F().scale), (int)((card.y + 2) * F().scale), (int)((card.width - 4) * F().scale),
                   (int)((card.height - 4) * F().scale));
  DrawRing(c, 34, 52, 0, 360, 48, col::panel);
  EndScissorMode();
  DrawRing(c, 31.5f, 34.5f, 0, 360, 48, col::lineHi);
  DrawRing(c, 34.5f, 36.5f, 0, 360, 48, col::ink);

  float ix = card.x + 8 + 68 + 10, iw = card.x + card.width - 12 - ix;
  drawText(hero.name, ix, card.y + 9, {FontKind::Pixel, 13, col::text});
  drawText("Lv. " + std::to_string(hero.level), ix + iw, card.y + 9, {FontKind::Pixel, 13, col::expHi, Align::Right});
  float by = card.y + 28;
  bar("hp", {ix, by, iw, 18}, hero.hp, st["maxHp"], "HP");
  bar("mp", {ix, by + 22, iw, 18}, hero.mp, st["maxMp"], "MP");
  double stam = s.stamina < 0 ? st["stamina"] : std::min(s.stamina, st["stamina"]);
  bar("stamina", {ix, by + 44, iw, 6}, stam, st["stamina"], "", false);
  bar("exp", {ix, by + 54, iw, 8}, maxed ? 1 : hero.exp, maxed ? 1 : A::expToNext(hero.level), "", false);
  if (hero.barrier > 0) {  // barrier: a pale shell over the HP bar
    float bw = (float)(iw * std::min(1.0, hero.barrier / st["maxHp"]));
    DrawRectangleRec({ix, by, bw, 18}, Color{170, 220, 255, 110});
    DrawRectangleLinesEx({ix, by, bw, 18}, 1, Color{200, 235, 255, 220});
  }
  // ---- Archetype meter (under the hero card)
  if (const MeterDef* m = A::heroMeter()) {
    Rectangle mr{card.x, card.y + card.height + 4, card.width, 18};
    panel(mr);
    bool hot = A::overheated();
    float fill = (float)(std::clamp(s.meter, 0.0, 100.0) / 100.0);
    Rectangle in{mr.x + 90, mr.y + 5, mr.width - 98, 8};
    DrawRectangleRec(in, rgb(0x0a0c10));
    DrawRectangleRec({in.x, in.y, in.width * (hot ? 1 : fill), in.height}, hot ? rgb(0xff5a3a) : rgb(m->color));
    drawText(hot ? "OVERHEAT" : m->name, mr.x + 8, mr.y + 2, {FontKind::Pixel, 11, hot ? rgb(0xff8a5a) : rgb(m->color)});
  }
  // Hero statuses and buffs (phase 4)
  {
    static const std::pair<const char*, const char*> ICONS[] = {
        {"burn", "assets/icons/st_burn.png"},     {"chill", "assets/icons/st_chill.png"},
        {"slow", "assets/icons/st_slow.png"},     {"weaken", "assets/icons/st_weaken.png"},
        {"haste", "assets/icons/buff_haste.png"}, {"attackup", "assets/icons/buff_attack_up.png"}};
    float ix = card.x, iy = card.y + card.height + 26;
    for (auto& [id, path] : ICONS) {
      if (!A::heroHas(id)) continue;
      const Texture2D& tex = assets::tex(path);
      DrawTexturePro(tex, {0, 0, (float)tex.width, (float)tex.height}, {ix, iy, 22, 22}, {0, 0}, 0, WHITE);
      ix += 25;
    }
  }

  // ---- party (phase 9): the other members under the hero card
  if (net && net->party.members.size() > 1) {
    float py = card.y + card.height + 54;
    for (auto& m : net->party.members) {
      if (m.id == net->myId()) continue;
      Rectangle pr{card.x, py, 220, 34};
      panel(pr);
      drawText(m.name + " · Lv. " + std::to_string(m.level), pr.x + 8, pr.y + 2, {FontKind::Body, 17, m.dead ? col::hp : col::text});
      bar("hp", {pr.x + 8, pr.y + 22, pr.width - 16, 7}, m.dead ? 0 : m.hp, std::max(1.0, m.maxHp), "", false);
      py += 38;
    }
  }

  // ---- wallet (top right)
  {
    TextStyle cs{FontKind::Body, 24, col::text};
    float w1 = 24 + 6 + measureText(thousands(s.wallet["gold"]), cs).x;
    float w2 = 24 + 6 + measureText(thousands(s.wallet["shards"]), cs).x;
    Rectangle r{W - 14 - (w1 + 16 + w2 + 28), 14, w1 + 16 + w2 + 28, 42};
    panel(r);
    currency(r.x + 14, r.y + 9, "gold", s.wallet["gold"]);
    currency(r.x + 14 + w1 + 16, r.y + 9, "shards", s.wallet["shards"]);
  }

  // ---- boss bars: centred between the hero card and the wallet, or below the card if that gap is too narrow
  float gapL = card.x + card.width + 16, gapR = W - 14 - 200;
  float bossW = std::min(460.f, W * 0.44f), bossX = W / 2, bossY = 16;
  if (bossX - bossW / 2 < gapL) {
    if (gapR - gapL >= 300) {
      bossW = std::min(bossW, gapR - gapL);
      bossX = gapL + (gapR - gapL) / 2;
    } else {
      bossY = card.y + card.height + 30;
    }
  }
  if (s.rush) {
    const RushHud& r = *s.rush;
    const RushTier& tier = rushTier(r.tier);
    float pw = std::max(320.f, std::min(bossW, 380.f)), ph = 92;
    Rectangle pr{bossX - pw / 2, bossY - 2, pw, ph};
    panel(pr);
    DrawRectangleRec({pr.x + 4, pr.y + 4, pr.width - 8, 3}, rgb(tier.color));
    drawText("EXP RUSH · " + upperCase(tier.label), pr.x + 14, pr.y + 13, {FontKind::Pixel, 12, rgb(tier.color)});
    int secs = (int)std::ceil(r.msLeft / 1000);
    char clock[16];
    std::snprintf(clock, sizeof clock, "%d:%02d", secs / 60, secs % 60);
    bool hurry = secs <= 10 && std::fmod(GetTime(), 0.5) < 0.25;
    drawText(clock, pr.x + pw - 14, pr.y + 9, {FontKind::Pixel, 22, secs <= 10 ? (hurry ? col::hpHi : WHITE) : WHITE, Align::Right, 0, 2});
    drawText(thousands((int)r.meter) + " EXP", pr.x + 14, pr.y + 32, {FontKind::Body, 30, col::expHi, Align::Left, 0, 2});
    char line[96];
    std::snprintf(line, sizeof line, "Slays %d · Damage %s · Slay bonus ×%.2f", r.kills, thousands((int)r.damage).c_str(), r.slayMult);
    drawText(line, pr.x + 14, pr.y + 64, {FontKind::Body, 18, col::silver});
  } else if (s.rift) {
    const RiftHud& r = *s.rift;
    Color ec = rgb(elementColor(elementFromId(r.element)));
    float pw = std::max(320.f, std::min(bossW, 400.f)), ph = 86;
    Rectangle pr{bossX - pw / 2, bossY - 2, pw, ph};
    panel(pr);
    DrawRectangleRec({pr.x + 4, pr.y + 4, pr.width - 8, 3}, ec);
    drawText("RIFT · TIER " + std::to_string(r.tier) + " · " + upperCase(elementName(elementFromId(r.element))), pr.x + 14, pr.y + 13,
             {FontKind::Pixel, 12, ec});
    int secs = (int)std::ceil(r.msLeft / 1000);
    char clock[16];
    std::snprintf(clock, sizeof clock, "%d:%02d", secs / 60, secs % 60);
    drawText(clock, pr.x + pw - 14, pr.y + 9, {FontKind::Pixel, 22, secs <= 20 ? col::hpHi : WHITE, Align::Right, 0, 2});
    Rectangle bar{pr.x + 14, pr.y + 40, pw - 28, 16};
    DrawRectangleRec(bar, rgb(0x0b0d12));
    double f = r.guardian ? r.guardianHp / std::max(1.0, r.guardianMax) : (double)r.kills / std::max(1, r.goal);
    DrawRectangleRec({bar.x, bar.y, (float)(bar.width * std::clamp(f, 0.0, 1.0)), bar.height}, r.guardian ? rgb(0xff8a3a) : ec);
    DrawRectangleLinesEx(bar, 1, col::line);
    std::string line = r.guardian ? "Rift Guardian" : "Slain " + std::to_string(r.kills) + " / " + std::to_string(r.goal) + " · then the Guardian";
    drawText(line, pr.x + 14, pr.y + 60, {FontKind::Body, 18, col::silver});
  } else if (s.boss) {
    std::string tier = s.boss->tier > 0 ? " · Empowered ★" + std::to_string(s.boss->tier) : "";
    bossBar(bossX, bossY, bossW, s.boss->name, s.boss->title, tier, rgb(0xffb020), "boss", s.boss->hp, s.boss->maxHp, rgb(0xe6d2ff));
  } else if (s.worldBoss) {
    const auto& wb = *s.worldBoss;
    bossBar(bossX, bossY, bossW, wb.name, wb.title + " · ", wb.shield ? "Bond Shield: strike together!" : "Shield broken!",
            wb.shield ? rgb(0x9ff8ff) : rgb(0xffb0b8), wb.shield ? "shielded" : "boss", wb.hp, wb.maxHp, rgb(0xffb0b8));
  }

  // ---- balance arena meter (phase 10)
  if (s.arena) {
    const ArenaHud& a = *s.arena;
    float pw = 360, ph = a.strikers ? 132 : 92;
    Rectangle pr{bossX - pw / 2, bossY - 2, pw, ph};
    panel(pr);
    DrawRectangleRec({pr.x + 4, pr.y + 4, pr.width - 8, 3}, rgb(0x9fd0ff));
    drawText("BALANCE ARENA · " + upperCase(a.cls), pr.x + 14, pr.y + 13, {FontKind::Pixel, 12, rgb(0x9fd0ff)});
    char buf[128];
    double pctD = a.target > 0 ? a.dps10 / a.target * 100 : 0;
    std::snprintf(buf, sizeof buf, "%s DPS", thousands((int)a.dps10).c_str());
    drawText(buf, pr.x + 14, pr.y + 30, {FontKind::Body, 28, col::expHi, Align::Left, 0, 2});
    Color pc = a.dps10 <= 0 ? col::muted : std::abs(pctD - 100) <= 10 ? col::good : pctD > 100 ? col::expHi : col::hpHi;
    std::snprintf(buf, sizeof buf, "%d%% of target", (int)std::lround(pctD));
    drawText(buf, pr.x + pw - 14, pr.y + 36, {FontKind::Body, 20, pc, Align::Right});
    std::snprintf(buf, sizeof buf, "Target %s · total %s in %.0f s", thousands((int)a.target).c_str(), thousands((int)a.total).c_str(), a.secs);
    drawText(buf, pr.x + 14, pr.y + 64, {FontKind::Body, 18, col::silver});
    if (a.strikers) {
      double pctS = a.survTarget > 0 ? a.timeToDie / a.survTarget * 100 : 0;
      std::snprintf(buf, sizeof buf, "Taken %s/s · lasts %.1f s (target %.1f s)", thousands((int)a.takenPerSec).c_str(), a.timeToDie,
                    a.survTarget);
      drawText(buf, pr.x + 14, pr.y + 88, {FontKind::Body, 18, col::text});
      std::snprintf(buf, sizeof buf, "Survival %d%% of target", (int)std::lround(pctS));
      drawText(buf, pr.x + 14, pr.y + 108, {FontKind::Body, 18, std::abs(pctS - 100) <= 10 ? col::good : col::hpHi});
    }
  }

  // ---- region banner (3 s: rise in, hold, fade)
  if (!s.region.empty()) {
    double t = (A::now() - s.regionSince) / 3000.0;
    if (t < 1) {
      float a = t < 0.15 ? (float)(t / 0.15) : t < 0.7 ? 1.f : (float)(1 - (t - 0.7) / 0.3);
      float dy = t < 0.15 ? (float)(8 * (1 - t / 0.15)) : 0;
      float size = std::clamp(W * 0.03f, 18.f, 30.f);
      TextStyle bs{FontKind::Pixel, size, withAlpha(WHITE, a), Align::Center, 0, 3};
      float y = H * 0.22f + dy;
      float tw = measureText(s.region, bs).x + 56;
      DrawRectangle((int)(W / 2 - tw / 2), (int)(y - 8), (int)tw, 2, withAlpha(WHITE, 0.5f * a));
      DrawRectangle((int)(W / 2 - tw / 2), (int)(y + size + 6), (int)tw, 2, withAlpha(WHITE, 0.5f * a));
      drawText(s.region, W / 2, y, bs);
    }
  }

  // ---- interaction prompt
  if (!s.prompt.empty()) {
    TextStyle ps{FontKind::Body, 21, col::text};
    float tw = std::min(measureText(s.prompt, ps).x + 28, W - 28);
    Rectangle r{W / 2 - tw / 2, H - 104 - 34, tw, 34};
    DrawRectangleRec(r, withAlpha(rgb(0x0a0c10), 0.85f));
    DrawRectangleLinesEx(r, 2, col::lineHi);
    BeginScissorMode((int)(r.x * F().scale), (int)(r.y * F().scale), (int)(r.width * F().scale), (int)(r.height * F().scale));
    drawText(s.prompt, r.x + 14, r.y + 6, ps);
    EndScissorMode();
  }

  // ---- hotbar: J K L H U | 1 2 3
  const SpecialSkill& special = ch.special;
  float slotW = 54, gap = 6;
  float barW = 6 + 5 * (slotW + gap) + 10 + (float)CONSUMABLES.size() * (slotW + gap);
  Rectangle hb{W / 2 - barW / 2, H - 30 - 66, barW, 66};
  panel(hb);
  float sx = hb.x + 6, sy = hb.y + 6;
  auto cd = [&](const char* k) -> const Cooldown* {
    auto it = s.cooldowns.find(k);
    return it == s.cooldowns.end() ? nullptr : &it->second;
  };
  float charge = (float)s.chargeLevel;
  const ItemInst* wpn = A::wornIn("mainhand");
  slot({sx, sy, slotW, slotW}, "J", assets::tex(wpn ? "assets/items/icons/" + wpn->def().icon + ".png" : ch.art.weapon), nullptr, false, charge >= 1 ? "MAX" : "", 0, false, nullptr,
       charge, col::expHi, charge >= 1);
  sx += slotW + gap;
  slot({sx, sy, slotW, slotW}, "K", assets::tex(special.icon), cd("special"), hero.mp < special.mpCost,
       std::to_string(special.mpCost) + "mp", 0, false, nullptr);
  sx += slotW + gap;
  std::string boots = gearFor(ch.id, "boots");
  slot({sx, sy, slotW, slotW}, "L", assets::tex(item(boots.empty() ? "boots" : boots)->icon), cd("dash"), false, "", 0, false, nullptr);
  sx += slotW + gap;
  slot({sx, sy, slotW, slotW}, "H", assets::tex("assets/generated/recall.png"), cd("recall"), false, "", 0, false, nullptr);
  sx += slotW + gap;
  bool ultReady = s.ultGauge >= 100;
  slot({sx, sy, slotW, slotW}, "U", assets::tex(ch.ult.icon), cd("ult"), !ultReady, ultReady ? "" : std::to_string((int)s.ultGauge) + "%",
       0, false, nullptr, (float)(s.ultGauge / 100), rgb(ch.boltTint), ultReady);
  sx += slotW + gap;
  DrawRectangle((int)(sx + 2), (int)sy, 2, (int)slotW, col::line);
  sx += 10;
  for (const auto& con : CONSUMABLES) {
    int n = s.bag[con.id];
    std::string id = con.id;
    // clickable only with no window open (a window over the hotbar gets the click)
    bool clickable = s.overlay == Overlay::None;
    std::function<void()> use = nullptr;
    if (clickable) use = [id] { A::useConsumable(id); };
    slot({sx, sy, slotW, slotW}, con.hotkey, assets::tex(con.icon), nullptr, n <= 0, "", n, true, use);
    sx += slotW + gap;
  }

  // ---- minimap (bottom right)
  if (scene && !s.bigMap && W >= 900) {
    Rectangle mr{W - 14 - 186, H - 34 - 158, 186, 158};
    scene->drawMinimap(mr, false);
    drawText("N · map", mr.x + mr.width, mr.y - 20, {FontKind::Body, 16, withAlpha(col::text, 0.6f), Align::Right, 0, 1});
  }

  // ---- hint & network status
  std::string specialLower = special.name;
  for (auto& ch2 : specialLower) ch2 = (char)std::tolower((unsigned char)ch2);
  std::string hint = "WASD move · Shift sprint · J slash (hold: charge) · K " + specialLower +
                     " · L dash · H recall · U ultimate · E interact · N map · Tab menu";
  drawText(hint, W / 2, H - 22, {FontKind::Body, 16, withAlpha(col::text, 0.6f), Align::Center, 0, 1});
  if (net && net->status() != NetClient::Status::Offline) {
    bool ok = net->online();
    drawText(net->statusText(), 14, card.y + card.height + 8,
             {FontKind::Body, 17, ok ? withAlpha(col::good, 0.85f) : withAlpha(col::hpHi, 0.85f), Align::Left, 0, 1});
  }
}

void toasts() {
  auto& s = S();
  float W = F().w;
  float maxW = std::min(340.f, W - 28);
  float y = 70;
  int64_t t = A::now();
  for (const auto& to : s.toasts) {
    bool ach = to.kind == "achievement";
    float iconW = !to.icon.empty() ? 42 : ach ? 34 : 0;
    float textW = maxW - 24 - iconW;
    TextStyle ts{FontKind::Body, 21, to.kind == "level" ? col::expHi : col::text};
    TextStyle ss{FontKind::Body, 17, col::muted};
    float hText = drawTextWrapped(to.text, 0, 0, textW, ts, 0, false);
    float hSub = to.sub.empty() ? 0 : drawTextWrapped(to.sub, 0, 0, textW, ss, 0, false);
    float hKick = ach ? 13 : 0;
    float contentW = std::max(measureText(to.text, ts).x, to.sub.empty() ? 0.f : measureText(to.sub, ss).x);
    float w = std::min(maxW, iconW + std::max(contentW, 60.f) + 24);
    float h = std::max(hKick + hText + hSub + 16, iconW > 0 ? 48.f : 0.f);
    float age = (float)(t - to.born);
    float k = std::min(1.f, age / 250.f);
    float x = W - 14 - w + (1 - k) * 20;
    Rectangle r{x, y, w, h};
    Color border = to.kind == "level" || ach ? col::exp : to.kind == "item" ? col::mpHi : to.kind == "perk" ? col::violet : col::lineHi;
    if (ach) DrawRectangleGradientH((int)r.x, (int)r.y, (int)r.width, (int)r.height, withAlpha(rgb(0x40300c), 0.95f * k), withAlpha(rgb(0x0e1015), 0.95f * k));
    else DrawRectangleRec(r, withAlpha(rgb(0x0e1015), 0.92f * k));
    DrawRectangleLinesEx(r, 2, withAlpha(border, k));
    float cx = r.x + 12;
    if (ach) {
      drawText("★", cx, r.y + h / 2 - 16, {FontKind::Body, 30, withAlpha(col::expHi, k)});
      cx += iconW;
    } else if (!to.icon.empty()) {
      drawFit(assets::tex(to.icon), {cx, r.y + h / 2 - 16, 32, 32}, withAlpha(WHITE, k));
      cx += iconW;
    }
    float cy = r.y + 8;
    if (ach) {
      drawText("ACHIEVEMENT UNLOCKED", cx, cy, {FontKind::Pixel, 10, withAlpha(col::expHi, k)});
      cy += hKick;
    }
    ts.color = withAlpha(ts.color, k);
    ss.color = withAlpha(ss.color, k);
    cy += drawTextWrapped(to.text, cx, cy, textW, ts, 0);
    if (!to.sub.empty()) drawTextWrapped(to.sub, cx, cy, textW, ss, 0);
    y += h + 8;
  }
}

// ------------------------------------------------------------------ world map

void worldMap(const WorldScene* scene) {
  if (!scene) return;
  overlayDim(0.6f);
  float W = F().w, H = F().h;
  float w = std::min(W - 60, (H - 110) * 104.f / 88.f), h = w * 88.f / 104.f;
  Rectangle r{(W - w) / 2, (H - h) / 2 + 10, w, h};
  drawText("World map", W / 2, r.y - 34, {FontKind::Pixel, 18, col::text, Align::Center, 0, 2});
  scene->drawMinimap(r, true);
  float lx = r.x, ly = r.y + r.height + 10;
  struct Key { Color c; const char* label; };
  for (const Key& k : {Key{WHITE, "You"}, Key{rgb(0x9fe8ff), "Shrine"}, Key{rgb(0xffd05a), "Chest"}, Key{rgb(0xd63c4a), "Boss"},
                       Key{rgb(0xb078ff), "EXP Rush"}, Key{rgb(0x7fb0ff), "Ally"}}) {
    DrawCircleV({lx + 6, ly + 10}, 5, k.c);
    drawText(k.label, lx + 16, ly, {FontKind::Body, 19, col::silver});
    lx += 30 + measureText(k.label, {FontKind::Body, 19}).x;
  }
  drawText("N / Esc to close", r.x + r.width, ly, {FontKind::Body, 19, col::muted, Align::Right});
}

// ------------------------------------------------------------------ hotkeys (App.jsx)

void hotkeys() {
  auto& s = S();
  for (int key : F().keys) {
    if (s.screen == Screen::Dead && (key == KEY_ENTER || key == KEY_KP_ENTER)) return A::respawn();
    if (s.screen != Screen::Playing) continue;
    if (key == KEY_TAB || key == KEY_I) {
      if (s.overlay == Overlay::Menu) A::closeOverlay();
      else if (s.overlay == Overlay::None) A::openOverlay(Overlay::Menu);
      continue;
    }
    if (key == KEY_P && (s.overlay == Overlay::None || s.overlay == Overlay::Social)) {  // party & trade
      if (s.overlay == Overlay::Social) A::closeOverlay();
      else A::openOverlay(Overlay::Social);
      continue;
    }
    if (key == KEY_N && s.overlay == Overlay::None) {
      s.bigMap = !s.bigMap;
      continue;
    }
    if (key == KEY_ESCAPE && s.bigMap) {
      s.bigMap = false;
      continue;
    }
    if (key == KEY_ESCAPE) {
      if (s.overlay == Overlay::RushResult) A::closeOverlay();
      else if (s.overlay != Overlay::None) A::closeOverlay();
      else A::openOverlay(Overlay::Menu);
      continue;
    }
    if (key == KEY_M) {
      A::toggleMute();
      continue;
    }
    if (s.overlay != Overlay::None) continue;
    if (!s.perkOffer.empty()) {
      int idx = key >= KEY_ONE && key <= KEY_NINE ? key - KEY_ONE : key >= KEY_KP_1 && key <= KEY_KP_9 ? key - KEY_KP_1 : -1;
      if (idx >= 0 && idx < (int)s.perkOffer.size()) {
        A::choosePerk(s.perkOffer[(size_t)idx]);
        continue;
      }
      if (key == KEY_R) A::rerollPerks();
      continue;
    }
    if (key == KEY_ONE || key == KEY_KP_1) A::useConsumable("potion");
    if (key == KEY_TWO || key == KEY_KP_2) A::useConsumable("ether");
    if (key == KEY_THREE || key == KEY_KP_3) A::useConsumable("stamina");
  }
}

}  // namespace hc::ui
