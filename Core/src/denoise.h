// denoise.h - internal: classical noise-adaptive wavelet denoiser.
#ifndef RAWVERT_DENOISE_H
#define RAWVERT_DENOISE_H

#include <vector>

namespace rv {

// Denoises an interleaved linear RGB float image in place.
// strength 0..1; 0.5 thresholds at the noise level measured in this image.
// The noise is measured per photo and per wavelet scale, so no camera
// calibration is needed. This is the classical baseline the ML model replaces.
void denoise_rgb(float *rgb, int w, int h, float strength);

// Noise sigma estimate for a plane (robust, from the finest wavelet scale).
// Exposed for tests.
float estimate_noise_sigma(const std::vector<float> &plane, int w, int h);

}  // namespace rv

#endif  // RAWVERT_DENOISE_H
