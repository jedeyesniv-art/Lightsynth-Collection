// VLM-2's HD replay (src/vlm2_gpu.h): one thread per canvas pixel, one group per 16 x 16 tile. The thread starts
// from what the target holds at its pixel, runs its tile's commands in order (each one that reaches the pixel) and
// stores once. A line-by-line port of HdRenderer's Canvas::Draw (src/vlm2_hd.cpp); keep the two alike.
// Storage buffers are ByteAddressBuffers: SDL's D3D12 backend makes every storage-buffer view RAW (stride 0), and a
// StructuredBuffer read through a raw view is undefined - NVIDIA computes the address itself, other drivers (AMD)
// take the stride from the view and read element 0 everywhere (a black picture).
struct Cmd {
  uint4 h;       // kind, x0 | x1 << 16, y0 | y1 << 16, index
  float4 p[7];
};
ByteAddressBuffer Src : register(t0, space0);       // the previous frame (half floats, Unpack): 8 bytes a pixel
ByteAddressBuffer Cmds : register(t1, space0);      // Cmd: 128 bytes (HdGpuCmd)
ByteAddressBuffer Texels : register(t2, space0);    // float4
ByteAddressBuffer Tables : register(t3, space0);    // float
ByteAddressBuffer TileOff : register(t4, space0);   // uint
ByteAddressBuffer TileList : register(t5, space0);  // uint
RWByteAddressBuffer Dst : register(u0, space1);     // as Src

uint2 SrcAt(uint i) { return Src.Load2(i * 8); }
float4 TexelAt(uint i) { return asfloat(Texels.Load4(i * 16)); }
Cmd CmdAt(uint i) {
  Cmd c;
  const uint a = i * 128;
  c.h = Cmds.Load4(a);
  [unroll] for (uint j = 0; j < 7; ++j) c.p[j] = asfloat(Cmds.Load4(a + 16 + j * 16));
  return c;
}
cbuffer Frame : register(b0, space2) {
  float4 geo;    // L T sx sy
  float4 geo2;   // isx isy own_x own_y
  uint4 size;    // w h tiles_x round
  uint4 flags;   // diffuse nearest
  float4 black;
};

// Canvases hold each pixel as four half floats (Y Cr Cb -): the N501 frames (multiples of 64 within +-16320) are
// exact in them; the maths runs in floats.
float4 Unpack(uint2 v) { return float4(f16tof32(v.x), f16tof32(v.x >> 16), f16tof32(v.y), f16tof32(v.y >> 16)); }
uint2 Pack(float4 c) {
  return uint2(f32tof16(c.x) | (f32tof16(c.y) << 16), f32tof16(c.z) | (f32tof16(c.w) << 16));
}

float4 Mix(float4 a, float4 b, float t) { return a + (b - a) * t; }

float4 Put(float4 v) {
  if (size.w != 0) v = floor(v * (1.0 / 64)) * 64;
  return min(max(v, float4(0, -8192, -8192, 0)), float4(16320, 8128, 8128, 0));
}

float4 At(int x, int y, bool blk) {
  const int w = int(size.x), h = int(size.y);
  // (read inside the picture whatever is asked for: "?:" works out both its sides, and past a buffer's end Direct3D
  // reads 0 but Vulkan may fault - the GPU hung on it in the Llamasoft Museum's Android build, 2026-12-24)
  const float4 v = Unpack(SrcAt(uint(clamp(y, 0, h - 1)) * size.x + uint(clamp(x, 0, w - 1))));
  return !blk || (x >= 0 && y >= 0 && x < w && y < h) ? v : black;
}

// The previous frame at canvas pixel coordinates, bilinear; beyond the canvas black (blk) or its edge continued.
float4 SampleAt(float fx, float fy, bool blk) {
  fx = clamp(fx, -1e6, 1e6);
  fy = clamp(fy, -1e6, 1e6);
  const float flx = floor(fx), fly = floor(fy);
  const int x0 = int(flx), y0 = int(fly);
  const float ax = fx - flx, ay = fy - fly;
  return Mix(Mix(At(x0, y0, blk), At(x0 + 1, y0, blk), ax), Mix(At(x0, y0 + 1, blk), At(x0 + 1, y0 + 1, blk), ax), ay);
}

