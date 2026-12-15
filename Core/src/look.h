// look.h - internal: the film-look stage of the render (display-referred).
#ifndef RAWVERT_LOOK_H
#define RAWVERT_LOOK_H

#include <cstdint>
#include <vector>

#include "rawvert_core.h"

namespace rv {

// Precomputed tables for one RVLook. Cheap to build per render.
class LookStage {
 public:
  explicit LookStage(const RVLook &look);

  bool has_curve() const { return has_curve_; }
  bool needs_clarity() const { return look_.clarity != 0.0f; }

  // Per-pixel, before clarity: whites/blacks and tone curve on display RGB (0..1).
  void tone(float &r, float &g, float &b) const;

  // Per-pixel, after clarity: HSL, saturation, split toning, grain.
  // fx, fy are the pixel's position in full-resolution coordinates (for grain).
  void color(float &r, float &g, float &b, float fx, float fy) const;

  // Local contrast on an interleaved RGB display buffer, in place.
  void clarity(std::vector<float> &rgb, int w, int h, float full_long_edge) const;

 private:
  float curve(float v) const;
  float grain_at(float fx, float fy) const;

  RVLook look_;
  bool has_curve_ = false;
  bool has_hsl_ = false;
  static constexpr int kCurveN = 1024;
  float curve_lut_[kCurveN + 1];
  float shadow_tint_[3] = {0, 0, 0};
  float highlight_tint_[3] = {0, 0, 0};
};

// Monotone cubic (Fritsch-Carlson) evaluation of a point curve, for tests.
float eval_curve(const float *xs, const float *ys, int n, float x);

}  // namespace rv

#endif  // RAWVERT_LOOK_H
