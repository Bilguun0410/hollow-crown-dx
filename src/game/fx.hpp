#pragma once
// Visual effects and timing: delayed calls, property tweens, particles,
// floating combat text, rings and short-lived images. These stand in for
// Phaser's time.delayedCall, tweens and particle emitters.
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "raylib.h"

namespace hc {

/** Easing curves used by the original tweens. */
namespace ease {
inline double linear(double t) { return t; }
inline double cubicOut(double t) { return 1 - (1 - t) * (1 - t) * (1 - t); }
inline double backOut(double t) {
  const double c1 = 1.70158, c3 = c1 + 1;
  return 1 + c3 * (t - 1) * (t - 1) * (t - 1) + c1 * (t - 1) * (t - 1);
}
}  // namespace ease

/** Animates one double owned by the same object that owns the tween list. */
struct Tween {
  double* target;
  double from, to;
  double start, duration;
  std::function<double(double)> curve = ease::linear;
  bool yoyo = false;
  int repeat = 0;  // extra cycles
  std::function<void()> done;
  bool begun = false;  // `from` is captured when the tween starts (after any delay)
  bool finished = false;
};

class Tweens {
 public:
  /** Tween *target to `to` over `ms`, starting at `now + delay`. */
  Tween& add(double* target, double to, double ms, double now, double delay = 0) {
    list_.push_back({target, *target, to, now + delay, ms});
    return list_.back();
  }
  void update(double now);
  void clear() { list_.clear(); }
  bool empty() const { return list_.empty(); }

 private:
  std::vector<Tween> list_;
};

struct Timer {
  double at;
  std::function<void()> fn;
};

class Timers {
 public:
  void after(double now, double ms, std::function<void()> fn) { pending_.push_back({now + ms, std::move(fn)}); }
  void update(double now);
  void clear() { list_.clear(), pending_.clear(); }

 private:
  std::vector<Timer> list_, pending_;
};

/** A short-lived image (slash arcs, afterimages, chest loot pop-ups). */
struct FxImage {
  const Texture2D* tex = nullptr;
  int frame = 0, frameW = 0, frameH = 0;
  double x = 0, y = 0, ox = 0.5, oy = 0.5, scale = 1, scaleY = -1, rotation = 0, alpha = 1, depth = 0;
  Color tint = WHITE;
  bool flipX = false, fill = false;
  bool alive = true;
  Tweens tweens;
};

/** Circles: attack telegraphs and shockwaves. */
struct FxRing {
  double x = 0, y = 0, radius = 10, scale = 1, depth = 2;
  Color fill = BLANK;
  double fillAlpha = 0;
  Color stroke = WHITE;
  double strokeWidth = 0, strokeAlpha = 1, alpha = 1;
  bool alive = true;
  Tweens tweens;
};

struct FloatText {
  std::string text;
  double x, y, y0, alpha = 1;
  Color color;
  float size;
  double born;
};

struct Particle {
  const Texture2D* tex;
  double x, y, vx, vy, age = 0, life;
  double scale0, scale1, alpha0, alpha1, gravity = 0, rotation = 0;
  Color tint;
};

enum class Burst { Puff, Spark, Leaf };

class Particles {
 public:
  void burst(Burst kind, double x, double y, int n, uint32_t tint);
  /** Bolt trail puffs (lifespan 280ms, speed 5-25). */
  void trail(double x, double y, uint32_t tint);
  void update(double dtMs);
  void draw() const;
  void clear() { list_.clear(); }

 private:
  std::vector<Particle> list_;
};

}  // namespace hc
