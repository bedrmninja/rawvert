// look.cpp - film-look stage. All operations work on display-referred RGB
// (sRGB-encoded, 0..1), after exposure and the base filmic curve.

#include "look.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace rv {
namespace {

inline float clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
inline float luma(float r, float g, float b) { return 0.2126f * r + 0.7152f * g + 0.0722f * b; }
inline float smoothstep(float a, float b, float x) {
  if (b <= a) return x >= b ? 1.0f : 0.0f;
  float t = clamp01((x - a) / (b - a));
  return t * t * (3.0f - 2.0f * t);
}

// Hue band centres in degrees, Lightroom-style order.
constexpr float kBandCentre[RV_HSL_BANDS] = {0, 30, 60, 120, 180, 240, 270, 300};

void rgb_to_hsv(float r, float g, float b, float &h, float &s, float &v) {
  float mx = std::max({r, g, b}), mn = std::min({r, g, b}), d = mx - mn;
  v = mx;
  s = mx > 1e-6f ? d / mx : 0.0f;
  if (d < 1e-6f) {
    h = 0;
    return;
  }
  if (mx == r) h = 60.0f * std::fmod((g - b) / d + 6.0f, 6.0f);
  else if (mx == g) h = 60.0f * ((b - r) / d + 2.0f);
  else h = 60.0f * ((r - g) / d + 4.0f);
}

void hsv_to_rgb(float h, float s, float v, float &r, float &g, float &b) {
  h = std::fmod(h, 360.0f);
  if (h < 0) h += 360.0f;
  float c = v * s, x = c * (1.0f - std::fabs(std::fmod(h / 60.0f, 2.0f) - 1.0f)), m = v - c;
  float rr, gg, bb;
  if (h < 60) { rr = c; gg = x; bb = 0; }
  else if (h < 120) { rr = x; gg = c; bb = 0; }
  else if (h < 180) { rr = 0; gg = c; bb = x; }
  else if (h < 240) { rr = 0; gg = x; bb = c; }
  else if (h < 300) { rr = x; gg = 0; bb = c; }
  else { rr = c; gg = 0; bb = x; }
  r = rr + m;
  g = gg + m;
  b = bb + m;
}

// Weights of the two bands either side of hue h (degrees). Returns band index i;
// weight of band i is 1 - t, of band (i + 1) % 8 is t.
int band_of(float h, float &t) {
  for (int i = 0; i < RV_HSL_BANDS; ++i) {
    float a = kBandCentre[i];
    float b = i + 1 < RV_HSL_BANDS ? kBandCentre[i + 1] : 360.0f;
    if (h >= a && h < b) {
      t = smoothstep(0.0f, 1.0f, (h - a) / (b - a));
      return i;
    }
  }
  t = 0;
  return 0;
}

void tint_chroma(float hue, float out[3]) {
  float r, g, b;
  hsv_to_rgb(hue, 1.0f, 1.0f, r, g, b);
  float y = luma(r, g, b);
  out[0] = r - y;
  out[1] = g - y;
  out[2] = b - y;
}

inline uint32_t hash2(int32_t x, int32_t y) {
  uint32_t h = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u;
  h ^= h >> 13;
  h *= 0x5bd1e995u;
  h ^= h >> 15;
  return h;
}

inline float lattice(int32_t x, int32_t y) {
  return (hash2(x, y) & 0xffffff) / float(0xffffff) * 2.0f - 1.0f;  // -1..1
}

float value_noise(float x, float y) {
  int32_t x0 = (int32_t)std::floor(x), y0 = (int32_t)std::floor(y);
  float tx = x - x0, ty = y - y0;
  tx = tx * tx * (3 - 2 * tx);
  ty = ty * ty * (3 - 2 * ty);
  float a = lattice(x0, y0), b = lattice(x0 + 1, y0);
  float c = lattice(x0, y0 + 1), d = lattice(x0 + 1, y0 + 1);
  return (a + (b - a) * tx) + ((c + (d - c) * tx) - (a + (b - a) * tx)) * ty;
}

// Three box-blur passes approximate a Gaussian. In place on a w*h plane.
void box_blur(std::vector<float> &p, int w, int h, int r) {
  std::vector<float> tmp(std::max(w, h));
  for (int pass = 0; pass < 3; ++pass) {
    for (int y = 0; y < h; ++y) {  // horizontal
      float *row = &p[(size_t)y * w];
      float acc = 0;
      for (int i = -r; i <= r; ++i) acc += row[std::clamp(i, 0, w - 1)];
      for (int x = 0; x < w; ++x) {
        tmp[x] = acc / (2 * r + 1);
        acc += row[std::min(x + r + 1, w - 1)] - row[std::max(x - r, 0)];
      }
      std::memcpy(row, tmp.data(), sizeof(float) * w);
    }
    for (int x = 0; x < w; ++x) {  // vertical
      float acc = 0;
      for (int i = -r; i <= r; ++i) acc += p[(size_t)std::clamp(i, 0, h - 1) * w + x];
      for (int y = 0; y < h; ++y) {
        tmp[y] = acc / (2 * r + 1);
        acc += p[(size_t)std::min(y + r + 1, h - 1) * w + x] - p[(size_t)std::max(y - r, 0) * w + x];
      }
      for (int y = 0; y < h; ++y) p[(size_t)y * w + x] = tmp[y];
    }
  }
}

}  // namespace

