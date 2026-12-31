// vlm2_flash: how much each VLM-2 effect strobes, plain and with vlm2_tone's controls. vlm2_flash.py runs it.
//   vlm2_flash --firmware=F --effects=A-B [--nearest] [--speed=30] [--hold=1.5]
// Loud music with a hard beat (made here); the stick in 8 directions, each at 12 depths - half pushes bring out what
// neither the centre nor the rim shows.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <string>
#include <vector>
#include "vlm2_engine.h"

struct Count {   // a second with more than 3 flashes over 11 % of the picture or more
  static constexpr int N = 22 * 15;
  struct T { double ext = -1; int dir = 0; std::deque<double> at; } lum[N], red[N];
  double last[N];
  Count() { std::fill(last, last + N, -9.); }
  static double Lin(int v) { double c = v / 255.; return c <= .04045 ? c / 12.92 : std::pow((c + .055) / 1.055, 2.4); }
  static bool Add(T& a, double v, double step, double dark, double t) {
    while (!a.at.empty() && t - a.at.front() >= 1) a.at.pop_front();
    if (a.ext < 0) { a.ext = v; return false; }
    if (a.dir == 0) { if (std::fabs(v - a.ext) < step) return false; a.dir = v > a.ext ? 1 : -1; bool d = std::min(a.ext, v) < dark; a.ext = v; if (d) a.at.push_back(t); return d; }
    if ((v - a.ext) * a.dir > 0) { a.ext = v; return false; }
    if (std::fabs(v - a.ext) < step) return false;
    const bool d = std::min(a.ext, v) < dark;
    a.dir = -a.dir; a.ext = v;
    if (d) a.at.push_back(t);
    return d;
  }
  double Frame(const uint8_t* rgb, double t) {   // -> the part of the picture flashing too often now
    static double lin[256]; static bool init = false;
    if (!init) { for (int i = 0; i < 256; ++i) lin[i] = Lin(i); init = true; }
    int over = 0, now = 0;
    for (int i = 0; i < N; ++i) {
      double L = 0, R = 0;
      const int tx = i % 22 * 8, ty = i / 22 * 8;
      for (int y = 0; y < 8; ++y) for (int x = 0; x < 8; ++x) {
        const uint8_t* p = rgb + ((ty + y) * 176 + tx + x) * 3;
        const double r = lin[p[0]], g = lin[p[1]], b = lin[p[2]];
        L += .2126 * r + .7152 * g + .0722 * b;
        if (r + g + b > 0 && r / (r + g + b) >= .8) R += std::max(0., r - g - b);
      }
      const bool a = Add(lum[i], L / 64, .1, .8, t), b = Add(red[i], R / 64, 20. / 320, 9, t);
      if ((a && lum[i].at.size() > 6) || (b && red[i].at.size() > 6)) last[i] = t, ++now;
      if (t - last[i] < .12) ++over;
    }
    return now ? double(over) / N : 0;
  }
};

