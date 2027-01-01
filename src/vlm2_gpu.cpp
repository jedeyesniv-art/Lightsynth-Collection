// VLM-2's HD replay on the GPU - see vlm2_gpu.h.
#include "vlm2_gpu.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "shader_code.h"
#ifdef __APPLE__
#include "shaders/vlm2_replay.msl.h"
#include "shaders/vlm2_rgba.msl.h"
#elif defined(__linux__)
#include "shaders/vlm2_replay.spv.h"
#include "shaders/vlm2_rgba.spv.h"
#else
#include "shaders/vlm2_replay.dxil.h"
#include "shaders/vlm2_rgba.dxil.h"
#endif

namespace vlm2 {

namespace {
// Canvas pixels: four half floats (Y Cr Cb -). The N501 frames (multiples of 64 within +-16320) are exact in them.
constexpr size_t kPxBytes = 8;

uint16_t ToHalf(float f) {  // round to nearest even; the canvas's range has no overflow / NaN
  uint32_t x;
  memcpy(&x, &f, 4);
  const uint32_t sign = (x >> 16) & 0x8000;
  const int32_t e = int32_t((x >> 23) & 0xFF) - 127 + 15;
  uint32_t m = x & 0x7FFFFF;
  if (e >= 31) return uint16_t(sign | 0x7C00);
  if (e <= 0) {  // a subnormal half (or zero)
    if (e < -10) return uint16_t(sign);
    m |= 0x800000;
    const int shift = 14 - e;
    uint32_t h = m >> shift;
    const uint32_t rest = m & ((1u << shift) - 1), half = 1u << (shift - 1);
    if (rest > half || (rest == half && (h & 1))) ++h;
    return uint16_t(sign | h);
  }
  uint32_t h = (uint32_t(e) << 10) | (m >> 13);
  const uint32_t rest = m & 0x1FFF;
  if (rest > 0x1000 || (rest == 0x1000 && (h & 1))) ++h;  // a carry into the exponent is still right
  return uint16_t(sign | h);
}

float FromHalf(uint16_t h) {
  const uint32_t sign = uint32_t(h & 0x8000) << 16, e = (h >> 10) & 0x1F, m = h & 0x3FF;
  uint32_t x;
  if (e == 0) {
    if (!m) {
      x = sign;
    } else {  // subnormal: m * 2^-24
      const float v = float(m) * (1.0f / 16777216.0f);
      memcpy(&x, &v, 4);
      x |= sign;
    }
  } else if (e == 31) {
    x = sign | 0x7F800000 | (m << 13);
  } else {
    x = sign | ((e - 15 + 127) << 23) | (m << 13);
  }
  float f;
  memcpy(&f, &x, 4);
  return f;
}

SDL_GPUComputePipeline* Pipeline(SDL_GPUDevice* dev, const unsigned char* code, size_t size, Uint32 ro_buffers,
                                 Uint32 rw_buffers, Uint32 rw_textures) {
  SDL_GPUComputePipelineCreateInfo ci{};
  ci.code = code;
  ci.code_size = size;
  ci.entrypoint = LS_SHADER_ENTRY;
  ci.format = LS_SHADER_FORMAT;
  ci.num_readonly_storage_buffers = ro_buffers;
  ci.num_readwrite_storage_buffers = rw_buffers;
  ci.num_readwrite_storage_textures = rw_textures;
  ci.num_uniform_buffers = 1;
  ci.threadcount_x = kGpuTile;
  ci.threadcount_y = kGpuTile;
  ci.threadcount_z = 1;
  return SDL_CreateGPUComputePipeline(dev, &ci);
}
}  // namespace

const char* HdGpu::Error() { return SDL_GetError(); }

HdGpu* HdGpu::Create(SDL_GPUDevice* dev) {
  HdGpu* g = new HdGpu;
  if (!dev) {  // a device of its own (SDL wants its video subsystem up for one)
    if (!SDL_InitSubSystem(SDL_INIT_VIDEO)) {
      delete g;
      return nullptr;
    }
    dev = SDL_CreateGPUDevice(LS_SHADER_FORMAT, false, nullptr);
    g->own_ = true;
  }
  g->dev_ = dev;
  if (!dev || !(SDL_GetGPUShaderFormats(dev) & LS_SHADER_FORMAT)) {
    if (dev) SDL_SetError("the GPU device takes none of our shaders");
    delete g;
    return nullptr;
  }
  g->replay_ = Pipeline(dev, LS_SHADER_BYTES(vlm2_replay), sizeof(LS_SHADER_BYTES(vlm2_replay)), 6, 1, 0);
  g->rgba_ = Pipeline(dev, LS_SHADER_BYTES(vlm2_rgba), sizeof(LS_SHADER_BYTES(vlm2_rgba)), 1, 0, 1);
  if (!g->replay_ || !g->rgba_) {
    delete g;
    return nullptr;
  }
  return g;
}

HdGpu::~HdGpu() {
  if (!dev_) {
    if (own_) SDL_QuitSubSystem(SDL_INIT_VIDEO);
    return;
  }
  SDL_WaitForGPUIdle(dev_);
  for (auto*& b : fb_)
    if (b) SDL_ReleaseGPUBuffer(dev_, b);
  for (Grow* g : {&cmds_, &texels_, &tables_, &toff_, &tlist_})
    if (g->buf) SDL_ReleaseGPUBuffer(dev_, g->buf);
  if (tex_) SDL_ReleaseGPUTexture(dev_, tex_);
  if (up_) SDL_ReleaseGPUTransferBuffer(dev_, up_);
  if (down_) SDL_ReleaseGPUTransferBuffer(dev_, down_);
  if (replay_) SDL_ReleaseGPUComputePipeline(dev_, replay_);
  if (rgba_) SDL_ReleaseGPUComputePipeline(dev_, rgba_);
  if (own_) {
    SDL_DestroyGPUDevice(dev_);
    SDL_QuitSubSystem(SDL_INIT_VIDEO);
  }
}

bool HdGpu::Ensure(Grow& g, uint32_t bytes, uint32_t usage) {
  bytes = std::max<uint32_t>(bytes, 256);
  if (g.buf && g.cap >= bytes) return true;
  if (g.buf) SDL_ReleaseGPUBuffer(dev_, g.buf);
  const uint32_t cap = std::max(bytes, g.cap * 2);
  SDL_GPUBufferCreateInfo bi{};
  bi.usage = usage;
  bi.size = cap;
  g.buf = SDL_CreateGPUBuffer(dev_, &bi);
  g.cap = g.buf ? cap : 0;
  return g.buf != nullptr;
}

SDL_GPUTransferBuffer* HdGpu::Transfer(SDL_GPUTransferBuffer*& tb, uint32_t& cap, uint32_t bytes, bool upload) {
  bytes = std::max<uint32_t>(bytes, 256);
  if (tb && cap >= bytes) return tb;
  if (tb) SDL_ReleaseGPUTransferBuffer(dev_, tb);
  const uint32_t c = std::max(bytes, cap * 2);
  SDL_GPUTransferBufferCreateInfo ti{};
  ti.usage = upload ? SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD : SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
  ti.size = c;
  tb = SDL_CreateGPUTransferBuffer(dev_, &ti);
  cap = tb ? c : 0;
  return tb;
}

bool HdGpu::Resize(int w, int h, const std::vector<HdPx>& pic) {
  SDL_WaitForGPUIdle(dev_);
  for (auto*& b : fb_)
    if (b) SDL_ReleaseGPUBuffer(dev_, b), b = nullptr;
  if (tex_) SDL_ReleaseGPUTexture(dev_, tex_), tex_ = nullptr;
  w_ = w;
  h_ = h;
  const uint32_t bytes = uint32_t(size_t(w) * h * kPxBytes);
  SDL_GPUBufferCreateInfo bi{};
  bi.usage = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ | SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE;
  bi.size = bytes;
  for (auto*& b : fb_)
    if (!(b = SDL_CreateGPUBuffer(dev_, &bi))) return false;
  SDL_GPUTextureCreateInfo ti{};
  ti.type = SDL_GPU_TEXTURETYPE_2D;
  ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
  ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COMPUTE_STORAGE_WRITE;
  ti.width = Uint32(w);
  ti.height = Uint32(h);
  ti.layer_count_or_depth = 1;
  ti.num_levels = 1;
  if (!(tex_ = SDL_CreateGPUTexture(dev_, &ti))) return false;
  SDL_GPUTransferBuffer* tb = Transfer(up_, up_cap_, bytes, true);
  if (!tb) return false;
  void* p = SDL_MapGPUTransferBuffer(dev_, tb, true);
  if (!p) return false;
  auto* hp = static_cast<uint16_t*>(p);
  for (size_t i = 0, n = std::min<size_t>(size_t(w) * h, pic.size()); i < n; ++i) {
    for (int k = 0; k < 3; ++k) hp[i * 4 + k] = ToHalf(pic[i].c[k]);
    hp[i * 4 + 3] = ToHalf(pic[i].pad);
  }
  SDL_UnmapGPUTransferBuffer(dev_, tb);
  SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(dev_);
  SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
  for (auto* b : fb_) {
    SDL_GPUTransferBufferLocation from{tb, 0};
    SDL_GPUBufferRegion to{b, 0, bytes};
    SDL_UploadToGPUBuffer(cp, &from, &to, false);
  }
  SDL_EndGPUCopyPass(cp);
  return SDL_SubmitGPUCommandBuffer(cb);
}

void HdGpu::Replay(const Job& job, int src, int dst) {
  if (!w_) return;
  const auto ro = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
  struct Part {
    Grow* g;
    const void* data;
    uint32_t bytes;
  } parts[] = {
      {&cmds_, job.cmds.data(), uint32_t(job.cmds.size() * sizeof(HdGpuCmd))},
      {&texels_, job.texels.data(), uint32_t(job.texels.size() * sizeof(HdPx))},
      {&tables_, job.tables.data(), uint32_t(job.tables.size() * sizeof(float))},
      {&toff_, job.tile_off.data(), uint32_t(job.tile_off.size() * sizeof(uint32_t))},
      {&tlist_, job.tile_list.data(), uint32_t(job.tile_list.size() * sizeof(uint32_t))},
  };
  uint32_t total = 0;
  for (Part& p : parts) {
    if (!Ensure(*p.g, p.bytes, ro)) return;
    total += (p.bytes + 15) & ~15u;
  }
  SDL_GPUTransferBuffer* tb = Transfer(up_, up_cap_, total, true);
  if (!tb) return;
  auto* m = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev_, tb, true));
  if (!m) return;
  uint32_t at = 0;
  for (Part& p : parts) {
    if (p.bytes) memcpy(m + at, p.data, p.bytes);
    at += (p.bytes + 15) & ~15u;
  }
  SDL_UnmapGPUTransferBuffer(dev_, tb);

  SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(dev_);
  SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
  at = 0;
  for (Part& p : parts) {
    if (p.bytes) {
      SDL_GPUTransferBufferLocation from{tb, at};
      SDL_GPUBufferRegion to{p.g->buf, 0, p.bytes};
      SDL_UploadToGPUBuffer(cp, &from, &to, true);
    }
    at += (p.bytes + 15) & ~15u;
  }
  SDL_EndGPUCopyPass(cp);
  SDL_GPUStorageBufferReadWriteBinding rw{};
  rw.buffer = fb_[dst];
  SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cb, nullptr, 0, &rw, 1);
  SDL_BindGPUComputePipeline(pass, replay_);
  SDL_GPUBuffer* bufs[6] = {fb_[src], cmds_.buf, texels_.buf, tables_.buf, toff_.buf, tlist_.buf};
  SDL_BindGPUComputeStorageBuffers(pass, 0, bufs, 6);
  SDL_PushGPUComputeUniformData(cb, 0, &job.u, sizeof job.u);
  SDL_DispatchGPUCompute(pass, job.u.tiles_x, Uint32((h_ + kGpuTile - 1) / kGpuTile), 1);
  SDL_EndGPUComputePass(pass);
  SDL_SubmitGPUCommandBuffer(cb);
}

