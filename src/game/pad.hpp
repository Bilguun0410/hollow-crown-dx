// Gamepad support. Button presses become the same key codes the keyboard sends, so every
// hotkey and the perk picker work unchanged; held buttons and the left stick are read by the
// world through held().
#pragma once
#include <vector>

namespace hc::pad {

struct Held {
  bool up = false, down = false, left = false, right = false;
  bool attack = false, special = false, dash = false, sprint = false;
};

// Call once a frame, before the key list is used: appends a key code for each button pressed.
void poll(std::vector<int>& keys);
// Buttons and stick directions held this frame (all false without a pad).
Held held();

}  // namespace hc::pad
