// fit_look: tunes a preset's tone and colour values so a RAW file rendered by
// Rawvert matches a reference export of the same photo (e.g. from Lightroom).
//
//   fit_look photo.RW2 reference.ppm [preset index] [out.ppm]
//
// The reference must be a binary PPM (P6) of the whole frame. Both images are
// compared as a grid of cell means (robust to the small crop/lens-correction
// differences between apps), in a perceptual-ish space. Prints the fitted
// values. Coordinate descent over: exposure, warmth, tint, contrast,
// highlights, shadows, whites, blacks, saturation.
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "rawvert_core.h"

namespace {

constexpr int GW = 32, GH = 24;

struct Grid {
  std::vector<float> v = std::vector<float>(GW * GH * 3, 0.0f);
};

// Cell means of an RGBA8 or RGB8 image, converted to a gamma-ish space.
Grid grid_of(const uint8_t *px, int w, int h, int stride, int bpp) {
  Grid g;
  std::vector<int> n(GW * GH, 0);
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      int cx = x * GW / w, cy = y * GH / h, c = cy * GW + cx;
      const uint8_t *p = px + (size_t)y * stride + (size_t)x * bpp;
      for (int k = 0; k < 3; ++k) g.v[c * 3 + k] += p[k];
      n[c]++;
    }
  for (int c = 0; c < GW * GH; ++c)
    for (int k = 0; k < 3; ++k) g.v[c * 3 + k] /= std::max(1, n[c]) * 255.0f;
  return g;
}

double err(const Grid &a, const Grid &b) {
  // Luma differences weigh 1, chroma differences 2 (colour casts matter).
  double e = 0;
  for (int c = 0; c < GW * GH; ++c) {
    const float *p = &a.v[c * 3], *q = &b.v[c * 3];
    float la = 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
    float lb = 0.2126f * q[0] + 0.7152f * q[1] + 0.0722f * q[2];
    double dl = la - lb;
    double d1 = (p[0] - la) - (q[0] - lb), d2 = (p[2] - la) - (q[2] - lb);
    e += dl * dl + 2 * (d1 * d1 + d2 * d2);
  }
  return e / (GW * GH);
}

bool read_ppm(const char *path, std::vector<uint8_t> &px, int &w, int &h) {
  FILE *f = std::fopen(path, "rb");
  if (!f) return false;
  int maxv = 0;
  if (std::fscanf(f, "P6 %d %d %d", &w, &h, &maxv) != 3 || maxv != 255) {
    std::fclose(f);
    return false;
  }
  std::fgetc(f);
  px.resize((size_t)w * h * 3);
  bool ok = std::fread(px.data(), 1, px.size(), f) == px.size();
  std::fclose(f);
  return ok;
}

}  // namespace

int main(int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s photo.raw reference.ppm [preset]\n", argv[0]);
    return 2;
  }
  RVDecodeOptions opts{1, 0.6f};
  char e[256];
  RVRaw *raw = rv_open_file(argv[1], &opts, e, sizeof e);
  if (!raw) {
    std::fprintf(stderr, "decode: %s\n", e);
    return 1;
  }
  std::vector<uint8_t> refpx;
  int rw, rh;
  if (!read_ppm(argv[2], refpx, rw, rh)) {
    std::fprintf(stderr, "cannot read %s (binary PPM)\n", argv[2]);
    return 1;
  }
  Grid ref = grid_of(refpx.data(), rw, rh, rw * 3, 3);

  int preset = argc > 3 ? std::atoi(argv[3]) : rv_preset_default();
  RVLook look;
  rv_preset_look(preset, &look);
  look.grain_amount = 0;  // grain is noise for the fit
  RVRenderParams prm{};
  prm.exposure_ev = rv_auto_exposure(raw);
  const float auto_ev = prm.exposure_ev;

  auto eval = [&]() {
    RVImage img{};
    if (rv_render(raw, &prm, &look, 512, &img) != 0) return 1e9;
    Grid g = grid_of(img.rgba, img.width, img.height, img.stride, 4);
    rv_free_image(&img);
    return err(g, ref);
  };

  struct Param {
    const char *name;
    float *v;
    float lo, hi;
  } params[] = {
      {"exposure_ev (user)", &prm.exposure_ev, -3, 4},
      {"warmth", &look.warmth, -1, 1},
      {"tint", &look.tint, -1, 1},
      {"contrast", &look.contrast, -1, 1},
      {"highlights", &look.highlights, -1, 1},
      {"shadows", &look.shadows, -1, 1},
      {"whites", &look.whites, -1, 1},
      {"blacks", &look.blacks, -1, 1},
      {"saturation", &look.saturation, -1, 1},
  };
  double best = eval();
  std::printf("start error %.6f (auto exposure %.2f EV)\n", best, auto_ev);
  for (float step = 0.4f; step > 0.01f; step *= 0.5f) {
    for (int pass = 0; pass < 3; ++pass) {
      bool improved = false;
      for (auto &p : params) {
        for (float dir : {1.0f, -1.0f}) {
          float old = *p.v;
          *p.v = std::fmin(p.hi, std::fmax(p.lo, old + dir * step));
          double e2 = eval();
          if (e2 < best - 1e-9) {
            best = e2;
            improved = true;
          } else {
            *p.v = old;
          }
        }
      }
      if (!improved) break;
    }
  }
  std::printf("final error %.6f\n", best);
  for (auto &p : params) std::printf("  %-20s %+.3f\n", p.name, *p.v);
  std::printf("  exposure vs auto     %+.3f EV\n", prm.exposure_ev - auto_ev);
  if (argc > 4) {  // write the fitted render, with grain back on
    RVLook full_look;
    rv_preset_look(preset, &full_look);
    look.grain_amount = full_look.grain_amount;
    RVImage img{};
    if (rv_render(raw, &prm, &look, 1200, &img) == 0) {
      FILE *f = std::fopen(argv[4], "wb");
      if (f) {
        std::fprintf(f, "P6\n%d %d\n255\n", img.width, img.height);
        for (int i = 0; i < img.width * img.height; ++i) std::fwrite(img.rgba + i * 4, 1, 3, f);
        std::fclose(f);
      }
      rv_free_image(&img);
    }
  }
  rv_close(raw);
  return 0;
}
