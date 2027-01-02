// VLM-2 native at any resolution - see vlm2_hd.h.
#include "vlm2_hd.h"

#include "vlm2_gpu.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <complex>
#include <cstdio>
#if defined(__aarch64__) || defined(_M_ARM64)
#include "sse2neon.h"   // (the macOS port on Apple silicon: SSE2 as NEON; third_party/sse2neon, MIT)
#else
#include <emmintrin.h>
#endif
#include <cstdlib>
#include <cstring>

namespace vlm2 {

HdPx HdLoad(uint32_t w) {
  HdPx p;
  p.c[0] = float((w >> 24) << 6);
  p.c[1] = float((int32_t((w >> 16) & 0xFF) - 128) * 64);
  p.c[2] = float((int32_t((w >> 8) & 0xFF) - 128) * 64);
  p.pad = 0;
  return p;
}

// ---- the pool
HdPool::HdPool(int threads) {
  if (threads <= 0) threads = std::clamp(int(std::thread::hardware_concurrency()) - 1, 1, 12);
  if (const char* e = std::getenv("VLM2_HD_THREADS")) threads = std::max(1, std::atoi(e));
  for (int i = 1; i < threads; ++i) workers_.emplace_back([this] { Work(); });
}

HdPool::~HdPool() {
  {
    std::lock_guard<std::mutex> lk(mu_);
    quit_ = true;
  }
  go_.notify_all();
  for (auto& t : workers_) t.join();
}

void HdPool::Drain() {
  for (;;) {
    const int i = next_.fetch_add(1);
    if (i >= n_) break;
    (*fn_)(i);
  }
}

void HdPool::Work() {
  uint64_t seen = 0;
  for (;;) {
    std::unique_lock<std::mutex> lk(mu_);
    go_.wait(lk, [&] { return quit_ || gen_ != seen; });
    if (quit_) return;
    seen = gen_;
    lk.unlock();
    Drain();
    lk.lock();
    if (--busy_ == 0) done_.notify_one();
  }
}

void HdPool::Run(int n, const std::function<void(int)>& fn) {
  if (workers_.empty() || n <= 1) {
    for (int i = 0; i < n; ++i) fn(i);
    return;
  }
  {
    std::lock_guard<std::mutex> lk(mu_);
    fn_ = &fn;
    n_ = n;
    next_ = 0;
    busy_ = int(workers_.size());
    ++gen_;
  }
  go_.notify_all();
  Drain();
  std::unique_lock<std::mutex> lk(mu_);
  done_.wait(lk, [&] { return busy_ == 0; });
  fn_ = nullptr;
}

// ---- the canvas
namespace {
constexpr float kViewL = -0.5f, kViewT = -0.5f;

inline float Clamp(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
// floor without a library call (no SSE4.1 assumed); |v| < 2^31 (2^63 for the double)
inline float Fl(float v) {
  const float t = float(int32_t(v));
  return t > v ? t - 1.f : t;
}
inline double FlD(double v) {
  const double t = double(int64_t(v));
  return t > v ? t - 1.0 : t;
}

// A pixel in one SSE register (Y, Cr, Cb, -).
using V = __m128;
inline V Ld(const HdPx& p) { return _mm_loadu_ps(p.c); }
inline V Set1(float v) { return _mm_set1_ps(v); }
inline V Mix(V a, V b, V t) { return _mm_add_ps(a, _mm_mul_ps(_mm_sub_ps(b, a), t)); }  // a + (b - a) * t
inline V FloorV(V v) {
  const V t = _mm_cvtepi32_ps(_mm_cvttps_epi32(v));
  return _mm_sub_ps(t, _mm_and_ps(_mm_cmpgt_ps(t, v), _mm_set1_ps(1.f)));
}
// Stored as the N501 stores: 8 bits a component, rounded down (the pixel registers' >> 6). Not a detail: every
// frame's round-down darkens the trails and pulls the colour toward green, and the effects were tuned on it.
// In sub-steps only the one that completes an N501 frame rounds (once a frame, as there).
inline void PutQ(HdPx& d, V v, bool round) {
  const V lo = _mm_setr_ps(0.f, -8192.f, -8192.f, 0.f), hi = _mm_setr_ps(16320.f, 8128.f, 8128.f, 0.f);
  if (round) v = _mm_mul_ps(FloorV(_mm_mul_ps(v, _mm_set1_ps(1.f / 64))), _mm_set1_ps(64.f));
  _mm_storeu_ps(d.c, _mm_min_ps(_mm_max_ps(v, lo), hi));
}
}  // namespace

// Layer 1.2's texture coordinates along a row or column: a i + da i (i - 1) / 2 (the N501's quadratic steps) over
// the pixels it drew, [lo, hi]; beyond them (a wider canvas) straight on with the slope at the edge. The quadratic
// carried on bends harder and harder: the texture repeated ever faster toward the sides, a strobing kaleidoscope at
// the edges of widescreen (effect 52), nothing the N501 ever drew.
inline double TexPoly(double i, double lo, double hi, double a, double da) {
  const double c = i < lo ? lo : i > hi ? hi : i;
  return a * c + da * c * (c - 1) * 0.5 + (a + da * (c - 0.5)) * (i - c);
}

// A line as the N501 places it: the top end first, its colour the base; the colour's position along the longer axis
// from the bottom end (Canvas::Draw and Encode).
struct LineGeom {
  double x0, y0, x1, y1, pen, ox, fx, fy, k;
  HdPx base, delta;
};
LineGeom LineSetup(const HdLine& l) {
  LineGeom f;
  const bool sw = l.by < l.ay;
  f.x0 = sw ? l.bx : l.ax; f.y0 = sw ? l.by : l.ay; f.x1 = sw ? l.ax : l.bx; f.y1 = sw ? l.ay : l.by;
  f.pen = l.pen;
  f.k = l.k;
  const HdPx &b = sw ? l.cb : l.ca, &e = sw ? l.ca : l.cb;
  f.base = b;
  for (int k = 0; k < 3; ++k) f.delta.c[k] = e.c[k] - b.c[k];
  f.delta.pad = e.pad - b.pad;
  double sdy = f.y1 - f.y0, sdx = f.x1 - f.x0;
  if (sdy < 1.0 / 256) sdy = 1.0 / 256;
  if (std::abs(sdx) < 1.0 / 256) sdx = 1.0 / 256;
  const bool across = !(sdy > std::abs(sdx));
  const double span = std::floor(across ? std::abs(sdx) : sdy) + 1 + 2 * f.pen;
  f.ox = sdx < 0 ? -f.pen : f.pen;
  f.fx = across ? 1 / span : 0;
  f.fy = across ? 0 : 1 / span;
  return f;
}

struct HdRenderer::Canvas {
  float view_r, buf_extra;           // the view's right edge; the player's buffer reaches this far past it (180 / 360 wide)
  int w, h, r0, r1;                  // size; the rows this band draws
  float L, T, R, B, sx, sy;          // edges in view coordinates, view units per canvas pixel
  float isx, isy;                    // canvas pixels per view unit
  const HdPx* src;                   // the previous frame
  HdPx* dst;
  bool diffuse;                      // soften as the N501's bilinear samples do (Diffused)
  float own_x, own_y;                // the spread our own bilinear sample gives already (view pixels^2)
  HdPx black;
  const HdList* list;                // the commands' textures, tables, sub-step factors
  bool round;                        // store as the N501 does (rounded down to 8 bits)
  bool nearest;                      // no bilinear filter (SetNearest)

