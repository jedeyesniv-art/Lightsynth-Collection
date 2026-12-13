// nrender - nd3d's frames on SDL's GPU API (nrender.h).

#include "nrender.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#ifdef __APPLE__   // the macOS port: Metal (tools/build_shaders_msl.py from the same HLSL)
#include "../../src/shaders/neon_ps.msl.h"
#include "../../src/shaders/neon_vs.msl.h"
#else
#include "../../src/shaders/neon_ps.dxil.h"
#include "../../src/shaders/neon_vs.dxil.h"
#endif

namespace nrender {
namespace {

// The layers' alpha is written and blended as the colour (cleared to the Clear colour's): Neon's shaders read it
// (ps 3 / 4 / 11-17 weigh by it). Tests: NEON_ALPHA=0 keeps it at 1 instead (the old way).
bool RealAlpha() {
  static const bool on = [] { const char* e = std::getenv("NEON_ALPHA"); return !(e && *e == '0'); }();
  return on;
}

constexpr SDL_GPUTextureFormat kFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;

SDL_GPUBlendFactor Factor(uint8_t d3d) {
  switch (d3d) {  // the 360's D3DBLEND values
    case 0: return SDL_GPU_BLENDFACTOR_ZERO;
    case 1: return SDL_GPU_BLENDFACTOR_ONE;
    case 4: return SDL_GPU_BLENDFACTOR_SRC_COLOR;
    case 5: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR;
    case 6: return SDL_GPU_BLENDFACTOR_SRC_ALPHA;
    case 7: return SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
    case 8: return SDL_GPU_BLENDFACTOR_DST_COLOR;
    case 9: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_COLOR;
    case 10: return SDL_GPU_BLENDFACTOR_DST_ALPHA;
    case 11: return SDL_GPU_BLENDFACTOR_ONE_MINUS_DST_ALPHA;
    default: return SDL_GPU_BLENDFACTOR_ONE;
  }
}

SDL_GPUShader* Shader(SDL_GPUDevice* dev, const unsigned char* code, size_t size, SDL_GPUShaderStage stage,
                      Uint32 samplers) {
  SDL_GPUShaderCreateInfo ci{};
  ci.code = code;
  ci.code_size = size;
#ifdef __APPLE__
  ci.entrypoint = "main0";
  ci.format = SDL_GPU_SHADERFORMAT_MSL;
#else
  ci.entrypoint = "main";
  ci.format = SDL_GPU_SHADERFORMAT_DXIL;
#endif
  ci.stage = stage;
  ci.num_samplers = samplers;
  ci.num_uniform_buffers = 1;
  SDL_GPUShader* s = SDL_CreateGPUShader(dev, &ci);
  if (!s) std::fprintf(stderr, "nrender: shader: %s\n", SDL_GetError());
  return s;
}

struct PsUniforms {
  float c[5][4];
  int32_t shader;
  int32_t pad[3];
};

}  // namespace

bool Renderer::Create(SDL_GPUDevice* dev) {
  dev_ = dev;
#ifdef __APPLE__
  if (!dev_ || !(SDL_GetGPUShaderFormats(dev_) & SDL_GPU_SHADERFORMAT_MSL)) return false;
  vs_ = Shader(dev_, k_neon_vs_msl, sizeof k_neon_vs_msl, SDL_GPU_SHADERSTAGE_VERTEX, 0);
  ps_ = Shader(dev_, k_neon_ps_msl, sizeof k_neon_ps_msl, SDL_GPU_SHADERSTAGE_FRAGMENT, 3);
#else
  if (!dev_ || !(SDL_GetGPUShaderFormats(dev_) & SDL_GPU_SHADERFORMAT_DXIL)) return false;
  vs_ = Shader(dev_, k_neon_vs_dxil, sizeof k_neon_vs_dxil, SDL_GPU_SHADERSTAGE_VERTEX, 0);
  ps_ = Shader(dev_, k_neon_ps_dxil, sizeof k_neon_ps_dxil, SDL_GPU_SHADERSTAGE_FRAGMENT, 3);
#endif
  if (!vs_ || !ps_) return false;
  // a 1 x 1 transparent black texture for empty stages
  SDL_GPUTextureCreateInfo ti{};
  ti.type = SDL_GPU_TEXTURETYPE_2D;
  ti.format = kFormat;
  ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
  ti.width = ti.height = 1;
  ti.layer_count_or_depth = 1;
  ti.num_levels = 1;
  black_ = SDL_CreateGPUTexture(dev_, &ti);
  SDL_GPUTransferBufferCreateInfo xi{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, 4, 0};
  SDL_GPUTransferBuffer* x = SDL_CreateGPUTransferBuffer(dev_, &xi);
  if (!black_ || !x) return false;
  std::memset(SDL_MapGPUTransferBuffer(dev_, x, false), 0, 4);
  SDL_UnmapGPUTransferBuffer(dev_, x);
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev_);
  SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureTransferInfo src{x, 0, 1, 1};
  SDL_GPUTextureRegion dst{};
  dst.texture = black_, dst.w = dst.h = dst.d = 1;
  SDL_UploadToGPUTexture(cp, &src, &dst, false);
  SDL_EndGPUCopyPass(cp);
  SDL_SubmitGPUCommandBuffer(cmd);
  SDL_ReleaseGPUTransferBuffer(dev_, x);
  SetScale(scale_);
  return true;
}