void HdGpu::Copy(int from, int to) {
  if (!w_) return;
  SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(dev_);
  SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
  SDL_GPUBufferLocation a{fb_[from], 0}, b{fb_[to], 0};
  SDL_CopyGPUBufferToBuffer(cp, &a, &b, uint32_t(size_t(w_) * h_ * kPxBytes), false);
  SDL_EndGPUCopyPass(cp);
  SDL_SubmitGPUCommandBuffer(cb);
}

void HdGpu::Download(int idx, std::vector<HdPx>& out) {
  out.assign(size_t(w_) * h_, HdPx{});
  if (!w_) return;
  const uint32_t bytes = uint32_t(out.size() * kPxBytes);
  SDL_GPUTransferBuffer* tb = Transfer(down_, down_cap_, bytes, false);
  if (!tb) return;
  SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(dev_);
  SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cb);
  SDL_GPUBufferRegion from{fb_[idx], 0, bytes};
  SDL_GPUTransferBufferLocation to{tb, 0};
  SDL_DownloadFromGPUBuffer(cp, &from, &to);
  SDL_EndGPUCopyPass(cp);
  SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cb);
  if (!fence) return;
  SDL_WaitForGPUFences(dev_, true, &fence, 1);
  SDL_ReleaseGPUFence(dev_, fence);
  if (const void* p = SDL_MapGPUTransferBuffer(dev_, tb, false)) {
    const auto* hp = static_cast<const uint16_t*>(p);
    for (size_t i = 0; i < out.size(); ++i) {
      for (int k = 0; k < 3; ++k) out[i].c[k] = FromHalf(hp[i * 4 + k]);
      out[i].pad = FromHalf(hp[i * 4 + 3]);
    }
    SDL_UnmapGPUTransferBuffer(dev_, tb);
  }
}

