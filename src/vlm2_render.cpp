// VLM-2 native renderer routines - see vlm2_render.h. Fixed point as the MPE does it, so the frames match the N501's
// (checked against the recorded ones: vlm2test --records).
#include "vlm2_render.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "vlm2_hd.h"

namespace vlm2 {
namespace {

// ---- notes for the HD renderer (vlm2_hd.h)
constexpr double k16 = 1.0 / 65536;
HdPx Hd(uint32_t w) { return HdLoad(w); }
void Note(Ctx& ctx, HdCmd&& c) {
  if (ctx.hd) ctx.hd->cmds.push_back(std::move(c));
}

// ---- MPE arithmetic
int32_t Mul(int32_t a, int32_t b, int shift) { return int32_t((int64_t(a) * int64_t(b)) >> shift); }
int Msb(int32_t n) {  // significant bits
  if (uint32_t(n) + 1 <= 1) return 0;
  uint32_t u = uint32_t(n ^ (n >> 31)), k = 0;
  while (u) { ++k; u >>= 1; }
  return int(k);
}
int32_t Ls(int32_t v, int sh) { return sh >= 0 ? int32_t(uint32_t(v) >> sh) : int32_t(uint32_t(v) << -sh); }
int32_t As(int32_t v, int sh) { return sh >= 0 ? v >> sh : int32_t(uint32_t(v) << -sh); }

// Reciprocal (the routines' $20300E06): a table guess (block 0 at $201001B0: 128 entries, from the bank) and two Newton
// steps. x > 0; returns the mantissa, *e = the exponent the caller shifts by (e_in - Msb(x) + 29).
int32_t Recip(const Local& m, int32_t x, int32_t* e) {
  const int b = Msb(x);
  const int32_t idx = As(x, b - 10);
  *e = b - *e + 29;
  const int32_t y0 = int32_t(m.U32((0x200FFFB0u + uint32_t(idx)) & ~3u));
  int32_t t = 0x40000000 - Mul(y0, x, b);
  const int32_t y1 = Mul(t, y0, 29);
  t = 0x40000000 - Mul(y1, x, b);
  return Mul(y1, t, 29);
}

// Sine and cosine ($20300E4C): angle 0x10000 = a turn; 2.30 results. A quarter's polynomial in x^2, both ends.
void SinCos(uint32_t a, int32_t* c, int32_t* s) {
  const uint32_t q = (a >> 12) & 0xC;
  int32_t r1 = 0, r6 = 0x40000000;
  if ((a << 18) != 0) {
    const int32_t x = int32_t((a << 18) >> 2), y = 0x40000000 - x;
    const int32_t x2 = Mul(x, x, 30), y2 = Mul(y, y, 30);
    const int32_t k[4] = {int32_t(0xFFB901AF), 0x051573CA, int32_t(0xD6A9B10A), 0x6487D705};
    r1 = Mul(x2, k[0], 30) + k[1];
    r6 = Mul(y2, k[0], 30) + k[1];
    r1 = Mul(x2, r1, 30) + k[2];
    r6 = Mul(y2, r6, 30) + k[2];
    r1 = Mul(x2, r1, 30) + k[3];
    r6 = Mul(y2, r6, 30) + k[3];
    r1 = Mul(x, r1, 30);
    r6 = Mul(y, r6, 30);
  }
  switch (q) {
    case 0: *c = r6; *s = r1; break;
    case 4: *c = -r1; *s = r6; break;
    case 8: *c = -r6; *s = -r1; break;
    default: *c = r1; *s = -r6; break;
  }
}

// ---- pixels: 16-bit components as the MPE's pixel registers hold them (Y << 6; Cr, Cb signed, - 128 << 6)
struct Px { int16_t c[3]; };
Px Load(uint32_t w) {
  Px p;
  p.c[0] = int16_t((w >> 24) << 6);
  p.c[1] = int16_t((int32_t((w >> 16) & 0xFF) - 128) << 6);
  p.c[2] = int16_t((int32_t((w >> 8) & 0xFF) - 128) << 6);
  return p;
}
uint32_t Store(const Px& p, uint32_t old) {
  const int y = std::clamp(p.c[0] >> 6, 0, 255);
  const int cr = std::clamp(p.c[1] >> 6, -128, 127) + 128, cb = std::clamp(p.c[2] >> 6, -128, 127) + 128;
  return uint32_t(y) << 24 | uint32_t(cr) << 16 | uint32_t(cb) << 8 | (old & 0xFF);
}
int16_t Scale(int32_t f14, int16_t v) { return int16_t((f14 * int32_t(v)) >> 14); }  // mul_p >>#30, top half

uint32_t Get(const Frame& f, int x, int y) {
  const uint8_t* p = f.px + (size_t(y) * f.stride + x) * 4;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
void Put(const Frame& f, int x, int y, uint32_t w) {
  uint8_t* p = f.px + (size_t(y) * f.stride + x) * 4;
  p[0] = uint8_t(w >> 24); p[1] = uint8_t(w >> 16); p[2] = uint8_t(w >> 8); p[3] = uint8_t(w);
}

constexpr uint32_t kRec = 0x20100080, kTile = 0x201009B0, kLine = 0x20100E50;

}  // namespace

// The feedback (routine 5; the Jaguar's DVF): each pixel of the band's view is the previous frame sampled through
// an affine map - zoom, rotation and shift about the centre - blended bilinearly and faded:
// fade + (sample - fade) * decay. The view is done in blocks of N x N pixels (N <= 32, as many as keep a block's
// source within 16 x 16); each block copies its 16 x 16 source tile into local memory (outside the buffer: the edge
// colour) and samples from it. As on the N501 the last column and row of the band are left alone, the map's own
// centre is (90, 60) while the view's is 0x7FEF / 0x10000 of the record's (89.95, 59.97), and each strip of blocks
// starts N * (step << 8) >> 8 further on, not N steps.

// A 16.16 position's fraction as the bilinear blends take it (2.14); with the filter off all or nothing.
static int32_t Fraction(const Ctx& ctx, int32_t p) {
  const int32_t f = (p >> 2) & 0x3FFF;
  return ctx.nearest ? (f + 0x2000) & 0x4000 : f;
}

void Feedback(Ctx& ctx, const Frame& src, const Frame& dst) {
  Local& m = ctx.m;
  if (m.U32(0x201001A8) == 0) return;  // no previous frame yet
  ctx.chnorm = true;
  if (const uint32_t n = m.U32(kRec + 0x24)) m.Set(kRec + 0x2C, m.U32(0x20100048 + 4 * (n - 1)));  // fade colour
  uint32_t w[16];
  for (int i = 0; i < 16; ++i) w[i] = m.U32(kRec + 4 * i);
  const uint32_t geo = m.U32(0x2010003C);
  const int32_t sx = int32_t(geo >> 16) + 0x11, sy = int32_t(geo & 0xFFFF) + 0x11;
  const int32_t shx = Mul(sx, int32_t(w[2]), 16), shy = Mul(sy, int32_t(w[3]), 16);
  const int32_t bw = Mul(sx, int32_t(w[1] >> 16), 16), bh = Mul(sy, int32_t(w[1] & 0xFFFF), 16);
  const int32_t zx = int32_t(w[4]), zy = int32_t(w[5]);
  const uint32_t rot = w[6] | 1;

  // the forward map (10.22) for the bounding box, the reciprocals of the zooms (8.24)
  int32_t c, s;
  SinCos(rot, &c, &s);
  const int32_t f00 = Mul(zx, c, 24), f01 = Mul(zy, -s, 24), f10 = Mul(zx, s, 24), f11 = Mul(zy, c, 24);
  auto inv = [&](int32_t z) {
    int32_t e = 16;
    const int32_t q = Recip(m, std::abs(z), &e), r = Ls(q, e - 24);
    return z < 0 ? -r : r;
  };
  const int32_t izx = inv(zx), izy = inv(zy);

  // the block size: a 14-pixel step's footprint
  int32_t n;
  {
    int32_t rx = Mul(zy, izx, 24), ry = Mul(zx, izy, 24);
    const bool nx = rx < 0, ny = ry < 0;
    rx = std::min(std::abs(rx), 0x10000);
    ry = std::min(std::abs(ry), 0x10000);
    if (nx) rx = -rx;
    if (ny) ry = -ry;
    int32_t e = 30;
    const int32_t sum = std::abs(c) + std::abs(s);
    const int32_t q = Recip(m, sum, &e), k = Ls(q, e - 16);
    const int32_t t = std::abs(Mul(Mul(std::abs(s), 14, 14), k, 16));
    int32_t p0 = -0x70000, p1 = t - 0x70000, p2 = 0xE0000 - t - 0x70000, p3 = -0x70000;
    const int32_t a = Mul(zx, std::abs(c), 30), b = Mul(zy, -std::abs(s), 30);
    p0 = Mul(a, Mul(rx, p0, 16), 16);
    p2 = Mul(a, Mul(rx, p2, 16), 16);
    p1 = Mul(b, Mul(ry, p1, 16), 16);
    p3 = Mul(b, Mul(ry, p3, 16), 16);
    n = int32_t(uint32_t(std::abs((p2 + p3) - (p0 + p1))) >> 16);
    if (n > 32) n = 32;
  }
  if (n <= 0) return;

  // the bounding box of the map's corners (+-bw, +-bh), sorted by y
  int32_t cx_[4], cy_[4];
  {
    const int32_t xs[4] = {-bw, bw, bw, -bw}, ys[4] = {-bh, -bh, bh, bh};
    for (int i = 0; i < 4; ++i) {
      cx_[i] = Mul(xs[i], f00, 6) + Mul(ys[i], f01, 6);
      cy_[i] = Mul(xs[i], f10, 6) + Mul(ys[i], f11, 6);
    }
    auto order = [&](int i, int j) {
      if (cy_[j] - cy_[i] < 0) { std::swap(cy_[i], cy_[j]); std::swap(cx_[i], cx_[j]); }
    };
    order(0, 1); order(0, 2); order(0, 3); order(1, 2); order(1, 3); order(2, 3);
  }
  int32_t x0 = std::min(cx_[1], cx_[2]), wd = std::abs(cx_[2] - cx_[1]);
  int32_t y0 = cy_[0], ht = cy_[3] - cy_[0];
  const uint32_t xr = m.U32(0x20100030), yr = m.U32(0x20100034);
  const int32_t xmin = int32_t(xr << 16), xmax = int32_t(xr >> 16 << 16);
  const int32_t ymin = int32_t(yr << 16), ymax = int32_t(yr >> 16 << 16);
  const int32_t vcx = Mul(int32_t(geo >> 16), int32_t(w[0]), 16);
  const int32_t vcy = Mul(int32_t(geo & 0xFFFF), int32_t(w[0] << 16), 16);
  const int32_t box_x = x0 + vcx, box_y = y0 + vcy, box_w = wd, box_h = ht;  // before the clip (HD)
  {
    const int32_t ax = x0 + vcx, ay = y0 + vcy;
    if (ax - xmax >= 0 || ay - ymax >= 0) return;
    const int32_t rx = ax + wd, ry = ay + ht;
    if (rx - xmin <= 0 || ry - ymin <= 0) return;
    if (ax - xmin < 0) { wd += ax - xmin; x0 -= ax - xmin; }
    if (ay - ymin < 0) { ht += ay - ymin; y0 -= ay - ymin; }
    if (rx - xmax > 0) wd -= rx - xmax;
    if (ry - ymax > 0) ht -= ry - ymax;
  }
  const int32_t W = int32_t(uint32_t(wd) >> 16), H = int32_t(uint32_t(ht) >> 16);

  // the inverse map (output -> source, relative to the centres)
  SinCos(0u - rot, &c, &s);
  const int32_t i00 = Mul(izx, c, 30), i01 = Mul(izx, -s, 30), i10 = Mul(izy, s, 30), i11 = Mul(izy, c, 30);
  const int32_t sux = Mul(i00, n, 8), svx = Mul(i10, n, 8);  // a strip of n columns on
  int32_t u = Mul(i00, x0, 24) + Mul(i01, y0, 24), v = Mul(i10, x0, 24) + Mul(i11, y0, 24);
  const int32_t dux = i00 >> 8, duy = i01 >> 8, dvx = i10 >> 8, dvy = i11 >> 8;

  const uint32_t edge = m.U32(kRec + 0x28);
  const Px fade = Load(m.U32(kRec + 0x2C));
  const int16_t decay = int16_t(w[7] >> 16);
  const int32_t hx = bw >> 1, hy = bh >> 1;
  if (ctx.hd) {
    HdFeedback f;
    const uint8_t edges = uint8_t((box_x <= xmin) | (box_x + box_w >= xmax - 0x10000) << 1 | (box_y <= ymin) << 2 |
                                  (box_y + box_h >= ymax - 0x10000) << 3);
    f.area = {float(box_x * k16 - 0.5), float(box_y * k16 - 0.5), float((box_x + box_w) * k16 - 0.5),
              float((box_y + box_h) * k16 - 0.5), edges};
    f.ox = double((vcx + x0) >> 16);
    f.oy = double((vcy + y0) >> 16);
    f.u0 = (double(u) + shx) * k16 + hx;
    f.v0 = (double(v) + shy) * k16 + hy;
    f.dux = dux * k16; f.duy = duy * k16; f.dvx = dvx * k16; f.dvy = dvy * k16;
    f.shx = shx * k16; f.shy = shy * k16;
    f.fade = Hd(m.U32(kRec + 0x2C));
    f.edge = Hd(edge);
    f.decay = float(decay) / 16384.f;
    Note(ctx, f);
  }
  if (!ctx.pixels) return;
  int32_t wr = W, sxo = x0;
  for (;;) {  // strips of n columns
    int32_t bu = u, bv = v, by = y0;
    for (int32_t hr = H; ; ) {  // blocks of n rows
      const int32_t bwid = wr - n > 0 ? n : wr, bhgt = hr - n < 0 ? hr : n;
      hr -= n;
      // the block's source footprint -> its tile
      int32_t mu = bu, mv = bv;
      const int32_t u1 = bu + sux, v1 = bv + svx, ny_u = Mul(duy, n, 0), ny_v = Mul(dvy, n, 0);
      if (mu > u1) mu = u1;
      if (mv > v1) mv = v1;
      const int32_t u2 = ny_u + u1, v2 = v1 + ny_v, u3 = ny_u + mu, v3 = ny_v + mv;
      if (mu > u2) mu = u2;
      if (mv > v2) mv = v2;
      if (mu > u3) mu = u3;
      if (mv > v3) mv = v3;
      const int32_t tu = mu >> 16, tv = mv >> 16;
      const int32_t tx = tu + hx, ty = tv + hy;
      const bool skip = tx + 16 <= 0 || ty + 16 <= 0 || tx - bw >= 0 || ty - bh >= 0;
      if (!skip) {
        for (int r = 0; r < 16; ++r)
          for (int k = 0; k < 16; ++k) {
            const int x = tx + k, y = ty + r;
            const bool in = x >= 0 && x < bw && y >= 0 && y < bh;
            m.Set(kTile + uint32_t(r * 64 + k * 4), in ? Get(src, x + (shx >> 16), y + (shy >> 16)) : edge);
          }
        const int32_t lu = bu + shx - ((tu + (shx >> 16)) << 16), lv = bv + shy - ((tv + (shy >> 16)) << 16);
        for (int32_t row = 0; row < bhgt; ++row) {
          int32_t pu = lu + row * duy, pv = lv + row * dvy;
          const int ox = int(uint32_t(vcx + sxo) >> 16), oy = int(uint32_t(vcy + by + (row << 16)) >> 16);
          for (int32_t i = 0; i < bwid; ++i, pu += dux, pv += dvx) {
            auto at = [&](int32_t uu, int32_t vv) {
              const uint32_t a = (uint32_t(vv) >> 16 & 0xFFFF) * 16 + (uint32_t(uu) >> 16 & 0xFFFF);
              return Load(m.U32(kTile + a * 4));
            };
            const Px p00 = at(pu, pv), p10 = at(pu + 0x10000, pv), p01 = at(pu, pv + 0x10000),
                     p11 = at(pu + 0x10000, pv + 0x10000);
            const int32_t fu = Fraction(ctx, pu), fv = Fraction(ctx, pv);
            Px o;
            for (int ch = 0; ch < 3; ++ch) {
              const int16_t a = Scale(fu, int16_t(p10.c[ch] - p00.c[ch]));
              const int16_t b = Scale(fu, int16_t(p11.c[ch] - p01.c[ch]));
              const int16_t d = int16_t(b - int16_t(a + int16_t(p00.c[ch] - p01.c[ch])));
              int16_t t = int16_t(int16_t(p00.c[ch] + a) - fade.c[ch]);
              t = int16_t(t + Scale(fv, d));
              o.c[ch] = int16_t(Scale(decay, t) + fade.c[ch]);
            }
            const uint32_t lw = kLine + uint32_t(i) * 4;
            m.Set(lw, Store(o, m.U32(lw)));
          }
          for (int32_t i = 0; i < bwid; ++i) Put(dst, ox + i, oy, m.U32(kLine + uint32_t(i) * 4));
        }
      }
      if (hr <= 0) break;
      bu += Mul(n, duy, 0);
      bv += Mul(n, dvy, 0);
      by += n << 16;
    }
    u += sux;
    v += svx;
    sxo += n << 16;
    wr -= n;
    if (wr <= 0) break;
  }
}

namespace {

// The record's area (word 0 = x | y, word 1 = w | h, half pixels) in pixels, cut to the band ($20300B78). Also how
// much was cut at the top and the left (variant 2 starts its walk there).
struct Area { int32_t x, y, w, h, cut_top, cut_left; };
bool Clip(const Local& m, Area* a) {
  const uint32_t w0 = m.U32(kRec), w1 = m.U32(kRec + 4), g = m.U32(0x2010003C);
  const uint32_t rows = m.U32(0x20100034), cols = m.U32(0x20100030);
  const int32_t sx = int32_t(g >> 16), sy = int32_t(g & 0xFFFF);
  const int32_t x0 = Mul(sx, int32_t(w0), 32), y0 = Mul(sy, int32_t(w0 << 16), 32);
  const int32_t x1 = x0 + Mul(sx, int32_t(w1), 32) - 1, y1 = y0 + Mul(sy, int32_t(w1 << 16), 32) - 1;
  const int32_t ylast = int32_t(rows >> 16), yfirst = int32_t(rows & 0xFFFF);
  const int32_t xlast = int32_t(cols >> 16), xfirst = int32_t(cols & 0xFFFF);
  if (ylast - y0 < 0 || yfirst - y1 > 0 || xlast - x0 < 0 || xfirst - x1 > 0) return false;
  const int32_t ct = y0 < yfirst ? yfirst - y0 : 0, cb = ylast < y1 ? y1 - ylast : 0;
  const int32_t cl = x0 < xfirst ? xfirst - x0 : 0, cr = xlast < x1 ? x1 - xlast : 0;
  *a = {x0 + cl, y0 + ct, x1 - x0 + 1 - cl - cr, y1 - y0 + 1 - ct - cb, ct, cl};
  return true;
}

// An area for the HD renderer: its pixels' edges (w / h rounded up to whole blocks of bw / bh), and which view edges
// it reached.
HdArea AreaOf(const Local& m, const Area& a, int bw = 1, int bh = 1) {
  const uint32_t rows = m.U32(0x20100034), cols = m.U32(0x20100030);
  const int32_t ylast = int32_t(rows >> 16), yfirst = int32_t(rows & 0xFFFF);
  const int32_t xlast = int32_t(cols >> 16), xfirst = int32_t(cols & 0xFFFF);
  const int32_t w = (a.w + bw - 1) / bw * bw, h = (a.h + bh - 1) / bh * bh;
  const uint8_t edges = uint8_t((a.x <= xfirst) | (a.x + a.w >= xlast) << 1 | (a.y <= yfirst) << 2 |
                                (a.y + a.h >= ylast) << 3);
  return {float(a.x) - 0.5f, float(a.y) - 0.5f, float(a.x + w) - 0.5f, float(a.y + h) - 0.5f, edges};
}

// Bilinear from four pixels and the 14-bit fractions, as the overlays' pixel loops do it (2.14 halves, wrapping).
Px Bilinear(const Px& p00, const Px& p10, const Px& p01, const Px& p11, int32_t fu, int32_t fv) {
  Px o;
  for (int ch = 0; ch < 3; ++ch) {
    const int16_t a = Scale(fu, int16_t(p10.c[ch] - p00.c[ch]));
    const int16_t b = Scale(fu, int16_t(p11.c[ch] - p01.c[ch]));
    const int16_t d = int16_t(b - int16_t(a + int16_t(p00.c[ch] - p01.c[ch])));
    o.c[ch] = int16_t(int16_t(p00.c[ch] + a) + Scale(fv, d));
  }
  return o;
}

constexpr uint32_t kTexture = 0x201005B0;

// Variant 2 ($2030088A): the texture (record word 9 = its bank offset; 16 x 16, wrapping) walked with steps that
// change as they go: u, v += a, b each pixel and a, b += word 6 (both halves); each row starts from the last by the
// row steps (words 7, 10), which change by word 11. Word 2, 3 = u, v at the area's centre. Keyed by its own
// brightness: dst + (texture - dst) * texture Y.
void LayerTexture(Ctx& ctx, const Frame& dst) {
  Local& m = ctx.m;
  ctx.chnorm = true;
  Area ar;
  if (!Clip(m, &ar)) return;
  const uint32_t toff = m.U32(kRec + 0x24);
  if (ctx.bank && toff + 0x400 <= ctx.bank_size)
    for (uint32_t i = 0; i < 0x400; ++i) m.b[(kTexture & 0xFFF) + i] = ctx.bank[toff + i];
  uint32_t w[16];
  for (int i = 0; i < 16; ++i) w[i] = m.U32(kRec + 4 * i);
  const uint32_t g = m.U32(0x2010003C), t = m.U32(0x20100040);
  const int32_t sx = int32_t(g >> 16), sy = int32_t(g & 0xFFFF), tx = int32_t(t >> 16), ty = int32_t(t & 0xFFFF);
  int32_t u = int32_t(w[2]), v = int32_t(w[3]);
  int32_t da = Mul(tx, int32_t(w[6]), 24), db = Mul(tx, int32_t(w[6] << 16), 24);
  int32_t a = Mul(tx, int32_t(w[4]), 8), b = Mul(tx, int32_t(w[5]), 8);
  int32_t rda = Mul(ty, int32_t(w[11]), 24), rdb = Mul(ty, int32_t(w[11] << 16), 24);
  int32_t ra = Mul(ty, int32_t(w[7]), 8), rb = Mul(ty, int32_t(w[10]), 8);
  // from the centre to the area's top ...
  for (int32_t k = Mul(sy, int32_t(w[1] << 16) >> 17, 16); ; ) {
    --k;
    u += ra; v += rb;
    ra -= rda; rb -= rdb;
    if (k == 0) break;
  }
  for (int32_t k = ar.cut_top; k != 0; --k) {
    u += ra; v += rb;
    ra += rda; rb += rdb;
  }
  // ... and to its left
  if (int32_t k = ar.cut_left - Mul(sx, int32_t(w[1]) >> 17, 16)) {
    const int32_t sgn = k < 0 ? -1 : 1;
    for (k = std::abs(k); k != 0; --k) {
      u += a; v += b;
      a += sgn * da; b += sgn * db;
    }
  }
  if (ctx.hd) {
    HdTexture f;
    f.area = AreaOf(m, ar);
    f.ox = ar.x; f.oy = ar.y;
    f.u0 = u; f.v0 = v; f.a = a; f.b = b; f.da = da; f.db = db; f.ra = ra; f.rb = rb; f.rda = rda; f.rdb = rdb;
    HdTex& t = ctx.hd->textures.emplace_back();
    for (uint32_t i = 0; i < 256; ++i) {
      t[i] = Hd(m.U32(kTexture + 4 * i));
      t[i].pad = t[i].c[0] / 16384.f;  // the key
    }
    f.tex = uint32_t(ctx.hd->textures.size() - 1);
    Note(ctx, f);
  }
  if (!ctx.pixels) return;
  for (int32_t row = 0; row < ar.h; ++row) {
    int32_t pu = u, pv = v, pa = a, pb = b;
    for (int32_t x = 0; x < ar.w; x += 64) {
      const int32_t len = std::min<int32_t>(64, ar.w - x);
      for (int32_t i = 0; i < len; ++i) {
        auto at = [&](int32_t uu, int32_t vv) {
          return Load(m.U32(kTexture + ((uint32_t(vv) >> 16 & 15) * 16 + (uint32_t(uu) >> 16 & 15)) * 4));
        };
        const Px tex = Bilinear(at(pu, pv), at(pu + 0x10000, pv), at(pu, pv + 0x10000), at(pu + 0x10000, pv + 0x10000),
                                Fraction(ctx, pu), Fraction(ctx, pv));
        const int px = ar.x + x + i, py = ar.y + row;
        const uint32_t old = Get(dst, px, py);
        const Px d = Load(old);
        Px o;
        for (int ch = 0; ch < 3; ++ch) o.c[ch] = int16_t(d.c[ch] + Scale(tex.c[0], int16_t(tex.c[ch] - d.c[ch])));
        Put(dst, px, py, Store(o, old));
        pu += pa; pv += pb;
        pa += da; pb += db;
      }
      pu += pa;  // each 64-pixel chunk ends with u one step further on (but not v): the loop's rts delay slots
                 // (Jeff's LLAMA tutorial warp5: x kept one xi ahead, never taken back; warp6 added sub xi,x)
    }
    u += ra; v += rb;
    ra += rda; rb += rdb;
  }
}

// Variant 1 ($2030050C): the previous frame, moved by word 2 (x << 16 | y, added to the source position as DMA
// coordinates: 11 bits each, wrapping through the 360-wide buffer), pulled toward colour word 3 by word 4 (2.30, top
// half): c + (src - c) * k. Nothing without a previous frame.
void LayerCopy(Ctx& ctx, const Frame& src, const Frame& dst) {
  Local& m = ctx.m;
  Area ar;
  if (!Clip(m, &ar)) return;
  if (m.U32(0x201001A8) == 0) return;
  ctx.chnorm = true;
  const uint32_t off = m.U32(kRec + 8);
  const int32_t dx = int32_t(off >> 16), dy = int32_t(off & 0xFFFF);
  const Px c = Load(m.U32(kRec + 0xC));
  const int32_t k = int32_t(m.U32(kRec + 0x10)) >> 16;
  if (ctx.hd) {  // the DMA's 11-bit coordinates as a signed move
    auto s11 = [](int32_t v) { v &= 0x7FF; return float(v >= 0x400 ? v - 0x800 : v); };
    Note(ctx, HdCopy{AreaOf(m, ar), s11(dx), s11(dy), Hd(m.U32(kRec + 0xC)), float(k) / 16384.f});
  }
  if (!ctx.pixels) return;
  for (int32_t y = ar.y; y < ar.y + ar.h; ++y)
    for (int32_t x = ar.x; x < ar.x + ar.w; ++x) {
      const uint32_t sx = uint32_t(x + dx) & 0x7FF, sy = uint32_t(y + dy) & 0x7FF;
      const size_t at = size_t(sy) * size_t(src.stride) + sx;  // linear, as the DMA addresses it
      const uint32_t s = at < size_t(src.stride) * size_t(src.rows)
                               ? Get(src, int(at % size_t(src.stride)), int(at / size_t(src.stride)))
                               : 0x10808000;  // rows never drawn: black, as cleared
      const Px p = Load(s);
      Px o;
      for (int ch = 0; ch < 3; ++ch) o.c[ch] = int16_t(c.c[ch] + Scale(k, int16_t(p.c[ch] - c.c[ch])));
      Put(dst, x, y, Store(o, s));
    }
}

// Variant 3 ($20300696): word 2 written as it is (a DMA fill) over the area in 8 x 4 blocks - so the area rounded up
// to whole blocks (rows by DMA's y, 8 bits). Word 14 nonzero (left half a, right half b): four bars instead, each
// clipped and filled - (x, y, a, h), (w - a, y, a + 6, h), (x, y, w, b), (x, h - b - 4, w, a + 6) from words 0 / 1
// = y << 16 | x, h << 16 | w - written into the record, so the next band starts from the last bar.
void LayerFill(Ctx& ctx, const Frame& dst) {
  Local& m = ctx.m;
  auto fill = [&]() {
    Area ar;
    if (!Clip(m, &ar)) return;
    const uint32_t colour = m.U32(kRec + 8);
    Note(ctx, HdFill{AreaOf(m, ar, 8, 4), Hd(colour)});
    if (!ctx.pixels) return;
    for (int32_t by = 0; by < ar.h; by += 4)
      for (int32_t bx = 0; bx < ar.w; bx += 8)
        for (int32_t j = 0; j < 4; ++j)
          for (int32_t i = 0; i < 8; ++i) {
            const int32_t y = ((ar.y + by) & 0xFF) + j, x = ar.x + bx + i;
            if (x >= 0 && x < dst.stride && y < dst.rows) Put(dst, x, y, colour);
          }
  };
  const uint32_t bars = m.U32(kRec + 0x38);
  if (!bars) { fill(); return; }
  const uint32_t a = bars >> 16, b = bars & 0xFFFF;
  const uint32_t w0 = m.U32(kRec), w1 = m.U32(kRec + 4);
  const uint32_t x = w0 & 0xFFFF, y = w0 >> 16, w = w1 & 0xFFFF, h = w1 >> 16;
  auto bar = [&](uint32_t bx, uint32_t by, uint32_t bw, uint32_t bh) {
    m.Set(kRec, by << 16 | (bx & 0xFFFF));
    m.Set(kRec + 4, bh << 16 | (bw & 0xFFFF));
    fill();
  };
  bar(x, y, a, h);
  bar(w - a, y, a + 6, h);
  bar(x, y, w, b);
  bar(x, h - b - 4, w, a + 6);
}

}  // namespace

void Layer(Ctx& ctx, const Frame& src, const Frame& dst) {
  const int variant = int(ctx.m.U32(kRec + 0x3C) >> 8 & 0xFF);
  if (variant == 1) LayerCopy(ctx, src, dst);
  else if (variant == 2) LayerTexture(ctx, dst);
  else if (variant == 3) LayerFill(ctx, dst);
}

// ---- the object (routine 6): soft thick lines along a shape stream
namespace {

// Multiply with a shift that may be negative (a left shift) - the MPE's mul >>rN.
int32_t MulR(int32_t a, int32_t b, int sh) {
  const int64_t p = int64_t(a) * int64_t(b);
  if (sh >= 64) return p < 0 ? -1 : 0;
  if (sh <= -64) return 0;
  return int32_t(sh >= 0 ? p >> sh : int64_t(uint64_t(p) << -sh));
}
// The reciprocal with a zero guard (the routine returns at once for 0: mantissa 0, exponent 0 - e).
int32_t RecipZ(const Local& m, int32_t x, int* e) {
  if (x == 0) { *e = -*e; return 0; }
  return Recip(m, x, e);
}
// RecipZ(x, e_in) shifted by its exponent - sub (sequenced: the exponent is only known after the call).
int32_t RecipLs(const Local& m, int32_t x, int e_in, int sub) {
  int e = e_in;
  const int32_t r = RecipZ(m, x, &e);
  return Ls(r, e - sub);
}
// 1 / sqrt ($20300E06): table guess at $201006B0 and two Newton steps (y * (3 - x y^2) / 2). *e in / out as Recip.
int32_t InvSqrt(const Local& m, int32_t x, int* e) {
  int32_t r2 = ((Msb(x) - *e + 1) & ~1);
  const int32_t r7 = r2 + *e;
  r2 >>= 1;
  const int32_t r4 = int32_t(m.U32((0x201006B0u + uint32_t(As(x, r7 - 10))) & ~3u));
  int32_t r6 = MulR(r4, x, r7);
  r6 = 0x30000000 - MulR(r4, r6, 30);
  const int32_t y1 = MulR(r6, r4, 29);
  int32_t r0 = MulR(y1, x, r7);
  r0 = MulR(y1, r0, 30);
  *e = 0x1D + r2;
  return MulR(y1, 0x30000000 - r0, 29);
}
// sqrt ($20300E60): x * (1 / sqrt x), the same table and steps. *e in / out.
int32_t Sqrt(const Local& m, int32_t x, int* e) {
  if (x == 0) return 0;
  const int32_t b = Msb(x), r4 = b - *e;
  const int32_t r3e = (r4 + 1) & ~1, r5 = r3e + *e;
  const int32_t y0 = int32_t(m.U32((0x201006B0u + uint32_t(As(x, r5 - 10))) & ~3u));
  int32_t r3 = MulR(y0, x, r5);
  r3 = 0x30000000 - MulR(y0, r3, 30);
  const int32_t y1 = MulR(r3, y0, 29);
  int32_t r0 = MulR(y1, x, r5);
  r0 = 0x30000000 - MulR(y1, r0, 30);
  r0 = MulR(y1, r0, 29);
  *e = 0x1D + (r3e >> 1) - r4;
  return MulR(x, r0, b);
}

// A pixel as the routine holds it in a vector of four registers: the high halves (Y, Cr, Cb as Px, the fourth
// byte << 8).
struct Px4 { int16_t c[4]; };
Px4 LoadZ(uint32_t w) {
  const Px p = Load(w);
  return {{p.c[0], p.c[1], p.c[2], int16_t((w & 0xFF) << 8)}};
}
int16_t MulHi(int32_t s, int16_t c) { return int16_t(uint32_t(int64_t(s) * c) << 2 >> 16); }  // mul_sv / mul_p >>#30

struct Obj {
  const Local* m;
  int32_t pen, c30, d68;                // pen width << 16, the moving edge's limit, +-pen
  int32_t x0, y0, x1, y1;               // the line, top point first (16.16)
  int32_t slope, steep, dl, el, inv2, k;  // dx / dy, dy / |dx|, dx / len, dy / len, 1 / len^2, intensity scale
  int32_t rx, ry;                       // 1 / the span in x / y (the colour's position along the line)
  bool left;                            // the line goes left from the top
  Px4 base, delta;                      // colour at the top point, bottom - top
};

// One run of n pixels of row y from x (16.16, whole pixels). r6: carried from run to run (see Segment).
void ObjRun(const Obj& o, const Frame& dst, int32_t x, int32_t y, int n, int32_t& r6) {
  const Local& m = *o.m;
  const int32_t r25 = y - o.y0;
  int32_t r19 = x - o.x0;
  int32_t r24 = o.left ? o.x0 - x : x - o.x0;
  const int32_t sgn = o.left ? -1 : 1;
  r24 = Mul(o.steep, r24, 20) + o.y0;
  r24 = Mul(o.dl, y - r24, 28);
  int32_t r23 = -o.dl;
  int32_t r0 = Mul(o.dl, o.steep >> 4, 28) * sgn;
  const int32_t r3 = o.el;
  if (o.slope == 0) { r24 = o.x0 - x; r0 = 0x10000; r23 = 0; }
  int32_t r27 = int32_t(uint32_t(x) & 0xFFFF0000u);
  const int32_t ryf = int32_t(uint32_t(o.ry) & 0xFFFF0000u);
  int32_t r15 = Mul(o.rx, std::abs(o.x1 - r27 + o.d68), 15) + Mul(ryf, std::abs(o.y1 - y + o.pen), 15);
  const int px0 = x >> 16, py = y >> 16;
  for (int i = 0; i < n; ++i) {
    const int32_t s24 = r24, s27 = r27;
    int32_t r6n = Mul(r24, r6, 28) + r19;
    int32_t r2 = Mul(r24, r23, 28);
    int32_t r4 = Mul(o.x0 - r27, o.x0 - r27, 16);
    const bool before = int64_t(r2) + r25 < 0;
    r2 = Mul(r2 + r25, r2 + r25, 32);
    r6 = Mul(r6n, r6n, 32);
    int32_t a24 = std::abs(r24);
    const bool outside = o.pen < a24;
    r24 = o.pen - a24;
    int32_t r5 = Mul(o.y0 - y, o.y0 - y, 16);
    r6 = r2 + r6;
    Px4 v7;
    for (int c = 0; c < 4; ++c) v7.c[c] = MulHi(r15 >> 16, o.delta.c[c]);
    int32_t r14 = o.d68;
    enum { kDraw, kCap, kSkip } path;
    if (before) path = kCap;
    else if (outside) path = kSkip;
    else {
      r6 = Mul(o.inv2, r6, 16);
      r4 = o.x1 - r27;
      r14 += r4;
      r5 = Mul(o.y1 - y, o.y1 - y, 16);
      r4 = Mul(r4, r4, 16);
      r14 = std::abs(r14);
      path = r6 >= 0x3FFF ? kCap : kDraw;
    }
    if (path == kCap) {  // round end: the distance to the end point
      const int32_t p2 = Mul(o.pen, o.pen, 16);
      r4 = r4 + r5;
      r14 = std::abs(o.x1 - r27 + o.d68);
      if (p2 < r4) path = kSkip;
      else {
        int e = 16;
        const int32_t sq = Sqrt(m, r4, &e);
        r24 = o.pen - Ls(sq, e - 16);
        path = kDraw;
      }
    }
    if (path == kDraw) {
      const int32_t t15 = o.y1 - y + o.pen;
      r14 = Mul(o.rx, r14, 15);
      const int32_t r15n = Mul(ryf, t15, 15);
      for (int c = 0; c < 4; ++c) v7.c[c] = int16_t(o.base.c[c] + v7.c[c]);
      const uint32_t old = Get(dst, px0 + i, py);
      const Px d = Load(old);
      const int32_t r31 = Mul(o.k, int32_t(uint32_t(uint16_t(v7.c[3])) << 16), 29);
      const int32_t a = Mul(r31, r24, 16);
      Px out;
      for (int c = 0; c < 3; ++c) out.c[c] = int16_t(d.c[c] + MulHi(a >> 16, int16_t(v7.c[c] - d.c[c])));
      Put(dst, px0 + i, py, Store(out, old));
      r15 = r14 + r15n;
    }
    r24 = s24 - r0;
    r27 = s27 + 0x10000;
    r19 += 0x10000;
    r6 = r3;
  }
}

// One line from shape point a to b (x << 16 | y, shape units): placed, its colours, then drawn row by row in bands.
void Segment(Ctx& ctx, const Frame& dst, uint32_t wa, uint32_t wb) {
  Local& m = ctx.m;
  ctx.chnorm = true;
  Obj o;
  o.m = &m;
  const uint32_t style = m.U32(kRec + 0x14);
  int32_t pen = int32_t(style & 0xFF);
  const int32_t k0 = int32_t(style >> 2);
  const int32_t t20 = int32_t(m.U32(0x20100C10)), t21 = int32_t(m.U32(0x20100C14));
  const int32_t t22 = int32_t(m.U32(0x20100C18)), t23 = int32_t(m.U32(0x20100C1C));
  const uint32_t centre = m.U32(kRec);
  auto place = [&](uint32_t w, int32_t* X, int32_t* Y) {
    const int32_t py = int32_t(w << 16) >> 16, pxx = int32_t(w) >> 16;
    *Y = Mul(t22, py, 14) + Mul(t23, pxx, 14);
    *X = Mul(t20, py, 14) + Mul(t21, pxx, 14);
    *X += int32_t(centre & 0xFFFF0000u);
    *Y += int32_t(centre << 16);
  };
  int32_t r8, r9, r10, r11;
  place(wa, &r8, &r9);
  place(wb, &r10, &r11);
  const uint32_t half = m.U32(0x2010003C);
  r9 = Mul(int32_t(half & 0xFFFF), r9, 16); r11 = Mul(int32_t(half & 0xFFFF), r11, 16);
  r8 = Mul(int32_t(half >> 16), r8, 16); r10 = Mul(int32_t(half >> 16), r10, 16);
  const bool swapped = r11 < r9;
  if (swapped) { std::swap(r8, r10); std::swap(r9, r11); }
  o.x0 = r8; o.y0 = r9; o.x1 = r10; o.y1 = r11;
  int32_t dy = r11 - r9;
  const int32_t least = ctx.newer ? 0x1000 : 0x100;
  if (dy < least) dy = least;
  int32_t dx = r10 - r8;
  if (std::abs(dx) < least) dx = least;
  r8 >>= 16; r9 >>= 16; r10 >>= 16;
  o.left = dx < 0;
  o.c30 = int32_t(uint32_t(o.left ? r10 - pen : r10 + pen) << 16);
  // colours: base at the top point, delta to the bottom one
  const Px4 c1 = LoadZ(m.U32(kRec + 8)), c2 = LoadZ(m.U32(kRec + 12));
  o.base = swapped ? c2 : c1;
  const Px4& other = swapped ? c1 : c2;
  for (int c = 0; c < 4; ++c) o.delta.c[c] = int16_t(other.c[c] - o.base.c[c]);
  o.rx = o.ry = 0;
  {
    const int32_t adx = std::abs(dx);
    int e = 0;
    if (dy > adx) {
      const int32_t q = int32_t(uint32_t(dy) >> 16) + 1 + (pen << 1);
      const int32_t r = RecipZ(m, q, &e);
      o.ry = Ls(r, e - 29);
    } else {
      const int32_t q = int32_t(uint32_t(adx) >> 16) + 1 + (pen << 1);
      const int32_t r = RecipZ(m, q, &e);
      o.rx = Ls(r, e - 29);
    }
  }
  const int32_t invdy = RecipLs(m, dy, 16, 20);
  int32_t rows = int32_t(uint32_t(dy) >> 16);           // rows to draw (+ the pen above and below)
  const int32_t main_rows = 1 + int32_t(uint32_t(dy) >> 16);
  int32_t len2 = Mul(dx, dx, 32) + Mul(dy, dy, 32);     // length^2
  o.slope = Mul(dx, invdy, 20);
  int e = 0;
  int32_t is = InvSqrt(m, len2, &e);
  is = Ls(is, e - 0x1C);
  o.dl = Mul(dx, is, 16);
  o.el = Mul(dy, is, 16);
  o.steep = Mul(RecipLs(m, std::abs(dx), 16, 20), dy, 16);
  o.k = Mul(RecipLs(m, pen, 0, 16), k0, 16);
  rows += 2 * pen;
  if (o.steep == 0) { o.steep |= 0x100; o.dl = o.left ? -0x10000000 : 0x10000000; }
  if (o.slope == 0) o.el = 0x10000000;
  pen <<= 16;
  o.pen = pen;
  o.d68 = o.left ? -pen : pen;
  m.Set(0x20100D68, uint32_t(o.d68));
  int32_t r12 = int32_t(uint32_t(r8) << 16), r13 = int32_t(uint32_t(r9) << 16);
  if (!(len2 > 0)) len2 = 1;
  o.inv2 = RecipLs(m, len2, 0, 30);
  const int32_t a1 = Mul(pen, std::abs(o.dl), 27);
  r10 = r12 + pen;
  r12 -= pen;
  r13 -= pen;
  int32_t cap_rows = int32_t(uint32_t(a1) >> 16) + 1;  // r23
  r10 += 0x10000;
  m.Set(0x20100C20, uint32_t(o.x0));
  m.Set(0x20100C24, uint32_t(o.y0));
  if (ctx.hd) {
    HdLine f;  // in the stream's order (the top end first was ours)
    const int32_t ax = swapped ? o.x1 : o.x0, ay = swapped ? o.y1 : o.y0;
    const int32_t bx = swapped ? o.x0 : o.x1, by = swapped ? o.y0 : o.y1;
    f.ax = ax * k16; f.ay = ay * k16; f.bx = bx * k16; f.by = by * k16;
    f.pen = o.pen * k16;
    f.k = std::ldexp(double(o.k), -43);
    for (int c = 0; c < 3; ++c) { f.ca.c[c] = c1.c[c]; f.cb.c[c] = c2.c[c]; }
    f.ca.pad = c1.c[3];  // the fourth byte << 8 (alpha)
    f.cb.pad = c2.c[3];
    Note(ctx, f);
  }
  if (!ctx.pixels) return;
  // bands
  const int32_t per = int32_t(m.U32(0x20100020)), stride = int32_t(m.U32(0x20100024));
  const int32_t idx = int32_t(m.U32(0x2010018C));
  const uint32_t rr = m.U32(0x20100034);
  const int32_t first = int32_t(rr & 0xFFFF), last = int32_t(rr >> 16);
  const int32_t step = int32_t(uint32_t(per) * uint32_t(stride)), base_row = int32_t(uint32_t(per) * uint32_t(idx));
  const uint32_t xr = m.U32(0x20100030);
  const int32_t xmax = int32_t(uint32_t(int32_t(xr) >> 16) << 16), xmin = int32_t(xr << 16);
  for (int32_t band = 0;; ++band) {
    int32_t bs = int32_t(uint32_t(step) * uint32_t(band)) + base_row, be = bs + per;
    const int32_t top = r13 >> 16, end = rows + top + 1;
    bool next = false;
    if (be < first) next = true;
    else {
      if (!(first < bs)) bs = first;
      if (bs >= last) return;
      if (be - last > 0) be = last;
      if (bs >= end) return;
      if (top >= be) next = true;
    }
    if (!next) {
      int32_t over = be < end ? be - end : 0;
      int32_t skip, r1;
      if (bs - top < 0) { skip = 0; r1 = over; }
      else { skip = bs - top; r1 = over - skip; }
      int32_t c23 = cap_rows, m25 = main_rows, n19 = rows, e10 = r10, e12 = r12, y13 = r13;
      // The pixel loop's along-the-line term starts each run from dy / len - except the band's first run, which
      // starts from the row count (the N501 does it so; it only moves the first pixel's colour position).
      int32_t r6 = rows;
      int32_t r3 = 0, r2 = skip;
      const bool ge1 = c23 >= skip;
      c23 -= skip;
      const bool ge2 = m25 >= skip;
      m25 -= skip;
      if (!ge1) r3 = int32_t(uint32_t(o.slope) * uint32_t(c23));
      if (!ge2) {
        r2 += m25;
        const int32_t r30 = Mul(pen, o.dl, 27);
        if (!o.left) e10 += r30; else e12 += r30;
      }
      r2 = int32_t(uint32_t(o.slope) * uint32_t(r2));
      if (!o.left) { e10 += r2; e12 -= r3; } else { e12 += r2; e10 -= r3; }
      y13 += int32_t(uint32_t(skip) << 16);
      e10 = e10 >= 0 ? e10 + 0x10000 : -(std::abs(e10) + 0x10000);
      n19 += r1;
      if (!o.left) { if (e10 > o.c30) e10 = o.c30; }
      else { if (e12 < o.c30) e12 = o.c30; }
      for (;;) {
        int32_t L = e12, R = e10;
        if (!(R < xmin) && !(L >= xmax)) {
          if (L < xmin) L = xmin;
          if (!(R < xmax)) R = xmax;
          if (R - L > 0) {
            int32_t left = (R - L) >> 16;
            L = int32_t(uint32_t(L) & 0xFFFF0000u);
            do {
              left -= 32;
              const int n = left < 0 ? 32 + left + 1 : 32;
              ObjRun(o, dst, L, y13, n, r6);
              L += n << 16;
            } while (left >= 0);
          }
        }
        // the edges move on: the leading one by the slope, the trailing one too once the cap rows are done
        const bool ge = c23 >= 0;
        --c23;
        if (!o.left) {
          if (!ge) e12 += o.slope;
          e10 += o.slope;
          if (!(e10 < o.c30)) e10 = o.c30;
        } else {
          if (!ge) e10 += o.slope;
          e12 += o.slope;
          if (!(e12 > o.c30)) e12 = o.c30;
        }
        y13 += 0x10000;
        if (--n19 < 0) break;
      }
    }
    if (stride == 0) return;
  }
}

}  // namespace

void Object(Ctx& ctx, const Frame& dst) {
  Local& m = ctx.m;
  m.Set(0x20100D70, 0);
  const uint32_t pal = ctx.newer ? 0x20100048 : 0x20100D80;
  int32_t c, s;
  SinCos(m.U32(kRec + 0x18), &c, &s);
  const uint32_t size = m.U32(kRec + 0x10);
  const int32_t sx = int32_t(size << 6) >> 14, sy = int32_t(size << 22) >> 14;
  m.Set(0x20100C10, uint32_t(Mul(sx, c, 16)));
  m.Set(0x20100C14, uint32_t(Mul(sy, -s, 16)));
  m.Set(0x20100C18, uint32_t(Mul(sx, s, 16)));
  m.Set(0x20100C1C, uint32_t(Mul(sy, c, 16)));
  const uint32_t bank_addr = m.U32(0x20100194);
  const uint32_t off = m.U32(kRec + 0x1C);
  auto word = [&](uint32_t i) -> uint32_t {
    const size_t p = size_t(off) + 4 * size_t(i);
    if (!ctx.bank || p + 4 > ctx.bank_size) return 0x80000001u;  // past the bank: end
    const uint8_t* b = ctx.bank + p;
    return uint32_t(b[0]) << 24 | uint32_t(b[1]) << 16 | uint32_t(b[2]) << 8 | b[3];
  };
  constexpr uint32_t kNone = 0x80808080u;
  uint32_t i = 0, prev = kNone;
  for (int guard = 0; guard < 1 << 20; ++guard) {
    const uint32_t w = word(i);
    if ((w >> 16) != 0x8000) {
      if (prev != kNone) { Segment(ctx, dst, prev, w); prev = kNone; continue; }  // then the same point again as a move
      prev = w;
      ++i;
      continue;
    }
    ++i;
    switch (w & 15) {
      case 0: case 5:  // style (record word 5's high half)
        m.Set(kRec + 0x14, word(i) << 16 | (m.U32(kRec + 0x14) & 0xFFFF));
        ++i; prev = kNone; break;
      case 2: prev = kNone; break;  // pen up
      case 3: m.Set(kRec + 8, word(i)); ++i; break;
      case 4: m.Set(kRec + 12, word(i)); m.Set(kRec + 8, word(i + 1)); i += 2; break;
      case 6: {  // a 16-colour palette from the bank
        const uint32_t a = word(i) - bank_addr;
        for (uint32_t k = 0; k < 16; ++k) {
          const size_t p = size_t(a) + 4 * k;
          uint32_t v = 0;
          if (ctx.bank && p + 4 <= ctx.bank_size)
            v = uint32_t(ctx.bank[p]) << 24 | uint32_t(ctx.bank[p + 1]) << 16 | uint32_t(ctx.bank[p + 2]) << 8 | ctx.bank[p + 3];
          m.Set(pal + 4 * k, v);
        }
        ++i; prev = kNone; break;
      }
      case 7:
        m.Set(kRec + 8, m.U32(pal + 4 * ((w >> 8) & 15)));
        m.Set(kRec + 12, m.U32(pal + 4 * ((w >> 12) & 15)));
        break;
      case 8: m.Set(0x20100D70, m.U32(0x20100D70) + uint32_t(int32_t(w << 16) >> 20)); break;
      case 9: m.Set(0x20100D70, word(i)); ++i; break;
      default: return;  // 1: end
    }
  }
}

// ---- the rays (routine 7): a shape stream for the object to draw
namespace {

// The stream goes out through a 64-word buffer at $20100880, DMA'd into the bank at header +0x28 whenever it fills.
// At the end the routine sends the part filled plus one word more (whatever the buffer held there) - kept, so the
// bank matches the N501's word for word.
struct Stream {
  Ctx& ctx;
  uint32_t dest;  // bank offset
  int n = 0;
  static constexpr uint32_t kBuf = 0x20100880;
  explicit Stream(Ctx& c) : ctx(c), dest(c.m.U32(0x20100028)) {}
  void Send(int words) {
    for (int i = 0; i < words; ++i) {
      const size_t p = size_t(dest) + 4 * size_t(i);
      if (!ctx.bank || p + 4 > ctx.bank_size) break;
      const uint32_t w = ctx.m.U32(kBuf + 4 * uint32_t(i));
      ctx.bank[p] = uint8_t(w >> 24); ctx.bank[p + 1] = uint8_t(w >> 16);
      ctx.bank[p + 2] = uint8_t(w >> 8); ctx.bank[p + 3] = uint8_t(w);
    }
  }
  void Put(uint32_t w) {
    ctx.m.Set(kBuf + 4 * uint32_t(n), w);
    if (++n == 64) { Send(64); dest += 0x100; n = 0; }
  }
  void Point(int32_t x, int32_t y) { Put((uint32_t(x) >> 16) << 16 | (uint32_t(y) >> 16)); }
  void Colours(uint32_t c2, uint32_t c1) { Put(0x80000004u); Put(c2); Put(c1); }
  void PenUp() { Put(0x80000002u); }
  void End() { Put(0x80000001u); if (n > 0) Send(n + 1); }
  // A line (16.16 shape units) and its mirror images, by the flag bits (record word 2's low byte): bits 0-3 =
  // (x, y), (x, -y), (-x, -y), (-x, y); bits 4-7 the same with x and y swapped. Each is followed by a pen up,
  // drawn or not.
  void Line(int32_t x0, int32_t y0, int32_t x1, int32_t y1, uint32_t flags) {
    for (int pass = 0; pass < 2; ++pass) {
      const uint32_t f = flags >> (4 * pass);
      int32_t a = x0, b = y0, c = x1, d = y1;
      // pass 2 starts from (y, -x): the first pass leaves x negated, then swaps
      if (pass) { a = y0; b = -x0; c = y1; d = -x1; }
      for (int k = 0; k < 4; ++k) {
        if (f >> k & 1) { Point(a, b); Point(c, d); }
        PenUp();
        if (k == 0 || k == 2) { b = -b; d = -d; }
        else if (k == 1) { a = -a; c = -c; }
      }
    }
  }
};

// sin / cos as the routines' $203004E0 table (same code as $20300E4C in the feedback).
void Sc(uint32_t a, int32_t* c, int32_t* s) { SinCos(a, c, s); }

// "|((v << 4) & 0x1FE) - 0xFF|"-style triangle of a phase, used for the colour drift.
int32_t Tri(int32_t v) { return std::abs((v & 0x1FE) - 0xFF); }

// Variant 1 ($20300C3E): the spectrum ring if word 2 asks, then a burst of rays from a centre that moves on a Lissajous path (words 0, 1 = its phases,
// 3 = its radius, 8, 9 = its offset); word 7 = the first ray's angle, + word 6 per ray; length from the audio
// (word 4 + word 5 per ray, bouncing at the buffer's end); word 12 = rays, 13 / 14 = phase steps per ray.
void RaysRing(Ctx& ctx, Stream& st);
void RaysBurst(Ctx& ctx, Stream& st) {
  RaysRing(ctx, st);  // the ring first, when word 2 asks for it (as variants 2-5), on the audio words
  Local& m = ctx.m;
  if (ctx.window_hi)  // then the window's second half over them (64 words from header +0x44)
    for (uint32_t i = 0; i < 0x100; ++i) m.b[(0x9D0 + i) & 0xFFF] = ctx.window_hi[i];
  auto W = [&](int i) { return int32_t(m.U32(kRec + 4 * uint32_t(i))); };
  int32_t count = W(12);
  const int32_t dph0 = W(13), dph1 = W(14);
  int32_t len = W(4), dlen = W(5);
  const int32_t dang = W(6);
  int32_t ph0 = W(0), ph1 = W(1), ang = W(7);
  const int32_t radius = W(3);
  uint32_t audio = 0x201009D0;
  int32_t step = 4;
  do {
    int32_t lo = int32_t((m.U32(audio) << 5) >> 27);
    // colour: Y and Cb drift with the audio block's levels, Cr with the centre's phase; clamped by words 10, 11
    int32_t r1 = Tri((int32_t(m.U32(0x20100AF8)) + int32_t(m.U32(0x20100B08))) * 16 + int32_t(m.U32(0x20100B0C)));
    r1 = (r1 - 0x7F) >> 2;
    int32_t cb = 0xC0 - (int32_t(m.U32(0x20100B0C)) << 1) + r1;
    r1 = Tri((int32_t(m.U32(0x20100B04)) + int32_t(m.U32(0x20100AF4))) * 16);
    r1 = (r1 - 0x7F) >> 2;
    const uint32_t w10 = m.U32(kRec + 0x28), w11 = m.U32(kRec + 0x2C);
    int32_t y = 0xC0 + r1;
    if (!(y < int32_t(w10 & 0xFF))) y = int32_t(w10 & 0xFF);
    if (!(y > int32_t(w10 >> 8 & 0xFF))) y = int32_t(w10 >> 8 & 0xFF);
    if (!(cb < int32_t(w10 >> 16 & 0xFF))) cb = int32_t(w10 >> 16 & 0xFF);
    if (!(cb > int32_t(w10 >> 24))) cb = int32_t(w10 >> 24);
    lo |= cb << 8;
    int32_t cr = Tri(int32_t(uint32_t(ph0) >> 7));
    if (!(cr < int32_t(w11 & 0xF7))) cr = int32_t(w11 & 0xF7);
    if (!(cr > int32_t(w11 >> 8 & 0xFF))) cr = int32_t(w11 >> 8 & 0xFF);
    const uint32_t yy = uint32_t(y) << 24;
    const uint32_t c2 = (uint32_t(0xE0 - cr + 0x10) << 16 | uint32_t(lo)) | yy;
    const uint32_t c1 = (uint32_t(cr + 0x10) << 16 | (uint32_t(lo) >> 8 << 8)) | yy;
    st.Colours(c2, c1);
    // the centre
    int32_t c, s, c0, s0;
    Sc(uint32_t(ph0), &c0, &s0);
    Sc(uint32_t(ph1), &c, &s);
    const int32_t ax = Mul(radius, c0, 30) + W(8), ay = Mul(radius, s, 30) + W(9);
    // the ray
    Sc(uint32_t(ang), &c, &s);
    int32_t lvl = int32_t(m.U32(audio));
    audio += uint32_t(step);
    if (!(int32_t(audio - 0x20100AD0u) < 0)) { step = -step; dlen = -dlen; audio += uint32_t(step); }
    lvl = std::abs(int32_t(uint32_t(lvl) << 5)) + 0x02000000;
    lvl = Mul(len, lvl, 24);
    len += dlen;
    const int32_t bx = Mul(lvl, c, 34) + ax, by = Mul(lvl, -s, 34) + ay;
    m.Set(0x201009A0, uint32_t(bx));
    m.Set(0x201009A4, uint32_t(by));
    st.Line(ax, ay, bx, by, m.U32(kRec + 8) & 0xFF);
    ph0 += dph0;
    ph1 += dph1;
    ang += dang;
  } while (--count > 0);
}

// The spectrum ring ($203009EA, when word 2 bit 16 + 2 is set; variants 2-5 draw it first): 48 segments stepping left
// from x 0x150, heights from the audio words' magnitudes (msb), a quarter size, mirrored by word 2's second byte.
void RaysRing(Ctx& ctx, Stream& st) {
  Local& m = ctx.m;
  const uint32_t w2 = m.U32(kRec + 8);
  if (!(w2 >> 18 & 1)) return;
  int32_t x = 0x01500000;
  const int32_t base = 0x00E00000;
  uint32_t a = 0x201009D0;
  uint32_t col = 0xE0E87700u;
  for (int k = 0; k < 0x30; ++k) {
    const int32_t l1 = Msb(int32_t(m.U32(a))) * 2;
    a += 4;
    const int32_t l2 = Msb(int32_t(m.U32(a))) * 2;
    st.Colours(uint32_t(l2) | col, uint32_t(l1) | col);
    const int32_t x0 = x;
    x -= 0x70000;
    auto q = [](int32_t v) { return Mul(0x4000, v, 16); };
    st.Line(q(x0), q(base - (l1 << 18)), q(x), q(base - (l2 << 18)), w2 >> 8 & 0xFF);
    col = col - 0x40000 + 0x200;
  }
}

// Variant 2 ($20300AEA): rings of zigzag stars, one per audio word pair (word 6 rings, word 4 points each, word 5 the
// angle step): the points alternate between two radii from the audio (scaled by word 3 in x, word 9 in y), round a
// centre (words 10, 11); colours words 12 / 13, swapped on every other line.
void RaysStar(Ctx& ctx, Stream& st) {
  Local& m = ctx.m;
  auto W = [&](int i) { return int32_t(m.U32(kRec + 4 * uint32_t(i))); };
  RaysRing(ctx, st);
  int32_t ang = W(0), rings = W(6), off = W(7), cx = W(10), cy = W(11), c16 = W(12), c17 = W(13);
  uint32_t p = 0x20100AF0;
  const uint32_t flags = uint32_t(W(2)) & 0xFF;
  do {
    int32_t points = W(4);
    const int32_t dang = W(5);
    int32_t r10 = int32_t(m.U32(p));
    p += 4;
    const int32_t s16 = c16, s17 = c17;
    int32_t r11 = int32_t(m.U32(p));
    const int32_t sh = -((4 - int32_t((p - 0x20100AF0u) >> 5)) + 6);
    r10 = Ls(r10, sh) + off;
    r11 = Ls(r11, sh) + off;
    const int32_t sx = W(3), sy = W(9);
    const int32_t rx0 = Mul(sx, r10, 16), rx1 = Mul(sx, r11, 16), ry0 = Mul(sy, r10, 16), ry1 = Mul(sy, r11, 16);
    int32_t lvl = int32_t((uint32_t(m.U32(p - 4)) + m.U32(p)) >> 8);
    if (!(lvl < 0x2F)) lvl = 0x2F;
    if (!(lvl > 0)) lvl = 0;
    c17 = int32_t((uint32_t(c17) >> 8) << 8 | uint32_t(lvl));
    c16 -= lvl << 25;
    c17 += lvl << 25;
    auto at = [&](int32_t a, int32_t rx, int32_t ry, int32_t* x, int32_t* y) {
      int32_t c, s;
      SinCos(uint32_t(a), &c, &s);
      *x = Mul(rx, c, 30) + cx;
      *y = Mul(ry, s, 30) + cy;
    };
    do {
      int32_t x1, y1, x2, y2, x3, y3;
      st.Colours(uint32_t(c17), uint32_t(c16));
      at(ang, rx0, ry0, &x1, &y1);
      ang += dang;
      at(ang, rx1, ry1, &x2, &y2);
      st.Line(x2, y2, x1, y1, flags);
      st.Colours(uint32_t(c16), uint32_t(c17));
      ang += dang;
      at(ang, rx0, ry0, &x3, &y3);
      st.Line(x3, y3, x2, y2, flags);
    } while (--points > 0);
    st.PenUp();
    c16 = s16; c17 = s17;
    c16 += 0x4000;
    c17 -= 0x100000;
    c16 -= 0x100000;
    off += int32_t(uint32_t(off) << 16);
    if (W(2) >> 16 & 1) ang = -ang;
    ang += W(8);
    cx += int32_t(uint32_t(cx) << 16);
    cy += int32_t(uint32_t(cy) << 16);
  } while (--rings > 0);
}

uint32_t StoreZ(const Px4& v) {
  return (Store(Px{{v.c[0], v.c[1], v.c[2]}}, 0) & ~0xFFu) | (uint16_t(v.c[3]) >> 8);
}

// Variant 4 ($20300686): branching trees. Word 1's low 5 bits = arms (and colour steps), at angle word 8 + word 3
// each, from the centre (word 0); each arm a trunk then a binary tree word 2 >> 24 deep, drawn depth first: branch
// angles from the audio and a random walk (an LFSR at $20100980), lengths from word 13 and the audio; leaves = a
// four-way star sized by the audio. Colours: a ramp (word 9 -> 11 by word 12, then -> word 10) by depth.
void RaysTree(Ctx& ctx, Stream& st) {
  Local& m = ctx.m;
  auto W = [&](int i) { return int32_t(m.U32(kRec + 4 * uint32_t(i))); };
  RaysRing(ctx, st);
  {
    const Px4 a = LoadZ(uint32_t(W(9))), b = LoadZ(uint32_t(W(11))), w = LoadZ(uint32_t(W(10)));
    Px4 v4;
    for (int c = 0; c < 4; ++c) v4.c[c] = int16_t(a.c[c] + MulHi(W(12) >> 16, int16_t(b.c[c] - a.c[c])));
    const int n = W(1) & 31;
    const int32_t step = RecipLs(m, n, 0, 30);
    int32_t t = 0;
    for (int i = 0; i <= n + 1; ++i) {
      Px4 v;
      for (int c = 0; c < 4; ++c) v.c[c] = int16_t(v4.c[c] + MulHi(t >> 16, int16_t(w.c[c] - v4.c[c])));
      t += step;
      m.Set(0x20100CB0 + 4 * uint32_t(i), StoreZ(v));
    }
  }
  uint32_t seed = m.U32(0x20100980);
  int arms = W(1) & 31;
  int32_t arm_ang = W(8);
  uint32_t src = kRec + 0x10;
  do {
    m.Set(0x20100CD4, m.U32(src));
    src += 4;
    m.Set(0x20100CD8, uint32_t(W(13)));
    m.Set(0x20100CDC, uint32_t(W(1)) >> 16);
    const int32_t a0 = arm_ang;
    arm_ang += W(3);
    // one arm ($20300742)
    const uint32_t flags = uint32_t(W(2)) & 0xFF;
    int32_t r17 = int32_t(uint32_t(W(0)) & 0xFFFF0000u), r18 = int32_t(uint32_t(W(0)) << 16);
    int32_t r10 = int32_t(uint32_t(W(2)) >> 24);
    int32_t r16 = int32_t(m.U32(0x20100CD8) << 2);
    m.Set(0x201009B8, uint32_t(r10));
    uint32_t sp = 0x20100B20;
    int32_t r19 = -1, r12 = -1, r21 = 0, r27 = 0, r20 = a0, r26 = 0;
    st.Colours(m.U32(0x20100CB0), m.U32(0x20100CB0));
    {
      int32_t c, s;
      SinCos(uint32_t(r20), &c, &s);
      const int32_t nx = r17 + Mul(r16, c, 30), ny = r18 + Mul(r16, s, 30);
      st.Line(nx, ny, r17, r18, uint32_t(W(2)) & 0xFF);
      st.PenUp();
      r17 = nx; r18 = ny;
    }
    for (int guard = 0; guard < 1 << 16; ++guard) {
      // a branch from (r17, r18)
      const bool bit = seed & 1;
      seed >>= 1;
      if (bit) seed ^= 0xA3000000u;
      const int32_t depth = int32_t(m.U32(0x201009B8)) - r10;
      const uint32_t col = m.U32(0x20100CB0 + 4 * uint32_t(depth + 1));
      st.Colours(col, col);
      const uint32_t w2 = uint32_t(W(2));
      int32_t idx = depth << 2;
      if (!(uint32_t(r19) >> 31) && !(w2 >> 16 & 1)) idx += 4;
      const uint32_t lv = m.U32(0x20100AF0 + uint32_t(idx)) >> 1;
      r16 = int32_t(lv << 8);
      int32_t len;
      if (w2 >> 16 & 1) len = Mul(r19, int32_t(m.U32(0x20100CDC)), 0);
      else {
        int32_t v = Mul(int32_t(seed >> 16), int32_t(lv << 1), 17);
        const int32_t lim = int32_t(m.U32(0x20100CDC)) + int32_t(uint32_t(depth + 1) << 13);
        if (!(v - lim <= 0)) v = lim;
        len = Mul(r19, v, 0);
      }
      r26 = r20 - len;
      int32_t c, s;
      SinCos(uint32_t(r26), &c, &s);
      r16 = Mul(int32_t(m.U32(0x20100CD8)), r16, 16);
      const int32_t dx = Mul(r16, c, 30), dy = Mul(r16, s, 30);
      const int32_t saved[6] = {r16, r17, r18, r19, r20, r21};
      for (int i = 0; i < 6; ++i) { m.Set(sp, uint32_t(saved[i])); sp += 0x10; }
      r21 = 0;
      st.Line(r17 + dx, r18 + dy, r17, r18, flags);
      st.PenUp();
      m.Set(0x20100CDC, uint32_t(W(12)) + m.U32(0x20100CDC));
      r17 += dx;
      r18 += dy;
      r20 -= r19;
      if (--r10 > 0) continue;
      // a leaf: a four-way star
      if (!(w2 >> 17 & 1)) {
        const uint32_t lp = 0x201009D0 + (uint32_t(r27) << 5);
        int32_t la = r26;
        for (int q = 0; q < 4; ++q) {
          st.Colours(0xD0901000u, m.U32(0x20100CD4) | (uint32_t(W(14)) >> 24));
          SinCos(uint32_t(la), &c, &s);
          la += 0x4000;
          const int32_t l = Ls(Msb(int32_t(m.U32(lp))), -int32_t(uint32_t(W(1)) >> 8 & 0xFF));
          st.Line(r17 + Mul(l, c, 30), r18 + Mul(l, s, 30), r17, r18, flags);
          st.PenUp();
        }
      }
      ++r27;
      // back up the tree
      auto pop = [&]() {
        m.Set(0x20100CDC, m.U32(0x20100CDC) - uint32_t(W(12)));
        int32_t v[6];
        for (int i = 5; i >= 0; --i) { sp -= 0x10; v[i] = int32_t(m.U32(sp)); }
        r16 = v[0]; r17 = v[1]; r18 = v[2]; r19 = v[3]; r20 = v[4]; r21 = v[5];
      };
      bool done = false;
      if (r19 == r12) {
        pop();
        r21 = 1;
        r19 = -r19;
        ++r10;
      } else {
        for (;;) {
          pop();
          ++r10;
          r19 = -r19;
          r12 = r19;
          if (r10 - int32_t(m.U32(0x201009B8)) > 0) { done = true; break; }
          if (r21 == 0) break;
        }
        if (!done) r21 = 1;
      }
      if (done) break;
    }
  } while (--arms > 0);
}

}  // namespace

void Oscillators(Ctx& ctx) {
  Local& m = ctx.m;
  const uint32_t w14 = m.U32(kRec + 0x38);
  int n = int(w14 & 0xF);
  const uint32_t mode = w14 >> 8 & 0xF;
  uint32_t dst = 0x20100048u + ((w14 >> 16) << 2);
  uint32_t src = kRec;
  auto hi = [](uint32_t r) { return int32_t(int16_t(r >> 16)); };
  do {
    const uint32_t p0 = m.U32(src), p1 = m.U32(src + 4), w2 = m.U32(src + 8);
    src += 12;
    const int32_t bias = (mode & 1) ? 0 : 0x20000000;
    auto osc = [&](uint32_t ph) {
      int32_t c, s;
      SinCos(ph & 0xFFFF, &c, &s);
      return (c >> 1) + bias;
    };
    int32_t v[4] = {osc(p0 >> 16), osc(p0), osc(p1 >> 16), osc(p1)};
    if (mode & 1) {  // one scalar: the sum of the four
      for (int32_t& x : v) x >>= 13;
      m.Set(dst, uint32_t(v[0] + v[1] + v[2] + v[3]));
    } else {
      // four channels (R, G, B and a fourth): base * 16 + osc * amp * 16, nibbles of word 2 (amp above base)
      uint32_t ch[4];
      for (int k = 0; k < 4; ++k) {
        const int sh = 24 - 8 * k;
        const int32_t base = int32_t(w2 >> sh & 15) << 4, amp = int32_t(w2 >> (sh + 4) & 15) << 4;
        ch[k] = uint32_t(base + Mul(v[k], amp, 30));
      }
      ch[3] >>= 2;
      const uint32_t word = ch[0] << 24 | (ch[1] << 16 | ch[2] << 8) | ch[3];
      m.Set(dst, word);
      ctx.chnorm = false;
      // ... then to YCrCb in place: the 3 x 4 matrix at $201007C0 (dotp), scaled by $201007F0, + (1/16, 1/2, 1/2);
      // no chroma offset in this pixel mode
      const int32_t a[4] = {int32_t(word >> 24) << 6, int32_t(word >> 16 & 0xFF) << 6, int32_t(word >> 8 & 0xFF) << 6,
                            hi((word & 0xFF) << 24)};
      auto dot = [&](uint32_t row) {
        uint32_t s = 0;
        for (int k = 0; k < 4; ++k) s += uint32_t(hi(m.U32(row + 4 * uint32_t(k))) * a[k]);
        return s << 2;
      };
      const uint32_t r[3] = {dot(0x201007C0), dot(0x201007D0), dot(0x201007E0)};
      const int32_t add[3] = {0x0400, 0x2000, 0x2000};
      uint32_t out = word & 0xFF;
      for (int k = 0; k < 3; ++k) {
        const uint32_t sc = uint32_t(hi(m.U32(0x201007F0 + 4 * uint32_t(k))) * hi(r[k])) << 2;
        const int16_t h = int16_t(add[k] + hi(sc));
        const uint32_t byte = h < 0 ? 0 : h >= 0x4000 ? 0xFF : uint32_t(h >> 6);
        out |= byte << (24 - 8 * k);
      }
      m.Set(dst, out);
    }
    dst += 4;
  } while (--n > 0);
}

void Wave(Ctx& ctx) {
  Local& m = ctx.m;
  const uint32_t w14 = m.U32(kRec + 0x38), clock = m.U32(kRec + 0x34);
  const uint32_t n = std::clamp<uint32_t>(w14 & 0xFFFF, 1, sizeof ctx.wave / 4), count = std::min<uint32_t>(w14 >> 16, 13);
  int32_t v = 0x40000000;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t w = m.U32(kRec + 4 * i);
    int32_t c, s;
    SinCos((((w >> 16) * clock >> 16) + w) & 0xFFFF, &c, &s);
    v = Mul(v, c, 30);
  }
  v >>= 5;
  std::memmove(ctx.wave, ctx.wave + 4, (n - 1) * 4);
  for (int k = 0; k < 4; ++k) ctx.wave[(n - 1) * 4 + uint32_t(k)] = uint8_t(uint32_t(v) >> (24 - 8 * k));
  ctx.wave_on = ctx.quiet;
}

// ---- the figures (routine 8): a shape stream, like the rays
namespace {

Px4 LoadZc(uint32_t w, bool chnorm) {
  if (chnorm) return LoadZ(w);
  return {{int16_t((w >> 24) << 6), int16_t((w >> 16 & 0xFF) << 6), int16_t((w >> 8 & 0xFF) << 6),
           int16_t((w & 0xFF) << 8)}};
}
uint32_t StoreZc(const Px4& v, bool chnorm) {
  if (chnorm) return StoreZ(v);
  uint32_t out = uint32_t(uint16_t(v.c[3]) >> 8);
  for (int k = 0; k < 3; ++k) {
    const int16_t h = v.c[k];
    out |= uint32_t(h < 0 ? 0 : h >= 0x4000 ? 0xFF : h >> 6) << (24 - 8 * k);
  }
  return out;
}

constexpr uint32_t kRampA = 0x20100CC0, kRampB = 0x20100CD0;  // ramp A + step at +0xC, ramp B + step at +0x4

// Two colour ramps over `count` steps between palette entries (word 3's bytes: 3 -> 2 and 1 -> 0), kept as stored
// pixels (so each step saturates by the inherited pixel mode).
void Ramps(Ctx& ctx, int32_t count, uint32_t base = kRampA) {
  Local& m = ctx.m;
  const uint32_t w3 = m.U32(kRec + 0xC);
  const int32_t inv = RecipLs(m, count, 0, 30);
  auto pal = [&](uint32_t i) { return LoadZc(m.U32(0x20100048 + 4 * i), ctx.chnorm); };
  const uint32_t starts[2] = {base, base + 0x10}, steps[2] = {base + 0xC, base + 0x14};
  for (int r = 0; r < 2; ++r) {
    const Px4 a = pal(w3 >> (24 - 16 * r) & 0xFF), b = pal(w3 >> (16 - 16 * r) & 0xFF);
    m.Set(starts[r], StoreZc(a, ctx.chnorm));
    Px4 d;
    for (int c = 0; c < 4; ++c) d.c[c] = MulHi(inv >> 16, int16_t(b.c[c] - a.c[c]));
    d.c[3] = 0;
    m.Set(steps[r], StoreZc(d, ctx.chnorm));
  }
}
void RampsStep(Ctx& ctx, uint32_t base = kRampA) {
  Local& m = ctx.m;
  const uint32_t starts[2] = {base, base + 0x10}, steps[2] = {base + 0xC, base + 0x14};
  for (int r = 0; r < 2; ++r) {
    const Px4 a = LoadZc(m.U32(starts[r]), ctx.chnorm), d = LoadZc(m.U32(steps[r]), ctx.chnorm);
    Px4 v;
    for (int c = 0; c < 4; ++c) v.c[c] = int16_t(a.c[c] + d.c[c]);
    m.Set(starts[r], StoreZc(v, ctx.chnorm));
  }
}
uint32_t LowFrom(uint32_t c, uint32_t low) { return (c >> 8 << 8) | low; }

// Variants 3 / 5 ($203006AC, when word 2 bit 16 + 2 is set): `word 6` steps from (word 0 + word 4 * word 6 / 2,
// word 1), moving left by word 4; at each an audio pair (msb or level, word 8) scaled by word 5 draws, by word 7:
// 0 a bar between the two heights, 1 a bar up from the base line, 2 / 3 a stroke between two Lissajous points
// (cosines of phases words 10 / 11, stepping; radius word 9, + the audio; 3 scales the two ends by word 12's
// halves); word 14 bit 0 mirrors the strokes. A quarter size, mirrored by word 2's second byte.
void FigureBars(Ctx& ctx, Stream& st) {
  Local& m = ctx.m;
  auto W = [&](int i) { return int32_t(m.U32(kRec + 4 * uint32_t(i))); };
  if (!(uint32_t(W(2)) >> 18 & 1)) return;
  int32_t x = W(0), y = W(1);
  const int32_t dx = W(4), k = W(5);
  int32_t count = W(6);
  {
    const int32_t r0 = Mul(count, dx, 1);
    if (W(8) != 1) y += int32_t(uint32_t(k) << 5);
    x += r0;
  }
  Ramps(ctx, count);
  int32_t a0 = int32_t(uint32_t(W(10)) >> 16), a1 = int32_t(uint32_t(W(11)) >> 16);
  uint32_t audio = 0x201009E0;
  const uint32_t flags = uint32_t(W(2)) >> 8 & 0xFF;
  auto quarter = [&](int32_t x0, int32_t y0, int32_t x1, int32_t y1) {
    auto q = [](int32_t v) { return Mul(0x4000, v, 16); };
    st.Line(q(x0), q(y0), q(x1), q(y1), flags);
  };
  auto cosine = [](int32_t a) {
    int32_t c, s;
    SinCos(uint32_t(a), &c, &s);
    return c;
  };
  do {
    const int32_t mode = W(7);
    const uint32_t l1 = m.U32(audio);
    audio += 4;
    const uint32_t l2 = m.U32(audio);
    int32_t h1, h2;
    if (W(8) == 0) {
      h1 = Mul(k, Msb(int32_t(l1)) * 2, 0);
      h2 = Mul(k, Msb(int32_t(l2)) * 2, 0);
    } else {
      h1 = Mul(k, int32_t(l1 << 3), 22);
      h2 = Mul(k, int32_t(l2 << 3), 22);
    }
    {  // the colour 0x3F00 / 0x4000 of the way from ramp A to ramp B
      const Px4 a = LoadZc(m.U32(kRampA), ctx.chnorm), b = LoadZc(m.U32(kRampB), ctx.chnorm);
      Px4 v;
      for (int c = 0; c < 3; ++c) v.c[c] = int16_t(a.c[c] + MulHi(0x3F00, int16_t(b.c[c] - a.c[c])));
      v.c[3] = a.c[3];
      m.Set(0x20100CC4, StoreZc(v, ctx.chnorm));
      m.Set(0x20100CC8, StoreZc(v, ctx.chnorm));
    }
    auto colours = [&]() {
      uint32_t c1 = m.U32(0x20100CC4), c2 = m.U32(kRampA);
      if (const uint32_t w13 = uint32_t(W(13))) { c1 = LowFrom(c1, w13 >> 16); c2 = LowFrom(c2, w13 & 0xFFFF); }
      st.Colours(c2, c1);
    };
    if (mode == 0) {
      st.Colours(m.U32(0x20100CC8), m.U32(0x20100CC4));
      quarter(x, y - h1, x, y - h2);
    } else if (mode == 1) {
      colours();
      quarter(x, y, x, y - h1);
      st.PenUp();
    } else {
      colours();
      const int32_t d0 = W(10) & 0xFFFF, d1 = W(11) & 0xFFFF, r20 = W(9);
      auto stroke = [&](int32_t p0, int32_t p1) {
        const int32_t ca = cosine(p0), cb = cosine(p1);
        int32_t ex, ey, fx, fy;
        if (mode != 3) {
          ex = Mul(r20, ca, 30); ey = Mul(r20, cb, 30);
          const int32_t r = int32_t(uint32_t(h1) << 1) + r20;
          fx = Mul(r, ca, 30); fy = Mul(r, cb, 30);
        } else {
          const int32_t s0 = int32_t(uint32_t(W(12)) >> 16), s1 = W(12) & 0xFFFF;
          const int32_t r = Mul(s0, h1, 14) + r20;
          ex = Mul(r, ca, 30); ey = Mul(r, cb, 30);
          const int32_t ca2 = cosine(int32_t(m.U32(0x201009BC))), cb2 = cosine(int32_t(m.U32(0x201009C0)));
          const int32_t r2 = Mul(s1, h2, 16) + r20;
          fx = Mul(r2, ca2, 30); fy = Mul(r2, cb2, 30);
        }
        quarter(x + ex, y + ey, x + fx, y + fy);
        st.PenUp();
      };
      m.Set(0x201009BC, uint32_t(a0 + d0));
      m.Set(0x201009C0, uint32_t(a1 + d1));
      stroke(a0, a1);
      if (W(14) & 1) {
        const int32_t b0 = 0x10000 - a0, b1 = 0x10000 - a1;
        m.Set(0x201009BC, uint32_t(b0 - d0));
        m.Set(0x201009C0, uint32_t(b1 - d1));
        stroke(b0, b1);
      }
      a0 += d0;
      a1 += d1;
    }
    x -= dx;
    RampsStep(ctx);
  } while (--count > 0);
}

// Variant 4 ($20300A10): a harmonograph walk. Word 14's bytes first patch record words (high halves) from the
// oscillators' scalars; then word 13 steps: two sums of three cosines (phases words 4-9, each its own step in the
// high half, written back) give a point scaled by word 10's high half and one further out by the audio and word 10's
// low half; a line between them, the walk moving left by the second sum; colours along the two ramps.
void FigureWalk(Ctx& ctx, Stream& st) {
  Local& m = ctx.m;
  auto W = [&](int i) { return int32_t(m.U32(kRec + 4 * uint32_t(i))); };
  int32_t x = W(0);
  const int32_t y = W(1);
  int32_t count = W(13) & 0xFFFF;
  Ramps(ctx, count);
  for (uint32_t b = uint32_t(W(14)); (b & 0xFF) != 0; b >>= 8) {
    const uint32_t v = b & 0xFF, addr = 0x2010008C + ((v >> 4) << 2);
    const int32_t s = int32_t(m.U32(0x20100044 + ((v & 0xF) << 2))) >> 6;
    m.Set(addr, uint32_t(s) << 16 | (m.U32(addr) & 0xFFFF));
  }
  uint32_t audio = 0x201009E0;
  do {
    uint32_t c1 = m.U32(kRampA), c2 = m.U32(kRampB);
    if (const uint32_t w11 = uint32_t(W(11))) { c1 = LowFrom(c1, w11 >> 16); c2 = LowFrom(c2, w11 & 0xFFFF); }
    st.Colours(c2, c1);
    int32_t sums[2];
    uint32_t p = kRec + 0x10;
    for (int g = 0; g < 2; ++g) {
      int32_t sum = 0;
      for (int i = 0; i < 3; ++i) {
        const uint32_t w = m.U32(p);
        const int32_t step = int32_t(w) >> 16;
        const uint32_t ph = (uint32_t(step) + (w & 0xFFFF)) & 0xFFFF;
        m.Set(p, uint32_t(step) << 16 | ph);
        p += 4;
        int32_t c, s;
        SinCos(ph, &c, &s);
        sum += c >> 14;
      }
      m.Set(0x20100CD8 + 4 * uint32_t(g), uint32_t(sum));
      sums[g] = sum;
    }
    const uint32_t w10 = uint32_t(W(10));
    const int32_t r2 = int32_t((w10 >> 16) << 8), r7 = int32_t((w10 & 0xFFFF) << 8);
    const int32_t ax = Mul(sums[0], r2, 16) + x, ay = Mul(sums[1], r2, 16) + y;
    const int32_t lv = int32_t(m.U32(audio) << 5);
    audio += 4;
    const int32_t r = Mul(lv, r7, 28) + r2;
    const int32_t bx = Mul(r, sums[0], 16) + x, by = Mul(r, sums[1], 16) + y;
    st.Line(bx, by, ax, ay, uint32_t(W(2)) & 0xFF);
    st.PenUp();
    x -= sums[1];
    RampsStep(ctx);
  } while (--count > 0);
}

// ---- routine 10: the figures as soft dots drawn straight into the frame
constexpr uint32_t kDotRamp = 0x20100D60;  // its ramps: A $D60 (+$D6C step), B $D70 (+$D74); in-between $D64 / $D68

struct DotCtx {
  Ctx& ctx;
  const Frame& dst;
  int32_t intensity = 0;  // r13: how far the dot's centre goes toward its colour
};

// One soft dot ($20300CB8): centre from the point (half size, mirrored in x, about (179.5, 119.5)), size $20100C70
// (at most 15), colour $20100C50. Clipped to the area and the band ($20300E86: the band repeats by its stride, ten
// times at most); drawn row by row through four row buffers - and as on the N501, each row is shaded with the
// distances of the row below it (the buffer filled one row ahead).
void Dot(DotCtx& dc, int32_t bx, int32_t by) {
  Local& m = dc.ctx.m;
  int32_t r4 = 0xB38000 - (bx >> 1), r5 = 0x778000 + (by >> 1);
  int32_t r6 = int32_t(m.U32(0x20100C70));
  if (!(r6 <= 0xF0000)) r6 = 0xF0000;
  int32_t r7 = r6;
  const uint32_t g = m.U32(0x2010003C);
  r4 = Mul(int32_t(g >> 16), r4, 16) - (r6 >> 1);
  r5 = Mul(int32_t(g & 0xFFFF), r5, 16) - (r7 >> 1);
  const int32_t c30[4] = {r4, r5, r6, r7};
  if (dc.ctx.hd) {
    const int32_t half = int32_t(uint32_t(r6) >> 1), rr = Mul(half, int32_t(uint32_t(r7) >> 1), 16);
    if (rr > 0) {
      const int32_t inv = RecipLs(m, rr, 16, 30);
      Note(dc.ctx, HdDisc{(r4 + half) * k16, (r5 + half) * k16, rr * k16,
                          std::ldexp(double(inv) * double(dc.intensity), -60), Hd(m.U32(0x20100C50))});
    }
  }
  const uint32_t cols = m.U32(0x20100030), rows = m.U32(0x20100034);
  const int32_t r20 = int32_t((cols & 0xFFFF) << 16), r21 = int32_t((cols >> 16) << 16);
  const int32_t r22 = int32_t((rows & 0xFFFF) << 16), r23 = int32_t((rows >> 16) << 16);
  const uint32_t per = m.U32(0x20100020);
  int32_t r25 = int32_t(per * m.U32(0x2010018C)), r26 = r25 + int32_t(per) - 1;
  const int32_t r27 = int32_t(per * m.U32(0x20100024));
  auto fl = [](int32_t v) { return int32_t(uint32_t(v) & 0xFFFF0000u); };
  r4 = fl(r4); r5 = fl(r5); r6 = fl(r6); r7 = fl(r7);
  for (int tries = 0;;) {
    const int32_t r0 = r5 + r7, r1 = r4 + r6;
    if (r5 > r23 || r0 <= r22 || r4 > r21 || r1 <= r20 || r23 < r25) return;
    if (!(r22 >= r26)) {
      const int32_t y0 = r22 > r25 ? r22 : r25, y1 = r23 < r26 ? r23 : r26;
      if (!(r5 > y1) && !(r0 <= y0) && !(r4 > r21) && !(r1 <= r20)) {
        // the dot ($20300D02), from the unrounded corner and size
        int32_t x = c30[0], y = c30[1], w = c30[2], h = c30[3];
        const int32_t half = int32_t(uint32_t(w) >> 1);
        const int32_t cx = x + half, cy = y + half;
        const int32_t rr = Mul(half, int32_t(uint32_t(h) >> 1), 16);
        m.Set(0x20100C40, uint32_t(rr));
        x = fl(x); y = fl(y);
        w = int32_t(((uint32_t(w) >> 16) + 1) << 16);
        h = int32_t(((uint32_t(h) >> 16) + 1) << 16);
        if (y - y0 < 0) { h += y - y0; y = y0; }
        if (y1 - r0 < 0) h += y1 - r0;
        if (x - r20 < 0) { w += x - r20; x = r20; }
        if (r21 - r1 < 0) w += r21 - r1;
        const int32_t inv = RecipLs(m, rr, 16, 30);
        m.Set(0x20100C44, uint32_t(inv));
        const int32_t n = (h >> 16) + 1;
        if (n > 0) {
          dc.ctx.chnorm = true;  // linpixctl $10400040
          const int32_t width = w >> 16;
          if (width > 0 && dc.ctx.pixels) {
            const Px col = Load(m.U32(0x20100C50));
            // rows y .. y + n - 2 are drawn, each with the distances of the next row
            for (int32_t i = 1; i < n; ++i) {
              const int py = (y >> 16) + i - 1;
              const int32_t dy = (y + int32_t(uint32_t(i) << 16)) - cy;
              int32_t dx = x - cx;
              const int32_t r8 = Mul(dy, dy, 16);
              int32_t r9 = rr - (r8 + Mul(dx, dx, 16));
              bool inside = r9 > 0;
              for (int p = 0; p < width; ++p) {
                const int px = (x >> 16) + p;
                const int32_t t = Mul(inv, r9, 16);
                dx += 0x10000;
                if (inside) {
                  const uint32_t old = Get(dc.dst, px, py);
                  const Px pix = Load(old);
                  const int32_t k = 0x40000000 - Mul(t, dc.intensity, 30);
                  Px o;
                  for (int c = 0; c < 3; ++c) o.c[c] = int16_t(col.c[c] + MulHi(k >> 16, int16_t(pix.c[c] - col.c[c])));
                  Put(dc.dst, px, py, Store(o, old));
                }
                r9 = rr - (r8 + Mul(dx, dx, 16));
                inside = r9 > 0;
              }
            }
          }
        }
      }
    }
    if (!(++tries < 10)) return;
    r25 += r27;
    r26 += r27;
  }
}

// A dot at each of a point's mirror images (by the flag bits, as Stream::Line's images).
void Dots(DotCtx& dc, int32_t x, int32_t y, uint32_t flags) {
  for (int pass = 0; pass < 2; ++pass) {
    const uint32_t f = flags >> (4 * pass);
    int32_t a = pass ? y : x, b = pass ? -x : y;
    for (int k = 0; k < 4; ++k) {
      if (f >> k & 1) Dot(dc, a, b);
      if (k == 0 || k == 2) b = -b;
      else if (k == 1) a = -a;
    }
  }
}

// Variants 3 / 5 ($203006C0): as routine 8's FigureBars, but a dot at each stroke's end (size and intensity from
// the audio level and word 13), in the ramp colour.
void DotBars(DotCtx& dc) {
  Ctx& ctx = dc.ctx;
  Local& m = ctx.m;
  auto W = [&](int i) { return int32_t(m.U32(kRec + 4 * uint32_t(i))); };
  if (!(uint32_t(W(2)) >> 18 & 1)) return;
  int32_t x = W(0), y = W(1);
  const int32_t dx = W(4), k = W(5);
  int32_t count = W(6);
  {
    const int32_t r0 = Mul(count, dx, 1);
    if (W(8) != 1) y += int32_t(uint32_t(k) << 5);
    x += r0;
  }
  Ramps(ctx, count, kDotRamp);
  int32_t a0 = int32_t(uint32_t(W(10)) >> 16), a1 = int32_t(uint32_t(W(11)) >> 16);
  uint32_t audio = 0x20100AB0;
  const uint32_t flags = uint32_t(W(2)) >> 8 & 0xFF;
  auto q = [](int32_t v) { return Mul(0x4000, v, 16); };
  auto cosine = [](int32_t a) {
    int32_t c, s;
    SinCos(uint32_t(a), &c, &s);
    return c;
  };
  do {
    const int32_t mode = W(7);
    const uint32_t l1 = m.U32(audio);
    audio += 4;
    const uint32_t l2 = m.U32(audio);
    int32_t h1, h2;
    if (W(8) == 0) {
      h1 = Mul(k, Msb(int32_t(l1)) * 2, 0);
      h2 = Mul(k, Msb(int32_t(l2)) * 2, 0);
    } else {
      h1 = Mul(k, int32_t(l1 << 3), 22);
      h2 = Mul(k, int32_t(l2 << 3), 22);
      const uint32_t w13 = uint32_t(W(13));
      dc.intensity = int32_t(uint32_t(std::abs(Mul(h1, int32_t(w13 & 0xFFFF), 1))) + ((w13 >> 24) << 24));
      m.Set(0x20100C70, uint32_t(std::abs(Mul(h1, int32_t(w13 >> 16 & 0xFF), 3)) + 0x10000));
    }
    {
      const Px4 a = LoadZc(m.U32(kDotRamp), ctx.chnorm), b = LoadZc(m.U32(kDotRamp + 0x10), ctx.chnorm);
      Px4 v;
      for (int c = 0; c < 3; ++c) v.c[c] = int16_t(a.c[c] + MulHi(0x3F00, int16_t(b.c[c] - a.c[c])));
      v.c[3] = a.c[3];
      m.Set(0x20100D64, StoreZc(v, ctx.chnorm));
      m.Set(0x20100D68, StoreZc(v, ctx.chnorm));
    }
    if (mode == 0) {
      m.Set(0x20100C50, m.U32(0x20100D68));
      Dots(dc, q(x), q(y - h2), flags);
    } else if (mode == 1) {
      uint32_t c = m.U32(kDotRamp);
      if (const uint32_t w13 = uint32_t(W(13))) c = LowFrom(c, w13 & 0xFFFF);
      m.Set(0x20100C50, c);
      Dots(dc, q(x), q(y - h1), flags);
    } else {
      m.Set(0x20100C50, m.U32(kDotRamp));
      const int32_t d0 = W(10) & 0xFFFF, d1 = W(11) & 0xFFFF, r20 = W(9);
      auto stroke = [&](int32_t p0, int32_t p1) {
        const int32_t ca = cosine(p0), cb = cosine(p1);
        // modes 2 and 3 alike ($203008AA): a dot at the outer end of the stroke from radius word 9 out
        const int32_t r = int32_t(uint32_t(h1) << 1) + r20;
        const int32_t fx = Mul(r, ca, 30), fy = Mul(r, cb, 30);
        Dots(dc, q(x + fx), q(y + fy), flags);
      };
      m.Set(0x20100D40, uint32_t(a0 + d0));
      m.Set(0x20100D44, uint32_t(a1 + d1));
      stroke(a0, a1);
      if (W(14) & 1) {
        const int32_t b0 = 0x10000 - a0, b1 = 0x10000 - a1;
        m.Set(0x20100D40, uint32_t(b0 - d0));
        m.Set(0x20100D44, uint32_t(b1 - d1));
        stroke(b0, b1);
      }
      a0 += d0;
      a1 += d1;
    }
    x -= dx;
    RampsStep(ctx, kDotRamp);
  } while (--count > 0);
}

// Variant 4 ($20300A1E): routine 8's harmonograph walk with a dot at each step's outer point (scales >> 14; size and
// intensity from the audio and word 11), in ramp B's colour.
void DotWalk(DotCtx& dc) {
  Ctx& ctx = dc.ctx;
  Local& m = ctx.m;
  auto W = [&](int i) { return int32_t(m.U32(kRec + 4 * uint32_t(i))); };
  int32_t x = W(0);
  const int32_t y = W(1);
  int32_t count = W(13) & 0xFFFF;
  Ramps(ctx, count, kDotRamp);
  for (uint32_t b = uint32_t(W(14)); (b & 0xFF) != 0; b >>= 8) {
    const uint32_t v = b & 0xFF, addr = 0x2010008C + ((v >> 4) << 2);
    const int32_t s = int32_t(m.U32(0x20100044 + ((v & 0xF) << 2))) >> 6;
    m.Set(addr, uint32_t(s) << 16 | (m.U32(addr) & 0xFFFF));
  }
  uint32_t audio = 0x20100AB0;
  do {
    m.Set(0x20100C50, m.U32(kDotRamp + 0x10));
    int32_t sums[2];
    uint32_t p = kRec + 0x10;
    for (int g = 0; g < 2; ++g) {
      int32_t sum = 0;
      for (int i = 0; i < 3; ++i) {
        const uint32_t w = m.U32(p);
        const int32_t step = int32_t(w) >> 16;
        const uint32_t ph = (uint32_t(step) + (w & 0xFFFF)) & 0xFFFF;
        m.Set(p, uint32_t(step) << 16 | ph);
        p += 4;
        int32_t c, s;
        SinCos(ph, &c, &s);
        sum += c >> 14;
      }
      m.Set(0x20100D78 + 4 * uint32_t(g), uint32_t(sum));
      sums[g] = sum;
    }
    const uint32_t w10 = uint32_t(W(10)), w11 = uint32_t(W(11));
    const int32_t r2 = int32_t((w10 >> 16) << 8), r7 = int32_t((w10 & 0xFFFF) << 8);
    int32_t lv = int32_t(m.U32(audio) << 3);
    audio += 4;
    dc.intensity = int32_t(uint32_t(std::abs(Mul(lv, int32_t(w11 & 0xFFFF), 3))) + ((w11 >> 24) << 24));
    m.Set(0x20100C70, uint32_t(std::abs(Mul(lv, int32_t(w11 >> 16 & 0xFF), 5)) + 0x10000));
    lv = int32_t(uint32_t(lv) << 2);
    const int32_t r = Mul(lv, r7, 28) + r2;
    Dots(dc, Mul(r, sums[0], 14) + x, Mul(r, sums[1], 14) + y, uint32_t(W(2)) & 0xFF);
    m.Set(0x20100C50, m.U32(kDotRamp));
    x -= sums[1];
    RampsStep(ctx, kDotRamp);
  } while (--count > 0);
}

}  // namespace

void FigureDots(Ctx& ctx, const Frame& dst) {
  DotCtx dc{ctx, dst};
  ctx.m.Set(0x20100190, ctx.m.U32(0x20100190) & ~4u);
  switch (int(ctx.m.U32(kRec + 0x3C) >> 8 & 0xFF)) {
    case 3: case 5: DotBars(dc); break;
    case 4: DotWalk(dc); break;
    default: break;
  }
}

void Figure(Ctx& ctx) {
  Local& m = ctx.m;
  m.Set(0x20100190, m.U32(0x20100190) & ~4u);
  m.Set(0x2010098C, 0);
  Stream st(ctx);
  switch (int(m.U32(kRec + 0x3C) >> 8 & 0xFF)) {
    case 3: case 5: FigureBars(ctx, st); break;
    case 4: FigureWalk(ctx, st); break;
    default: break;
  }
  st.End();
}

namespace {

// Variant 2 ($20300630): 8 palette entries from words 4-11 (top 12 bits = R G B nibbles; 0 = none) through the matrix
// at $20100E00 into $20100E40 (pixel mode without chroma offset once any is set), then the record's dispatch entry
// ($20100DF0 + 4 * the tag's variant) paints the texture. Entry 2 ($2030077E, the only one used: effect 112): 8
// nested square rings into a new texture, ring i = palette entry i (or, for an empty entry, the source texel) from
// black by audio level i ($20100CD0); source = bank texture word 0, result DMA'd to bank texture word 1.
void ShadeRings(Ctx& ctx) {
  Local& m = ctx.m;
  bool lin = true;  // linpixctl $10400020 at the start
  auto hi = [](uint32_t r) { return int32_t(int16_t(r >> 16)); };
  for (uint32_t j = 0; j < 8; ++j) {
    const uint32_t w = m.U32(kRec + 0x10 + 4 * j), at = 0x20100E40 + 4 * j;
    const uint32_t n = w >> 20;
    if (!n) { m.Set(at, 0); continue; }
    lin = false;  // linpixctl $00400000
    const int32_t a[3] = {int32_t(n >> 8 & 15) << 10, int32_t(n >> 4 & 15) << 10, int32_t(n & 15) << 10};
    const int32_t add[3] = {0x0400, 0x2000, 0x2000};
    uint32_t out = m.U32(at) & 0xFF;
    for (int k = 0; k < 3; ++k) {
      uint32_t s = 0;
      for (int i = 0; i < 3; ++i) s += uint32_t(hi(m.U32(0x20100E00 + 16 * uint32_t(k) + 4 * uint32_t(i))) * a[i]);
      s <<= 2;
      const uint32_t sc = uint32_t(hi(m.U32(0x20100E30 + 4 * uint32_t(k))) * hi(s)) << 2;
      const int16_t h = int16_t(add[k] + hi(sc));
      out |= uint32_t(h < 0 ? 0 : h >= 0x4000 ? 0xFF : h >> 6) << (24 - 8 * k);
    }
    m.Set(at, out);
  }
  ctx.chnorm = lin;
  const int entry = int(m.U32(kRec + 0x3C) >> 8 & 0xFF);
  if (entry != 2 || !ctx.bank) return;  // entries 0 and 1 ($746, $7B6): not used by any effect, not modelled
  const uint32_t src = m.U32(kRec), dst = m.U32(kRec + 4);
  if (size_t(src) + 0x400 > ctx.bank_size || size_t(dst) + 0x400 > ctx.bank_size) return;
  auto bank = [&](uint32_t off) {
    const uint8_t* p = ctx.bank + off;
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
  };
  for (uint32_t i = 0; i < 0x400; i += 4) m.Set(0x201003B0 + i, bank(src + i));
  const Px4 black = LoadZc(m.U32(0x20100D40), lin);
  for (uint32_t r = 0; r < 8; ++r) {
    const uint32_t entry_w = m.U32(0x20100E40 + 4 * r);
    const int32_t level = hi(m.U32(0x20100CD0 + 4 * r) << 16);
    const uint32_t len = 16 - 2 * r;
    auto texel = [&](uint32_t x, uint32_t y) {
      const uint32_t off = (y * 16 + x) * 4;
      const Px4 c = LoadZc(entry_w ? entry_w : m.U32(0x201003B0 + off), lin);
      Px4 o;
      for (int k = 0; k < 4; ++k) o.c[k] = int16_t(black.c[k] + MulHi(level, int16_t(c.c[k] - black.c[k])));
      const uint32_t old = m.U32(0x201007B0 + off);
      m.Set(0x201007B0 + off, (StoreZc(o, lin) & ~0xFFu) | (old & 0xFF));
    };
    for (uint32_t i = 0; i < len; ++i) {
      texel(r, r + i);
      texel(15 - r, r + i);
      texel(r + i, r);
      texel(r + i, 15 - r);
    }
  }
  for (uint32_t i = 0; i < 0x400; i += 4) {
    const uint32_t w = m.U32(0x201007B0 + i);
    uint8_t* p = ctx.bank + dst + i;
    p[0] = uint8_t(w >> 24); p[1] = uint8_t(w >> 16); p[2] = uint8_t(w >> 8); p[3] = uint8_t(w);
  }
}

}  // namespace

void Shade(Ctx& ctx, const Frame& dst) {
  (void)dst;
  Local& m = ctx.m;
  const int variant = int(m.U32(kRec + 0x3C) >> 8 & 0xFF);
  if (variant == 2) { ShadeRings(ctx); return; }
  ctx.chnorm = true;
  if (variant != 3 || !ctx.bank) return;
  // Variant 3 ($20300568): the record's 16 x 16 texture (bank offset word 0) fades toward word 1's colour by word 2,
  // then four audio-sized "plus" marks are painted into it (words 4, 6, 8, 10: x in the top byte, y in bits 8-11;
  // words 5, 7, 9, 11 their colours; strength = two of the audio levels at $20100CB0, half at the four neighbours).
  // The texture goes back into the bank, where the layer (1.2) maps it.
  const uint32_t toff = m.U32(kRec);
  if (size_t(toff) + 0x400 > ctx.bank_size) return;
  uint8_t* tex = ctx.bank + toff;
  auto get = [&](int i) {
    const uint8_t* p = tex + 4 * i;
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
  };
  auto put = [&](int i, uint32_t w) {
    uint8_t* p = tex + 4 * i;
    p[0] = uint8_t(w >> 24); p[1] = uint8_t(w >> 16); p[2] = uint8_t(w >> 8); p[3] = uint8_t(w);
  };
  auto blend = [&](int i, uint32_t colour, int32_t alpha) {
    const Px4 t = LoadZ(get(i)), c = LoadZ(colour);
    Px4 o;
    for (int k = 0; k < 4; ++k) o.c[k] = int16_t(t.c[k] + MulHi(alpha >> 16, int16_t(c.c[k] - t.c[k])));
    put(i, StoreZ(o));
  };
  const uint32_t fade = m.U32(kRec + 4);
  const int32_t amount = int32_t(m.U32(kRec + 8));
  for (int i = 0; i < 256; ++i) blend(i, fade, amount);
  for (int k = 0; k < 4; ++k) {
    const uint32_t pos = m.U32(kRec + 0x10 + 8 * uint32_t(k)), colour = m.U32(kRec + 0x14 + 8 * uint32_t(k));
    int32_t a = int32_t((m.U32(0x20100CB0 + 8 * uint32_t(k)) + m.U32(0x20100CB4 + 8 * uint32_t(k))) << 15);
    const int x = int(pos >> 24), y = int(pos >> 8 & 0xF);
    auto at = [&](int xx, int yy, int32_t al) { blend((yy & 15) * 16 + (xx & 15), colour, al); };
    at(x, y, a);
    a = int32_t(uint32_t(a) >> 1);
    at(x, y - 1, a);
    at(x, y + 1, a);
    at(x - 1, y, a);
    at(x + 1, y, a);
  }
}

void Rays(Ctx& ctx) {
  Local& m = ctx.m;
  m.Set(0x20100190, m.U32(0x20100190) & ~4u);
  m.Set(0x2010098C, 0);
  Stream st(ctx);
  switch (int(m.U32(kRec + 0x3C) >> 8 & 0xFF)) {
    case 1: RaysBurst(ctx, st); break;
    case 2: RaysStar(ctx, st); break;
    case 3: case 5: RaysRing(ctx, st); break;
    case 4: RaysTree(ctx, st); break;
    default: break;
  }
  st.End();
}

// ---- routine 3: the warp - the previous frame resampled through a sine displacement, toward a colour
namespace {

constexpr uint32_t kWarpTile = 0x201007F0, kWarpOut = 0x20100A00, kWarpSine = 0x20100B10;

// A pixel of a frame as DMA addresses it (11-bit coordinates, linear in the 360-wide buffer); rows we don't have
// (never drawn on the N501) are black, as cleared.
uint32_t FbRead(const Frame& f, uint32_t x, uint32_t y) {
  const size_t at = size_t(y & 0x7FF) * size_t(f.stride) + (x & 0x7FF);
  if (at >= size_t(f.stride) * size_t(f.rows)) return 0x10808000;
  return Get(f, int(at % size_t(f.stride)), int(at / size_t(f.stride)));
}
void FbWrite(const Frame& f, uint32_t x, uint32_t y, uint32_t w) {
  const size_t at = size_t(y & 0x7FF) * size_t(f.stride) + (x & 0x7FF);
  if (at < size_t(f.stride) * size_t(f.rows)) Put(f, int(at % size_t(f.stride)), int(at / size_t(f.stride)), w);
}

}  // namespace

// The area in 4 x 4 blocks. Each block: an 8 x 8 tile of the previous frame from 2 pixels up / left (DMA'd into
// local memory at $201007F0; at the frame's top / left edge it starts at 0, shifted into the tile, and the two edge
// rows / columns are filled black - even when they were read), then each pixel samples the tile (bilinear) at its
// own place + 2 + (T[a], T[b]): T = the 64-entry sine at $20100B10 (amplitude 1.0), a = phase P >> 16, b = (P + Q)
// >> 16; P = word 6 + word 4' * (tile x + i), Q = word 7 + word 5' * (tile y + j) (word 4' / 5' = word 4 / 5 times
// the view's scale >> 8). Then toward the colour word 3 (or palette entry word 8 - 1) by word 2: p + (c - p) * k.
// The block goes back through a 4 x 4 buffer ($20100A00), always whole.
void Warp(Ctx& ctx, const Frame& src, const Frame& dst) {
  Local& m = ctx.m;
  if (m.U32(0x201001A8) == 0) return;
  if (const uint32_t n = m.U32(kRec + 0x20)) m.Set(kRec + 0xC, m.U32(0x20100048 + 4 * (n - 1)));
  Area ar;
  if (!Clip(m, &ar)) return;
  ctx.chnorm = true;
  const uint32_t t = m.U32(0x20100040);
  const int32_t sx = int32_t(t >> 16), sy = int32_t(t & 0xFFFF);
  const int32_t r30 = Mul(sx, int32_t(m.U32(kRec + 0x10)), 8), r31 = Mul(sy, int32_t(m.U32(kRec + 0x14)), 8);
  const int32_t k = int32_t(m.U32(kRec + 8)) >> 16;
  const uint32_t cols = m.U32(0x20100030) >> 18 << 3, rows = m.U32(0x20100034) >> 18 << 3;
  if (ctx.hd) {
    HdWarp f;
    f.area = AreaOf(m, ar);
    f.p0 = (double(int32_t(m.U32(kRec + 0x18))) - 2.0 * r30) * k16;
    f.dp = r30 * k16;
    f.q0 = (double(int32_t(m.U32(kRec + 0x1C))) - 2.0 * r31) * k16;
    f.dq = r31 * k16;
    HdTable& t = ctx.hd->tables.emplace_back();
    for (uint32_t i = 0; i < 64; ++i) t[i] = float(int32_t(m.U32(kWarpSine + 4 * i)) * k16);
    f.table = uint32_t(ctx.hd->tables.size() - 1);
    f.colour = Hd(m.U32(kRec + 0xC));
    f.k = float(k) / 16384.f;
    Note(ctx, f);
  }
  if (!ctx.pixels) return;
  for (int32_t by = 0; by < ar.h; by += 4) {
    const int32_t bh = std::min(4, ar.h - by), y = ar.y + by;
    for (int32_t bx = 0; bx < ar.w; bx += 4) {
      const int32_t bw = std::min(4, ar.w - bx), x = ar.x + bx;
      // the tile
      int32_t tx = x - 2, ty = y - 2;
      uint32_t off = 0, flags = 0;
      if (tx < 0) { off = uint32_t(-tx) * 4; flags |= 1; tx = 0; }
      if (uint32_t(tx) >= cols) flags |= 2;
      if (ty <= 0) { off += uint32_t(-ty) * 32; flags |= 4; ty = 0; }
      if (uint32_t(ty) >= rows) flags |= 8;
      const int th = flags & 0xC ? 6 : 8;
      for (int r = 0; r < th; ++r)
        for (int c = 0; c < 8; ++c)
          m.Set(kWarpTile + off + uint32_t(r * 8 + c) * 4, FbRead(src, uint32_t(tx + c), uint32_t(ty + r)));
      auto fill_rows = [&](int r0) {
        for (int i = 0; i < 16; ++i) m.Set(kWarpTile + uint32_t(r0 * 32 + i * 4), 0x10808000);
      };
      auto fill_cols = [&](int c0) {
        for (int r = 0; r < 8; ++r)
          for (int c = 0; c < 2; ++c) m.Set(kWarpTile + uint32_t(r * 32 + (c0 + c) * 4), 0x10808000);
      };
      if (flags & 4) fill_rows(0);
      if (flags & 8) fill_rows(6);
      if (flags & 1) fill_cols(0);
      if (flags & 2) fill_cols(6);
      // the pixels
      auto at = [&](int32_t u, int32_t v) {
        return Load(m.U32(kWarpTile + ((uint32_t(v) >> 16 & 7) * 8 + (uint32_t(u) >> 16 & 7)) * 4));
      };
      const Px col = Load(m.U32(kRec + 0xC));
      int32_t q = int32_t(m.U32(kRec + 0x1C)) + Mul(r31, ty, 0);
      for (int32_t j = 0; j < bh; ++j, q += r31) {
        int32_t p = int32_t(m.U32(kRec + 0x18)) + Mul(r30, tx, 0);
        for (int32_t i = 0; i < bw; ++i, p += r30) {
          const int32_t ta = int32_t(m.U32(kWarpSine + (uint32_t(p) >> 16 & 63) * 4));
          const int32_t tb = int32_t(m.U32(kWarpSine + (uint32_t(p + q) >> 16 & 63) * 4));
          const int32_t u = 0x20000 + i * 0x10000 + ta, v = 0x20000 + j * 0x10000 + tb;
          const Px s = Bilinear(at(u, v), at(u + 0x10000, v), at(u, v + 0x10000), at(u + 0x10000, v + 0x10000),
                                Fraction(ctx, u), Fraction(ctx, v));
          Px o;
          for (int ch = 0; ch < 3; ++ch) o.c[ch] = int16_t(s.c[ch] + Scale(k, int16_t(col.c[ch] - s.c[ch])));
          const uint32_t a = kWarpOut + uint32_t(j * 4 + i) * 4;
          m.Set(a, Store(o, m.U32(a)));
        }
      }
      for (int j = 0; j < 4; ++j)
        for (int i = 0; i < 4; ++i)
          FbWrite(dst, uint32_t(x + i), uint32_t(y + j), m.U32(kWarpOut + uint32_t(j * 4 + i) * 4));
    }
  }
}

// ---- routine 4: soft discs - rings of them (variant 0) or a spiral of audio-sized ones (variant 1)
namespace {

constexpr uint32_t kDiscColour = 0x20100BC0, kDiscR2 = 0x20100BB0, kDiscInvR2 = 0x20100BB4;

struct DiscSet {
  Ctx* ctx;
  const Frame* dst;
  bool lin;                          // linpixctl's chroma offset as it stands (the rasteriser sets it)
  int32_t cl[4];                     // the clip: x first / last, y first / last (<< 16)
  int32_t band_top, band_bot, band_step;
  int32_t k;                         // the intensity (r13)