float4 Sample(float x, float y, bool blk) {
  const float iu = (x - geo.x) * geo2.x - 0.5, iv = (y - geo.y) * geo2.y - 0.5;
  if (flags.y != 0) return SampleAt(floor(iu + 0.5), floor(iv + 0.5), blk);
  return SampleAt(iu, iv, blk);
}

float Spread(float d, float own, float steps) {
  d *= steps;
  const float f = d - floor(d), v = f * (1 - f) * (1.0 / steps) - own;
  return v > 0 ? sqrt(v) : 0;
}

// The previous frame at source (su, sv) for output (x, y), softened as the N501's bilinear sample (Canvas::Diffused).
float4 Diffused(float su, float sv, float x, float y, bool blk, float steps) {
  if (flags.y != 0)
    return Sample(x + floor((su - x) * steps + 0.5) / steps, y + floor((sv - y) * steps + 0.5) / steps, blk);
  const float iu = (su - geo.x) * geo2.x - 0.5, iv = (sv - geo.y) * geo2.y - 0.5;
  if (flags.x == 0) return SampleAt(iu, iv, blk);
  const float du = Spread(su - x, geo2.z, steps) * geo2.x, dv = Spread(sv - y, geo2.w, steps) * geo2.y;
  if (du == 0 && dv == 0) return SampleAt(iu, iv, blk);
  const float4 a = SampleAt(iu - du, iv - dv, blk) + SampleAt(iu + du, iv - dv, blk);
  const float4 b = SampleAt(iu - du, iv + dv, blk) + SampleAt(iu + du, iv + dv, blk);
  return (a + b) * 0.25;
}

float TableAt(uint table, float ph, float amp) {
  const float fl = floor(ph);
  const uint i = uint(int(fl)) & 63;
  const float t = ph - fl;
  const uint row = table * 64;
  const float a = asfloat(Tables.Load((row + i) * 4)), b = asfloat(Tables.Load((row + ((i + 1) & 63)) * 4));
  return (a + (b - a) * t) * amp;
}

// Layer 1.2's coordinates along a row or column (vlm2_hd.cpp TexPoly): the N501's quadratic over [lo, hi], straight
// on beyond.
float TexPoly(float i, float lo, float hi, float a, float da) {
  const float c = clamp(i, lo, hi);
  return a * c + da * c * (c - 1) * 0.5 + (a + da * (c - 0.5)) * (i - c);
}

