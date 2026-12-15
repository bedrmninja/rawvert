// rawvert_core.cpp - milestone 1 processing core.
// See rawvert_core.h for the pipeline overview.

#include "rawvert_core.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <new>
#include <thread>
#include <vector>

#include "libraw/libraw.h"
#include "denoise.h"
#include "look.h"
#include "parallel.h"

#define RAWVERT_VERSION "0.1.0"
#ifndef RV_SKIN_TARGET
#define RV_SKIN_TARGET 0.21f
#endif

struct RVRaw {
  int width = 0;
  int height = 0;
  std::vector<float> rgb;  // linear, sRGB primaries, interleaved RGB, 1.0 = sensor white
  RVInfo info{};
};

namespace {

void set_err(char *err, int err_len, const char *msg) {
  if (err && err_len > 0) {
    std::snprintf(err, (size_t)err_len, "%s", msg);
  }
}

using rv::parallel_rows;

void configure(LibRaw &lr, const RVDecodeOptions *opts) {
  libraw_output_params_t &p = lr.imgdata.params;
  p.output_bps = 16;
  p.gamm[0] = 1.0;  // linear output
  p.gamm[1] = 1.0;
  p.no_auto_bright = 1;  // keep sensor white at 1.0; exposure is ours to set
  p.use_camera_wb = 1;
  p.output_color = 1;  // sRGB primaries
  p.highlight = 0;     // clip (highlight recovery comes later)
  p.user_qual = 3;     // AHD demosaic
  p.half_size = (opts && opts->half_size) ? 1 : 0;
  p.threshold = 0.0f;  // LibRaw's own denoise is off; ours runs after decode
}

RVRaw *finish_decode(LibRaw &lr, const RVDecodeOptions *opts, char *err, int err_len) {
  int rc = lr.unpack();
  if (rc != LIBRAW_SUCCESS) {
    set_err(err, err_len, libraw_strerror(rc));
    return nullptr;
  }
  rc = lr.dcraw_process();
  if (rc != LIBRAW_SUCCESS) {
    set_err(err, err_len, libraw_strerror(rc));
    return nullptr;
  }
  libraw_processed_image_t *img = lr.dcraw_make_mem_image(&rc);
  if (!img || rc != LIBRAW_SUCCESS) {
    set_err(err, err_len, img ? libraw_strerror(rc) : "could not build image");
    if (img) LibRaw::dcraw_clear_mem(img);
    return nullptr;
  }
  if (img->type != LIBRAW_IMAGE_BITMAP || img->colors != 3 || img->bits != 16) {
    LibRaw::dcraw_clear_mem(img);
    set_err(err, err_len, "unexpected decoded image format");
    return nullptr;
  }

  std::unique_ptr<RVRaw> raw(new (std::nothrow) RVRaw());
  if (!raw) {
    LibRaw::dcraw_clear_mem(img);
    set_err(err, err_len, "out of memory");
    return nullptr;
  }
  raw->width = img->width;
  raw->height = img->height;
  try {
    raw->rgb.resize((size_t)img->width * img->height * 3);
  } catch (...) {
    LibRaw::dcraw_clear_mem(img);
    set_err(err, err_len, "out of memory");
    return nullptr;
  }
  const uint16_t *src = reinterpret_cast<const uint16_t *>(img->data);
  const float inv = 1.0f / 65535.0f;
  for (size_t i = 0, n = raw->rgb.size(); i < n; ++i) raw->rgb[i] = src[i] * inv;
  LibRaw::dcraw_clear_mem(img);

  const float dn = opts ? std::clamp(opts->denoise, 0.0f, 1.0f) : 0.0f;
  if (dn > 0) rv::denoise_rgb(raw->rgb.data(), raw->width, raw->height, dn);

  RVInfo &info = raw->info;
  info.width = raw->width;
  info.height = raw->height;
  info.iso = (int)lroundf(lr.imgdata.other.iso_speed);
  info.shutter = lr.imgdata.other.shutter;
  info.aperture = lr.imgdata.other.aperture;
  info.focal_length = lr.imgdata.other.focal_len;
  std::snprintf(info.make, sizeof info.make, "%s", lr.imgdata.idata.make);
  std::snprintf(info.model, sizeof info.model, "%s", lr.imgdata.idata.model);
  return raw.release();
}

inline float luma(float r, float g, float b) {
  return 0.2126f * r + 0.7152f * g + 0.0722f * b;
}

// Filmic curve (Narkowicz ACES fit) with a pre-scale that puts 18% grey
// close to sRGB 0.46.
inline float filmic(float x) {
  x *= 0.7f;
  const float a = 2.51f, b = 0.03f, c = 2.43f, d = 0.59f, e = 0.14f;
  float y = (x * (a * x + b)) / (x * (c * x + d) + e);
  return std::clamp(y, 0.0f, 1.0f);
}

// Linear -> sRGB-encoded float, via an interpolated table.
struct SrgbLut {
  static constexpr int N = 4096;
  float v[N + 1];
  SrgbLut() {
    for (int i = 0; i <= N; ++i) {
      float x = (float)i / N;
      v[i] = x <= 0.0031308f ? 12.92f * x : 1.055f * std::pow(x, 1.0f / 2.4f) - 0.055f;
    }
  }
  float encode(float x) const {
    float f = std::clamp(x, 0.0f, 1.0f) * N;
    int i = std::min((int)f, N - 1);
    return v[i] + (v[i + 1] - v[i]) * (f - i);
  }
};

inline uint8_t to8(float v) { return (uint8_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f); }

const SrgbLut &srgb() {
  static const SrgbLut lut;
  return lut;
}

}  // namespace