SDL_GPUTexture* HdGpu::Picture(int idx, const Tone& tone) {
  if (!w_ || !tex_) return nullptr;
  SDL_GPUCommandBuffer* cb = SDL_AcquireGPUCommandBuffer(dev_);
  SDL_GPUStorageTextureReadWriteBinding rw{};
  rw.texture = tex_;
  rw.cycle = true;  // the renderer may still be drawing the last picture
  SDL_GPUComputePass* pass = SDL_BeginGPUComputePass(cb, &rw, 1, nullptr, 0);
  SDL_BindGPUComputePipeline(pass, rgba_);
  SDL_GPUBuffer* b = fb_[idx];
  SDL_BindGPUComputeStorageBuffers(pass, 0, &b, 1);
  const struct { uint32_t w, h, pad[2]; float tone[4]; } u{uint32_t(w_), uint32_t(h_), {}, {tone.colour, tone.bright, tone.vignette, 0}};
  SDL_PushGPUComputeUniformData(cb, 0, &u, sizeof u);
  SDL_DispatchGPUCompute(pass, Uint32((w_ + kGpuTile - 1) / kGpuTile), Uint32((h_ + kGpuTile - 1) / kGpuTile), 1);
  SDL_EndGPUComputePass(pass);
  SDL_SubmitGPUCommandBuffer(cb);
  return tex_;
}

void HdGpu::Finish() {
  if (dev_) SDL_WaitForGPUIdle(dev_);
}

}  // namespace vlm2
