// denoise.cpp - noise-adaptive "a trous" wavelet denoiser.
//
// 1. RGB -> luma + two opponent chroma planes.
// 2. Each plane is split into 5 detail scales with a B3-spline a trous
//    transform.
// 3. For every scale, noise is measured from the image itself as a function
//    of brightness (signal-dependent: sigma^2 = A * brightness + B), using a
//    low percentile of |detail| so texture does not inflate the estimate.
// 4. Detail coefficients are soft-thresholded with a BayesShrink threshold
//    (noise^2 / local signal deviation): flat areas are smoothed hard, edges
//    and texture are kept.
// 5. Chroma is treated more strongly than luma (colour blotches are what
//    looks worst), and a little luma noise is kept so skin does not go plastic.

#include "denoise.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "parallel.h"

namespace rv {
namespace {

constexpr int kScales = 5;
constexpr int kBins = 16;
constexpr float kLogMin = -12.0f;  // log2 brightness range covered by bins
constexpr float kLogMax = 0.5f;

// One a trous level: out = B3 blur of in with holes of size `step`.
void atrous_blur(const std::vector<float> &in, std::vector<float> &tmp, std::vector<float> &out,
                 int w, int h, int step) {
  static const float k[5] = {1 / 16.f, 4 / 16.f, 6 / 16.f, 4 / 16.f, 1 / 16.f};
  parallel_rows(h, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      const float *r = &in[(size_t)y * w];
      float *o = &tmp[(size_t)y * w];
      for (int x = 0; x < w; ++x) {
        float s = 0;
        for (int i = -2; i <= 2; ++i) {
          int xx = std::clamp(x + i * step, 0, w - 1);
          s += k[i + 2] * r[xx];
        }
        o[x] = s;
      }
    }
  });
  parallel_rows(h, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      float *o = &out[(size_t)y * w];
      const float *rows[5];
      for (int i = -2; i <= 2; ++i) rows[i + 2] = &tmp[(size_t)std::clamp(y + i * step, 0, h - 1) * w];
      for (int x = 0; x < w; ++x) {
        o[x] = k[0] * rows[0][x] + k[1] * rows[1][x] + k[2] * rows[2][x] + k[3] * rows[3][x] +
               k[4] * rows[4][x];
      }
    }
  });
}

// out = box mean of d^2 over a (2r+1)^2 window. tmp is scratch.
void local_energy(const std::vector<float> &d, std::vector<float> &tmp, std::vector<float> &out,
                  int w, int h, int r) {
  const float inv = 1.0f / (2 * r + 1);
  parallel_rows(h, [&](int y0, int y1) {
    for (int y = y0; y < y1; ++y) {
      const float *row = &d[(size_t)y * w];
      float *o = &tmp[(size_t)y * w];
      float acc = 0;
      for (int i = -r; i <= r; ++i) {
        float v = row[std::clamp(i, 0, w - 1)];
        acc += v * v;
      }
      for (int x = 0; x < w; ++x) {
        o[x] = acc * inv;
        float a = row[std::min(x + r + 1, w - 1)], b = row[std::max(x - r, 0)];
        acc += a * a - b * b;
      }
    }
  });
  // Vertical running sum; parallel_rows hands out column ranges here.
  parallel_rows(w, [&](int x0, int x1) {
    std::vector<float> acc(x1 - x0, 0.0f);
    for (int i = -r; i <= r; ++i) {
      const float *row = &tmp[(size_t)std::clamp(i, 0, h - 1) * w];
      for (int x = x0; x < x1; ++x) acc[x - x0] += row[x];
    }
    for (int y = 0; y < h; ++y) {
      float *o = &out[(size_t)y * w];
      const float *add = &tmp[(size_t)std::min(y + r + 1, h - 1) * w];
      const float *sub = &tmp[(size_t)std::max(y - r, 0) * w];
      for (int x = x0; x < x1; ++x) {
        o[x] = acc[x - x0] * inv;
        acc[x - x0] += add[x] - sub[x];
      }
    }
  });
}

inline int bin_of(float g) {
  float l = std::log2(std::max(g, 1e-6f));
  int b = (int)((l - kLogMin) / (kLogMax - kLogMin) * kBins);
  return std::clamp(b, 0, kBins - 1);
}

inline float bin_centre(int b) {
  return std::exp2(kLogMin + (b + 0.5f) * (kLogMax - kLogMin) / kBins);
}

// Signal-dependent noise model for one detail scale: sigma^2(g) = A g + B.
struct NoiseModel {
  float A = 0, B = 0;
  float sigma(float g) const { return std::sqrt(std::max(A * std::max(g, 0.0f) + B, 1e-12f)); }
};

