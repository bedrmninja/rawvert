// rawvert_core.h
// Portable C API for the Rawvert processing core. Shared by the iOS app (via a
// Swift bridging header) and, later, the Android app (via JNI).
//
// Pipeline (milestone 1):
//   RAW file -> LibRaw decode + demosaic -> linear sRGB-primaries float image
//   -> exposure -> tone curve -> sRGB gamma -> RGBA8
//
// The decoded linear image is kept inside the RVRaw handle so that slider
// changes only re-run rv_render(), never the decode.

#ifndef RAWVERT_CORE_H
#define RAWVERT_CORE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct RVRaw RVRaw;

typedef struct RVDecodeOptions {
  // 1 = decode at half resolution (fast, for previews), 0 = full resolution.
  int half_size;
  // Denoise strength, 0..1. 0 = off, 0.5 = threshold at the measured noise.
  // Classical noise-adaptive wavelet denoiser (noise is measured per photo);
  // replaced by the ML model later.
  float denoise;
} RVDecodeOptions;

typedef struct RVRenderParams {
  float exposure_ev;   // added on top of the base exposure; 0 = as decoded
  float contrast;      // -1..1, 0 = default film-ish curve
  float highlights;    // -1..1, negative recovers highlights
  float shadows;       // -1..1, positive lifts shadows
} RVRenderParams;

// A film look: everything a preset sets. All slider-style values are -1..1
// (Lightroom-style -100..100 divided by 100) unless noted. Zeroed = no look.
#define RV_CURVE_MAX_POINTS 16
#define RV_HSL_BANDS 8  // red, orange, yellow, green, aqua, blue, purple, magenta

typedef struct RVLook {
  // Tone, added on top of the user's RVRenderParams.
  float exposure_ev;
  float contrast;
  float highlights;
  float shadows;
  float whites;
  float blacks;
  // Point tone curve on display values, x and y in 0..1, x increasing.
  // curve_points < 2 means no curve.
  int curve_points;
  float curve_x[RV_CURVE_MAX_POINTS];
  float curve_y[RV_CURVE_MAX_POINTS];
  // Colour.
  float saturation;
  float hsl_hue[RV_HSL_BANDS];
  float hsl_sat[RV_HSL_BANDS];
  float hsl_lum[RV_HSL_BANDS];
  // Split toning: hues in degrees 0..360, saturations 0..1, balance -1..1.
  float split_shadow_hue;
  float split_shadow_sat;
  float split_highlight_hue;
  float split_highlight_sat;
  float split_balance;
  // Local contrast. Negative softens, like Lightroom's Clarity.
  float clarity;
  // Grain: amount 0..1, size 0..1, roughness 0..1.
  float grain_amount;
  float grain_size;
  float grain_roughness;
  // White balance shift applied in linear light before tone: warmth > 0 is
  // warmer (more red, less blue), tint > 0 is more magenta. -1..1.
  float warmth;
  float tint;
} RVLook;

typedef struct RVInfo {
  int width;           // decoded image size (after half_size, if used)
  int height;
  int iso;
  float shutter;       // seconds
  float aperture;      // f-number
  float focal_length;  // mm
  char make[64];
  char model[64];
} RVInfo;

typedef struct RVImage {
  int width;
  int height;
  int stride;          // bytes per row (width * 4)
  uint8_t *rgba;       // premultiplied-free RGBA8, alpha = 255, sRGB encoded
} RVImage;

// Returns a short version string, e.g. "rawvert 0.1.0 / LibRaw 0.22.3".
const char *rv_version(void);

// Decodes a RAW file. On failure returns NULL and writes a message to err.
RVRaw *rv_open_file(const char *path, const RVDecodeOptions *opts,
                    char *err, int err_len);

// Same, from a memory buffer (the buffer may be freed after the call).
RVRaw *rv_open_buffer(const void *data, size_t size, const RVDecodeOptions *opts,
                      char *err, int err_len);

// Wraps an already-linear RGB float image (sRGB primaries, 1.0 = white).
// Used by tests and, later, to feed the ML denoiser's output into rendering.
RVRaw *rv_open_linear(const float *rgb, int width, int height);

void rv_close(RVRaw *raw);

void rv_get_info(const RVRaw *raw, RVInfo *info);

// Suggested exposure in EV for the "Auto" button. Milestone 1 uses a
// histogram rule (mid-tones to 18% grey, protect highlights); later replaced
// by the learned model.
float rv_auto_exposure(const RVRaw *raw);

// Auto exposure that puts faces at a pleasant skin brightness. boxes holds
// `count` face rectangles as normalised x, y, width, height (0..1, origin top
// left), e.g. from Apple's Vision face detector. With no faces this is the
// same as rv_auto_exposure().
float rv_auto_exposure_faces(const RVRaw *raw, const float *boxes, int count);

// Median linear luminance inside a normalised box (inner 60%). For tools.
float rv_region_luminance(const RVRaw *raw, float x, float y, float w, float h);

// Renders the image with the given parameters and optional look (NULL = none).
// max_dim > 0 downsizes the output so its long edge is at most max_dim
// (for previews). Returns 0 on success. Free the result with rv_free_image().
int rv_render(const RVRaw *raw, const RVRenderParams *params, const RVLook *look,
              int max_dim, RVImage *out);

// Renders only the region (x, y, width, height) of the decoded image, in
// decoded-image pixels; the region is clipped to the image. Used for sharp
// zoomed-in views. Returns 0 on success, -3 for an empty region.
int rv_render_region(const RVRaw *raw, const RVRenderParams *params, const RVLook *look,
                     int x, int y, int width, int height, int max_dim, RVImage *out);

// Built-in presets. Index 0 is "None". rv_preset_default() is the preset new
// photos start with.
int rv_preset_count(void);
int rv_preset_default(void);
const char *rv_preset_name(int index);
// Fills *look. Returns 0 on success, -1 for a bad index.
int rv_preset_look(int index, RVLook *look);

void rv_free_image(RVImage *img);

#ifdef __cplusplus
}
#endif

#endif  // RAWVERT_CORE_H