float eval_curve(const float *xs, const float *ys, int n, float x) {
  if (n < 2) return x;
  if (x <= xs[0]) return ys[0];
  if (x >= xs[n - 1]) return ys[n - 1];
  // Secants and Fritsch-Carlson tangents.
  float d[RV_CURVE_MAX_POINTS], m[RV_CURVE_MAX_POINTS];
  for (int k = 0; k < n - 1; ++k) {
    float dx = xs[k + 1] - xs[k];
    d[k] = dx > 1e-9f ? (ys[k + 1] - ys[k]) / dx : 0.0f;
  }
  m[0] = d[0];
  m[n - 1] = d[n - 2];
  for (int k = 1; k < n - 1; ++k) m[k] = (d[k - 1] * d[k] <= 0) ? 0.0f : 0.5f * (d[k - 1] + d[k]);
  for (int k = 0; k < n - 1; ++k) {
    if (d[k] == 0) {
      m[k] = m[k + 1] = 0;
      continue;
    }
    float a = m[k] / d[k], b = m[k + 1] / d[k], s = a * a + b * b;
    if (s > 9) {
      float tau = 3.0f / std::sqrt(s);
      m[k] = tau * a * d[k];
      m[k + 1] = tau * b * d[k];
    }
  }
  int k = 0;
  while (k < n - 2 && x > xs[k + 1]) ++k;
  float hgt = xs[k + 1] - xs[k];
  float t = (x - xs[k]) / hgt, t2 = t * t, t3 = t2 * t;
  return (2 * t3 - 3 * t2 + 1) * ys[k] + (t3 - 2 * t2 + t) * hgt * m[k] +
         (-2 * t3 + 3 * t2) * ys[k + 1] + (t3 - t2) * hgt * m[k + 1];
}

LookStage::LookStage(const RVLook &look) : look_(look) {
  int n = std::clamp(look.curve_points, 0, RV_CURVE_MAX_POINTS);
  look_.curve_points = n;
  has_curve_ = n >= 2;
  for (int i = 0; i <= kCurveN; ++i) {
    float x = (float)i / kCurveN;
    curve_lut_[i] = has_curve_ ? clamp01(eval_curve(look_.curve_x, look_.curve_y, n, x)) : x;
  }
  for (int i = 0; i < RV_HSL_BANDS; ++i) {
    if (look.hsl_hue[i] != 0 || look.hsl_sat[i] != 0 || look.hsl_lum[i] != 0) has_hsl_ = true;
  }
  tint_chroma(look.split_shadow_hue, shadow_tint_);
  tint_chroma(look.split_highlight_hue, highlight_tint_);
}

float LookStage::curve(float v) const {
  float f = clamp01(v) * kCurveN;
  int i = std::min((int)f, kCurveN - 1);
  float t = f - i;
  return curve_lut_[i] + (curve_lut_[i + 1] - curve_lut_[i]) * t;
}

