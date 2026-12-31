// VLM-2 native: the renderer's kernel (see vlm2_kernel.h).
#include "vlm2_kernel.h"

#include <cstring>

namespace vlm2 {
namespace {

uint32_t BankU32(const Ctx& ctx, uint32_t off) {
  if (size_t(off) + 4 > ctx.bank_size) return 0;
  const uint8_t* p = ctx.bank + off;
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}

// A DMA of `words` words into local memory from big-endian bytes (n available; past them: zeros).
void Dma(Ctx& ctx, uint32_t local, const uint8_t* src, size_t n, uint32_t words) {
  for (uint32_t i = 0; i < words; ++i) {
    const size_t o = size_t(i) * 4;
    uint8_t* d = ctx.m.b + ((local + o) & 0xFFF);
    for (int k = 0; k < 4; ++k) d[k] = src && o + k < n ? src[o + k] : 0;
  }
}
void DmaBank(Ctx& ctx, uint32_t local, uint32_t off, uint32_t words) {
  const size_t n = off < ctx.bank_size ? ctx.bank_size - off : 0;
  Dma(ctx, local, n ? ctx.bank + off : nullptr, n, words);
}

void ClearBlocks(Ctx& ctx, uint32_t bits) { ctx.m.Set(0x20100190, ctx.m.U32(0x20100190) & ~bits); }

// The kernel's loads before a routine runs (its $20300238).
void Load(Ctx& ctx, uint32_t tag) {
  uint32_t loaded = ctx.m.U32(0x20100190);
  const uint32_t want = tag >> 20 & 7, blocks = ctx.m.U32(0x2010002C);
  static const uint32_t kOff[3] = {0, 0x200, 0x600}, kWords[3] = {0x80, 0x100, 0xC0},
                        kTo[3] = {0x201001B0, 0x201003B0, 0x201007B0};
  for (int b = 0; b < 3; ++b)
    if ((want >> b & 1) && !(loaded >> b & 1)) {
      DmaBank(ctx, kTo[b], blocks + kOff[b], kWords[b]);
      loaded |= 1u << b;
    }
  const uint32_t routine = tag & 0xFF;
  if ((loaded >> 8 & 0xFF) != routine) {
    loaded = (loaded & 0xFF) | routine << 8;
    const uint32_t entry = ctx.m.U32(0x20100010) + routine * 32;
    DmaBank(ctx, 0x201000E0, entry, 8);
    const uint32_t data_off = ctx.m.U32(0x201000F0), data_to = ctx.m.U32(0x201000F4),
                   data_size = ctx.m.U32(0x201000F8);
    DmaBank(ctx, data_to, data_off, data_size / 4 + 1);
  }
  ctx.m.Set(0x20100190, loaded);
}

// What a routine does before its own work: the block flags it clears, its own DMAs.
void Prologue(Ctx& ctx, const KernelJob& job, uint32_t tag) {
  const uint32_t routine = tag & 0xFF, variant = tag >> 8 & 0xFF;
  const uint8_t* win = ctx.wave_on ? ctx.wave : job.window_hi;
  const uint8_t* au = job.audio;
  auto audio = [&](uint32_t local, uint32_t off, uint32_t words) {
    Dma(ctx, local, au ? au + off : nullptr, au && off < 0x800 ? 0x800 - off : 0, words);
  };
  auto window = [&](uint32_t local, uint32_t words) { Dma(ctx, local, win, win ? 0x200 : 0, words); };
  const uint32_t w6 = ctx.m.U32(0x20100098), w8 = ctx.m.U32(0x201000A0), w13 = ctx.m.U32(0x201000B4);
  switch (routine) {
    case 0: ClearBlocks(ctx, 7); break;
    case 1: ClearBlocks(ctx, variant == 2 ? 7 : 4); break;
    case 2:
      ClearBlocks(ctx, 7);
      DmaBank(ctx, 0x201003B0, ctx.m.U32(0x20100080), 0x100);
      audio(0x20100BB0, 0, 0x40);
      audio(0x20100CB0, 0x600, 0x10);
      break;
    case 3: ClearBlocks(ctx, 7); break;
    case 4:
      ClearBlocks(ctx, 4);
      if (variant == 0) audio(0x20100AB0, 0x600, 0x12);
      else audio(0x20100AB0, 0x400, 0x40);
      break;
    case 5: ClearBlocks(ctx, 4); break;
    case 7:
      ClearBlocks(ctx, 4);
      ctx.m.Set(0x2010098C, 0);
      audio(0x201009D0, 0, 0x40);
      audio(0x20100AD0, 0x600, 0x11);  // 7.1 DMAs the window over 9D0 after its ring (RaysBurst)
      break;
    case 8:
      ClearBlocks(ctx, 4);
      ctx.m.Set(0x2010098C, 0);
      if ((variant & 0xF) != 4) {
        if (w8 == 1) window(0x201009E0, w6 + 1);
        else audio(0x201009E0, 0, w6 + 1);
        audio(0x20100AE0, 0x600, 0x11);
      } else {
        window(0x201009E0, w13 & 0xFFFF);
      }
      break;
    case 9: ClearBlocks(ctx, 4); break;
    case 10:
      ClearBlocks(ctx, 4);
      if ((variant & 0xF) != 4) {
        if (w8 == 1) window(0x20100AB0, w6 + 1);
        else audio(0x20100AB0, 0, w6 + 1);
      } else {
        window(0x20100AB0, w13 & 0xFFFF);
      }
      break;
    default: break;
  }
}

bool Dispatch(Ctx& ctx, uint32_t tag, const Frame& s, const Frame& d) {
  const int routine = int(tag & 0xFF), variant = int(tag >> 8 & 0xFF);
  if (routine == 5) Feedback(ctx, s, d);
  else if (routine == 1 && variant >= 1 && variant <= 3) Layer(ctx, s, d);
  else if (routine == 6) Object(ctx, d);
  else if (routine == 7) Rays(ctx);
  else if (routine == 8) Figure(ctx);
  else if (routine == 10) FigureDots(ctx, d);
  else if (routine == 2 && (variant == 2 || variant == 3)) Shade(ctx, d);
  else if (routine == 9 && variant == 1) Wave(ctx);
  else if (routine == 9) Oscillators(ctx);
  else if (routine == 3) Warp(ctx, s, d);
  else if (routine == 4) Discs(ctx, d);
  else if (routine == 0) {}
  else return false;
  return true;
}

}  // namespace

bool RunJob(Ctx& ctx, const KernelJob& job) {
  Local& m = ctx.m;
  ctx.window_hi = job.window_hi;
  ctx.wave_on = false;
  m.Set(0x201001AC, job.audio_addr);
  m.Set(0x20100194, job.bank_addr);
  m.Set(0x20100188, (job.frame & 0x7FFF) << 16 | (job.effect & 0xFFFF));
  m.Set(0x201001A8, job.prev_addr);
  m.Set(0x20100184, job.target_addr);
  if (m.U32(0x20100000) == 0) DmaBank(ctx, 0x20100000, 0, 0x20);
  m.Set(0x20100190, 0xFF00);
  m.Set(0x2010018C, 0);  // the band split between MPEs: one renderer here
  DmaBank(ctx, 0x20100198, m.U32(0x20100014) + job.effect * 16, 4);
  uint32_t rec = m.U32(0x20100198);
  bool ok = true;
  int k = 0;
  for (int guard = 0; guard < 64; ++guard, rec += 64, ++k) {
    DmaBank(ctx, 0x20100080, rec, 0x10);
    const uint32_t tag = m.U32(0x201000BC);
    if ((tag & 0xFF) == 0xFE) continue;
    if ((tag & 0xFF) == 0xFF) break;
    Load(ctx, tag);
    Prologue(ctx, job, tag);
    if (!Dispatch(ctx, tag, job.src, job.dst)) ok = false;
    if (job.after) job.after(job.user, k, tag);
  }
  m.Set(0x20100190, m.U32(0x20100190) | 0xFF00);
  return ok;
}

}  // namespace vlm2