// Fits the model from detail coefficients d, binned by guide brightness g.
NoiseModel fit_noise(const std::vector<float> &d, const std::vector<float> &g, int w, int h) {
  std::vector<std::vector<float>> bins(kBins);
  const int stride = std::max(1, (int)std::sqrt((double)w * h / 400000.0));  // ~400k samples
  for (int y = 2; y < h - 2; y += stride) {
    for (int x = 2; x < w - 2; x += stride) {
      size_t i = (size_t)y * w + x;
      bins[bin_of(g[i])].push_back(std::fabs(d[i]));
    }
  }
  // 25th percentile of |N(0, s)| is 0.3186 s. A low percentile keeps texture
  // from inflating the estimate; bins full of edges still read high, so the
  // model is fitted as a lower envelope (see below), not by least squares.
  struct Pt {
    float x, var;
    double wgt;
  };
  std::vector<Pt> pts;
  for (int b = 0; b < kBins; ++b) {
    auto &v = bins[b];
    if (v.size() < 300) continue;
    size_t k = v.size() / 4;
    std::nth_element(v.begin(), v.begin() + k, v.end());
    float s = v[k] / 0.3186f;
    pts.push_back({bin_centre(b), s * s, std::sqrt((double)v.size())});
  }
  NoiseModel m;
  if (pts.empty()) return m;
  // Candidate lines: through each pair of bins, through each bin from the
  // origin (pure shot noise), and flat through each bin. Keep candidates that
  // no bin falls far below (texture only raises a bin), and pick the one that
  // explains the most bins (by weight) within 35%.
  auto score = [&](float A, float B) {
    if (A < 0 || B < 0) return -1.0;
    double sc = 0;
    for (const Pt &p : pts) {
      float mdl = A * p.x + B;
      if (mdl <= 0) return -1.0;
      float r = p.var / mdl;
      if (r < 0.7f) return -1.0;  // model above a bin: too high
      if (r < 1.35f) sc += p.wgt;
    }
    return sc;
  };
  double best = -1;
  auto consider = [&](float A, float B) {
    double sc = score(A, B);
    if (sc > best || (sc == best && A * 0.5f + B < m.A * 0.5f + m.B)) {
      best = sc;
      m.A = A;
      m.B = B;
    }
  };
  for (size_t i = 0; i < pts.size(); ++i) {
    consider(0.0f, pts[i].var);
    consider(pts[i].var / pts[i].x, 0.0f);
    for (size_t j = i + 1; j < pts.size(); ++j) {
      float A = (pts[j].var - pts[i].var) / (pts[j].x - pts[i].x);
      consider(A, pts[i].var - A * pts[i].x);
    }
  }
  if (best < 0) {  // nothing consistent: use the quietest bin, flat
    float lo = pts[0].var;
    for (const Pt &p : pts) lo = std::min(lo, p.var);
    m.A = 0;
    m.B = lo;
  }
  return m;
}

// Denoises one plane. luma == nullptr: the plane is luma, so its own coarse
// approximation is the brightness guide; otherwise `luma` is the guide.
// k scales the noise threshold, keep is the share of removed detail put back,
// coarse_boost raises k on coarser scales.
void denoise_plane(std::vector<float> &p, const std::vector<float> *luma, int w, int h, float k,
                   float keep, float coarse_boost) {
  const size_t n = (size_t)w * h;
  std::vector<float> a = p, b(n), tmp(n), en(n);
  std::vector<float> &out = p;  // accumulate the result in place
  std::fill(out.begin(), out.end(), 0.0f);

  // White-noise sigma kept by each B3 a trous scale. Scales 0 and 1 are
  // measured (they are mostly noise); coarser scales are mostly picture, so
  // their noise is extrapolated from scale 1 instead of measured.
  static const float kRatio[kScales] = {0.8907f, 0.2007f, 0.0856f, 0.0413f, 0.0205f};
  NoiseModel nm1;
  for (int j = 0; j < kScales; ++j) {
    atrous_blur(a, tmp, b, w, h, 1 << j);
    // detail d = a - b, stored in a (a is no longer needed after this).
    parallel_rows(h, [&](int y0, int y1) {
      for (size_t i = (size_t)y0 * w; i < (size_t)y1 * w; ++i) a[i] -= b[i];
    });
    const std::vector<float> &guide = luma ? *luma : b;
    NoiseModel nm;
    if (j <= 1) {
      nm = fit_noise(a, guide, w, h);
      if (j == 1) nm1 = nm;
    } else {
      float r = kRatio[j] / kRatio[1];
      nm.A = nm1.A * r * r;
      nm.B = nm1.B * r * r;
    }
    local_energy(a, tmp, en, w, h, std::max(2, 1 << (j + 1)));  // window grows with scale
    const float kj = k * (1.0f + coarse_boost * j);
    const float k2 = kj * kj;
    parallel_rows(h, [&](int y0, int y1) {
      for (size_t i = (size_t)y0 * w; i < (size_t)y1 * w; ++i) {
        // Wiener-style gain: signal^2 / (signal^2 + k^2 noise^2). Smooth, so
        // no isolated noise specks survive next to smoothed areas.
        float s2 = nm.sigma(guide[i]);
        s2 *= s2;
        float sig2 = std::max(en[i] - s2, 0.0f);
        float gain = sig2 / (sig2 + k2 * s2 + 1e-20f);
        float d = a[i];
        out[i] += d * (gain + keep * (1.0f - gain));
      }
    });
    std::swap(a, b);  // next level works on the coarse approximation
  }
  parallel_rows(h, [&](int y0, int y1) {
    for (size_t i = (size_t)y0 * w; i < (size_t)y1 * w; ++i) out[i] += a[i];
  });
}