int main(int argc, char** argv) {
  std::string fw; int a = 0, b = 0, fields = 3; bool nearest = false; double hold = 1.5;
  for (int i = 1; i < argc; ++i) {
    if (!strncmp(argv[i], "--firmware=", 11)) fw = argv[i] + 11;
    else if (!strncmp(argv[i], "--effects=", 10)) sscanf(argv[i] + 10, "%d-%d", &a, &b);
    else if (!strcmp(argv[i], "--nearest")) nearest = true;
    else if (!strcmp(argv[i], "--speed=30")) fields = 2;
    else if (!strncmp(argv[i], "--hold=", 7)) hold = atof(argv[i] + 7);
  }
  // 137 a minute: a kick, a hat between, a bass and a chord, all but clipped
  std::vector<int16_t> pcm(48000 * 2 * 14);
  uint32_t rng = 1;
  const double beat = 60. / 137;
  for (size_t i = 0; i < pcm.size() / 2; ++i) {
    const double t = i / 48000., p = std::fmod(t, beat), q = std::fmod(t + beat / 2, beat), w = 6.283185307;
    rng = rng * 1664525 + 1013904223;
    double s = .9 * std::sin(w * (50 * p + 9 * (1 - std::exp(-p * 30)))) * std::exp(-p * 9);
    s += .35 * (int32_t(rng) / 2147483648.) * std::exp(-q * 30);
    s += .25 * std::sin(w * 55 * t) + .1 * std::sin(w * 220 * t) + .1 * std::sin(w * 330 * t);
    const double side = .12 * std::sin(w * 441 * t);
    pcm[i * 2] = int16_t(std::clamp(s + side, -1., 1.) * 32000);
    pcm[i * 2 + 1] = int16_t(std::clamp(s - side, -1., 1.) * 32000);
  }
  for (int e = a; e <= b; ++e) {
    vlm2::Engine eng; std::string err;
    if (!eng.Load(fw, err)) { fprintf(stderr, "%s\n", err.c_str()); return 1; }
    if (e >= eng.EffectCount()) break;
    eng.SetFrameFields(fields); eng.SetNearest(nearest); eng.SetShape(1); eng.SetEffect(e);
    const int W = eng.ViewW(), H = eng.ViewH();
    std::vector<uint8_t> rgb(size_t(W) * H * 3), sm(176 * 120 * 3);
    static const vlm2::Tone tones[] = {{}, {.5f, 1, 0}, {0, 1, 0}, {1, .7f, 0}, {1, .55f, 0}, {1, .4f, 0}, {1, 1, .5f}, {1, 1, 1}, {.5f, .7f, .75f}};
    constexpr int kT = 9;
    std::vector<Count> count(kT);
    std::vector<uint8_t> out(sm.size());
    int f = 0, frames = 0, bad[kT] = {}, centre = 0;
    for (int s = 0; s <= 96; ++s) {
      const int dir = (s - 1) / 12, r = s ? (s - 1) % 12 + 1 : 0;   // (0: the centre, first)
      const double an = dir * 0.785398, m = r / 12. * 127;
      eng.SetStick(int(std::lround(std::cos(an) * m)), int(std::lround(std::sin(an) * m)));
      for (int n = 0; n < int((s ? hold : 6) * 60); ++n, ++f) {
        eng.Push(&pcm[size_t(f % (14 * 60)) * 800 * 2], 800);
        if (!eng.Field()) continue;
        eng.PictureRgb(rgb.data());
        const int z = W / 176;
        for (int y = 0; y < 120; ++y) for (int x = 0; x < 176; ++x) for (int c = 0; c < 3; ++c) {
          int v = 0;
          for (int j = 0; j < z; ++j) for (int i = 0; i < z; ++i) v += rgb[(size_t(y * z + j) * W + x * z + i) * 3 + c];
          sm[(y * 176 + x) * 3 + c] = uint8_t(v / (z * z));
        }
        ++frames;
        for (int t = 0; t < kT; ++t) {
          for (int y = 0; y < 120; ++y) for (int x = 0; x < 176; ++x) {
            const uint8_t* p = &sm[(y * 176 + x) * 3];
            float c[3] = {p[0] / 255.f, p[1] / 255.f, p[2] / 255.f};
            tones[t].Apply(c, .299f * c[0] + .587f * c[1] + .114f * c[2], (x + .5f) / 176, (y + .5f) / 120);
            for (int i = 0; i < 3; ++i) out[(y * 176 + x) * 3 + i] = uint8_t(std::clamp(c[i], 0.f, 1.f) * 255 + .5f);
          }
          if (count[t].Frame(out.data(), f / 60.) >= .11) ++bad[t], centre += !t && !s;
        }
      }
    }
    printf("%d %d %d", e, frames, centre);
    for (int b : bad) printf(" %d", b);
    printf("\n"); fflush(stdout);
  }
}