[numthreads(16, 16, 1)]
void main(uint3 g : SV_GroupID, uint3 lt : SV_GroupThreadID) {
  const uint tile = g.y * size.z + g.x;
  const uint px = g.x * 16 + lt.x, py = g.y * 16 + lt.y;
  const bool inside = px < size.x && py < size.y;
  const uint at = min(py, size.y - 1) * size.x + min(px, size.x - 1);   // (as At: never past the end)
  float4 d = inside ? Unpack(Dst.Load2(at * 8)) : float4(0, 0, 0, 0);
  const float x = geo.x + (float(px) + 0.5) * geo.z, y = geo.y + (float(py) + 0.5) * geo.w;
  const uint k0 = TileOff.Load(tile * 4), k1 = TileOff.Load((tile + 1) * 4);
  for (uint k = k0; k < k1; ++k) {
    const Cmd c = CmdAt(TileList.Load(k * 4));
    if (px < (c.h.y & 0xFFFF) || px >= (c.h.y >> 16) || py < (c.h.z & 0xFFFF) || py >= (c.h.z >> 16)) continue;
    const uint kind = c.h.x;
    if (kind == 0) {
      // feedback: p0 = u at the area's first column for y = 0, du / dy, du a pixel across, the same for v (p0.w,
      // p1.x, p1.y); p1.zw = decay, steps; p2 = the source's inside test; p3 = fade, p4 = edge
      const float i = float(int(px) - int(c.h.y & 0xFFFF));
      const float u = (c.p[0].x + y * c.p[0].y) + i * c.p[0].z, v = (c.p[0].w + y * c.p[1].x) + i * c.p[1].y;
      const bool inb = u >= c.p[2].x && u < c.p[2].y && v >= c.p[2].z && v < c.p[2].w;
      d = Put(Mix(c.p[3], inb ? Diffused(u, v, x, y, false, c.p[1].w) : c.p[4], c.p[1].z));
    } else if (kind == 1) {
      // warp: p0 = phase p0, dp, q0, dq; p1 = colour, k; p2 = amp, steps
      const float p = c.p[0].x + c.p[0].y * x, q = c.p[0].z + c.p[0].w * y;
      const float4 s = Diffused(x + TableAt(c.h.w, p, c.p[2].x), y + TableAt(c.h.w, p + q, c.p[2].x), x, y, true,
                                c.p[2].y);
      d = Put(Mix(s, float4(c.p[1].xyz, 0), c.p[1].w));
    } else if (kind == 2) {
      // copy: p0 = dx, dy, k; p1 = colour
      d = Put(Mix(c.p[1], Sample(x + c.p[0].x, y + c.p[0].y, true), c.p[0].z));
    } else if (kind == 3) {
      // texture: p0 = ox, oy, u0, v0 (texels); p1 = a, b, da, db; p2 = ra, rb, rda, rdb (texels); p3 = the N501's
      // own pixels in i (lo, hi) and r (lo, hi) - beyond them straight on (TexPoly)
      const float r = y - c.p[0].y, i = x - c.p[0].x;
      const float u = (c.p[0].z + TexPoly(r, c.p[3].z, c.p[3].w, c.p[2].x, c.p[2].z)) + TexPoly(i, c.p[3].x, c.p[3].y, c.p[1].x, c.p[1].z);
      const float v = (c.p[0].w + TexPoly(r, c.p[3].z, c.p[3].w, c.p[2].y, c.p[2].w)) + TexPoly(i, c.p[3].x, c.p[3].y, c.p[1].y, c.p[1].w);
      const float fu = floor(u), fv = floor(v);
      const uint tu = uint(int(fu)) & 15, tv = uint(int(fv)) & 15, tu1 = (tu + 1) & 15, tv1 = (tv + 1) & 15;
      const uint base = c.h.w * 256;
      float au = u - fu, av = v - fv;
      if (flags.y != 0) { au = au >= 0.5 ? 1 : 0; av = av >= 0.5 ? 1 : 0; }
      const float4 t = Mix(Mix(TexelAt(base + tv * 16 + tu), TexelAt(base + tv * 16 + tu1), au),
                           Mix(TexelAt(base + tv1 * 16 + tu), TexelAt(base + tv1 * 16 + tu1), au), av);
      d = Put(Mix(d, t, t.w));
    } else if (kind == 4) {
      d = Put(c.p[0]);
    } else if (kind == 5) {
      // line: p0 = top end, bottom end; p1 = pen, ox, fx, fy; p2 = k, 1 / len^2, 1 / len, pen^2; p3 = base, p4 = delta
      const float x0 = c.p[0].x, y0 = c.p[0].y, x1 = c.p[0].z, y1 = c.p[0].w, pen = c.p[1].x;
      const float dx = x1 - x0, dy = y1 - y0, rx = x - x0, ry = y - y0;
      const float t = (rx * dx + ry * dy) * c.p[2].y;
      float dist = 0;
      bool hit;
      if (t <= 0) {
        const float q = rx * rx + ry * ry;
        hit = q <= c.p[2].w;
        dist = sqrt(q);
      } else if (t >= 1) {
        const float ex = x - x1, ey = y - y1, q = ex * ex + ey * ey;
        hit = q <= c.p[2].w;
        dist = sqrt(q);
      } else {
        dist = abs(rx * dy - ry * dx) * c.p[2].z;
        hit = dist <= pen;
      }
      if (hit) {
        const float s = c.p[1].z * abs(x1 - x + c.p[1].y) + c.p[1].w * abs(y1 - y + pen);
        const float4 col = c.p[3] + c.p[4] * s;
        // the fourth lane as the N501's 16-bit register holds it (lround, then the low 16 bits)
        const int r = int(col.w >= 0 ? floor(col.w + 0.5) : -floor(-col.w + 0.5));
        const float a4 = float(uint(r) & 0xFFFF);
        d = Put(Mix(d, col, c.p[2].x * a4 * (pen - dist)));
      }
    } else {
      // disc: p0 = cx, cy (a row up), rr, kk; p1 = colour
      const float ddy = y - c.p[0].y, left = c.p[0].z - ddy * ddy, ddx = x - c.p[0].x, v = left - ddx * ddx;
      if (v > 0) d = Put(Mix(c.p[1], d, 1 - c.p[0].w * v));
    }
  }
  if (inside) Dst.Store2(at * 8, Pack(d));
}