void Renderer::Destroy() {
  if (!dev_) return;
  SDL_WaitForGPUIdle(dev_);
  for (auto& [id, o] : objects_)
    if (o.tex) SDL_ReleaseGPUTexture(dev_, o.tex);
  objects_.clear();
  for (auto& [k, p] : pipelines_) SDL_ReleaseGPUGraphicsPipeline(dev_, p);
  pipelines_.clear();
  for (auto& [k, s] : samplers_) SDL_ReleaseGPUSampler(dev_, s);
  samplers_.clear();
  if (black_) SDL_ReleaseGPUTexture(dev_, black_);
  if (vbuf_) SDL_ReleaseGPUBuffer(dev_, vbuf_);
  if (xfer_) SDL_ReleaseGPUTransferBuffer(dev_, xfer_);
  if (vs_) SDL_ReleaseGPUShader(dev_, vs_);
  if (ps_) SDL_ReleaseGPUShader(dev_, ps_);
  black_ = nullptr, vbuf_ = nullptr, xfer_ = nullptr, vs_ = ps_ = nullptr;
  dev_ = nullptr;
}

void Renderer::SetScale(int scale) {
  scale_ = std::clamp(scale, 1, 4);
  if (!dev_) return;
  Object& bb = objects_[nd3d::kBackbufferId];
  bb.target = true;
  bb.neon_w = nd3d::kBackbufferWidth, bb.neon_h = nd3d::kBackbufferHeight;
  Make(bb, bb.neon_w * scale_, bb.neon_h * scale_);
}

SDL_GPUTexture* Renderer::Backbuffer() const {
  auto it = objects_.find(nd3d::kBackbufferId);
  return it == objects_.end() ? nullptr : it->second.tex;
}

Renderer::Object* Renderer::Get(uint32_t id) {
  auto it = objects_.find(id);
  return it == objects_.end() ? nullptr : &it->second;
}

bool Renderer::Make(Object& o, uint32_t w, uint32_t h) {
  if (o.tex && o.w == w && o.h == h) return true;
  if (o.tex) SDL_ReleaseGPUTexture(dev_, o.tex);
  SDL_GPUTextureCreateInfo ti{};
  ti.type = SDL_GPU_TEXTURETYPE_2D;
  ti.format = kFormat;
  ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
  ti.width = std::max(1u, w), ti.height = std::max(1u, h);
  ti.layer_count_or_depth = 1;
  ti.num_levels = 1;
  o.tex = SDL_CreateGPUTexture(dev_, &ti);
  o.w = ti.width, o.h = ti.height;
  if (!o.tex) std::fprintf(stderr, "nrender: texture %ux%u: %s\n", w, h, SDL_GetError());
  return o.tex != nullptr;
}