// 3x3 median, in place. Removes isolated colour speckles in chroma planes
// that are too large for the wavelet shrinkage to treat as noise.
void median3(std::vector<float> &p, int w, int h) {
  std::vector<float> src = p;
  parallel_rows(h, [&](int y0, int y1) {
    float v[9];
    for (int y = y0; y < y1; ++y) {
      for (int x = 0; x < w; ++x) {
        int k = 0;
        for (int dy = -1; dy <= 1; ++dy) {
          const float *row = &src[(size_t)std::clamp(y + dy, 0, h - 1) * w];
          for (int dx = -1; dx <= 1; ++dx) v[k++] = row[std::clamp(x + dx, 0, w - 1)];
        }
        std::nth_element(v, v + 4, v + 9);
        p[(size_t)y * w + x] = v[4];
      }
    }
  });
}

}  // namespace

float estimate_noise_sigma(const std::vector<float> &plane, int w, int h) {
  const size_t n = (size_t)w * h;
  std::vector<float> tmp(n), b(n), d(n);
  atrous_blur(plane, tmp, b, w, h, 1);
  for (size_t i = 0; i < n; ++i) d[i] = plane[i] - b[i];
  NoiseModel m = fit_noise(d, b, w, h);
  // Finest a trous scale keeps ~0.89 of white-noise sigma.
  float mean = 0;
  for (float v : b) mean += v;
  mean /= std::max<size_t>(1, n);
  return m.sigma(mean) / 0.8907f;
}

void denoise_rgb(float *rgb, int w, int h, float strength) {
  if (!rgb || w < 8 || h < 8 || strength <= 0) return;
  strength = std::min(strength, 1.0f);
  const size_t n = (size_t)w * h;
  std::vector<float> Y(n), U(n), V(n);
  parallel_rows(h, [&](int y0, int y1) {
    for (size_t i = (size_t)y0 * w; i < (size_t)y1 * w; ++i) {
      float r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
      Y[i] = (r + g + b) / 3.0f;
      U[i] = (r - b) / 2.0f;
      V[i] = (r - 2 * g + b) / 4.0f;
    }
  });
  // strength 0.5 -> noise factor 1 for luma, 3 for chroma.
  const float kl = 2.0f * strength, kc = 6.0f * strength;
  const float keep = 0.25f * (1.0f - strength);  // fine texture retained
  median3(U, w, h);
  median3(V, w, h);
  denoise_plane(U, &Y, w, h, kc, 0.0f, 0.0f);
  denoise_plane(V, &Y, w, h, kc, 0.0f, 0.0f);
  denoise_plane(Y, nullptr, w, h, kl, keep, 0.0f);
  parallel_rows(h, [&](int y0, int y1) {
    for (size_t i = (size_t)y0 * w; i < (size_t)y1 * w; ++i) {
      float y = Y[i], u = U[i], v = V[i];
      rgb[i * 3] = std::max(0.0f, y + u + 2.0f * v / 3.0f);
      rgb[i * 3 + 1] = std::max(0.0f, y - 4.0f * v / 3.0f);
      rgb[i * 3 + 2] = std::max(0.0f, y - u + 2.0f * v / 3.0f);
    }
  });
}

}  // namespace rv
