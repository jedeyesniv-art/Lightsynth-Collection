// VLM-2 native: the renderer's routines (what the N501's MPE2 overlays draw), written from what they compute. One
// call = one record. Frames: 32bpp YCrCb words (bytes Y Cr Cb -), kFbW wide; the renderer's local memory (MPE2
// DTRAM $20100000..+0x1000) is Local - the kernel's copy of the bank header, the record, palette, the reciprocal
// table (block 0) and the routines' scratch (the feedback's tile).
#pragma once
#include <cstddef>
#include <cstdint>

namespace vlm2 {

struct HdList;  // vlm2_hd.h

struct Local {
  uint8_t b[0x1000] = {};  // big-endian, as on the MPE
  uint32_t U32(uint32_t addr) const {
    const uint8_t* p = b + (addr & 0xFFF);
    return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
  }
  void Set(uint32_t addr, uint32_t v) {
    uint8_t* p = b + (addr & 0xFFF);
    p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
  }
};

struct Frame {
  uint8_t* px = nullptr;  // 4 bytes a pixel
  int stride = 0;         // pixels a row
  int rows = 120;         // rows there are (the drawn view; the N501's buffers have 240)
};

// What the routines share from record to record: the renderer's local memory and the bank (textures and shapes the
// records point into).
struct Ctx {
  Local m;
  uint8_t* bank = nullptr;  // writable: routine 7 writes its shape stream there (the native side keeps its own copy)
  size_t bank_size = 0;
  // The pixel mode's chroma offset (linpixctl bit 28) as the last routine left it: most routines set it, the colour
  // oscillators (9) clear it, the rays (7) and figures (8) only inherit it - and saturate their stored colours by it.
  bool chnorm = true;
  // The sample window's second half (0x200 bytes, big-endian) for routines that DMA it mid-way (7.1 after its ring);
  // null = leave local memory as it is (the per-record tests: it's already there).
  const uint8_t* window_hi = nullptr;
  // The 2002 renderer (PE 3.1.43.89): the object's colours come from the shared palette, its thinnest line is wider.
  bool newer = false;
  // Routine 9.1 (2002): its own sliding wave, kept from frame to frame, in place of the window's second half for the
  // records after it in the job (wave_on: it ran in this job, and nothing plays). Big-endian, as the window.
  uint8_t wave[0x200] = {};
  bool wave_on = false;
  // No music: the wave shows. It slides through the window itself, which the player's sound chip writes over all the
  // while a disc plays (the engine puts the music's window in `wave` then).
  bool quiet = false;
  // Ours: no bilinear filter - the feedback, the warp and the textures take the nearest pixel.
  bool nearest = false;
  // Ours: false = the pixel routines only note what they draw (hd), without working out a pixel of the player's own
  // picture. Whatever else they leave for the routines after them (the pixel mode, their marks in local memory) stays.
  bool pixels = true;
  // Set: the pixel routines also note what they draw, resolution-free, for the HD renderer (vlm2_hd.h).
  HdList* hd = nullptr;
};

// Record type 0030, routine 5: the feedback. The record is at $20100080; src = the previous frame.
void Feedback(Ctx& ctx, const Frame& src, const Frame& dst);

// Record type 0010, routine 1: the layers (tag bits 8-15 = variant). Variant 1: the previous frame (src), moved and
// pulled toward a colour. Variant 2: a 16 x 16 texture from the bank, mapped with quadratic steps, keyed into the
// frame by its own brightness. Variant 3: a flat fill in 8 x 4 blocks (or four bars: a border).
void Layer(Ctx& ctx, const Frame& src, const Frame& dst);

// Record type 0071, routine 6: the object - the shape stream at bank offset word 7 (points, pen up, colours: what
// routine 7 builds, or a built-in shape) drawn as soft round-ended lines, coloured from word 2 to word 3 along each.
void Object(Ctx& ctx, const Frame& dst);

// Record type 0031.xx07, routine 7: the rays - no pixels; writes a shape stream (one line per ray, colours from the
// audio, mirrored by record word 2's low byte) into the bank at header +0x28, for the object (6) to draw.
void Rays(Ctx& ctx);

// Record type 0031.xx08, routine 8: the figures - no pixels; a shape stream like the rays' (variants 3 / 5: bars or
// Lissajous strokes from the audio, colours along two palette ramps; 4: a harmonograph walk scaled by the audio).
void Figure(Ctx& ctx);

// Record type 0031.xx0a, routine 10: the figures as soft round dots drawn straight into the frame (routine 8's
// figure logic; a dot at each stroke's end, sized and shaded by the audio).
void FigureDots(Ctx& ctx, const Frame& dst);

// Record type 0031.0009, routine 9: the colour oscillators - no pixels; palette entries (or, in mode 1, one scalar)
// at $20100048 + 4 * (word 14 >> 16) from four cosines each (words 0, 1 = phases, 2 = levels), RGB -> YCrCb.
void Oscillators(Ctx& ctx);

// Record type 0031.0109, routine 9 variant 1 (the 2002 PE only): the wave - Ctx::wave slides on by one sample, the new
// one the product of word 14's high half cosines (words 0.. = speed << 16 | phase, word 13 = the clock).
void Wave(Ctx& ctx);

// Record type 0000.0003, routine 3: the warp - the previous frame (src) resampled in 4 x 4 blocks through a sine
// displacement (two phases from the record), pulled toward a colour.
void Warp(Ctx& ctx, const Frame& src, const Frame& dst);

// Record type 0031.xx04, routine 4: soft discs drawn into the frame. Variant 0: rings of them (word 13 rings shrinking
// by word 10, word 11 rings each, word 8 discs a ring; sizes from the audio). Variant 1: 64 discs along a spiral,
// sized and shaded by the audio spectrum, mirrored by word 11's bits.
void Discs(Ctx& ctx, const Frame& dst);

// Record type 0011, routine 2: the shaded areas (tag bits 8-15 = variant). Variant 3: paints into a bank texture
// (fades it, then four audio-sized marks) for the layer (1.2) to map - no pixels of its own.
void Shade(Ctx& ctx, const Frame& dst);

}  // namespace vlm2
