// VLM-2's HD replay on the GPU (SDL's GPU API; DXIL compute shaders src/shaders/vlm2_replay.comp.hlsl and
// vlm2_rgba.comp.hlsl, built by tools/build_shaders.py). HdRenderer (vlm2_hd) encodes each replay: every command as
// one HdGpuCmd (its canvas pixel range and the numbers its pixels need, worked out as the CPU's Canvas::Draw does),
// and per 16 x 16 tile the commands that may reach it, in order. One dispatch: each thread owns one canvas pixel, starts
// from what the target holds there, runs its tile's commands in order and stores once - commands read the previous
// frame (another buffer) anywhere but the target only at their own pixel, so nothing waits on anything, and each
// command's store rounds as the CPU's does.
// Canvases are storage buffers of four half floats a pixel (w x h, row-major, as HdRenderer's fb_; the maths runs in
// floats, only the stores are half): 0-2 the frames in turn, 3 the preview. The N501 frames (multiples of 64 within
// +-16320) are exact in half; only the previews (not rounded) lose a little (an eighth of a step at most), and they
// never feed back. Half the memory of float4 (4K: 4 x 66 MB).
#pragma once
#include <cstdint>
#include <vector>

#include "vlm2_hd.h"

struct SDL_GPUBuffer;
struct SDL_GPUTransferBuffer;
struct SDL_GPUComputePipeline;

namespace vlm2 {

constexpr int kGpuTile = 16;

// h = kind (HdCmd's index), canvas pixels x0 | x1 << 16, y0 | y1 << 16 (the half-open range it may touch), an index
// (warp: table, texture: texture); p = the kind's numbers (vlm2_hd.cpp Encode, the shader's Run*).
struct HdGpuCmd {
  uint32_t h[4];
  float p[7][4];
};
static_assert(sizeof(HdGpuCmd) == 128, "vlm2_replay.comp.hlsl CmdAt reads 128 bytes a command");

// The replay's uniforms (the shader's cbuffer, in float4s).
struct HdGpuFrame {
  float L, T, sx, sy;          // the canvas's left / top edge in view coordinates, view units per canvas pixel
  float isx, isy, own_x, own_y;
  uint32_t w, h, tiles_x, round;
  uint32_t diffuse, nearest, pad[2];
  float black[4];              // what a read beyond the canvas finds where the CPU passes &black
};

class HdGpu {
 public:
  // null `dev`: a device of its own. Null result: no device or the shaders didn't load (SDL_GetError()).
  static HdGpu* Create(SDL_GPUDevice* dev);
  static const char* Error();  // SDL's last error
  ~HdGpu();
  // New canvases w x h, all four holding `pic`.
  bool Resize(int w, int h, const std::vector<HdPx>& pic);
  struct Job {
    HdGpuFrame u;
    std::vector<HdGpuCmd> cmds;
    std::vector<uint32_t> tile_off;   // tiles + 1 offsets into tile_list
    std::vector<uint32_t> tile_list;  // command indices, in order, tile by tile
    std::vector<HdPx> texels;         // HdList::textures, 256 each
    std::vector<float> tables;        // HdList::tables, 64 each
  };
  void Replay(const Job& job, int src, int dst);
  void Copy(int from, int to);
  void Download(int idx, std::vector<HdPx>& out);  // waits for the GPU
  SDL_GPUTexture* Picture(int idx, const Tone& tone);                 // canvas idx -> the RGBA8 texture (BT.601 video range)
  void Finish();                                    // waits until the GPU has done all it was given

 private:
  HdGpu() = default;
  struct Grow {
    SDL_GPUBuffer* buf = nullptr;
    uint32_t cap = 0;
  };
  bool Ensure(Grow& g, uint32_t bytes, uint32_t usage);
  SDL_GPUDevice* dev_ = nullptr;
  bool own_ = false;
  SDL_GPUComputePipeline *replay_ = nullptr, *rgba_ = nullptr;
  SDL_GPUBuffer* fb_[4] = {};
  SDL_GPUTexture* tex_ = nullptr;
  int w_ = 0, h_ = 0;
  Grow cmds_, texels_, tables_, toff_, tlist_;
  SDL_GPUTransferBuffer *up_ = nullptr, *down_ = nullptr;
  uint32_t up_cap_ = 0, down_cap_ = 0;
  SDL_GPUTransferBuffer* Transfer(SDL_GPUTransferBuffer*& tb, uint32_t& cap, uint32_t bytes, bool upload);
};

}  // namespace vlm2