  void Put(HdPx& d, V v) const { PutQ(d, v, round); }

  float X(int px) const { return L + (float(px) + 0.5f) * sx; }
  float Y(int py) const { return T + (float(py) + 0.5f) * sy; }
  // The canvas pixels whose centres lie in [e0, e1).
  void Cols(double e0, double e1, int& a, int& b) const {
    a = int(std::max(0.0, std::ceil((e0 - L) / sx - 0.5)));
    b = int(std::min(double(w), std::ceil((e1 - L) / sx - 0.5)));
  }
  void Rows(double e0, double e1, int& a, int& b) const {
    a = int(std::max(double(r0), std::ceil((e0 - T) / sy - 0.5)));
    b = int(std::min(double(r1), std::ceil((e1 - T) / sy - 0.5)));
  }
  // An area on this canvas: stretched or moved out to a wider canvas's edges (see HdArea).
  HdArea Fit(HdArea a) const {
    if ((a.edges & 3) == 3) { a.x0 = std::min(a.x0, L); a.x1 = std::max(a.x1, R); }
    else if (a.edges & 1) { const float s = L - kViewL; a.x0 += s; a.x1 += s; }
    else if (a.edges & 2) { const float s = R - view_r; a.x0 += s; a.x1 += s; }
    if ((a.edges & 12) == 12) { a.y0 = std::min(a.y0, T); a.y1 = std::max(a.y1, B); }
    return a;
  }
  // The previous frame at view coordinates (x, y), bilinear; `out` beyond the canvas (null: the canvas's edge
  // continued). SampleAt takes canvas pixel coordinates.
  V Sample(float x, float y, const HdPx* out) const {
    const float iu = (x - L) * isx - 0.5f, iv = (y - T) * isy - 0.5f;
    return nearest ? SampleAt(Fl(iu + 0.5f), Fl(iv + 0.5f), out) : SampleAt(iu, iv, out);
  }
  V SampleAt(float fx, float fy, const HdPx* out) const {
    const float flx = Fl(fx), fly = Fl(fy);
    const int x0 = int(flx), y0 = int(fly);
    const HdPx *p00, *p10, *p01, *p11;
    if (x0 >= 0 && y0 >= 0 && x0 + 1 < w && y0 + 1 < h) {
      p00 = src + size_t(y0) * w + x0;
      p10 = p00 + 1;
      p01 = p00 + w;
      p11 = p01 + 1;
    } else {
      auto at = [&](int x, int y) {
        if (!out) return src + size_t(std::clamp(y, 0, h - 1)) * w + std::clamp(x, 0, w - 1);
        return x >= 0 && y >= 0 && x < w && y < h ? src + size_t(y) * w + x : out;
      };
      p00 = at(x0, y0); p10 = at(x0 + 1, y0); p01 = at(x0, y0 + 1); p11 = at(x0 + 1, y0 + 1);
    }
    const V ax = Set1(fx - flx);
    return Mix(Mix(Ld(*p00), Ld(*p10), ax), Mix(Ld(*p01), Ld(*p11), ax), Set1(fy - fly));
  }

  // The previous frame at source (su, sv) for output (x, y), blurred as the N501's own bilinear sample blurs it:
  // there the fraction is frac(source - output) (output pixels sit on whole coordinates), and a bilinear sample at
  // fraction f spreads the picture by a variance of f (1 - f) a step. Here: four taps spread by that much (less what
  // our own bilinear sample spreads), so the trails soften and glow as on the N501 - but no grid.
  // In a preview a fraction 1 / steps of the way, the pattern is the whole frame's (steps times this move) and it
  // softens by that fraction.
  // Without the filter the player's pixels each come from a whole number of pixels away: here the same moves, of our
  // finer picture (in a preview, their fraction).
  V Diffused(float su, float sv, float x, float y, const HdPx* out, float steps = 1) const {
    if (nearest) return Sample(x + Fl((su - x) * steps + 0.5f) / steps, y + Fl((sv - y) * steps + 0.5f) / steps, out);
    const float iu = (su - L) * isx - 0.5f, iv = (sv - T) * isy - 0.5f;
    if (!diffuse) return SampleAt(iu, iv, out);
    const float share = 1.f / steps;
    auto spread = [&](float d, float own) {
      d *= steps;
      const float f = d - Fl(d), v = f * (1 - f) * share - own;
      return v > 0 ? std::sqrt(v) : 0.f;
    };
    const float du = spread(su - x, own_x) * isx, dv = spread(sv - y, own_y) * isy;
    if (du == 0 && dv == 0) return SampleAt(iu, iv, out);
    const V a = _mm_add_ps(SampleAt(iu - du, iv - dv, out), SampleAt(iu + du, iv - dv, out));
    const V b = _mm_add_ps(SampleAt(iu - du, iv + dv, out), SampleAt(iu + du, iv + dv, out));
    return _mm_mul_ps(_mm_add_ps(a, b), Set1(0.25f));
  }

  // The feedback's buffer test: a source outside [ul, ur) x [vt, vb) (before the record's shift) takes the edge
  // colour, as on the N501 - in 4:3. On a wider canvas no test: a source past it continues the picture's edge (as a
  // read past the canvas always does). There the canvas's far corners are 159 view pixels from the centre (4:3: 106),
  // so a zoom with a turn pulls them from far beyond the N501's 120 rows: big wedges of the edge colour, fed back and
  // turned each frame - dark blades sweeping out from the edges (effect 52: x 1.32 and 17 deg a frame), where the
  // N501 blacks out only a few corner pixels.
  bool Wide() const { return R - L > view_r - kViewL + 0.5f; }
  void Inside(const HdFeedback& f, float& ul, float& ur, float& vt, float& vb) const {
    if (Wide()) {
      ul = vt = -1e30f;
      ur = vb = 1e30f;
      return;
    }
    ul = L - float(f.shx); ur = R + buf_extra - float(f.shx); vt = T - float(f.shy); vb = B - float(f.shy);
  }

