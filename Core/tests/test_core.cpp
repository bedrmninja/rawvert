// Unit tests for the render path that do not need a RAW file.
#include <cmath>
#include <cstdio>
#include <vector>

#include "rawvert_core.h"

static int failures = 0;
#define CHECK(cond)                                                   \
  do {                                                                \
    if (!(cond)) {                                                    \
      std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                     \
    }                                                                 \
  } while (0)

static RVRaw *flat(float v, int w = 64, int h = 48) {
  std::vector<float> px((size_t)w * h * 3, v);
  return rv_open_linear(px.data(), w, h);
}

int main() {
  // 18% grey renders near sRGB 118 with default params.
  RVRaw *grey = flat(0.18f);
  RVImage img{};
  RVRenderParams prm{};
  CHECK(rv_render(grey, &prm, 0, &img) == 0);
  CHECK(img.width == 64 && img.height == 48 && img.stride == 256);
  int v = img.rgba[0];
  std::printf("18%% grey -> %d\n", v);
  CHECK(v > 105 && v < 130);
  CHECK(img.rgba[3] == 255);
  rv_free_image(&img);

  // Auto exposure on 18% grey is ~0 EV.
  float ev = rv_auto_exposure(grey);
  std::printf("auto ev on grey: %.3f\n", ev);
  CHECK(std::fabs(ev) < 0.05f);
  rv_close(grey);

  // A dark frame gets pushed up, by about log2(0.18/0.045) = 2 EV.
  RVRaw *dark = flat(0.045f);
  ev = rv_auto_exposure(dark);
  std::printf("auto ev on dark: %.3f\n", ev);
  CHECK(std::fabs(ev - 2.0f) < 0.05f);
  rv_close(dark);

  // +1 EV brightens, monotonic.
  RVRaw *g2 = flat(0.18f);
  prm.exposure_ev = 1.0f;
  CHECK(rv_render(g2, &prm, 0, &img) == 0);
  int brighter = img.rgba[0];
  rv_free_image(&img);
  CHECK(brighter > v);

  // Downscale: long edge <= max_dim.
  prm = RVRenderParams{};
  CHECK(rv_render(g2, &prm, 20, &img) == 0);
  std::printf("downscaled to %dx%d\n", img.width, img.height);
  CHECK(img.width <= 20 && img.height <= 20);
  rv_free_image(&img);

  // Shadows lift dark tones; highlights pull down bright tones.
  RVRaw *lo = flat(0.01f);
  CHECK(rv_render(lo, &prm, 0, &img) == 0);
  int base_lo = img.rgba[0];
  rv_free_image(&img);
  prm.shadows = 1.0f;
  CHECK(rv_render(lo, &prm, 0, &img) == 0);
  CHECK(img.rgba[0] > base_lo);
  rv_free_image(&img);
  rv_close(lo);

  RVRaw *hi = flat(0.9f);
  prm = RVRenderParams{};
  CHECK(rv_render(hi, &prm, 0, &img) == 0);
  int base_hi = img.rgba[0];
  rv_free_image(&img);
  prm.highlights = -1.0f;
  CHECK(rv_render(hi, &prm, 0, &img) == 0);
  CHECK(img.rgba[0] < base_hi);
  rv_free_image(&img);
  rv_close(hi);
  rv_close(g2);

  // Bad input is rejected.
  char err[64];
  CHECK(rv_open_file("/nonexistent.rw2", nullptr, err, sizeof err) == nullptr);
  std::printf("missing file error: %s\n", err);
  CHECK(rv_open_linear(nullptr, 1, 1) == nullptr);

  std::printf("%s\n", failures ? "FAILED" : "all tests passed");
  return failures ? 1 : 0;
}
