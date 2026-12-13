#pragma once
// Immediate-mode UI drawn over the game: HUD, menus, shop, perk picker and
// the title / game-over / victory screens (port of src/ui/*.jsx + styles.css).
// Coordinates are "UI pixels": the window scaled so at least 960x640 fit.
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "raylib.h"
#include "game/look.hpp"
#include "game/assets.hpp"

namespace hc {
class NetClient;
class WorldScene;
}

namespace hc::ui {

// ---- palette (styles.css)
namespace col {
const Color ink = rgb(0x0e1015), panel = rgb(0x161a22), panel2 = rgb(0x1e232e), line = rgb(0x394155),
            lineHi = rgb(0x58627a), text = rgb(0xe6e7ec), muted = rgb(0x8d93a3), silver = rgb(0xc9cad1),
            hp = rgb(0xd8394a), hpHi = rgb(0xff6b7a), mp = rgb(0x3c7cff), mpHi = rgb(0x7fb0ff), exp = rgb(0xe8b93c),
            expHi = rgb(0xffe08a), violet = rgb(0xa86cff), good = rgb(0x7ddf64), steel = rgb(0x4a7ab8);
}

/** Per-frame input and layout, shared by every widget. */
struct Frame {
  float w = 960, h = 640, scale = 1;
  Vector2 offset{0, 0};  // UI origin in window pixels
  Vector2 mouse{-1, -1};
  bool clicked = false, pressed = false;
  float wheel = 0;
  std::vector<int> keys;  // keys pressed this frame
  bool wantsPointer = false;
  bool mouseOverUi = false;
};
Frame& F();

/** Screen-level choices the title screen hands back to main. */
struct TitleChoice {
  enum Kind { None, NewGame, Continue } kind = None;
  std::string name, characterId, mainJob;
  Look look;
  enum class Online { Solo, Join, Host } online = Online::Solo;
  std::string address;
};

void beginFrame(const std::vector<int>& keys);
void endFrame();

// ---- widgets
bool hovered(Rectangle r);
bool clickedIn(Rectangle r);
void panel(Rectangle r, float alpha = 0.92f);
bool button(Rectangle r, const std::string& label, bool enabled = true, bool primary = false, float fontSize = 14);
void bar(const std::string& kind, Rectangle r, double value, double max, const std::string& label = "", bool numbers = true);
void currency(float x, float y, const std::string& id, int value, float size = 24);
void heading(const std::string& text, float x, float y);  // h3: small caps, muted
float textInput(Rectangle r, std::string& value, bool& focused, size_t maxLen, const std::string& placeholder = "");
void overlayDim(float alpha = 0.55f);
void beginScroll(const std::string& id, Rectangle view);
/** Ends the scroll area; `contentH` is how tall the content turned out to be. */
void endScroll(float contentH);
float scrollY(const std::string& id);

// ---- screens
void hud(NetClient* net, const WorldScene* scene);
/** N: the full world map. */
void worldMap(const WorldScene* scene);
/** EXP Rush: pick a difficulty (opened at the totem). */
void rushSetup();
void rushResult();
void toasts();
TitleChoice titleScreen(NetClient* net);
void menu();
void shop();
void forge();
/** Full-screen reveal of a discovered job. */
void reveal();
/** P: party and trade requests (online). */
void social(NetClient* net);
/** The trade window (opens when both sides accept). */
void tradeWindow(NetClient* net);
void perkPicker();
void gameOver();
void victory();
/** App-level hotkeys (Tab, Esc, M, 1/2, perk picks). */
void hotkeys();

}  // namespace hc::ui
