#pragma once
// Small math/random helpers standing in for Phaser.Math and Math.random.
#include <algorithm>
#include <cmath>
#include <random>

#include "common/rules.hpp"

namespace hc {

inline std::mt19937& rng() {
  static std::mt19937 r{std::random_device{}()};
  return r;
}
/** Math.random(): [0, 1) */
inline double rnd() { return std::uniform_real_distribution<double>(0.0, 1.0)(rng()); }
/** Phaser.Math.Between: integer in [a, b] */
inline int between(int a, int b) { return std::uniform_int_distribution<int>(a, b)(rng()); }
inline double clampd(double v, double lo, double hi) { return std::max(lo, std::min(hi, v)); }
inline double dist(double x1, double y1, double x2, double y2) { return std::hypot(x2 - x1, y2 - y1); }
inline double angleTo(double x1, double y1, double x2, double y2) { return std::atan2(y2 - y1, x2 - x1); }

struct RectF {
  double x = 0, y = 0, w = 0, h = 0;
  double left() const { return x; }
  double right() const { return x + w; }
  double top() const { return y; }
  double bottom() const { return y + h; }
  bool contains(double px, double py) const { return px >= x && px <= x + w && py >= y && py <= y + h; }
  bool intersects(const RectF& o) const { return !(o.x > x + w || o.x + o.w < x || o.y > y + h || o.y + o.h < y); }
};

}  // namespace hc
