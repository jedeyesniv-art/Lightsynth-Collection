// VLM-2 native at any resolution. The exact renderer (vlm2_render) keeps running at the N501's 176 x 120 - it holds
// all the state (bank, local memory, the routines' quirks; its pixels only when wanted: Ctx::pixels) - and, when
// Ctx::hd is set, each pixel routine also notes what it drew as a resolution-free command: the feedback's map, a soft
// line, a soft disc, the warp, a layer. The HD renderer replays those commands on its own canvas, in floating point,
// sampling its own previous frames - so the trails, zooms and lines stay smooth at any size. Widescreen: the canvas may
// reach past the N501's view left and right; areas that filled the view stretch to the canvas, bars that hugged one side
// move with it.
//
// Coordinates in the commands are the N501's: pixel i of the view is the sample at i (its centre), so the view spans
// -0.5 .. 175.5 across and -0.5 .. 119.5 down (the RCA's: twice that, SetView). Pixel values: the renderer's pixel registers - Y << 6, (Cr - 128) << 6,
// (Cb - 128) << 6 - as floats.
#pragma once
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <variant>
#include <vector>

#include "vlm2_tone.h"

struct SDL_GPUDevice;
struct SDL_GPUTexture;

namespace vlm2 {

class HdGpu;
struct HdPx { float c[3]; float pad; };
HdPx HdLoad(uint32_t w);  // a stored YCrCb word (bytes Y Cr Cb -) as pixel-register values

// An area as edges [x0, x1) x [y0, y1) in view coordinates, and which edges of the view it reached (bit 0 left,
// 1 right, 2 top, 3 bottom): on a wider canvas an area that reached both sides stretches to the canvas's; one side
// only, it moves out with that side.
struct HdArea {
  float x0, y0, x1, y1;
  uint8_t edges;
};

// Routine 5: out = fade + (sample - fade) * decay. The source position (view coordinates of the previous frame) of
// output (x, y) = (u0, v0) + (x - ox) * (dux, dvx) + (y - oy) * (duy, dvy). Outside the area: untouched; a source
// that was outside the canvas before the record's shift (shx, shy) moved it: the edge colour.
// In a preview `steps` = 1 / the fraction of the frame's move: the softening's pattern comes from the whole move.
struct HdFeedback {
  HdArea area;
  double u0, v0, ox, oy, dux, duy, dvx, dvy, shx, shy;
  HdPx fade, edge;
  float decay;
  float steps = 1;
};
// Routine 3: the previous frame at (x + T(P), y + T(P + Q)), P = p0 + dp * x, Q = q0 + dq * y (table entries, 64 a
// turn; T = HdList::tables[table] * amp, in pixels), then toward the colour by k.
struct HdWarp {
  HdArea area;
  double p0, dp, q0, dq;
  uint32_t table;
  HdPx colour;
  float k;
  float amp = 1, steps = 1;
};
// Layer 1.1: colour + (previous frame at (x + dx, y + dy) - colour) * k.
struct HdCopy {
  HdArea area;
  float dx, dy;
  HdPx colour;
  float k;
};
// Layer 1.2: a 16 x 16 texture (HdList::textures[tex], wrapping) at u, v (texels) = polynomials in i = x - ox,
// r = y - oy: u = u0 + i a + da i (i - 1) / 2 + r ra + rda r (r - 1) / 2 (v the same with b, db, rb, rdb); keyed by
// its own Y (each texel's fourth lane holds the key: Y / 1 << 14).
struct HdTexture {
  HdArea area;
  double ox, oy, u0, v0, a, b, da, db, ra, rb, rda, rdb;
  uint32_t tex;
};
// Layer 1.3: a flat fill.
struct HdFill {
  HdArea area;
  HdPx colour;
};
// Routine 6: a soft round-ended line from shape point a to b (as the stream gave them, each with its colour; the
// fourth lane = the colour's fourth byte << 8, as the N501's 16-bit register holds it), pen = half its width (whole
// pixels). As the N501 draws it: top = the end higher up, bottom = the other; at distance d <= pen,
// colour = c_top + (c_bottom - c_top) * f, f = the distance from the bottom end along the longer axis (+ pen; - pen
// when the line runs left, across) / (that span, whole pixels, + 1 + 2 pen) - so the top end takes the bottom's
// colour - and alpha = k * a4 * (pen - d), a4 = that blend's fourth lane as an unsigned 16 bits.
struct HdLine {
  double ax, ay, bx, by, pen, k;
  HdPx ca, cb;
};
// Routines 4 and 10: a soft disc. At (x, y): v = rr - (x - cx)^2 - (y + 1 - cy)^2 (the N501 shades each row with the
// next row's distances); v > 0: out = colour + (pixel - colour) * (1 - kk v).
struct HdDisc {
  double cx, cy, rr, kk;
  HdPx colour;
};

using HdCmd = std::variant<HdFeedback, HdWarp, HdCopy, HdTexture, HdFill, HdLine, HdDisc>;
using HdTex = std::array<HdPx, 256>;
using HdTable = std::array<float, 64>;
struct HdList {
  std::vector<HdCmd> cmds;
  std::vector<HdTex> textures;
  std::vector<HdTable> tables;
  void Clear() { cmds.clear(); textures.clear(); tables.clear(); }
};

// A small pool: Run(n, fn) calls fn(0 .. n - 1) on every thread and returns when all are done.
class HdPool {
 public:
  explicit HdPool(int threads = 0);
  ~HdPool();
  int Threads() const { return int(workers_.size()) + 1; }
  void Run(int n, const std::function<void(int)>& fn);

