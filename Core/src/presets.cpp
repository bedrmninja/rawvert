// presets.cpp - built-in looks.
//
// Preset names are our own. Film and brand names (Kodak, Portra, Fujifilm...)
// are trademarks and are not used as preset names.

#include <cstring>

#include "rawvert_core.h"

namespace {

enum Band { kRed, kOrange, kYellow, kGreen, kAqua, kBlue, kPurple, kMagenta };

void set_curve(RVLook &l, const float (*pts)[2], int n) {
  l.curve_points = n;
  for (int i = 0; i < n; ++i) {
    l.curve_x[i] = pts[i][0] / 255.0f;
    l.curve_y[i] = pts[i][1] / 255.0f;
  }
}

// Warm Neg 700: warm, soft colour-negative look with lifted, faded blacks,
// rolled-off whites, warm skin, muted blues and purples, and visible grain.
// Starting values were taken from a free Lightroom preset Jay supplied
// (slider values only, mapped onto this engine) and should be re-fitted to
// real film scans before a public release.
void warm_neg_700(RVLook &l) {
  l.exposure_ev = 0.12f;
  l.highlights = 0.09f * 0.5f;
  l.shadows = 0.65f * 0.5f;  // this engine's Shadows is about twice as strong as Lightroom's
  l.whites = -0.23f;
  l.blacks = -0.07f;
  l.clarity = -0.23f;
  l.saturation = -0.16f;
  static const float curve[][2] = {{0, 24}, {29, 37}, {149, 154}, {253, 220}};
  set_curve(l, curve, 4);
  l.hsl_hue[kRed] = 0.15f;
  l.hsl_hue[kOrange] = 0.15f;
  l.hsl_hue[kBlue] = -0.25f;
  l.hsl_hue[kPurple] = -0.63f;
  l.hsl_sat[kRed] = 0.26f;
  l.hsl_sat[kOrange] = 0.06f;
  l.hsl_sat[kBlue] = -0.15f;
  l.hsl_sat[kPurple] = -0.13f;
  l.hsl_lum[kRed] = -0.26f;
  l.hsl_lum[kBlue] = 0.11f;
  l.split_shadow_hue = 70.0f;
  l.split_shadow_sat = 0.19f;
  l.split_highlight_hue = 343.0f;
  l.split_highlight_sat = 0.0f;
  l.split_balance = 0.10f;
  l.grain_amount = 0.45f;
  l.grain_size = 0.25f;
  l.grain_roughness = 0.71f;
}

struct Preset {
  const char *name;
  void (*fill)(RVLook &);
};

const Preset kPresets[] = {
    {"None", nullptr},
    {"Warm Neg 700", warm_neg_700},
};
constexpr int kCount = sizeof kPresets / sizeof kPresets[0];
constexpr int kDefault = 1;

}  // namespace

extern "C" {

int rv_preset_count(void) { return kCount; }
int rv_preset_default(void) { return kDefault; }

const char *rv_preset_name(int index) {
  return (index >= 0 && index < kCount) ? kPresets[index].name : nullptr;
}

int rv_preset_look(int index, RVLook *look) {
  if (!look || index < 0 || index >= kCount) return -1;
  std::memset(look, 0, sizeof *look);
  if (kPresets[index].fill) kPresets[index].fill(*look);
  return 0;
}

}  // extern "C"