  void Draw(const HdFeedback& f) const {
    const HdArea a = Fit(f.area);
    int x0, x1, y0, y1;
    Cols(a.x0, a.x1, x0, x1);
    Rows(a.y0, a.y1, y0, y1);
    float ul, ur, vt, vb;
    Inside(f, ul, ur, vt, vb);
    const V fade = Ld(f.fade), edge = Ld(f.edge), decay = Set1(f.decay);
    for (int py = y0; py < y1; ++py) {
      const double y = Y(py), xa = X(x0);
      // source at the row's first pixel, and its steps a canvas pixel across (view units)
      const float u0 = float(f.u0 + (xa - f.ox) * f.dux + (y - f.oy) * f.duy);
      const float v0 = float(f.v0 + (xa - f.ox) * f.dvx + (y - f.oy) * f.dvy);
      const float su = float(f.dux * sx), sv = float(f.dvx * sx), yf = float(y);
      HdPx* d = dst + size_t(py) * w;
      for (int px = x0; px < x1; ++px) {
        const float i = float(px - x0), x = float(xa) + i * sx;
        const float u = u0 + i * su, v = v0 + i * sv;
        // the N501 tests the source against its buffer before the record's shift moves it (beyond: the edge
        // colour); a read past the canvas finds what's at its edge (the N501's buffer is 180 wide: its border
        // bars reach past the view, which is what a zoom out pulls in)
        const bool in = u >= ul && u < ur && v >= vt && v < vb;
        Put(d[px], Mix(fade, in ? Diffused(u, v, x, yf, nullptr, f.steps) : edge, decay));
      }
    }
  }

  void Draw(const HdWarp& f) const {
    const HdArea a = Fit(f.area);
    int x0, x1, y0, y1;
    Cols(a.x0, a.x1, x0, x1);
    Rows(a.y0, a.y1, y0, y1);
    auto table = [&](double ph) {  // ph in entries, wrapping at 64
      const double fl = FlD(ph);
      const int i = int(int64_t(fl) & 63);
      const float t = float(ph - fl);
      const HdTable& tb = list->tables[f.table];
      return (tb[i] + (tb[(i + 1) & 63] - tb[i]) * t) * f.amp;
    };
    const V colour = Ld(f.colour), k = Set1(f.k);
    for (int py = y0; py < y1; ++py) {
      const double y = Y(py), q = f.q0 + f.dq * y;
      HdPx* d = dst + size_t(py) * w;
      for (int px = x0; px < x1; ++px) {
        const double x = X(px), p = f.p0 + f.dp * x;
        const V s = Diffused(float(x + table(p)), float(y + table(p + q)), float(x), float(y), &black, f.steps);
        Put(d[px], Mix(s, colour, k));
      }
    }
  }

  void Draw(const HdCopy& f) const {
    const HdArea a = Fit(f.area);
    int x0, x1, y0, y1;
    Cols(a.x0, a.x1, x0, x1);
    Rows(a.y0, a.y1, y0, y1);
    const V colour = Ld(f.colour), k = Set1(f.k);
    for (int py = y0; py < y1; ++py) {
      HdPx* d = dst + size_t(py) * w;
      const float y = Y(py) + f.dy;
      for (int px = x0; px < x1; ++px) Put(d[px], Mix(colour, Sample(X(px) + f.dx, y, &black), k));
    }
  }

  void Draw(const HdTexture& f) const {
    const HdArea a = Fit(f.area);
    int x0, x1, y0, y1;
    Cols(a.x0, a.x1, x0, x1);
    Rows(a.y0, a.y1, y0, y1);
    constexpr double kTexel = 1.0 / 65536;
    // the N501's own pixels (centres) in i / r
    const double ilo = f.area.x0 + 0.5 - f.ox, ihi = f.area.x1 - 0.5 - f.ox;
    const double rlo = f.area.y0 + 0.5 - f.oy, rhi = f.area.y1 - 0.5 - f.oy;
    for (int py = y0; py < y1; ++py) {
      const double r = Y(py) - f.oy;
      const double ur = f.u0 + TexPoly(r, rlo, rhi, f.ra, f.rda), vr = f.v0 + TexPoly(r, rlo, rhi, f.rb, f.rdb);
      HdPx* d = dst + size_t(py) * w;
      for (int px = x0; px < x1; ++px) {
        const double i = X(px) - f.ox;
        const double u = (ur + TexPoly(i, ilo, ihi, f.a, f.da)) * kTexel;
        const double v = (vr + TexPoly(i, ilo, ihi, f.b, f.db)) * kTexel;
        const double fu = FlD(u), fv = FlD(v);
        const int tu = int(int64_t(fu) & 15), tv = int(int64_t(fv) & 15), tu1 = (tu + 1) & 15, tv1 = (tv + 1) & 15;
        const double tx_u = nearest ? (u - fu >= 0.5) : u - fu, tx_v = nearest ? (v - fv >= 0.5) : v - fv;
        const V au = Set1(float(tx_u));
        const HdTex& tx = list->textures[f.tex];
        const V t = Mix(Mix(Ld(tx[size_t(tv * 16 + tu)]), Ld(tx[size_t(tv * 16 + tu1)]), au),
                        Mix(Ld(tx[size_t(tv1 * 16 + tu)]), Ld(tx[size_t(tv1 * 16 + tu1)]), au), Set1(float(tx_v)));
        // keyed by its own brightness (the texels' fourth lane)
        Put(d[px], Mix(Ld(d[px]), t, _mm_shuffle_ps(t, t, 0xFF)));
      }
    }
  }

  void Draw(const HdFill& f) const {
    const HdArea a = Fit(f.area);
    int x0, x1, y0, y1;
    Cols(a.x0, a.x1, x0, x1);
    Rows(a.y0, a.y1, y0, y1);
    const V colour = Ld(f.colour);
    for (int py = y0; py < y1; ++py) {
      HdPx* d = dst + size_t(py) * w;
      for (int px = x0; px < x1; ++px) Put(d[px], colour);
    }
  }

  void Draw(const HdLine& l) const {
    const LineGeom f = LineSetup(l);
    const V base = Ld(f.base), delta = Ld(f.delta);
    int x0, x1, y0, y1;
    Cols(std::min(f.x0, f.x1) - f.pen, std::max(f.x0, f.x1) + f.pen, x0, x1);
    Rows(std::min(f.y0, f.y1) - f.pen, std::max(f.y0, f.y1) + f.pen, y0, y1);
    if (x0 >= x1 || y0 >= y1) return;
    const double dx = f.x1 - f.x0, dy = f.y1 - f.y0, len2 = dx * dx + dy * dy;
    const double il2 = len2 > 1e-12 ? 1.0 / len2 : 0, il = len2 > 1e-12 ? 1.0 / std::sqrt(len2) : 0;
    const double pen2 = f.pen * f.pen;
    for (int py = y0; py < y1; ++py) {
      const double y = Y(py), ry = y - f.y0;
      HdPx* d = dst + size_t(py) * w;
      for (int px = x0; px < x1; ++px) {
        const double x = X(px), rx = x - f.x0;
        const double t = (rx * dx + ry * dy) * il2;
        double dist;
        if (t <= 0) {
          const double q = rx * rx + ry * ry;
          if (q > pen2) continue;
          dist = std::sqrt(q);
        } else if (t >= 1) {
          const double ex = x - f.x1, ey = y - f.y1, q = ex * ex + ey * ey;
          if (q > pen2) continue;
          dist = std::sqrt(q);
        } else {
          dist = std::abs(rx * dy - ry * dx) * il;
          if (dist > f.pen) continue;
        }
        // the colour along the span; the fourth lane (alpha) as the N501's 16-bit register holds it
        const float s = float(f.fx * std::abs(f.x1 - x + f.ox) + f.fy * std::abs(f.y1 - y + f.pen));
        const V c = _mm_add_ps(base, _mm_mul_ps(delta, Set1(s)));
        const float a4 = float(uint16_t(int32_t(std::lround(_mm_cvtss_f32(_mm_shuffle_ps(c, c, 0xFF))))));
        const float alpha = float(f.k * a4 * (f.pen - dist));
        Put(d[px], Mix(Ld(d[px]), c, Set1(alpha)));
      }
    }
  }

