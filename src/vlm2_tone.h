// vlm2_tone.h - VLM-2's picture made easier on the eyes, as the viewer likes it (2026-12-30): less colour, less light, the
// edges dark. Each picture by itself, as it is shown: nothing fed back changes, nothing lags. (A guard that held the
// picture back from flashing was tried first and dropped: it froze and blurred the effects.) The HD picture's is
// shaders/vlm2_rgba.comp.hlsl, the same sums.
#pragma once
#include <algorithm>
#include <cmath>

namespace vlm2 {

struct Tone {
  float colour = 1;     // 0 = grey
  float bright = 1;
  float vignette = 0;   // how dark the corners get, 0 - 1
  bool operator==(const Tone&) const = default;
  bool Plain() const { return *this == Tone(); }
  // rgb 0 - 1, y = its luma (the player's own Y); u, v = where in the picture, 0 - 1.
  void Apply(float rgb[3], float y, float u, float v) const {
    const float dx = u * 2 - 1, dy = v * 2 - 1;
    const float s = std::clamp((std::sqrt(dx * dx + dy * dy) - 0.3f) / 0.9f, 0.f, 1.f);
    const float k = bright * (1 - vignette * s * s * (3 - 2 * s));
    for (int i = 0; i < 3; ++i) rgb[i] = (y + (rgb[i] - y) * colour) * k;
  }
};

}  // namespace vlm2