  uint32_t StorePx(const Px& p) const { return StoreZc(Px4{{p.c[0], p.c[1], p.c[2], 0}}, lin); }
  Px LoadPx(uint32_t w) const { const Px4 v = LoadZc(w, lin); return Px{{v.c[0], v.c[1], v.c[2]}}; }

  // $20300B98: one disc into the rows r22..r23 (band-clipped). c = its box (x, y, w, h; 16.16) as $20100C70 kept it,
  // bottom / right = the truncated box's edges.
  void Raster(const int32_t c[4], int32_t bottom, int32_t right, int32_t r22, int32_t r23) {
    Local& m = ctx->m;
    const uint32_t half = uint32_t(c[2]) >> 1;
    const int32_t cx = c[0] + int32_t(half), cy = c[1] + int32_t(half);
    const int32_t r2 = Mul(int32_t(half), int32_t(uint32_t(c[3]) >> 1), 16);
    int32_t x0 = int32_t(uint32_t(c[0]) & 0xFFFF0000u), y0 = int32_t(uint32_t(c[1]) & 0xFFFF0000u);
    int32_t w = int32_t(((uint32_t(c[2]) >> 16) + 1) << 16), h = int32_t(((uint32_t(c[3]) >> 16) + 1) << 16);
    if (int32_t t = y0 - r22; t < 0) { h += t; y0 = r22; }
    if (int32_t t = r23 - bottom; t < 0) h += t;
    if (int32_t t = x0 - cl[0]; t < 0) { w += t; x0 = cl[0]; }
    if (int32_t t = cl[1] - right; t < 0) w += t;
    m.Set(kDiscR2, uint32_t(r2));
    const int32_t inv = RecipLs(m, r2, 16, 30);
    m.Set(kDiscInvR2, uint32_t(inv));
    const int32_t n = (h >> 16) + 1;
    if (n <= 0) return;
    lin = true;  // linpixctl $10400040
    if ((w >> 16) <= 0 || !ctx->pixels) return;
    const Px col = Load(m.U32(kDiscColour));
    const uint32_t px = uint32_t(x0) >> 16, cols = uint32_t(w) >> 16;
    for (int32_t j = 0; j + 1 < n; ++j) {
      const uint32_t py = (uint32_t(y0) >> 16) + uint32_t(j);
      const int32_t dy = y0 + ((j + 1) << 16) - cy;  // shaded with the next row's distance (the row then being read)
      const int32_t dy2 = Mul(dy, dy, 16);
      for (uint32_t i = 0; i < cols; ++i) {
        const int32_t dx = x0 + int32_t(i << 16) - cx;
        const int32_t v = r2 - (dy2 + Mul(dx, dx, 16));
        if (v <= 0) continue;
        const int32_t f = 0x40000000 - Mul(Mul(inv, v, 16), k, 30);
        const uint32_t old = FbRead(*dst, px + i, py);
        const Px p = Load(old);
        Px o;
        for (int ch = 0; ch < 3; ++ch) o.c[ch] = int16_t(col.c[ch] + Scale(f >> 16, int16_t(p.c[ch] - col.c[ch])));
        FbWrite(*dst, px + i, py, Store(o, old));
      }
    }
  }

