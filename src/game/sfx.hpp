#pragma once
// Retro sound effects synthesised at startup (port of sfx.js, which used
// WebAudio oscillators), so the game ships no audio files.

namespace hc::sfx {

void init();
void shutdown();
void setMuted(bool muted);

void slash();
void cut();
void hit();
void crit();
void hurt();
void kill();
void gem();
void coin();
void heart();
void drink();
void bolt();
void dash();
void chest();
void equip();
void levelUp();
void achievement();
void shrine();
void error();
void roar();
void stomp();
void gate();
void death();

}  // namespace hc::sfx
