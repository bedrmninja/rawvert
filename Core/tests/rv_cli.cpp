// rv_cli: decode a RAW file and write a PPM preview. Desktop dev tool.
//   rv_cli input.RW2 output.ppm [exposure_ev|auto] [max_dim] [denoise 0..1] [preset index]
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "rawvert_core.h"

int main(int argc, char **argv) {
  if (argc < 3) {
    std::fprintf(stderr, "usage: %s input.raw output.ppm [ev|auto] [max_dim] [denoise]\n", argv[0]);
    return 2;
  }
  RVDecodeOptions opts{};
  opts.denoise = argc > 5 ? (float)std::atof(argv[5]) : 0.0f;
  char err[256] = {0};
  RVRaw *raw = rv_open_file(argv[1], &opts, err, sizeof err);
  if (!raw) {
    std::fprintf(stderr, "decode failed: %s\n", err);
    return 1;
  }
  RVInfo info;
  rv_get_info(raw, &info);
  std::printf("%s\n%s %s  %dx%d  ISO %d  1/%.0fs  f/%.1f\n", rv_version(), info.make, info.model,
              info.width, info.height, info.iso, info.shutter > 0 ? 1.0f / info.shutter : 0.0f,
              info.aperture);
  RVRenderParams prm{};
  float autoev = rv_auto_exposure(raw);
  prm.exposure_ev = (argc > 3 && std::strcmp(argv[3], "auto") != 0) ? (float)std::atof(argv[3]) : autoev;
  std::printf("auto exposure %.2f EV, using %.2f EV\n", autoev, prm.exposure_ev);
  int preset = argc > 6 ? std::atoi(argv[6]) : rv_preset_default();
  RVLook look_storage;
  const RVLook *look = rv_preset_look(preset, &look_storage) == 0 ? &look_storage : nullptr;
  std::printf("preset: %s\n", rv_preset_name(preset) ? rv_preset_name(preset) : "?");
  RVImage img{};
  if (rv_render(raw, &prm, look, argc > 4 ? std::atoi(argv[4]) : 0, &img) != 0) {
    std::fprintf(stderr, "render failed\n");
    return 1;
  }
  FILE *f = std::fopen(argv[2], "wb");
  if (!f) return 1;
  std::fprintf(f, "P6\n%d %d\n255\n", img.width, img.height);
  for (int i = 0; i < img.width * img.height; ++i) std::fwrite(img.rgba + i * 4, 1, 3, f);
  std::fclose(f);
  rv_free_image(&img);
  rv_close(raw);
  return 0;
}