 private:
  void Work();
  void Drain();
  std::vector<std::thread> workers_;
  std::mutex mu_;
  std::condition_variable go_, done_;
  const std::function<void(int)>* fn_ = nullptr;
  std::atomic<int> next_{0};
  int n_ = 0, busy_ = 0;
  uint64_t gen_ = 0;
  bool quit_ = false;
};

class HdRenderer {
 public:
  HdRenderer();
  ~HdRenderer();
  // Draw on the GPU (src/vlm2_gpu: SDL's GPU API, one compute dispatch a replay) instead of the CPU: `dev` = the
  // device to share (vlm2.exe: its SDL renderer's), null = a device of its own (tests). False: no device or no
  // shaders - the CPU draws on. Either way the same commands, the same maths.
  bool UseGpu(SDL_GPUDevice* dev);
  bool OnGpu() const { return gpu_ != nullptr; }
  // Lets go of the GPU (its buffers and pipelines) - before a shared device goes (vlm2.exe: before the renderer).
  void DropGpu();
  // On the GPU: the picture shown (the preview or the newest frame) as an RGBA8 texture (sampler usage); the same
  // texture until the size changes.
  SDL_GPUTexture* GpuPicture();
  // Waits until the GPU has drawn all it was given (tests: timing).
  void Finish();
  // Tests: the picture shown, as floats (pixel-register values).
  void Floats(std::vector<HdPx>& out);
  // The player's own picture the commands are in: 176 x 120 (the N501), 352 x 240 (the RCA). Engine::SetHd says.
  void SetView(int w, int h);
  // The canvas: w x h pixels showing the view across `aspect` (display width / height; the N501's view is 4:3 -
  // wider reaches out left and right). Clears the frames when the size changes.
  void Configure(int w, int h, double aspect = 4.0 / 3.0);
  // The feedback's and the warp's per-frame softening as on the N501 (default) - or off: sharper, longer trails.
  void SetDiffuse(bool on) { diffuse_ = on; }
  // No bilinear filter: what is fed back moves by whole pixels of the player's (Ctx::nearest), textures take a texel.
  void SetNearest(bool on) { nearest_ = on; }
  // How it is shown (vlm2_tone.h); what is fed back stays.
  void SetTone(const Tone& t) { tone_ = t; }
  int Width() const { return w_; }
  int Height() const { return h_; }
  // Replays one job's commands into the next frame (the three frames in turn, as the N501's).
  void Render(const HdList& list);
  // More pictures a second than the N501's 20, without changing its frames: a preview `t` (0 < t < 1) of the way
  // from the newest frame to the next (whose commands are `cur`; `prev` = the newest frame's). What moves the picture
  // (the feedback's map, the warp, the layer copy) moves a fraction t of its way - the map's matrix to the power t (a
  // zoom^t, t of the turn) about its fixed point, the decay^t - and what paints (lines, discs, fills, textures) paints
  // whole at its shapes and colours t of the way from prev's (when the two lists line up). The preview is shown
  // (Rgba) until the next Render; it never feeds back, so the frames stay the 20-a-second ones exactly.
  void Preview(const HdList& prev, const HdList& cur, double t);
  // The newest frame as RGBA bytes (R G B A), `pitch` bytes a row.
  void Rgba(uint8_t* out, int pitch);
  // The newest frame (not a preview) as the player's own picture: YCrCb words, `stride` pixels a row, each pixel the
  // mean of the canvas's over it (Engine: its small picture goes on from there). Waits for the GPU.
  void Small(uint8_t* px, int stride);
  HdPool& Pool() { return pool_; }

 private:
  struct Canvas;
  HdPool pool_;
  int w_ = 0, h_ = 0, shown_ = 0;
  int view_w_ = 176, view_h_ = 120;
  double aspect_ = 0;
  bool diffuse_ = true;
  bool nearest_ = false;
  Tone tone_;
  float left_ = -0.5f, right_ = 175.5f;  // the canvas's edges in view coordinates
  std::vector<HdPx> fb_[3];
  // Frames 0-2 in turn, 3 = the preview.
  void Replay(const HdList& list, int src, int dst, bool round);
  std::unique_ptr<HdGpu> gpu_;
  bool gpu_view_ = false;     // the GPU's preview buffer holds a picture
  HdList work_;               // the preview's commands
  std::vector<HdPx> view_;    // the preview
  bool viewing_ = false;      // Rgba shows the preview
};

}  // namespace vlm2