extern "C" {

const char *rv_version(void) {
  static char buf[64];
  std::snprintf(buf, sizeof buf, "rawvert %s / LibRaw %s", RAWVERT_VERSION, LibRaw::version());
  return buf;
}

RVRaw *rv_open_file(const char *path, const RVDecodeOptions *opts, char *err, int err_len) {
  if (!path) {
    set_err(err, err_len, "no path");
    return nullptr;
  }
  std::unique_ptr<LibRaw> lr(new (std::nothrow) LibRaw());
  if (!lr) {
    set_err(err, err_len, "out of memory");
    return nullptr;
  }
  configure(*lr, opts);
  int rc = lr->open_file(path);
  if (rc != LIBRAW_SUCCESS) {
    set_err(err, err_len, libraw_strerror(rc));
    return nullptr;
  }
  return finish_decode(*lr, opts, err, err_len);
}

RVRaw *rv_open_buffer(const void *data, size_t size, const RVDecodeOptions *opts, char *err,
                      int err_len) {
  if (!data || size == 0) {
    set_err(err, err_len, "empty buffer");
    return nullptr;
  }
  std::unique_ptr<LibRaw> lr(new (std::nothrow) LibRaw());
  if (!lr) {
    set_err(err, err_len, "out of memory");
    return nullptr;
  }
  configure(*lr, opts);
  int rc = lr->open_buffer(data, size);
  if (rc != LIBRAW_SUCCESS) {
    set_err(err, err_len, libraw_strerror(rc));
    return nullptr;
  }
  return finish_decode(*lr, opts, err, err_len);
}

RVRaw *rv_open_linear(const float *rgb, int width, int height) {
  if (!rgb || width <= 0 || height <= 0) return nullptr;
  std::unique_ptr<RVRaw> raw(new (std::nothrow) RVRaw());
  if (!raw) return nullptr;
  try {
    raw->rgb.assign(rgb, rgb + (size_t)width * height * 3);
  } catch (...) {
    return nullptr;
  }
  raw->width = raw->info.width = width;
  raw->height = raw->info.height = height;
  return raw.release();
}

void rv_close(RVRaw *raw) { delete raw; }

void rv_get_info(const RVRaw *raw, RVInfo *info) {
  if (raw && info) *info = raw->info;
}

float rv_auto_exposure(const RVRaw *raw) {
  if (!raw || raw->rgb.empty()) return 0.0f;
  // Centre-weighted log-average luminance on a sparse grid.
  const int step = std::max(1, std::max(raw->width, raw->height) / 400);
  double wsum = 0, lsum = 0;
  std::vector<float> lums;
  lums.reserve((size_t)(raw->width / step + 1) * (raw->height / step + 1));
  const float cx = raw->width * 0.5f, cy = raw->height * 0.5f;
  const float rx = cx * cx, ry = cy * cy;
  for (int y = 0; y < raw->height; y += step) {
    for (int x = 0; x < raw->width; x += step) {
      const float *p = &raw->rgb[((size_t)y * raw->width + x) * 3];
      float l = luma(p[0], p[1], p[2]);
      lums.push_back(l);
      float dx = x - cx, dy = y - cy;
      float w = 1.0f + 2.0f * std::max(0.0f, 1.0f - (dx * dx / rx + dy * dy / ry));
      lsum += w * std::log(std::max(l, 1e-5f));
      wsum += w;
    }
  }
  if (lums.empty() || wsum <= 0) return 0.0f;
  float geo = (float)std::exp(lsum / wsum);
  float ev = std::log2(0.18f / std::max(geo, 1e-5f));

  // Highlight guard: keep the 99th percentile below ~3x white after exposure,
  // where the filmic curve still has some separation.
  size_t k = (size_t)(lums.size() * 0.99);
  std::nth_element(lums.begin(), lums.begin() + k, lums.end());
  float p99 = lums[k];
  if (p99 > 1e-5f) ev = std::min(ev, std::log2(3.0f / p99));
  return std::clamp(ev, -3.0f, 4.0f);
}

float rv_region_luminance(const RVRaw *raw, float bx, float by, float bw, float bh) {
  if (!raw || raw->rgb.empty()) return 0.0f;
  // Inner 60% of the box: skips hair, ears and background at the edges.
  float cx = bx + bw * 0.2f, cy = by + bh * 0.2f, cw = bw * 0.6f, ch = bh * 0.6f;
  int x0 = std::clamp((int)(cx * raw->width), 0, raw->width - 1);
  int y0 = std::clamp((int)(cy * raw->height), 0, raw->height - 1);
  int x1 = std::clamp((int)((cx + cw) * raw->width), x0 + 1, raw->width);
  int y1 = std::clamp((int)((cy + ch) * raw->height), y0 + 1, raw->height);
  const int step = std::max(1, std::max(x1 - x0, y1 - y0) / 64);
  std::vector<float> l;
  for (int y = y0; y < y1; y += step)
    for (int x = x0; x < x1; x += step) {
      const float *p = &raw->rgb[((size_t)y * raw->width + x) * 3];
      l.push_back(luma(p[0], p[1], p[2]));
    }
  if (l.empty()) return 0.0f;
  std::nth_element(l.begin(), l.begin() + l.size() / 2, l.end());
  return l[l.size() / 2];
}

float rv_auto_exposure_faces(const RVRaw *raw, const float *boxes, int count) {
  const float global = rv_auto_exposure(raw);
  if (!raw || !boxes || count <= 0) return global;
  // Linear skin luminance that renders as bright, airy skin through the
  // filmic curve. Calibrated on Jay's P1090340 against his Lightroom export.
  const float kSkinTarget = RV_SKIN_TARGET;
  double lsum = 0, wsum = 0;
  for (int i = 0; i < count; ++i) {
    const float *b = boxes + i * 4;
    float area = std::max(b[2] * b[3], 1e-6f);
    float l = rv_region_luminance(raw, b[0], b[1], b[2], b[3]);
    if (l <= 1e-5f) continue;
    lsum += area * std::log2(l);
    wsum += area;
  }
  if (wsum <= 0) return global;
  float face_ev = std::log2(kSkinTarget) - (float)(lsum / wsum);
  // Faces lead; the scene-wide value keeps extreme cases in check.
  return std::clamp(0.8f * face_ev + 0.2f * global, -3.0f, 4.0f);
}

int rv_render(const RVRaw *raw, const RVRenderParams *params, const RVLook *look, int max_dim,
              RVImage *out) {
  if (!raw) return -1;
  return rv_render_region(raw, params, look, 0, 0, raw->width, raw->height, max_dim, out);
}

int rv_render_region(const RVRaw *raw, const RVRenderParams *params, const RVLook *look, int rx,
                     int ry, int rw, int rh, int max_dim, RVImage *out) {
  if (!raw || !out || raw->rgb.empty()) return -1;
  // Clip the region to the image.
  int x0 = std::clamp(rx, 0, raw->width), y0r = std::clamp(ry, 0, raw->height);
  int x1 = std::clamp(rx + rw, 0, raw->width), y1r = std::clamp(ry + rh, 0, raw->height);
  if (x1 - x0 < 1 || y1r - y0r < 1) return -3;
  const int reg_w = x1 - x0, reg_h = y1r - y0r;
  RVRenderParams prm{};
  if (params) prm = *params;
  RVLook lk{};
  if (look) lk = *look;
  const rv::LookStage stage(lk);

  // The look's tone values add to the user's.
  const float gain = std::exp2(prm.exposure_ev + lk.exposure_ev);
  const float gain_r = gain * std::exp2(0.25f * lk.warmth + 0.05f * lk.tint);
  const float gain_g = gain * std::exp2(-0.15f * lk.tint);
  const float gain_b = gain * std::exp2(-0.25f * lk.warmth + 0.05f * lk.tint);
  const float contrast = 1.0f + 0.5f * std::clamp(prm.contrast + lk.contrast, -1.0f, 1.0f);
  const float shadows = 1.5f * std::clamp(prm.shadows + lk.shadows, -1.0f, 1.0f);
  const float highlights = 1.5f * std::clamp(prm.highlights + lk.highlights, -1.0f, 1.0f);

  int factor = 1;
  if (max_dim > 0) {
    int long_edge = std::max(reg_w, reg_h);
    factor = std::max(1, (long_edge + max_dim - 1) / max_dim);
  }
  const int ow = std::max(1, reg_w / factor);
  const int oh = std::max(1, reg_h / factor);
  std::vector<float> disp;
  try {
    disp.resize((size_t)ow * oh * 3);
  } catch (...) {
    return -2;
  }
  uint8_t *dst = (uint8_t *)std::malloc((size_t)ow * oh * 4);
  if (!dst) return -2;
  const SrgbLut &lut = srgb();
  const float inv_area = 1.0f / (factor * factor);

  // Pass 1: scene-referred tone -> display values -> look tone.
  parallel_rows(oh, [&](int y0, int y1) {
    for (int oy = y0; oy < y1; ++oy) {
      float *row = &disp[(size_t)oy * ow * 3];
      for (int ox = 0; ox < ow; ++ox) {
        float r = 0, g = 0, b = 0;  // box-filter downsample
        for (int dy = 0; dy < factor; ++dy) {
          const float *p =
              &raw->rgb[(((size_t)(y0r + oy * factor + dy)) * raw->width + x0 + ox * factor) * 3];
          for (int dx = 0; dx < factor; ++dx, p += 3) {
            r += p[0];
            g += p[1];
            b += p[2];
          }
        }
        r *= inv_area * gain_r;
        g *= inv_area * gain_g;
        b *= inv_area * gain_b;

        // Tone adjustments on luminance in log2 space (hue preserving).
        float l = luma(r, g, b);
        if (l > 1e-6f) {
          float L = std::log2(l / 0.18f);
          float ws = std::clamp(-L / 4.0f, 0.0f, 1.0f);  // shadow weight
          float wh = std::clamp(L / 3.0f, 0.0f, 1.0f);   // highlight weight
          float L2 = (L + shadows * ws + highlights * wh) * contrast;
          float s = 0.18f * std::exp2(L2) / l;
          r *= s;
          g *= s;
          b *= s;
        }
        r = lut.encode(filmic(r));
        g = lut.encode(filmic(g));
        b = lut.encode(filmic(b));
        stage.tone(r, g, b);
        row[ox * 3] = r;
        row[ox * 3 + 1] = g;
        row[ox * 3 + 2] = b;
      }
    }
  });

  // Local contrast needs the whole image.
  if (stage.needs_clarity()) stage.clarity(disp, ow, oh, (float)std::max(raw->width, raw->height));

  // Pass 2: colour, grain, quantise.
  parallel_rows(oh, [&](int y0, int y1) {
    for (int oy = y0; oy < y1; ++oy) {
      const float *src = &disp[(size_t)oy * ow * 3];
      uint8_t *row = dst + (size_t)oy * ow * 4;
      for (int ox = 0; ox < ow; ++ox) {
        float r = src[ox * 3], g = src[ox * 3 + 1], b = src[ox * 3 + 2];
        stage.color(r, g, b, x0 + (ox + 0.5f) * factor, y0r + (oy + 0.5f) * factor);
        row[ox * 4 + 0] = to8(r);
        row[ox * 4 + 1] = to8(g);
        row[ox * 4 + 2] = to8(b);
        row[ox * 4 + 3] = 255;
      }
    }
  });

  out->width = ow;
  out->height = oh;
  out->stride = ow * 4;
  out->rgba = dst;
  return 0;
}

void rv_free_image(RVImage *img) {
  if (!img) return;
  std::free(img->rgba);
  img->rgba = nullptr;
  img->width = img->height = img->stride = 0;
}

}  // extern "C"