  void Draw(const HdDisc& f) const {
    if (f.rr <= 0) return;
    const double r = std::sqrt(f.rr), cy = f.cy - 1;
    int x0, x1, y0, y1;
    Cols(f.cx - r, f.cx + r, x0, x1);
    Rows(cy - r, cy + r, y0, y1);
    const V colour = Ld(f.colour);
    const float rr = float(f.rr), kk = float(f.kk), cx = float(f.cx);
    for (int py = y0; py < y1; ++py) {
      const float dy = float(Y(py) - cy), left = rr - dy * dy;
      HdPx* d = dst + size_t(py) * w;
      for (int px = x0; px < x1; ++px) {
        const float dx = X(px) - cx, v = left - dx * dx;
        if (v <= 0) continue;
        Put(d[px], Mix(colour, Ld(d[px]), Set1(1.f - kk * v)));
      }
    }
  }

  // ---- each command as the GPU's shader takes it (vlm2_gpu.h, src/shaders/vlm2_replay.comp.hlsl): the same pixel
  // ranges and numbers as Draw above; false = it draws nothing
  static void Set(float* p, double a, double b = 0, double c = 0, double d = 0) {
    p[0] = float(a); p[1] = float(b); p[2] = float(c); p[3] = float(d);
  }
  static void Set(float* p, const HdPx& c) { memcpy(p, &c, sizeof c); }
  static double Wrap(double v, double period) { return v - period * std::floor(v / period); }
  bool Range(HdGpuCmd& g, int kind, int x0, int x1, int y0, int y1) const {
    if (x0 >= x1 || y0 >= y1) return false;
    g.h[0] = uint32_t(kind);
    g.h[1] = uint32_t(x0) | uint32_t(x1) << 16;
    g.h[2] = uint32_t(y0) | uint32_t(y1) << 16;
    g.h[3] = 0;
    return true;
  }
  bool AreaRange(HdGpuCmd& g, int kind, const HdArea& area) const {
    const HdArea a = Fit(area);
    int x0, x1, y0, y1;
    Cols(a.x0, a.x1, x0, x1);
    Rows(a.y0, a.y1, y0, y1);
    return Range(g, kind, x0, x1, y0, y1);
  }
  bool Encode(const HdFeedback& f, HdGpuCmd& g) const {
    if (!AreaRange(g, 0, f.area)) return false;
    const double xa = X(int(g.h[1] & 0xFFFF));
    // u at the area's first column, row y = p0.x + y p0.y; then p0.z a pixel across (v: p0.w, p1.x, p1.y)
    Set(g.p[0], f.u0 + (xa - f.ox) * f.dux - f.oy * f.duy, f.duy, float(f.dux * sx),
        f.v0 + (xa - f.ox) * f.dvx - f.oy * f.dvy);
    Set(g.p[1], f.dvy, float(f.dvx * sx), f.decay, f.steps);
    float ul, ur, vt, vb;
    Inside(f, ul, ur, vt, vb);
    Set(g.p[2], ul, ur, vt, vb);
    Set(g.p[3], f.fade);
    Set(g.p[4], f.edge);
    return true;
  }
  bool Encode(const HdWarp& f, HdGpuCmd& g) const {
    if (!AreaRange(g, 1, f.area)) return false;
    g.h[3] = f.table;
    Set(g.p[0], Wrap(f.p0, 64), f.dp, Wrap(f.q0, 64), f.dq);
    Set(g.p[1], f.colour.c[0], f.colour.c[1], f.colour.c[2], f.k);
    Set(g.p[2], f.amp, f.steps);
    return true;
  }
  bool Encode(const HdCopy& f, HdGpuCmd& g) const {
    if (!AreaRange(g, 2, f.area)) return false;
    Set(g.p[0], f.dx, f.dy, f.k);
    Set(g.p[1], f.colour);
    return true;
  }
  bool Encode(const HdTexture& f, HdGpuCmd& g) const {
    if (!AreaRange(g, 3, f.area)) return false;
    g.h[3] = f.tex;
    constexpr double kT = 1.0 / 65536;  // texels
    Set(g.p[0], f.ox, f.oy, Wrap(f.u0 * kT, 16), Wrap(f.v0 * kT, 16));
    Set(g.p[1], f.a * kT, f.b * kT, f.da * kT, f.db * kT);
    Set(g.p[2], f.ra * kT, f.rb * kT, f.rda * kT, f.rdb * kT);
    Set(g.p[3], f.area.x0 + 0.5 - f.ox, f.area.x1 - 0.5 - f.ox, f.area.y0 + 0.5 - f.oy, f.area.y1 - 0.5 - f.oy);
    return true;
  }
  bool Encode(const HdFill& f, HdGpuCmd& g) const {
    if (!AreaRange(g, 4, f.area)) return false;
    Set(g.p[0], f.colour);
    return true;
  }
  bool Encode(const HdLine& l, HdGpuCmd& g) const {
    const LineGeom f = LineSetup(l);
    int x0, x1, y0, y1;
    Cols(std::min(f.x0, f.x1) - f.pen, std::max(f.x0, f.x1) + f.pen, x0, x1);
    Rows(std::min(f.y0, f.y1) - f.pen, std::max(f.y0, f.y1) + f.pen, y0, y1);
    if (!Range(g, 5, x0, x1, y0, y1)) return false;
    const double dx = f.x1 - f.x0, dy = f.y1 - f.y0, len2 = dx * dx + dy * dy;
    Set(g.p[0], f.x0, f.y0, f.x1, f.y1);
    Set(g.p[1], f.pen, f.ox, f.fx, f.fy);
    Set(g.p[2], f.k, len2 > 1e-12 ? 1.0 / len2 : 0, len2 > 1e-12 ? 1.0 / std::sqrt(len2) : 0, f.pen * f.pen);
    Set(g.p[3], f.base);
    Set(g.p[4], f.delta);
    return true;
  }
  bool Encode(const HdDisc& f, HdGpuCmd& g) const {
    if (f.rr <= 0) return false;
    const double r = std::sqrt(f.rr), cy = f.cy - 1;
    int x0, x1, y0, y1;
    Cols(f.cx - r, f.cx + r, x0, x1);
    Rows(cy - r, cy + r, y0, y1);
    if (!Range(g, 6, x0, x1, y0, y1)) return false;
    Set(g.p[0], f.cx, cy, f.rr, f.kk);
    Set(g.p[1], f.colour);
    return true;
  }
};

void HdRenderer::Configure(int w, int h, double aspect) {
  w = std::max(w, 16);
  h = std::max(h, 16);
  aspect = std::clamp(aspect, 4.0 / 3.0, 4.0);
  if (w == w_ && h == h_ && aspect == aspect_) return;
  std::vector<HdPx> old;
  if (gpu_) gpu_->Download(viewing_ ? 3 : shown_, old);
  else old = viewing_ ? view_ : fb_[shown_];
  const int ow = w_, oh = h_;
  const float ol = left_, oright = right_;
  w_ = w;
  h_ = h;
  aspect_ = aspect;
  const float view_r = float(view_w_) - 0.5f, view_b = float(view_h_) - 0.5f;
  // the view (176 x 120, or 352 x 240) is shown 4:3; a wider display reaches out on both sides about its centre
  const double across = view_w_ * aspect / (4.0 / 3.0), mid = (kViewL + view_r) * 0.5;
  left_ = float(mid - across * 0.5);
  right_ = float(mid + across * 0.5);
  const HdPx black = HdLoad(0x10808000);
  std::vector<HdPx> pic(size_t(w) * h, black);
  if (ow > 0 && oh > 0 && old.size() == size_t(ow) * oh) {  // the picture so far, at the new size (no black flash)
    const float sx = (right_ - left_) / float(w), sy = (view_b - kViewT) / float(h);
    const float osx = (oright - ol) / float(ow), osy = (view_b - kViewT) / float(oh);
    pool_.Run(std::min(h, pool_.Threads() * 2), [&](int b) {
      const int bands = std::min(h, pool_.Threads() * 2);
      for (int y = h * b / bands; y < h * (b + 1) / bands; ++y) {
        const float fy = Clamp((kViewT + (float(y) + 0.5f) * sy - kViewT) / osy - 0.5f, 0.f, float(oh - 1));
        const int y0 = std::min(int(fy), oh - 2 < 0 ? 0 : oh - 2);
        const float ay = fy - float(y0);
        for (int x = 0; x < w; ++x) {
          const float fx = Clamp((left_ + (float(x) + 0.5f) * sx - ol) / osx - 0.5f, 0.f, float(ow - 1));
          const int x0 = std::min(int(fx), ow - 2 < 0 ? 0 : ow - 2);
          const V ax = Set1(fx - float(x0));
          const HdPx* p = &old[size_t(y0) * ow + x0];
          const V v = Mix(Mix(Ld(p[0]), Ld(p[1]), ax), Mix(Ld(p[ow]), Ld(p[ow + 1]), ax), Set1(ay));
          PutQ(pic[size_t(y) * w + x], v, true);
        }
      }
    });
  }
  if (gpu_ && !gpu_->Resize(w, h, pic)) {
    fprintf(stderr, "vlm2 hd: GPU canvases %d x %d: %s - drawing on the CPU\n", w, h, HdGpu::Error());
    gpu_.reset();
  }
  if (gpu_) for (auto& f : fb_) f.clear();
  else for (auto& f : fb_) f = pic;
  view_.clear();
  gpu_view_ = false;
  viewing_ = false;
  shown_ = 0;
}

void HdRenderer::SetView(int w, int h) {
  if (w == view_w_ && h == view_h_) return;
  view_w_ = w;
  view_h_ = h;
  const int cw = w_, ch = h_;
  const double aspect = aspect_;
  w_ = h_ = 0;   // (made again at the next Configure, from black)
  if (cw) Configure(cw, ch, aspect);
}

HdRenderer::HdRenderer() = default;
HdRenderer::~HdRenderer() = default;

void HdRenderer::DropGpu() { gpu_.reset(); }

bool HdRenderer::UseGpu(SDL_GPUDevice* dev) {
  std::unique_ptr<HdGpu> g(HdGpu::Create(dev));
  if (!g) {
    fprintf(stderr, "vlm2 hd: no GPU renderer (%s) - drawing on the CPU\n", HdGpu::Error());
    return false;
  }
  if (w_ && !g->Resize(w_, h_, viewing_ ? view_ : fb_[shown_])) {
    fprintf(stderr, "vlm2 hd: GPU canvases: %s - drawing on the CPU\n", HdGpu::Error());
    return false;
  }
  gpu_ = std::move(g);
  for (auto& f : fb_) f.clear();
  view_.clear();
  gpu_view_ = viewing_ = false;
  shown_ = 0;
  return true;
}

SDL_GPUTexture* HdRenderer::GpuPicture() {
  return gpu_ && w_ ? gpu_->Picture(viewing_ ? 3 : shown_, tone_) : nullptr;
}

void HdRenderer::Finish() {
  if (gpu_) gpu_->Finish();
}

void HdRenderer::Floats(std::vector<HdPx>& out) {
  if (gpu_) gpu_->Download(viewing_ ? 3 : shown_, out);
  else out = viewing_ ? view_ : fb_[shown_];
}

void HdRenderer::Render(const HdList& list) {
  if (!w_) return;
  const int dst = (shown_ + 1) % 3;
  Replay(list, shown_, dst, true);
  shown_ = dst;
  viewing_ = false;
}

void HdRenderer::Replay(const HdList& list, int src_i, int dst_i, bool round) {
  const float view_r = float(view_w_) - 0.5f, view_b = float(view_h_) - 0.5f, extra = float(view_w_) / 44;
  const float sx = (right_ - left_) / float(w_), sy = (view_b - kViewT) / float(h_);
  if (gpu_) {
    const Canvas c{view_r, extra, w_, h_, 0, h_, left_, kViewT, right_, view_b, sx, sy, 1.f / sx, 1.f / sy, nullptr, nullptr,
                   diffuse_, sx * sx / 6, sy * sy / 6, HdLoad(0x10808000), &list, round, nearest_};
    HdGpu::Job job;
    const uint32_t tx = uint32_t((w_ + kGpuTile - 1) / kGpuTile), ty = uint32_t((h_ + kGpuTile - 1) / kGpuTile);
    job.u = {c.L, c.T, c.sx, c.sy, c.isx, c.isy, c.own_x, c.own_y, uint32_t(w_), uint32_t(h_), tx, round ? 1u : 0u,
             diffuse_ ? 1u : 0u, nearest_ ? 1u : 0u, {}, {c.black.c[0], c.black.c[1], c.black.c[2], c.black.pad}};
    job.cmds.reserve(list.cmds.size());
    for (const HdCmd& cmd : list.cmds) {
      HdGpuCmd g{};
      if (std::visit([&](const auto& k) { return c.Encode(k, g); }, cmd)) job.cmds.push_back(g);
    }
    // per tile, the commands that reach it, in order: of a line or a disc only the tiles along it, not its whole box
    job.tile_off.assign(size_t(tx) * ty + 1, 0);
    auto tiles = [&](const HdGpuCmd& g, auto&& fn) {
      const int x0 = int(g.h[1] & 0xFFFF) / kGpuTile, x1 = (int(g.h[1] >> 16) - 1) / kGpuTile;
      const int y0 = int(g.h[2] & 0xFFFF) / kGpuTile, y1 = (int(g.h[2] >> 16) - 1) / kGpuTile;
      const bool line = g.h[0] == 5, box = g.h[0] < 5 || x1 - x0 < 2 || y1 - y0 < 2;
      const float* p = g.p[0];
      const float r = box ? 0 : (line ? g.p[1][0] : std::sqrt(p[2])) + 2 * std::max(sx, sy);  // (two pixels to spare)
      for (int y = y0; y <= y1; ++y) {
        int a = x0, b = x1;
        if (!box) {  // how far across it reaches in this row of tiles (the view's ya .. yb)
          const float ya = kViewT + float(y * kGpuTile) * sy, yb = ya + kGpuTile * sy;
          float l, e;
          if (line) {  // from the top end: the stretch of it within r of the row
            const float dx = p[2] - p[0], dy = p[3] - p[1];
            float t0 = 0, t1 = 1;
            if (dy > 1e-6f) t0 = std::max(t0, (ya - r - p[1]) / dy), t1 = std::min(t1, (yb + r - p[1]) / dy);
            if (t0 > t1) continue;
            l = p[0] + std::min(dx * t0, dx * t1) - r;
            e = p[0] + std::max(dx * t0, dx * t1) + r;
          } else {
            const float d = std::max({0.f, ya - p[1], p[1] - yb}), q = r * r - d * d;
            if (q <= 0) continue;
            l = p[0] - std::sqrt(q);
            e = p[0] + std::sqrt(q);
          }
          a = std::max(a, int(Fl(Clamp((l - left_) / (sx * kGpuTile), 0.f, float(tx)))));
          b = std::min(b, int(Fl(Clamp((e - left_) / (sx * kGpuTile), 0.f, float(tx)))));
        }
        for (int x = a; x <= b; ++x) fn(uint32_t(y) * tx + uint32_t(x));
      }
    };
    for (const HdGpuCmd& g : job.cmds) tiles(g, [&](uint32_t t) { ++job.tile_off[t + 1]; });
    for (size_t t = 1; t < job.tile_off.size(); ++t) job.tile_off[t] += job.tile_off[t - 1];
    job.tile_list.resize(job.tile_off.back());
    std::vector<uint32_t> fill(job.tile_off.begin(), job.tile_off.end() - 1);
    for (uint32_t i = 0; i < job.cmds.size(); ++i) tiles(job.cmds[i], [&](uint32_t t) { job.tile_list[fill[t]++] = i; });
    for (const HdTex& t : list.textures) job.texels.insert(job.texels.end(), t.begin(), t.end());
    for (const HdTable& t : list.tables) job.tables.insert(job.tables.end(), t.begin(), t.end());
    gpu_->Replay(job, src_i, dst_i);
    return;
  }
  const HdPx* src = src_i == 3 ? view_.data() : fb_[src_i].data();
  HdPx* dst = dst_i == 3 ? view_.data() : fb_[dst_i].data();
  Canvas base{view_r, extra, w_, h_, 0, h_, left_, kViewT, right_, view_b, sx, sy, 1.f / sx, 1.f / sy, src, dst, diffuse_,
              sx * sx / 6, sy * sy / 6, HdLoad(0x10808000), &list, round, nearest_};
  if (std::getenv("VLM2_HD_PROFILE")) {  // tests: time each kind of command, on this thread
    static double total[7];
    static int frames;
    Canvas c = base;
    for (const HdCmd& cmd : list.cmds) {
      const auto t0 = std::chrono::steady_clock::now();
      std::visit([&](const auto& k) { c.Draw(k); }, cmd);
      total[cmd.index()] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    }
    if (++frames % 40 == 0)
      fprintf(stderr, "hd ms a frame: feedback %.2f warp %.2f copy %.2f texture %.2f fill %.2f line %.2f disc %.2f\n",
              total[0] / frames, total[1] / frames, total[2] / frames, total[3] / frames, total[4] / frames,
              total[5] / frames, total[6] / frames);
    return;
  }
  const int bands = std::min(h_, pool_.Threads() * 4);
  pool_.Run(bands, [&](int b) {
    Canvas c = base;
    c.r0 = h_ * b / bands;
    c.r1 = h_ * (b + 1) / bands;
    for (const HdCmd& cmd : list.cmds) std::visit([&](const auto& k) { c.Draw(k); }, cmd);
  });
}

// ---- previews: the commands part of the way to the next frame
namespace {

double Mixd(double a, double b, double t) { return a + (b - a) * t; }
float Mixf(float a, float b, double t) { return float(a + (b - a) * t); }
// Between two values that wrap every `period` (phases, texture positions): the short way round.
double MixWrap(double a, double b, double t, double period) {
  double d = std::fmod(b - a, period);
  if (d > period / 2) d -= period;
  if (d < -period / 2) d += period;
  return a + d * t;
}
HdPx MixPx(const HdPx& a, const HdPx& b, double t) {
  HdPx o;
  for (int k = 0; k < 3; ++k) o.c[k] = Mixf(a.c[k], b.c[k], t);
  o.pad = Mixf(a.pad, b.pad, t);
  return o;
}
HdArea MixArea(const HdArea& a, const HdArea& b, double t) {
  return {Mixf(a.x0, b.x0, t), Mixf(a.y0, b.y0, t), Mixf(a.x1, b.x1, t), Mixf(a.y1, b.y1, t), b.edges};
}
// How much of a feedback's move a preview shows, by its turn a frame: up to kSmoothTurn all of it (a spin); from
// kStepTurn none (a kaleidoscope's step - 60 deg in 94-99, sweeping up to 160 deg in 123-131 - which part of would
// twist the picture back and forth); in between, less and less (so a turn that sweeps doesn't switch mode).
constexpr double kSmoothTurn = 20 * 3.14159265358979 / 180, kStepTurn = 45 * 3.14159265358979 / 180;

// x^t keeping the sign (a factor kept a fraction t of the way: t = 1 / n is the n-th root)
double PowS(double v, double t) { return v >= 0 ? std::pow(v, t) : -std::pow(-v, t); }

// The feedback's map in one form: source = A x + (u0, v0).
void Normalise(HdFeedback& f) {
  f.u0 -= f.dux * f.ox + f.duy * f.oy;
  f.v0 -= f.dvx * f.ox + f.dvy * f.oy;
  f.ox = f.oy = 0;
}

// A^t of a 2 x 2 matrix (row-major), through its eigenvalues (Lagrange): a turn by t of its angle, a zoom by
// zoom^t; real eigenvalues keep their sign (a mirror can't be part done).
void MatPow(const double A[4], double t, double B[4]) {
  using C = std::complex<double>;
  const double a = A[0], b = A[1], c = A[2], d = A[3];
  const double half = (a + d) / 2, disc = half * half - (a * d - b * c);
  C l1, l2, f1, f2;
  if (disc >= 0) {
    const double s = std::sqrt(disc);
    l1 = half + s;
    l2 = half - s;
    f1 = PowS(l1.real(), t);
    f2 = PowS(l2.real(), t);
  } else {
    l1 = C(half, std::sqrt(-disc));
    l2 = std::conj(l1);
    f1 = std::pow(l1, t);
    f2 = std::conj(f1);
  }
  if (std::abs(l1 - l2) < 1e-9) {  // repeated: f(l) I + f'(l) (A - l I)
    const double l = half, fl = PowS(l, t), fp = l != 0 ? t * fl / l : 0;
    B[0] = fl + fp * (a - l); B[1] = fp * b; B[2] = fp * c; B[3] = fl + fp * (d - l);
    return;
  }
  const C k1 = f1 / (l1 - l2), k2 = f2 / (l2 - l1);
  B[0] = (k1 * (a - l2) + k2 * (a - l1)).real();
  B[1] = ((k1 + k2) * b).real();
  B[2] = ((k1 + k2) * c).real();
  B[3] = (k1 * (d - l2) + k2 * (d - l1)).real();
}

// One command of the preview: its shapes and colours t of the way from the frame before's (`p`, when the lists
// line up); what moves the picture (feedback, warp, the layer copy) by a fraction t of its move; what paints
// (lines, discs, fills, textures) whole.
struct Between {
  const HdList *a, *b;
  double t;
  HdList& out;