  // $20300D42: a disc at (x, y) (16.16, the record's 360 x 240 space) of size s6 x s7, through every band it meets.
  void Disc(int32_t x, int32_t y, int32_t s6, int32_t s7) {
    const uint32_t g = ctx->m.U32(0x2010003C);
    x = Mul(int32_t(g >> 16), x, 16) - (s6 >> 1);
    y = Mul(int32_t(g & 0xFFFF), y, 16) - (s7 >> 1);
    const int32_t c[4] = {x, y, s6, s7};
    if (ctx->hd) {
      const int32_t half = int32_t(uint32_t(s6) >> 1), rr = Mul(half, int32_t(uint32_t(s7) >> 1), 16);
      if (rr > 0) {
        const int32_t inv = RecipLs(ctx->m, rr, 16, 30);
        Note(*ctx, HdDisc{(x + half) * k16, (y + half) * k16, rr * k16, std::ldexp(double(inv) * double(k), -60),
                          Hd(ctx->m.U32(kDiscColour))});
      }
    }
    auto tr = [](int32_t v) { return int32_t(uint32_t(v) & 0xFFFF0000u); };
    const int32_t xt = tr(x), yt = tr(y), bottom = yt + tr(s7), right = xt + tr(s6);
    int32_t top = band_top, bot = band_bot;
    for (int it = 0; it < 10; ++it, top += band_step, bot += band_step) {
      if (yt > cl[3] || bottom <= cl[2] || xt > cl[1] || right <= cl[0] || cl[3] < top) return;
      if (cl[2] >= bot) continue;
      const int32_t r22 = cl[2] > top ? cl[2] : top, r23 = cl[3] < bot ? cl[3] : bot;
      if (yt > r23 || bottom <= r22) continue;
      Raster(c, bottom, right, r22, r23);
    }
  }
};

}  // namespace

void Discs(Ctx& ctx, const Frame& dst) {
  Local& m = ctx.m;
  DiscSet d{&ctx, &dst, ctx.chnorm, {}, 0, 0, 0, 0};
  {
    const int32_t rows = int32_t(m.U32(0x20100020));
    d.band_top = Mul(rows, int32_t(m.U32(0x2010018C)), 0);
    d.band_bot = d.band_top + rows - 1;
    d.band_step = Mul(rows, int32_t(m.U32(0x20100024)), 0);
    const uint32_t cx = m.U32(0x20100030), cy = m.U32(0x20100034);
    d.cl[0] = int32_t((cx & 0xFFFF) << 16); d.cl[1] = int32_t(cx & 0xFFFF0000u);
    d.cl[2] = int32_t((cy & 0xFFFF) << 16); d.cl[3] = int32_t(cy & 0xFFFF0000u);
  }
  auto W = [&](int i) { return int32_t(m.U32(kRec + 4 * uint32_t(i))); };
  const int variant = int(m.U32(kRec + 0x3C) >> 8 & 0xFF);
  if (variant == 0) {
    // the ring colour: word 3 toward word 14 by word 12
    {
      const Px a = d.LoadPx(m.U32(kRec + 0x38)), b = d.LoadPx(m.U32(kRec + 0xC));
      Px o;
      for (int ch = 0; ch < 3; ++ch) o.c[ch] = int16_t(a.c[ch] + Scale(W(12) >> 16, int16_t(b.c[ch] - a.c[ch])));
      m.Set(kRec + 0xC, d.StorePx(o));
    }
    const int32_t r16 = int32_t(uint32_t(W(4)) >> 16), r17 = int32_t(uint32_t(W(5)) >> 16);
    const int32_t r13 = W(4) & 0xFFFF, r15 = W(5) & 0xFFFF;
    int32_t r12 = Mul(r13, W(1) >> 16, 0), r14 = Mul(r15, W(1) >> 16, 0);
    int32_t r23 = 0x04000000;
    const int32_t r25 = W(8);
    for (uint32_t ring = 0;; ) {
      const int32_t count = W(11);
      const int32_t step = Mul(RecipLs(m, count, 0, 28), 0x10000, 28);
      const uint32_t level = m.U32(0x20100AD0 + (ring & 7) * 4);
      m.Set(0x20100BDC, level);
      m.Set(0x2010009C, (0x7FFEu - level) << 15);
      int32_t c, s;
      SinCos(uint32_t(r14), &c, &s);
      const int32_t r26 = int32_t(int16_t(W(9) & 0xFFFF)) + Mul(c, r17, 30);
      SinCos(uint32_t(r12), &c, &s);
      int32_t r24 = W(6) + Mul(c, r16, 30) + 0x4000;
      r12 -= r13;
      r14 -= r15;
      for (int32_t left = count;;) {
        // $20300720: one ring of r25 discs
        const int32_t r22 = W(9) + int32_t(m.U32(0x20100D14) << 16);
        const int32_t a24 = r24 + int32_t(m.U32(0x20100D18) << 14);
        const int32_t r30 = RecipLs(m, r23, 16, 28);
        const int32_t inv25 = RecipLs(m, r25, 0, 28);
        const int32_t s31 = int32_t(uint32_t(r26) >> 1);
        const int32_t r26s = Mul(inv25, r26, 28);
        const int32_t ustep = int32_t(uint32_t(inv25) >> 11);
        const int32_t rad = Mul(r30, r22, 20);
        int32_t size = Mul(r30, int32_t((m.U32(0x20100BDC) >> 8) + 1), 21) + (W(12) & 0x1F);
        const uint32_t w7 = m.U32(0x2010009C);
        const uint32_t hi = std::min<uint32_t>(w7 >> 16, 0x3FFF);
        d.k = int32_t(hi << 16 | (w7 & 0xFFFF));
        m.Set(0x20100BB8, uint32_t(d.k));
        if (size <= 1) size = 2;
        if (size > 15) size = 15;
        int32_t ang = a24 - s31;
        uint32_t ru = 0;
        for (int32_t n = r25;;) {
          auto uv = [&](uint32_t u) { return LoadZc(m.U32(kRec + 8 + (u >> 16 & 1) * 4), true); };
          const Px4 p0 = uv(ru), p1 = uv(ru + 0x10000);
          const int32_t fu = int32_t(ru >> 2) & 0x3FFF;
          Px o;
          for (int ch = 0; ch < 3; ++ch) o.c[ch] = int16_t(p0.c[ch] + Scale(fu, int16_t(p1.c[ch] - p0.c[ch])));
          m.Set(kDiscColour, d.StorePx(o));
          ru += uint32_t(ustep);
          SinCos(uint32_t(ang), &c, &s);
          const int32_t x = Mul(rad, c, 30), y = Mul(rad, s, 30);
          d.Disc(0x00B38000 + x, 0x00778000 + y, size << 16, size << 16);
          if (W(13) >> 16 & 1) d.Disc(0x00B38000 - x, 0x00778000 + y, size << 16, size << 16);
          ang += r26s;
          if (--n <= 0) break;
        }
        r24 += step;
        if (--left <= 0) break;
      }
      r23 -= W(10);
      if (r23 <= 0) break;
      if (++ring >= (uint32_t(W(13)) & 0xFF)) break;
    }
  } else if (variant == 1) {
    auto mix = [&](uint32_t a, uint32_t b, int32_t f14) {
      const Px pa = d.LoadPx(a), pb = d.LoadPx(b);
      Px o;
      for (int ch = 0; ch < 3; ++ch) o.c[ch] = int16_t(pa.c[ch] + Scale(f14, int16_t(pb.c[ch] - pa.c[ch])));
      return d.StorePx(o);
    };
    m.Set(0x20100BC4, mix(m.U32(kRec + 0x10), m.U32(kRec + 0x18), W(10) >> 16));
    m.Set(0x20100BC8, mix(m.U32(kRec + 0x14), m.U32(kRec + 0x1C), W(10) >> 16));
    for (int32_t r12 = 64; r12 > 0; --r12) {
      const uint32_t colour = mix(m.U32(0x20100BC4), m.U32(0x20100BC8), int32_t(uint32_t(r12) << 24) >> 16);
      const int32_t level = Mul(0x41 - r12, int32_t(m.U32(0x20100AB0 + uint32_t(64 - r12) * 4)), 0);
      const uint32_t q = std::min<uint32_t>(uint32_t(level) >> 9, 0x7F);
      const uint32_t c04 = q << 13, bfc = q << 22;
      int32_t c, s;
      SinCos(uint32_t(level << 2) + uint32_t(W(2)), &c, &s);
      const int32_t r3 = (W(11) >> 8 & 1) ? 0x40 - r12 : r12;
      const int32_t a = int32_t(uint32_t(r3) << 17);
      int32_t bf0 = Mul(a, s, 30), bf4 = Mul(a, c, 30);
      d.k = int32_t(bfc >> 16 << 16);
      // $20300B02: one disc, the spiral's point scaled by 1 / word 9, sized by the level
      auto disc = [&]() {
        const int32_t inv = RecipLs(m, W(9), 16, 28);
        int32_t size = d.k ? Mul(inv, int32_t(c04), 19) : int32_t(c04);
        const int32_t x = Mul(inv, bf0, 19) + (W(0) >> 4), y = Mul(inv, bf4, 19) + (int32_t(uint32_t(W(0)) << 16) >> 4);
        if (size == 0) return;
        if (size > 0x1E0000) size = 0x1E0000;
        m.Set(kDiscColour, colour);
        d.Disc(x, y, size, size);
      };
      const uint32_t flags = uint32_t(W(11));
      if (flags & 1) disc();
      bf0 = -bf0;
      if (flags & 2) disc();
      bf4 = -bf4;
      if (flags & 4) disc();
      bf0 = -bf0;
      if (flags & 8) disc();
      m.Set(0x20100C00, colour);
      m.Set(0x20100C04, c04);
      m.Set(0x20100BFC, bfc);
    }
  }
  ctx.chnorm = d.lin;
}

}  // namespace vlm2
