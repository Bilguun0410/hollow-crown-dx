#include "game/pad.hpp"

#include <cmath>

#include "raylib.h"
#include "game/state.hpp"

namespace hc::pad {
namespace {

int padId = -1;
Held cur;

constexpr float DEADZONE = 0.25f;  // radial, on the stick vector's length
constexpr float DIAG = 0.38f;      // sin(22.5°): 8 directions from the stick angle

int findPad() {
  for (int i = 0; i < 4; i++)
    if (IsGamepadAvailable(i)) return i;
  return -1;
}

bool trigger(int axis) { return GetGamepadAxisMovement(padId, axis) > 0.3f; }  // triggers rest at -1 or 0

}  // namespace

void poll(std::vector<int>& keys) {
  cur = Held{};
  padId = findPad();
  if (padId < 0) return;

  // Left stick with a radial deadzone, then the D-pad is left for potions and picks.
  float sx = GetGamepadAxisMovement(padId, GAMEPAD_AXIS_LEFT_X), sy = GetGamepadAxisMovement(padId, GAMEPAD_AXIS_LEFT_Y);
  float mag = std::sqrt(sx * sx + sy * sy);
  if (mag > DEADZONE) {
    float nx = sx / mag, ny = sy / mag;
    cur.left = nx < -DIAG, cur.right = nx > DIAG, cur.up = ny < -DIAG, cur.down = ny > DIAG;
  }
  cur.attack = IsGamepadButtonDown(padId, GAMEPAD_BUTTON_RIGHT_FACE_DOWN);
  cur.special = IsGamepadButtonDown(padId, GAMEPAD_BUTTON_RIGHT_FACE_LEFT);
  cur.dash = IsGamepadButtonDown(padId, GAMEPAD_BUTTON_RIGHT_FACE_RIGHT);
  cur.sprint = IsGamepadButtonDown(padId, GAMEPAD_BUTTON_LEFT_THUMB) || IsGamepadButtonDown(padId, GAMEPAD_BUTTON_LEFT_TRIGGER_2) ||
               IsGamepadButtonDown(padId, GAMEPAD_BUTTON_RIGHT_TRIGGER_2) || trigger(GAMEPAD_AXIS_LEFT_TRIGGER) ||
               trigger(GAMEPAD_AXIS_RIGHT_TRIGGER);

  bool picking = !S().perkOffer.empty();
  auto press = [&](int button, int key) {
    if (!IsGamepadButtonPressed(padId, button)) return;
    keys.push_back(key);
  };
  press(GAMEPAD_BUTTON_RIGHT_FACE_DOWN, S().screen == Screen::Dead ? KEY_ENTER : KEY_J);  // A: attack / respawn
  press(GAMEPAD_BUTTON_RIGHT_FACE_LEFT, KEY_K);   // X: special
  press(GAMEPAD_BUTTON_RIGHT_FACE_RIGHT, KEY_L);  // B: dash
  press(GAMEPAD_BUTTON_RIGHT_FACE_UP, KEY_E);     // Y: interact
  press(GAMEPAD_BUTTON_RIGHT_TRIGGER_1, KEY_U);   // RB: ultimate
  press(GAMEPAD_BUTTON_LEFT_TRIGGER_1, KEY_H);    // LB: recall
  press(GAMEPAD_BUTTON_MIDDLE_RIGHT, KEY_ESCAPE); // Start: menu / close
  press(GAMEPAD_BUTTON_MIDDLE_LEFT, KEY_N);       // Back: world map
  press(GAMEPAD_BUTTON_LEFT_FACE_LEFT, KEY_ONE);    // D-pad: tonic / ether / draught, or perk 1-3
  press(GAMEPAD_BUTTON_LEFT_FACE_UP, KEY_TWO);
  press(GAMEPAD_BUTTON_LEFT_FACE_RIGHT, KEY_THREE);
  if (picking) press(GAMEPAD_BUTTON_LEFT_FACE_DOWN, KEY_R);  // reroll the perk offer
}

Held held() { return cur; }

}  // namespace hc::pad
