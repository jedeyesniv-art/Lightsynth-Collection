// flash_guard.cpp - see flash_guard.h.
#include "flash_guard.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr double kStep = 0.1;      // a transition: this far from the last extreme
constexpr double kDarkBelow = 0.8; // ... with its darker side below this
constexpr int kMaxTransitions = 5; // in any second: 2.5 flashes (the limit is 3: a margin for where a second starts)
// A held picture is blended only this far from the area's last extreme: clearly inside kStep, so a checker that sums
// the luminance a little differently never sees a held frame as a transition (2026-12-11: aimed at kStep itself, held
// frames sat at 0.0995-0.1017 and counts drifted apart - Colourspace ST's T strobe, guard alone: 3.5 flashes / s).
constexpr double kHoldStep = 0.08;

const float* Linear() {
  static float lin[256];
  static bool init = false;
  if (!init) {
    for (int i = 0; i < 256; ++i) {
      const float c = i / 255.f;
      lin[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }
    init = true;
  }
  return lin;
}

}  // namespace

void FlashGuard::Luma(const uint32_t* px, unsigned w, unsigned h, double out[kAreas]) const {
  const float* lin = Linear();
  double q[4] = {0, 0, 0, 0};
  for (unsigned y = 0; y < h; ++y) {
    const uint32_t* row = px + size_t(y) * w;
    const int qy = y >= h / 2 ? 2 : 0;
    for (unsigned x = 0; x < w; ++x) {
      const uint32_t p = row[x];
      q[qy + (x >= w / 2 ? 1 : 0)] +=
          0.2126f * lin[(p >> 16) & 0xFF] + 0.7152f * lin[(p >> 8) & 0xFF] + 0.0722f * lin[p & 0xFF];
    }
  }
  const double n = (std::max)(1.0, double(w) * h / 4);
  out[0] = (q[0] + q[1] + q[2] + q[3]) / (4 * n);
  for (int i = 0; i < 4; ++i) out[i + 1] = q[i] / n;
}

bool FlashGuard::WouldTurn(const Area& a, double v, double step) const {
  if (a.ext < 0) return false;   // (dir 0: no transitions yet, so never at the limit)
  if (a.dir > 0 && a.ext - v >= step && (std::min)(a.ext, v) < kDarkBelow) return true;
  if (a.dir < 0 && v - a.ext >= step && (std::min)(a.ext, v) < kDarkBelow) return true;
  return false;
}

// The same hysteresis as tools/flash_check.py transitions().
void FlashGuard::Update(Area& a, double v, double t) {
  while (!a.trans.empty() && t - a.trans.front() >= 1.0) a.trans.pop_front();
  if (a.ext < 0) {
    a.ext = a.lo = a.hi = v;
    return;
  }
  if (a.dir == 0) {   // (one extreme here followed every small change: a slow swing was never counted, until 2027-01-01)
    a.lo = (std::min)(a.lo, v), a.hi = (std::max)(a.hi, v);
    if (a.hi - a.lo < kStep) return;
    a.dir = v == a.hi ? 1 : -1, a.ext = v;
    if (a.lo < kDarkBelow) a.trans.push_back(t);
    return;
  }
  if (a.dir > 0) {
    if (v > a.ext) { a.ext = v; return; }
    if (a.ext - v >= kStep) {
      if ((std::min)(a.ext, v) < kDarkBelow) a.trans.push_back(t);
      a.dir = -1, a.ext = v;
      return;
    }
  }
  if (a.dir < 0) {
    if (v < a.ext) { a.ext = v; return; }
    if (v - a.ext >= kStep) {
      if ((std::min)(a.ext, v) < kDarkBelow) a.trans.push_back(t);
      a.dir = 1, a.ext = v;
    }
  }
}

const uint32_t* FlashGuard::Apply(const uint32_t* px, unsigned w, unsigned h, double t) {
  const size_t n = size_t(w) * h;
  if (w != w_ || h != h_) {   // (a new size: start over)
    w_ = w, h_ = h;
    shown_.assign(px, px + n);
    for (Area& a : areas_) a = Area{};
  }
  double v[kAreas];
  Luma(px, w, h, v);
  bool hold = false;
  for (int i = 0; i < kAreas; ++i) {
    Area& a = areas_[i];
    while (!a.trans.empty() && t - a.trans.front() >= 1.0) a.trans.pop_front();
    if (WouldTurn(a, v[i], kStep) && int(a.trans.size()) >= kMaxTransitions) hold = true;
  }
  const uint32_t* out = px;
  if (hold) {
    // The furthest toward the new picture that turns no area that is at its limit: k by bisection.
    blend_.resize(n);
    auto make = [&](double k) {
      const int ki = int(k * 256);
      for (size_t i = 0; i < n; ++i) {
        const uint32_t a = shown_[i], b = px[i];
        uint32_t o = 0;
        for (int s = 0; s <= 16; s += 8) {
          const int ca = (a >> s) & 0xFF, cb = (b >> s) & 0xFF;
          o |= uint32_t(ca + ((cb - ca) * ki >> 8)) << s;
        }
        blend_[i] = o;
      }
    };
    auto ok = [&](double k) {
      make(k);
      double bv[kAreas];
      Luma(blend_.data(), w, h, bv);
      for (int i = 0; i < kAreas; ++i)
        if (int(areas_[i].trans.size()) >= kMaxTransitions && WouldTurn(areas_[i], bv[i], kHoldStep)) return false;
      return true;
    };
    double lo = 0, hi = 1;
    for (int it = 0; it < 7; ++it) {
      const double mid = (lo + hi) / 2;
      (ok(mid) ? lo : hi) = mid;
    }
    make(lo);
    Luma(blend_.data(), w, h, v);
    out = blend_.data();
    ++engaged_;
  }
  for (int i = 0; i < kAreas; ++i) Update(areas_[i], v[i], t);
  if (out != shown_.data()) std::memcpy(shown_.data(), out, n * sizeof(uint32_t));
  return out;
}