SDL_GPUGraphicsPipeline* Renderer::Pipeline(const nd3d::DrawState& s) {
  const uint32_t key = (s.blend ? 1u : 0u) | uint32_t(s.src & 15) << 1 | uint32_t(s.dst & 15) << 5;
  if (auto it = pipelines_.find(key); it != pipelines_.end()) return it->second;
  SDL_GPUVertexBufferDescription vb{0, sizeof(nd3d::Vertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0};
  SDL_GPUVertexAttribute attrs[4] = {
      {0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, 0},
      {1, 0, SDL_GPU_VERTEXELEMENTFORMAT_UINT, 12},
      {2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 16},
      {3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, 24},
  };
  SDL_GPUColorTargetDescription ct{};
  ct.format = kFormat;
  ct.blend_state.enable_blend = s.blend;
  ct.blend_state.src_color_blendfactor = ct.blend_state.src_alpha_blendfactor = Factor(s.src);
  ct.blend_state.dst_color_blendfactor = ct.blend_state.dst_alpha_blendfactor = Factor(s.dst);
  ct.blend_state.color_blend_op = ct.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
  // Alpha: see RealAlpha.
  if (!RealAlpha()) {
    ct.blend_state.enable_color_write_mask = true;
    ct.blend_state.color_write_mask = SDL_GPU_COLORCOMPONENT_R | SDL_GPU_COLORCOMPONENT_G | SDL_GPU_COLORCOMPONENT_B;
  }
  SDL_GPUGraphicsPipelineCreateInfo pi{};
  pi.vertex_shader = vs_;
  pi.fragment_shader = ps_;
  pi.vertex_input_state.vertex_buffer_descriptions = &vb;
  pi.vertex_input_state.num_vertex_buffers = 1;
  pi.vertex_input_state.vertex_attributes = attrs;
  pi.vertex_input_state.num_vertex_attributes = 4;
  pi.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
  pi.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
  pi.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
  // Clipped at the near (and far) plane as on the 360: SDL's default clamps depth instead, and the parts of Neon's
  // long 3D strips between the camera and the near plane then crossed the whole layer (preset 0's green lines).
  pi.rasterizer_state.enable_depth_clip = true;
  pi.target_info.color_target_descriptions = &ct;
  pi.target_info.num_color_targets = 1;
  SDL_GPUGraphicsPipeline* p = SDL_CreateGPUGraphicsPipeline(dev_, &pi);
  if (!p) std::fprintf(stderr, "nrender: pipeline: %s\n", SDL_GetError());
  pipelines_[key] = p;
  return p;
}

SDL_GPUSampler* Renderer::Sampler(const nd3d::Sampler& s) {
  const uint32_t key = uint32_t(s.address_u) | uint32_t(s.address_v) << 4 | uint32_t(s.filter) << 8;
  if (auto it = samplers_.find(key); it != samplers_.end()) return it->second;
  auto mode = [](uint8_t a) {
    return a == 1 ? SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT
         : a == 0 ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  };
  SDL_GPUSamplerCreateInfo si{};
  si.min_filter = si.mag_filter = s.filter ? SDL_GPU_FILTER_LINEAR : SDL_GPU_FILTER_NEAREST;
  si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  si.address_mode_u = mode(s.address_u);
  si.address_mode_v = mode(s.address_v);
  si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  SDL_GPUSampler* p = SDL_CreateGPUSampler(dev_, &si);
  samplers_[key] = p;
  return p;
}

void Renderer::Play(const nd3d::Frame& f) {
  if (!dev_) return;
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev_);
  if (!cmd) return;
  dump_seq_ = 0;

  // Vertices and texels through one transfer buffer: vertices first, the frame's texels after.
  const uint32_t vbytes = uint32_t(f.vertices.size() * sizeof(nd3d::Vertex));
  const uint32_t tbytes = uint32_t(f.texels.size());
  const uint32_t need = vbytes + tbytes;
  if (need > xfer_size_) {
    if (xfer_) SDL_ReleaseGPUTransferBuffer(dev_, xfer_);
    xfer_size_ = std::max(need, xfer_size_ * 2);
    SDL_GPUTransferBufferCreateInfo xi{SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD, xfer_size_, 0};
    xfer_ = SDL_CreateGPUTransferBuffer(dev_, &xi);
  }
  if (vbytes > vbuf_size_) {
    if (vbuf_) SDL_ReleaseGPUBuffer(dev_, vbuf_);
    vbuf_size_ = std::max(vbytes, vbuf_size_ * 2);
    SDL_GPUBufferCreateInfo bi{SDL_GPU_BUFFERUSAGE_VERTEX, vbuf_size_, 0};
    vbuf_ = SDL_CreateGPUBuffer(dev_, &bi);
  }
  if (!xfer_ || !vbuf_) {
    SDL_CancelGPUCommandBuffer(cmd);
    return;
  }
  if (need) {
    auto* p = static_cast<uint8_t*>(SDL_MapGPUTransferBuffer(dev_, xfer_, true));
    if (vbytes) std::memcpy(p, f.vertices.data(), vbytes);
    if (tbytes) std::memcpy(p + vbytes, f.texels.data(), tbytes);
    SDL_UnmapGPUTransferBuffer(dev_, xfer_);
  }
  if (vbytes) {
    SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
    SDL_GPUTransferBufferLocation src{xfer_, 0};
    SDL_GPUBufferRegion dst{vbuf_, 0, vbytes};
    SDL_UploadToGPUBuffer(cp, &src, &dst, true);
    SDL_EndGPUCopyPass(cp);
  }

  SDL_GPURenderPass* pass = nullptr;
  uint32_t target = nd3d::kBackbufferId;
  auto end_pass = [&] {
    if (pass) SDL_EndGPURenderPass(pass);
    pass = nullptr;
  };
  auto begin_pass = [&](const uint32_t* clear) {
    end_pass();
    Object* t = Get(target);
    if (!t || !t->tex) return false;
    SDL_GPUColorTargetInfo ci{};
    ci.texture = t->tex;
    ci.load_op = clear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
    ci.store_op = SDL_GPU_STOREOP_STORE;
    if (clear)
      ci.clear_color = {float((*clear >> 16) & 255) / 255, float((*clear >> 8) & 255) / 255,
                        float(*clear & 255) / 255,
                        RealAlpha() ? float(*clear >> 24) / 255 : 1.f};   // (alpha: see Pipeline)
    pass = SDL_BeginGPURenderPass(cmd, &ci, 1, nullptr);
    return pass != nullptr;
  };

  for (const nd3d::Cmd& c : f.cmds) {
    switch (c.op) {
      case nd3d::Op::kCreate: {
        Object& o = objects_[c.a];
        o.neon_w = c.b, o.neon_h = c.c, o.target = c.d != 0;
        Make(o, o.target ? c.b * scale_ : c.b, o.target ? c.c * scale_ : c.c);
        break;
      }
      case nd3d::Op::kDestroy:
        if (Object* o = Get(c.a)) {
          if (o->tex) SDL_ReleaseGPUTexture(dev_, o->tex);
          objects_.erase(c.a);
        }
        break;
      case nd3d::Op::kUpload: {
        Object& o = objects_[c.a];
        if (!Make(o, c.b, c.c)) break;
        end_pass();
        SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureTransferInfo src{xfer_, vbytes + c.d, c.b, c.c};
        SDL_GPUTextureRegion dst{};
        dst.texture = o.tex, dst.w = c.b, dst.h = c.c, dst.d = 1;
        SDL_UploadToGPUTexture(cp, &src, &dst, false);
        SDL_EndGPUCopyPass(cp);
        break;
      }
      case nd3d::Op::kTarget:
        end_pass();
        target = c.a;
        break;
      case nd3d::Op::kClear:
        begin_pass(&c.a);
        break;
      case nd3d::Op::kResolve: {
        end_pass();
        Object* t = Get(target);
        Object& d = objects_[c.a];
        if (!t || !t->tex || !Make(d, t->w, t->h)) break;
        SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
        SDL_GPUTextureLocation src{}, dst{};
        src.texture = t->tex, dst.texture = d.tex;
        SDL_CopyGPUTextureToTexture(cp, &src, &dst, t->w, t->h, 1, false);
        SDL_EndGPUCopyPass(cp);
        // A command buffer of its own for each layer: copied out and sampled again inside one command buffer,
        // the layers came out wrong (SDL's D3D12 backend; black or partly drawn feedback layers).
        if (dump_dir_.empty()) {
          SDL_SubmitGPUCommandBuffer(cmd);
          cmd = SDL_AcquireGPUCommandBuffer(dev_);
        } else {   // tests: each resolve as it happens
          SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
          SDL_WaitForGPUFences(dev_, true, &fence, 1);
          SDL_ReleaseGPUFence(dev_, fence);
          char name[64];
          std::snprintf(name, sizeof name, "/resolve_%02d_%X.bmp", dump_seq_++, c.a);
          Save(c.a, (dump_dir_ + name).c_str());
          cmd = SDL_AcquireGPUCommandBuffer(dev_);
        }
        break;
      }
      case nd3d::Op::kDraw: {
        if (!pass && !begin_pass(nullptr)) break;
        const nd3d::DrawState& s = f.states[c.c];
        SDL_GPUGraphicsPipeline* p = Pipeline(s);
        if (!p) break;
        SDL_BindGPUGraphicsPipeline(pass, p);
        SDL_GPUBufferBinding vb{vbuf_, 0};
        SDL_BindGPUVertexBuffers(pass, 0, &vb, 1);
        SDL_GPUTextureSamplerBinding tb[3];
        for (int i = 0; i < 3; ++i) {
          const Object* o = s.texture[i] ? Get(s.texture[i]) : nullptr;
          tb[i].texture = o && o->tex ? o->tex : black_;
          tb[i].sampler = Sampler(s.sampler[i]);
        }
        SDL_BindGPUFragmentSamplers(pass, 0, tb, 3);
        float vs[8][4];
        std::memcpy(vs, s.vs, sizeof vs);
        // Fill the screen: Neon's final composite onto the backbuffer is a quad of corners (+-320, +-246, 0)
        // projected by c0.x, c1.y and w = c3.w; it covers ~97% x ~95% - a TV-safe border. Both axes scaled alike
        // until the tighter one fills (the other loses a sliver at its edges; nothing stretched).
        if (fill_screen_ && target == nd3d::kBackbufferId && vs[3][3] > 0) {
          const float cover_x = std::fabs(vs[0][0]) * 320.0f / vs[3][3];
          const float cover_y = std::fabs(vs[1][1]) * 246.0f / vs[3][3];
          if (cover_x > 0.8f && cover_x < 1.0f && cover_y > 0.8f && cover_y < 1.0f) {
            const float k = 1.0f / std::min(cover_x, cover_y);
            vs[0][0] *= k, vs[1][1] *= k;
          }
        }
        SDL_PushGPUVertexUniformData(cmd, 0, vs, sizeof vs);
        PsUniforms u{};
        std::memcpy(u.c, s.ps, sizeof u.c);
        u.shader = s.pixel_shader;
        SDL_PushGPUFragmentUniformData(cmd, 0, &u, sizeof u);
        SDL_DrawGPUPrimitives(pass, c.b, 1, c.a, 0);
        break;
      }
    }
  }
  end_pass();
  SDL_SubmitGPUCommandBuffer(cmd);
}