void LookStage::tone(float &r, float &g, float &b) const {
  const float wh = look_.whites * 0.15f, bl = look_.blacks * 0.15f;
  float *ch[3] = {&r, &g, &b};
  for (float *c : ch) {
    float v = clamp01(*c);
    if (wh != 0 || bl != 0) {
      float iv = 1.0f - v;
      v = clamp01(v + wh * v * v * v * v + bl * iv * iv * iv * iv);
    }
    if (has_curve_) v = curve(v);
    *c = v;
  }
}

float LookStage::grain_at(float fx, float fy) const {
  float cell = 1.0f + look_.grain_size * 3.0f;  // grain cell in full-res pixels
  float x = fx / cell, y = fy / cell;
  float n = value_noise(x, y);
  float rough = look_.grain_roughness;
  n = n * (1.0f - 0.5f * rough) + value_noise(x * 2.3f + 17.1f, y * 2.3f - 5.3f) * 0.5f * rough;
  return n;
}

void LookStage::color(float &r, float &g, float &b, float fx, float fy) const {
  // HSL bands.
  if (has_hsl_) {
    float h, s, v;
    rgb_to_hsv(r, g, b, h, s, v);
    if (s > 1e-4f) {
      float t;
      int i = band_of(h, t);
      int j = (i + 1) % RV_HSL_BANDS;
      float wi = 1.0f - t, wj = t;
      float dh = (wi * look_.hsl_hue[i] + wj * look_.hsl_hue[j]) * 30.0f;
      float ds = wi * look_.hsl_sat[i] + wj * look_.hsl_sat[j];
      float dl = wi * look_.hsl_lum[i] + wj * look_.hsl_lum[j];
      float s2 = clamp01(s * (1.0f + ds));
      float v2 = v * (1.0f + dl * 0.5f * s);  // greys are left alone
      hsv_to_rgb(h + dh, s2, clamp01(v2), r, g, b);
    }
  }

  // Global saturation around luminance.
  float y = luma(r, g, b);
  if (look_.saturation != 0) {
    float k = 1.0f + look_.saturation;
    r = y + (r - y) * k;
    g = y + (g - y) * k;
    b = y + (b - y) * k;
  }

  // Split toning: luminance-neutral tint in shadows and highlights.
  if (look_.split_shadow_sat > 0 || look_.split_highlight_sat > 0) {
    float mid = 0.5f - 0.25f * std::clamp(look_.split_balance, -1.0f, 1.0f);
    float ws = 1.0f - smoothstep(0.0f, 2.0f * mid, y);
    float wh = smoothstep(std::max(0.0f, 2.0f * mid - 1.0f), 1.0f, y);
    float ks = look_.split_shadow_sat * 0.3f * ws, kh = look_.split_highlight_sat * 0.3f * wh;
    r += shadow_tint_[0] * ks + highlight_tint_[0] * kh;
    g += shadow_tint_[1] * ks + highlight_tint_[1] * kh;
    b += shadow_tint_[2] * ks + highlight_tint_[2] * kh;
  }

  // Grain, strongest in the mid-tones.
  if (look_.grain_amount > 0) {
    float yy = clamp01(luma(r, g, b));
    float w = 0.3f + 0.7f * 4.0f * yy * (1.0f - yy);
    float n = grain_at(fx, fy) * look_.grain_amount * 0.10f * w;
    r += n;
    g += n;
    b += n;
  }
  r = clamp01(r);
  g = clamp01(g);
  b = clamp01(b);
}

void LookStage::clarity(std::vector<float> &rgb, int w, int h, float) const {
  if (look_.clarity == 0 || w < 4 || h < 4) return;
  const size_t n = (size_t)w * h;
  std::vector<float> lum(n), blur(n);
  for (size_t i = 0; i < n; ++i) lum[i] = luma(rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]);
  blur = lum;
  int radius = std::max(1, (int)std::lround(0.008f * std::max(w, h)));
  box_blur(blur, w, h, radius);
  const float k = look_.clarity;
  for (size_t i = 0; i < n; ++i) {
    float y = lum[i];
    float m = clamp01(4.0f * y * (1.0f - y));
    float delta = k * (y - blur[i]) * m;
    rgb[i * 3] += delta;
    rgb[i * 3 + 1] += delta;
    rgb[i * 3 + 2] += delta;
  }
}

}  // namespace rv
