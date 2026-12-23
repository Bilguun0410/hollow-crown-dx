// Each effect is rendered once at startup into a PCM buffer that mimics the
// WebAudio graph of the web version: oscillators with exponential frequency
// and gain ramps, and band-passed white noise.
#include "game/sfx.hpp"

#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "raylib.h"
#include "game/util.hpp"

namespace hc::sfx {

namespace {

constexpr int RATE = 44100;
constexpr int VOICES = 4;  // overlapping plays of the same effect

enum class Osc { Square, Sawtooth, Triangle, Sine };

struct Tone { Osc type = Osc::Square; double from = 440, to = -1, dur = 0.12, vol = 0.12, delay = 0; };
struct Noise { double dur = 0.15, vol = 0.15, freq = 1200, delay = 0; };

struct Effect {
  std::vector<Sound> voices;
  int next = 0;
  double lastPlay = -1;  // GetTime() of the last play
};

std::map<std::string, Effect> effects;
bool muted = false;
bool ready = false;

void ensure(std::vector<float>& buf, double end) {
  size_t n = (size_t)std::ceil(end * RATE) + 1;
  if (buf.size() < n) buf.resize(n, 0.f);
}

void addTone(std::vector<float>& buf, Tone t) {
  if (t.to < 0) t.to = t.from;
  double to = std::max(20.0, t.to);
  double total = t.dur + 0.02;
  ensure(buf, t.delay + total);
  double phase = 0;
  size_t start = (size_t)(t.delay * RATE);
  size_t len = (size_t)(total * RATE);
  for (size_t i = 0; i < len; i++) {
    double time = (double)i / RATE;
    double k = std::min(1.0, time / t.dur);
    double f = t.from * std::pow(to / t.from, k);
    double g = t.vol * std::pow(0.0001 / t.vol, k);
    phase += f / RATE;
    phase -= std::floor(phase);
    double s;
    switch (t.type) {
      case Osc::Square: s = phase < 0.5 ? 1 : -1; break;
      case Osc::Sawtooth: s = 2 * phase - 1; break;
      case Osc::Triangle: s = 1 - 4 * std::fabs(phase - 0.5); break;
      default: s = std::sin(phase * 2 * kPI); break;
    }
    buf[start + i] += (float)(s * g);
  }
}

void addNoise(std::vector<float>& buf, Noise n) {
  ensure(buf, n.delay + n.dur);
  // RBJ band-pass (constant 0 dB peak), Q = 1 like a default BiquadFilterNode.
  double w0 = 2 * kPI * n.freq / RATE, alpha = std::sin(w0) / 2.0;
  double a0 = 1 + alpha;
  double b0 = alpha / a0, b2 = -alpha / a0, a1 = -2 * std::cos(w0) / a0, a2 = (1 - alpha) / a0;
  double x1 = 0, x2 = 0, y1 = 0, y2 = 0;
  size_t start = (size_t)(n.delay * RATE);
  size_t len = (size_t)(n.dur * RATE);
  for (size_t i = 0; i < len; i++) {
    double x = rnd() * 2 - 1;
    double y = b0 * x + b2 * x2 - a1 * y1 - a2 * y2;
    x2 = x1, x1 = x, y2 = y1, y1 = y;
    double k = (double)i / len;
    double g = n.vol * std::pow(0.0001 / n.vol, k);
    buf[start + i] += (float)(y * g);
  }
}

void arp(std::vector<float>& buf, std::initializer_list<double> notes, double step, Osc type, double vol) {
  int i = 0;
  for (double f : notes) addTone(buf, {type, f, f, step * 1.6, vol, i++ * step});
}

void make(const std::string& name, const std::vector<float>& buf) {
  std::vector<short> pcm(buf.size());
  for (size_t i = 0; i < buf.size(); i++) pcm[i] = (short)std::lround(clampd(buf[i], -1, 1) * 32767);
  ::Wave w{};
  w.frameCount = (unsigned)pcm.size();
  w.sampleRate = RATE;
  w.sampleSize = 16;
  w.channels = 1;
  w.data = pcm.data();
  Effect e;
  Sound base = LoadSoundFromWave(w);
  e.voices.push_back(base);
  for (int i = 1; i < VOICES; i++) e.voices.push_back(LoadSoundAlias(base));
  effects[name] = std::move(e);
}

// audio-design: one sweep that hits ten enemies should not play ten identical sounds on the
// same sample (it phases into one loud buzz). Repeats within 35 ms are dropped, and the
// frequent combat sounds vary their pitch a little so a flurry doesn't sound machine-gunned.
void play(const char* name, bool vary = false) {
  if (!ready || muted) return;
  auto it = effects.find(name);
  if (it == effects.end()) return;
  Effect& e = it->second;
  double t = GetTime();
  if (e.lastPlay >= 0 && t - e.lastPlay < 0.035) return;
  e.lastPlay = t;
  Sound& v = e.voices[e.next];
  SetSoundPitch(v, vary ? (float)(0.94 + 0.12 * (GetRandomValue(0, 1000) / 1000.0)) : 1.0f);
  PlaySound(v);
  e.next = (e.next + 1) % (int)e.voices.size();
}

}  // namespace

void init() {
  if (!IsAudioDeviceReady()) return;
  using W = Osc;
  std::vector<float> b;
  auto build = [&](const char* name, auto fn) {
    b.clear();
    fn();
    make(name, b);
  };
  build("slash", [&] { addNoise(b, {0.09, 0.12, 2600}); });
  build("cut", [&] { addNoise(b, {0.12, 0.1, 900}); });
  build("hit", [&] { addTone(b, {W::Square, 220, 90, 0.1, 0.1}); });
  build("crit", [&] {
    addTone(b, {W::Square, 520, 120, 0.14, 0.12});
    addNoise(b, {0.1, 0.12, 3000});
  });
  build("hurt", [&] { addTone(b, {W::Sawtooth, 300, 80, 0.22, 0.12}); });
  build("kill", [&] { arp(b, {392, 262, 196}, 0.05, W::Triangle, 0.1); });
  build("gem", [&] { arp(b, {1319, 1760}, 0.05, W::Square, 0.05); });
  build("coin", [&] { arp(b, {988, 1319}, 0.06, W::Square, 0.06); });
  build("heart", [&] { arp(b, {659, 880}, 0.06, W::Triangle, 0.1); });
  build("drink", [&] { arp(b, {392, 523, 659}, 0.06, W::Triangle, 0.1); });
  build("bolt", [&] { addTone(b, {W::Sawtooth, 900, 200, 0.2, 0.07}); });
  build("dash", [&] { addNoise(b, {0.14, 0.08, 600}); });
  build("chest", [&] { arp(b, {523, 659, 784, 1047}, 0.09, W::Square, 0.07); });
  build("equip", [&] { arp(b, {330, 440}, 0.05, W::Square, 0.06); });
  build("levelUp", [&] { arp(b, {523, 659, 784, 1047, 1319}, 0.08, W::Square, 0.07); });
  build("achievement", [&] { arp(b, {784, 988, 1175, 1568}, 0.07, W::Triangle, 0.1); });
  build("shrine", [&] { arp(b, {440, 554, 659, 880}, 0.12, W::Sine, 0.12); });
  build("error", [&] { addTone(b, {W::Square, 140, 110, 0.15, 0.08}); });
  build("roar", [&] {
    addTone(b, {W::Sawtooth, 110, 45, 0.8, 0.14});
    addNoise(b, {0.7, 0.12, 300});
  });
  build("stomp", [&] {
    addTone(b, {W::Sine, 90, 30, 0.4, 0.25});
    addNoise(b, {0.3, 0.14, 200});
  });
  build("gate", [&] { arp(b, {196, 247, 294, 392}, 0.15, W::Sine, 0.14); });
  build("death", [&] { arp(b, {392, 330, 262, 196, 131}, 0.14, W::Triangle, 0.12); });
  ready = true;
}

void shutdown() {
  for (auto& [name, e] : effects) {
    for (size_t i = 1; i < e.voices.size(); i++) UnloadSoundAlias(e.voices[i]);
    if (!e.voices.empty()) UnloadSound(e.voices[0]);
  }
  effects.clear();
  ready = false;
}

void setMuted(bool m) { muted = m; }

void setVolume(double v) {
  // Sliders are perceptual: map 0..1 onto -40..0 dB rather than a linear gain, so the bottom
  // half of the slider isn't nearly silent and the top half nearly unchanged.
  v = v < 0 ? 0 : v > 1 ? 1 : v;
  if (IsAudioDeviceReady()) SetMasterVolume(v <= 0 ? 0.f : (float)std::pow(10.0, -40.0 * (1 - v) / 20.0));
}

void slash() { play("slash", true); }
void cut() { play("cut", true); }
void hit() { play("hit", true); }
void crit() { play("crit"); }
void hurt() { play("hurt"); }
void kill() { play("kill", true); }
void gem() { play("gem", true); }
void coin() { play("coin", true); }
void heart() { play("heart"); }
void drink() { play("drink"); }
void bolt() { play("bolt", true); }
void dash() { play("dash"); }
void chest() { play("chest"); }
void equip() { play("equip"); }
void levelUp() { play("levelUp"); }
void achievement() { play("achievement"); }
void shrine() { play("shrine"); }
void error() { play("error"); }
void roar() { play("roar"); }
void stomp() { play("stomp"); }
void gate() { play("gate"); }
void death() { play("death"); }

}  // namespace hc::sfx