bool Renderer::Save(uint32_t id, const char* path) {
  Object* o = Get(id);
  if (!o || !o->tex) return false;
  const uint32_t bytes = o->w * o->h * 4;
  SDL_GPUTransferBufferCreateInfo xi{SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD, bytes, 0};
  SDL_GPUTransferBuffer* x = SDL_CreateGPUTransferBuffer(dev_, &xi);
  if (!x) return false;
  SDL_GPUCommandBuffer* cmd = SDL_AcquireGPUCommandBuffer(dev_);
  SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
  SDL_GPUTextureRegion src{};
  src.texture = o->tex, src.w = o->w, src.h = o->h, src.d = 1;
  SDL_GPUTextureTransferInfo dst{x, 0, o->w, o->h};
  SDL_DownloadFromGPUTexture(cp, &src, &dst);
  SDL_EndGPUCopyPass(cp);
  SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  SDL_WaitForGPUFences(dev_, true, &fence, 1);
  SDL_ReleaseGPUFence(dev_, fence);
  bool ok = false;
  if (void* p = SDL_MapGPUTransferBuffer(dev_, x, false)) {
    if (SDL_Surface* s = SDL_CreateSurfaceFrom(int(o->w), int(o->h), SDL_PIXELFORMAT_RGBA32, p, int(o->w * 4))) {
      ok = SDL_SaveBMP(s, path);
      SDL_DestroySurface(s);
    }
    SDL_UnmapGPUTransferBuffer(dev_, x);
  }
  SDL_ReleaseGPUTransferBuffer(dev_, x);
  return ok;
}

}  // namespace nrender
