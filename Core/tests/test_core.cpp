// Unit tests for the render path that do not need a RAW file.
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

#include "rawvert_core.h"
#include "../src/look.h"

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
  CHECK(rv_render(grey, &prm, nullptr, 0, &img) == 0);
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
  CHECK(rv_render(g2, &prm, nullptr, 0, &img) == 0);
  int brighter = img.rgba[0];
  rv_free_image(&img);
  CHECK(brighter > v);

  // Downscale: long edge <= max_dim.
  prm = RVRenderParams{};
  CHECK(rv_render(g2, &prm, nullptr, 20, &img) == 0);
  std::printf("downscaled to %dx%d\n", img.width, img.height);
  CHECK(img.width <= 20 && img.height <= 20);
  rv_free_image(&img);

  // Shadows lift dark tones; highlights pull down bright tones.
  RVRaw *lo = flat(0.01f);
  CHECK(rv_render(lo, &prm, nullptr, 0, &img) == 0);
  int base_lo = img.rgba[0];
  rv_free_image(&img);
  prm.shadows = 1.0f;
  CHECK(rv_render(lo, &prm, nullptr, 0, &img) == 0);
  CHECK(img.rgba[0] > base_lo);
  rv_free_image(&img);
  rv_close(lo);

  RVRaw *hi = flat(0.9f);
  prm = RVRenderParams{};
  CHECK(rv_render(hi, &prm, nullptr, 0, &img) == 0);
  int base_hi = img.rgba[0];
  rv_free_image(&img);
  prm.highlights = -1.0f;
  CHECK(rv_render(hi, &prm, nullptr, 0, &img) == 0);
  CHECK(img.rgba[0] < base_hi);
  rv_free_image(&img);
  rv_close(hi);
  rv_close(g2);

  // Bad input is rejected.
  char err[64];
  CHECK(rv_open_file("/nonexistent.rw2", nullptr, err, sizeof err) == nullptr);
  std::printf("missing file error: %s\n", err);
  CHECK(rv_open_linear(nullptr, 1, 1) == nullptr);

  // Point curve passes through its points and stays monotonic.
  {
    const float xs[] = {0.0f, 29 / 255.0f, 149 / 255.0f, 253 / 255.0f};
    const float ys[] = {24 / 255.0f, 37 / 255.0f, 154 / 255.0f, 220 / 255.0f};
    for (int i = 0; i < 4; ++i) CHECK(std::fabs(rv::eval_curve(xs, ys, 4, xs[i]) - ys[i]) < 1e-4f);
    float prev = -1;
    bool mono = true;
    for (int i = 0; i <= 100; ++i) {
      float y = rv::eval_curve(xs, ys, 4, i / 100.0f);
      if (y < prev - 1e-6f) mono = false;
      prev = y;
    }
    CHECK(mono);
    CHECK(std::fabs(rv::eval_curve(xs, ys, 4, 1.0f) - 220 / 255.0f) < 1e-4f);  // flat past last point
  }

  // Presets: "None" first, default is a real look, bad index rejected.
  CHECK(rv_preset_count() >= 2);
  CHECK(std::string(rv_preset_name(0)) == "None");
  CHECK(rv_preset_default() > 0 && rv_preset_default() < rv_preset_count());
  RVLook look;
  CHECK(rv_preset_look(-1, &look) == -1);
  CHECK(rv_preset_look(rv_preset_count(), &look) == -1);
  CHECK(rv_preset_look(0, &look) == 0 && look.curve_points == 0 && look.grain_amount == 0);

  // A None look renders the same as no look.
  {
    RVRaw *g = flat(0.18f);
    RVImage a{}, b{};
    prm = RVRenderParams{};
    CHECK(rv_preset_look(0, &look) == 0);
    CHECK(rv_render(g, &prm, nullptr, 0, &a) == 0);
    CHECK(rv_render(g, &prm, &look, 0, &b) == 0);
    CHECK(std::memcmp(a.rgba, b.rgba, (size_t)a.stride * a.height) == 0);
    rv_free_image(&a);
    rv_free_image(&b);

    // The default preset lifts black (curve starts at 24/255), changes the image,
    // and renders deterministically (grain is seeded by position).
    RVRaw *black = flat(0.0f);
    CHECK(rv_preset_look(rv_preset_default(), &look) == 0);
    CHECK(rv_render(black, &prm, &look, 0, &a) == 0);
    std::printf("default preset black -> %d\n", a.rgba[0]);
    CHECK(a.rgba[0] > 10);
    rv_free_image(&a);
    rv_close(black);
    CHECK(rv_render(g, &prm, &look, 0, &a) == 0);
    CHECK(rv_render(g, &prm, &look, 0, &b) == 0);
    CHECK(std::memcmp(a.rgba, b.rgba, (size_t)a.stride * a.height) == 0);
    rv_free_image(&a);
    rv_free_image(&b);
    rv_close(g);
  }

  // Split toning keeps a grey's luminance roughly unchanged but tints it.
  {
    RVLook tone{};
    tone.split_shadow_hue = 200.0f;  // blue-ish
    tone.split_shadow_sat = 1.0f;
    RVRaw *g = flat(0.05f);
    RVImage a{};
    CHECK(rv_render(g, &prm, &tone, 0, &a) == 0);
    std::printf("split-toned shadow grey -> %d %d %d\n", a.rgba[0], a.rgba[1], a.rgba[2]);
    CHECK(a.rgba[2] > a.rgba[0]);
    rv_free_image(&a);
    rv_close(g);
  }

  std::printf("%s\n", failures ? "FAILED" : "all tests passed");
  return failures ? 1 : 0;
}
