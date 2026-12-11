#include "game/fx.hpp"

#include <algorithm>
#include <cmath>

#include "game/assets.hpp"
#include "game/util.hpp"

namespace hc {

void Tweens::update(double now) {
  // Callbacks may add tweens to this list, so iterate by index over a snapshot size.
  for (size_t i = 0; i < list_.size(); i++) {
    Tween& t = list_[i];
    if (t.finished || now < t.start) continue;
    if (!t.begun) {
      t.begun = true;
      t.from = *t.target;
    }
    double cycle = t.yoyo ? t.duration * 2 : t.duration;
    double elapsed = now - t.start;
    int cycles = 1 + t.repeat;
    if (t.duration <= 0 || elapsed >= cycle * cycles) {
      *t.target = t.yoyo ? t.from : t.to;
      t.finished = true;
      if (t.done) {
        auto done = t.done;  // the list may reallocate inside done()
        done();
      }
      continue;
    }
    double local = std::fmod(elapsed, cycle);
    double k = local / t.duration;
    if (t.yoyo && k > 1) k = 2 - k;
    *list_[i].target = t.from + (t.to - t.from) * t.curve(std::min(1.0, k));
  }
  list_.erase(std::remove_if(list_.begin(), list_.end(), [](const Tween& t) { return t.finished; }), list_.end());
}

void Timers::update(double now) {
  list_.insert(list_.end(), std::make_move_iterator(pending_.begin()), std::make_move_iterator(pending_.end()));
  pending_.clear();
  std::vector<Timer> due;
  for (auto it = list_.begin(); it != list_.end();) {
    if (now >= it->at) {
      due.push_back(std::move(*it));
      it = list_.erase(it);
    } else {
      ++it;
    }
  }
  std::sort(due.begin(), due.end(), [](const Timer& a, const Timer& b) { return a.at < b.at; });
  for (auto& t : due) t.fn();
}

// ------------------------------------------------------------------ particles

namespace {
struct Spec {
  double life, speedMin, speedMax, scale0, scale1, alpha0, alpha1, gravity;
  bool rotate;
  const char* tex;
};
const Spec& spec(Burst b) {
  static const Spec puff{480, 40, 150, 2, 0, 1, 0, 0, false, "px"};
  static const Spec spark{380, 60, 200, 1.3, 0, 1, 0, 0, false, "spark"};
  static const Spec leaf{650, 50, 140, 1.6, 0.4, 1, 0, 260, true, "px"};
  return b == Burst::Puff ? puff : b == Burst::Spark ? spark : leaf;
}
}  // namespace

void Particles::burst(Burst kind, double x, double y, int n, uint32_t tint) {
  const Spec& s = spec(kind);
  const Texture2D* t = &assets::sprite(s.tex);
  for (int i = 0; i < n; i++) {
    double a = rnd() * 2 * kPI;
    double sp = s.speedMin + rnd() * (s.speedMax - s.speedMin);
    Particle p{t, x, y, std::cos(a) * sp, std::sin(a) * sp, 0, s.life, s.scale0, s.scale1, s.alpha0, s.alpha1, s.gravity,
               s.rotate ? rnd() * 2 * kPI : 0, rgb(tint)};
    list_.push_back(p);
  }
}

void Particles::trail(double x, double y, uint32_t tint) {
  double a = rnd() * 2 * kPI;
  double sp = 5 + rnd() * 20;
  list_.push_back({&assets::sprite("px"), x, y, std::cos(a) * sp, std::sin(a) * sp, 0, 280, 1.4, 0, 0.9, 0, 0, 0, rgb(tint)});
}

void Particles::update(double dtMs) {
  double dt = dtMs / 1000;
  for (auto& p : list_) {
    p.age += dtMs;
    p.vy += p.gravity * dt;
    p.x += p.vx * dt;
    p.y += p.vy * dt;
  }
  list_.erase(std::remove_if(list_.begin(), list_.end(), [](const Particle& p) { return p.age >= p.life; }), list_.end());
}

void Particles::draw() const {
  for (const auto& p : list_) {
    double k = p.age / p.life;
    double sc = p.scale0 + (p.scale1 - p.scale0) * k;
    double al = p.alpha0 + (p.alpha1 - p.alpha0) * k;
    if (sc <= 0.01 || al <= 0.01) continue;
    drawFrame(*p.tex, 0, p.tex->width, p.tex->height, (float)p.x, (float)p.y, 0.5f, 0.5f, (float)sc, (float)sc,
              (float)p.rotation, withAlpha(p.tint, (float)al));
  }
}

}  // namespace hc