  HdFeedback Make(const HdFeedback* p, HdFeedback f) {
    Normalise(f);
    if (p) {
      HdFeedback q = *p;
      Normalise(q);
      f.area = MixArea(q.area, f.area, t);
      f.u0 = Mixd(q.u0, f.u0, t); f.v0 = Mixd(q.v0, f.v0, t);
      f.dux = Mixd(q.dux, f.dux, t); f.duy = Mixd(q.duy, f.duy, t);
      f.dvx = Mixd(q.dvx, f.dvx, t); f.dvy = Mixd(q.dvy, f.dvy, t);
      f.shx = Mixd(q.shx, f.shx, t); f.shy = Mixd(q.shy, f.shy, t);
      f.fade = MixPx(q.fade, f.fade, t); f.edge = MixPx(q.edge, f.edge, t);
      f.decay = Mixf(q.decay, f.decay, t);
    }
    // source = A x + b, about its fixed point P (A P + b = P): a fraction t of it = P + A^t (x - P)
    const double A[4] = {f.dux, f.duy, f.dvx, f.dvy};
    // A feedback that steps rather than moves has no in-between: a big turn a frame (94-99: -60 deg with a zoom of
    // 1.66 - a six-way kaleidoscope that stands still at 20 a second; part of it twists the picture back and forth)
    // or a negative decay (colours flipped about the fade colour each frame; no part of a flip). The preview holds
    // the newest frame as it is - the picture changes at the N501's 20 a second - and only what paints moves.
    const double turn = std::abs(std::atan2(A[2] - A[1], A[0] + A[3]));
    const double share = f.decay < 0 ? 0 : std::clamp((kStepTurn - turn) / (kStepTurn - kSmoothTurn), 0.0, 1.0);
    const double tt = t * share;  // the fraction of the move shown
    if (tt < 1e-3) {
      f.u0 = f.v0 = 0;
      f.dux = 1; f.duy = 0; f.dvx = 0; f.dvy = 1;
      f.shx = f.shy = 0;
      f.decay = 1;
      f.steps = 1e6f;  // no softening
      return f;
    }
    double B[4];
    MatPow(A, tt, B);
    const double m00 = 1 - A[0], m01 = -A[1], m10 = -A[2], m11 = 1 - A[3], det = m00 * m11 - m01 * m10;
    if (std::abs(det) > 1e-6) {
      const double px = (m11 * f.u0 - m01 * f.v0) / det, py = (-m10 * f.u0 + m00 * f.v0) / det;
      f.u0 = px - (B[0] * px + B[1] * py);
      f.v0 = py - (B[2] * px + B[3] * py);
    } else {  // a plain shift
      f.u0 *= tt;
      f.v0 *= tt;
    }
    f.dux = B[0]; f.duy = B[1]; f.dvx = B[2]; f.dvy = B[3];
    f.shx *= tt;
    f.shy *= tt;
    f.decay = float(PowS(f.decay, tt));
    f.steps = float(1 / tt);
    return f;
  }
  HdWarp Make(const HdWarp* p, HdWarp f) {
    if (p) {
      f.area = MixArea(p->area, f.area, t);
      f.p0 = MixWrap(p->p0, f.p0, t, 64); f.q0 = MixWrap(p->q0, f.q0, t, 64);
      f.dp = Mixd(p->dp, f.dp, t); f.dq = Mixd(p->dq, f.dq, t);
      f.colour = MixPx(p->colour, f.colour, t);
      f.k = Mixf(p->k, f.k, t);
    }
    out.tables.push_back(b->tables[f.table]);
    f.table = uint32_t(out.tables.size() - 1);
    f.amp = float(t);
    f.k = float(1 - PowS(1 - f.k, t));
    f.steps = float(1 / t);
    return f;
  }
  HdCopy Make(const HdCopy* p, HdCopy f) {
    if (p) {
      f.area = MixArea(p->area, f.area, t);
      f.dx = Mixf(p->dx, f.dx, t); f.dy = Mixf(p->dy, f.dy, t);
      f.colour = MixPx(p->colour, f.colour, t);
      f.k = Mixf(p->k, f.k, t);
    }
    f.dx = float(f.dx * t);
    f.dy = float(f.dy * t);
    f.k = float(PowS(f.k, t));
    return f;
  }
  HdTexture Make(const HdTexture* p, HdTexture f) {
    HdTex tex = b->textures[f.tex];
    if (p) {
      const HdTex& from = a->textures[p->tex];
      for (size_t i = 0; i < tex.size(); ++i) tex[i] = MixPx(from[i], tex[i], t);
      f.area = MixArea(p->area, f.area, t);
      f.ox = Mixd(p->ox, f.ox, t); f.oy = Mixd(p->oy, f.oy, t);
      f.u0 = MixWrap(p->u0, f.u0, t, 16 * 65536.0); f.v0 = MixWrap(p->v0, f.v0, t, 16 * 65536.0);
      f.a = Mixd(p->a, f.a, t); f.b = Mixd(p->b, f.b, t); f.da = Mixd(p->da, f.da, t); f.db = Mixd(p->db, f.db, t);
      f.ra = Mixd(p->ra, f.ra, t); f.rb = Mixd(p->rb, f.rb, t);
      f.rda = Mixd(p->rda, f.rda, t); f.rdb = Mixd(p->rdb, f.rdb, t);
    }
    out.textures.push_back(tex);
    f.tex = uint32_t(out.textures.size() - 1);
    return f;
  }
  HdFill Make(const HdFill* p, HdFill f) {
    if (p) {
      f.area = MixArea(p->area, f.area, t);
      f.colour = MixPx(p->colour, f.colour, t);
    }
    return f;
  }
  HdLine Make(const HdLine* p, HdLine f) {
    if (p) {
      // the ends paired by where they are (a stream may draw a line from either end), each with its colour
      HdLine q = *p;
      const double same = std::hypot(q.ax - f.ax, q.ay - f.ay) + std::hypot(q.bx - f.bx, q.by - f.by);
      const double crossed = std::hypot(q.bx - f.ax, q.by - f.ay) + std::hypot(q.ax - f.bx, q.ay - f.by);
      if (crossed < same) {
        std::swap(q.ax, q.bx);
        std::swap(q.ay, q.by);
        std::swap(q.ca, q.cb);
      }
      f.ax = Mixd(q.ax, f.ax, t); f.ay = Mixd(q.ay, f.ay, t); f.bx = Mixd(q.bx, f.bx, t); f.by = Mixd(q.by, f.by, t);
      // the pen and the centre's strength (k pen) move, not k apart (k goes as 1 / pen)
      const double centre = Mixd(q.k * q.pen, f.k * f.pen, t);
      f.pen = Mixd(q.pen, f.pen, t);
      f.k = f.pen > 0 ? centre / f.pen : 0;
      f.ca = MixPx(q.ca, f.ca, t); f.cb = MixPx(q.cb, f.cb, t);
    }
    return f;
  }
  HdDisc Make(const HdDisc* p, HdDisc f) {
    if (p) {
      // the radius and the centre's strength (kk rr) move, not rr and kk apart (kk goes as 1 / rr)
      const double r = Mixd(std::sqrt(std::max(p->rr, 0.0)), std::sqrt(std::max(f.rr, 0.0)), t);
      const double centre = Mixd(p->kk * p->rr, f.kk * f.rr, t);
      f.cx = Mixd(p->cx, f.cx, t); f.cy = Mixd(p->cy, f.cy, t);
      f.rr = r * r;
      f.kk = f.rr > 0 ? centre / f.rr : 0;
      f.colour = MixPx(p->colour, f.colour, t);
    }
    return f;
  }
};

}  // namespace

void HdRenderer::Preview(const HdList& prev, const HdList& cur, double t) {
  if (!w_) return;
  t = std::clamp(t, 1e-3, 1.0);
  static const bool no_lerp = std::getenv("VLM2_NO_LERP") != nullptr;  // tests
  bool lined_up = !no_lerp && prev.cmds.size() == cur.cmds.size();
  for (size_t i = 0; lined_up && i < cur.cmds.size(); ++i) lined_up = prev.cmds[i].index() == cur.cmds[i].index();
  work_.Clear();
  Between bt{&prev, &cur, t, work_};
  for (size_t i = 0; i < cur.cmds.size(); ++i)
    std::visit(
        [&](const auto& k) {
          using K = std::decay_t<decltype(k)>;
          work_.cmds.push_back(bt.Make(lined_up ? &std::get<K>(prev.cmds[i]) : static_cast<const K*>(nullptr), k));
        },
        cur.cmds[i]);
  // (what no command draws keeps the last preview's picture)
  if (gpu_) {
    if (!gpu_view_) gpu_->Copy(shown_, 3);
    gpu_view_ = true;
  } else if (view_.size() != size_t(w_) * h_) {
    view_ = fb_[shown_];
  }
  Replay(work_, shown_, 3, false);
  viewing_ = true;
}

void HdRenderer::Rgba(uint8_t* out, int pitch) {
  if (!w_) return;
  std::vector<HdPx> down;
  if (gpu_) gpu_->Download(viewing_ ? 3 : shown_, down);
  const HdPx* f = gpu_ ? down.data() : viewing_ ? view_.data() : fb_[shown_].data();
  const int bands = std::min(h_, pool_.Threads() * 2);
  pool_.Run(bands, [&](int b) {
    for (int y = h_ * b / bands; y < h_ * (b + 1) / bands; ++y) {
      uint8_t* o = out + size_t(y) * size_t(pitch);
      const HdPx* s = f + size_t(y) * w_;
      for (int x = 0; x < w_; ++x, o += 4) {
        // as Engine::PictureRgb: video-range YCrCb (BT.601) to RGB
        const float Y = Clamp((s[x].c[0] * (1.f / 64) - 16.f) * (1.f / 219), 0.f, 1.f);
        const float cr = Clamp((s[x].c[1] * (1.f / 64) + 112.f) * (1.f / 224), 0.f, 1.f) - 0.5f;
        const float cb = Clamp((s[x].c[2] * (1.f / 64) + 112.f) * (1.f / 224), 0.f, 1.f) - 0.5f;
        float rgb[3] = {Y + 1.402f * cr, Y - 0.34413f * cb - 0.714136f * cr, Y + 1.772f * cb};
        if (!tone_.Plain()) {
          for (float& c : rgb) c = Clamp(c, 0.f, 1.f);
          tone_.Apply(rgb, Y, (x + 0.5f) / w_, (y + 0.5f) / h_);
        }
        for (int k = 0; k < 3; ++k) o[k] = uint8_t(Clamp(rgb[k], 0.f, 1.f) * 255.f + 0.5f);
        o[3] = 255;
      }
    }
  });
}

void HdRenderer::Small(uint8_t* px, int stride) {
  if (!w_) return;
  std::vector<HdPx> down;
  if (gpu_) gpu_->Download(shown_, down);
  const HdPx* f = gpu_ ? down.data() : fb_[shown_].data();
  const float sx = (right_ - left_) / float(w_), sy = (float(view_h_) - 0.5f - kViewT) / float(h_);
  auto span = [](int i, float from, float step, int n, int& a, int& b) {  // the canvas's pixels over view pixel i
    a = std::clamp(int(std::lround((float(i) - 0.5f - from) / step)), 0, n - 1);
    b = std::clamp(int(std::lround((float(i) + 0.5f - from) / step)), a + 1, n);
  };
  for (int y = 0; y < view_h_; ++y) {
    int y0, y1;
    span(y, kViewT, sy, h_, y0, y1);
    for (int x = 0; x < view_w_; ++x) {
      int x0, x1;
      span(x, left_, sx, w_, x0, x1);
      float sum[3] = {};
      for (int j = y0; j < y1; ++j)
        for (int i = x0; i < x1; ++i)
          for (int k = 0; k < 3; ++k) sum[k] += f[size_t(j) * w_ + i].c[k];
      uint8_t* o = px + (size_t(y) * stride + x) * 4;
      const float per = 1.f / (64.f * float((y1 - y0) * (x1 - x0)));
      for (int k = 0; k < 3; ++k) o[k] = uint8_t(Clamp(sum[k] * per + (k ? 128.f : 0.f), 0.f, 255.f) + 0.5f);
    }
  }
}

}  // namespace vlm2
