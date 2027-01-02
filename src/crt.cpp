// crt.cpp - from Llamasoft on the ST (its src/crt.cpp): the per-game looks and docs mode left out,
// the settings read with this project's settings::Num.
#include "crt.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>

#include "settings.h"

#define LOG(...) SDL_Log(__VA_ARGS__)

namespace crt {
namespace {

#include "shader_code.h"
#ifdef __APPLE__
#include "shaders/crt.msl.h"
#include "shaders/glow.msl.h"
#include "shaders/psy_trail.msl.h"
#include "shaders/psy_mix.msl.h"
#include "shaders/scar.msl.h"
#include "shaders/m7.msl.h"
#elif defined(__linux__)
#include "shaders/crt.spv.h"
#include "shaders/glow.spv.h"
#include "shaders/psy_trail.spv.h"
#include "shaders/psy_mix.spv.h"
#include "shaders/scar.spv.h"
#include "shaders/m7.spv.h"
#else
#include "shaders/crt.dxil.h"
#include "shaders/glow.dxil.h"
#include "shaders/psy_trail.dxil.h"
#include "shaders/psy_mix.dxil.h"
#include "shaders/scar.dxil.h"
#include "shaders/m7.dxil.h"
#endif

// The shader's cbuffer (six float4s, see crt.frag.hlsl).
struct Params {
  float src[4];
  float dst[4];
  float beam[4];    // scanline strength, beam width min, max, horizontal blur
  float glow[4];    // mask strength, mask bleed, halation, halation size
  float shape[4];   // curvature, 0, colour overflow, brightness
  float colour[4];  // saturation, contrast, temperature
};

SDL_GPUShader* g_shader = nullptr;
SDL_GPURenderState* g_state = nullptr;
SDL_GPUDevice* g_device = nullptr;
SDL_GPUShader* g_scar_shader = nullptr;
SDL_GPURenderState* g_scar_state = nullptr;
SDL_GPUShader* g_m7_shader = nullptr;
SDL_GPURenderState* g_m7_state = nullptr;
int g_mode = 0;  // 0 off, 1 CRT+, 2 CRT++ (setting crt)

Params g_params{};

// The halation's glow, rebuilt every frame (BuildGlow): the picture as linear light at 320 x 200 (level 0; from the
// remaster's 1280 x 800 through 640 x 400), then 160 x 100 ... 10 x 7, each a smooth blur of the one above. Levels
// 1-5 are bound to the shader. Float textures where the renderer has them (a faint tail in 8 bits would band).
constexpr int kLevels = 6;
constexpr int kLevelW[kLevels] = {320, 160, 80, 40, 20, 10}, kLevelH[kLevels] = {200, 100, 50, 25, 13, 7};
SDL_Texture* g_level[kLevels] = {};
SDL_Texture* g_mid = nullptr;  // 640 x 400
SDL_GPUSampler* g_sampler = nullptr;
SDL_GPUShader* g_lin_shader = nullptr;  // glow.frag.hlsl: level 0 drawn as linear light
SDL_GPURenderState* g_lin_state = nullptr;

// CRT++ (2026-11-05; lurid and overwhelming, after Minter's later games): every frame shown, the
// picture copied to 1280 x 800 (g_cur), the trails fed back (psy_trail: the last trail zoomed / turned about the
// centre, faded, tinted, this frame's bright parts on top; two textures in turn), then the picture with its
// colour bled and the trails screened over it (psy_mix -> g_out), which the CRT shader draws (glow and
// saturation boosted). Fades, zoom and colour turns are per second, so any refresh rate looks the same.
struct Psy {
  float length = 0.4f, trails = 0.9f, zoom = 0.25f, twist = 0, hue = 0.66f, tint = 0.3f, cycle = 0, threshold = 0.1f;
  float gain = 1, glow = 4, bleed = 0.5f, saturation = 1.3f, keep = 1;
} g_psy;
constexpr int kPsyW = 1280, kPsyH = 800;
SDL_Texture* g_cur = nullptr;
SDL_Texture* g_trail[2] = {};
SDL_Texture* g_out = nullptr;
int g_trail_at = 0;  // the newest trail
uint64_t g_psy_last = 0;
SDL_GPUShader* g_trail_shader = nullptr;
SDL_GPUShader* g_mix_shader = nullptr;
SDL_GPURenderState* g_trail_state = nullptr;
SDL_GPURenderState* g_mix_state = nullptr;

SDL_Texture* GlowTexture(SDL_Renderer* r, int w, int h) {
  SDL_Texture* t = SDL_CreateTexture(r, SDL_PIXELFORMAT_RGBA64_FLOAT, SDL_TEXTUREACCESS_TARGET, w, h);
  if (!t) t = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
  if (t) SDL_SetTextureScaleMode(t, SDL_SCALEMODE_LINEAR), SDL_SetTextureBlendMode(t, SDL_BLENDMODE_NONE);
  return t;
}

void FreePsy() {
  for (SDL_Texture** t : {&g_cur, &g_trail[0], &g_trail[1], &g_out})
    if (*t) SDL_DestroyTexture(*t), *t = nullptr;
  if (g_trail_state) SDL_DestroyGPURenderState(g_trail_state), g_trail_state = nullptr;
  if (g_mix_state) SDL_DestroyGPURenderState(g_mix_state), g_mix_state = nullptr;
  if (g_trail_shader) SDL_ReleaseGPUShader(g_device, g_trail_shader), g_trail_shader = nullptr;
  if (g_mix_shader) SDL_ReleaseGPUShader(g_device, g_mix_shader), g_mix_shader = nullptr;
}

void FreeGlow() {
  for (SDL_Texture*& t : g_level)
    if (t) SDL_DestroyTexture(t), t = nullptr;
  if (g_mid) SDL_DestroyTexture(g_mid), g_mid = nullptr;
  if (g_sampler) SDL_ReleaseGPUSampler(g_device, g_sampler), g_sampler = nullptr;
  if (g_lin_state) SDL_DestroyGPURenderState(g_lin_state), g_lin_state = nullptr;
  if (g_lin_shader) SDL_ReleaseGPUShader(g_device, g_lin_shader), g_lin_shader = nullptr;
}

bool MakeGlow(SDL_Renderer* r) {
  for (int i = 0; i < kLevels; ++i)
    if (!(g_level[i] = GlowTexture(r, kLevelW[i], kLevelH[i]))) return false;
  if (!(g_mid = GlowTexture(r, 640, 400))) return false;
  SDL_GPUSamplerCreateInfo si{};
  si.min_filter = si.mag_filter = SDL_GPU_FILTER_LINEAR;
  si.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
  si.address_mode_u = si.address_mode_v = si.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
  g_sampler = SDL_CreateGPUSampler(g_device, &si);
  if (!g_sampler) return false;
  SDL_GPUShaderCreateInfo info{};
  info.code = LS_SHADER_BYTES(glow);
  info.code_size = sizeof(LS_SHADER_BYTES(glow));
  info.entrypoint = LS_SHADER_ENTRY;
  info.format = LS_SHADER_FORMAT;
  info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
  info.num_samplers = 1;
  if (!(g_lin_shader = SDL_CreateGPUShader(g_device, &info))) return false;
  SDL_GPURenderStateCreateInfo state{};
  state.fragment_shader = g_lin_shader;
  g_lin_state = SDL_CreateGPURenderState(r, &state);
  return g_lin_state != nullptr;
}

SDL_GPUTexture* GpuTexture(SDL_Texture* t) {
  return static_cast<SDL_GPUTexture*>(
      SDL_GetPointerProperty(SDL_GetTextureProperties(t), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
}

// A fragment shader taking the drawn texture + g_cur (and uniforms), as a render state.
SDL_GPURenderState* PsyState(SDL_Renderer* r, const unsigned char* code, size_t size, SDL_GPUShader** shader) {
  SDL_GPUShaderCreateInfo info{};
  info.code = code;
  info.code_size = size;
  info.entrypoint = LS_SHADER_ENTRY;
  info.format = LS_SHADER_FORMAT;
  info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
  info.num_samplers = 2;
  info.num_uniform_buffers = 1;
  if (!(*shader = SDL_CreateGPUShader(g_device, &info))) return nullptr;
  SDL_GPUTextureSamplerBinding bind{GpuTexture(g_cur), g_sampler};
  SDL_GPURenderStateCreateInfo state{};
  state.fragment_shader = *shader;
  state.num_sampler_bindings = 1;
  state.sampler_bindings = &bind;
  return SDL_CreateGPURenderState(r, &state);
}

bool MakePsy(SDL_Renderer* r) {
  if (!(g_cur = SDL_CreateTexture(r, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, kPsyW, kPsyH))) return false;
  SDL_SetTextureBlendMode(g_cur, SDL_BLENDMODE_NONE);
  for (SDL_Texture** t : {&g_trail[0], &g_trail[1], &g_out})
    if (!(*t = GlowTexture(r, kPsyW, kPsyH))) return false;
  g_trail_state = PsyState(r, LS_SHADER_BYTES(psy_trail), sizeof(LS_SHADER_BYTES(psy_trail)), &g_trail_shader);
  g_mix_state = PsyState(r, LS_SHADER_BYTES(psy_mix), sizeof(LS_SHADER_BYTES(psy_mix)), &g_mix_shader);
  return g_trail_state && g_mix_state;
}

// Draws `from` over the whole of the current target.
void Blit(SDL_Renderer* r, SDL_Texture* from) {
  SDL_RenderTexture(r, from, nullptr, nullptr);
}

void BuildGlow(SDL_Renderer* r, SDL_Texture* picture) {
  SDL_Texture* old_target = SDL_GetRenderTarget(r);
  int lw = 0, lh = 0;
  SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
  SDL_GetRenderLogicalPresentation(r, &lw, &lh, &mode);
  SDL_ScaleMode scale = SDL_SCALEMODE_NEAREST;
  SDL_BlendMode blend = SDL_BLENDMODE_NONE;
  SDL_GetTextureScaleMode(picture, &scale);
  SDL_GetTextureBlendMode(picture, &blend);
  SDL_SetTextureScaleMode(picture, SDL_SCALEMODE_LINEAR);
  SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_NONE);
  auto target = [r](SDL_Texture* t) {
    SDL_SetRenderTarget(r, t);
    SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
  };
  float pw = 0, ph = 0;
  SDL_GetTextureSize(picture, &pw, &ph);
  SDL_Texture* from = picture;
  if (pw >= 1280) target(g_mid), Blit(r, picture), from = g_mid;  // 4x -> 2x: each bilinear tap a 2 x 2 average
  target(g_level[0]);
  SDL_SetGPURenderState(r, g_lin_state);  // as linear light from here on
  Blit(r, from);
  SDL_SetGPURenderState(r, nullptr);
  // Each level from the one above: four quarter-strength copies half a pixel apart, added (a smooth kernel).
  for (int i = 1; i < kLevels; ++i) {
    SDL_Texture* prev = g_level[i - 1];
    target(g_level[i]);
    SDL_SetRenderDrawColor(r, 0, 0, 0, 255);
    SDL_RenderClear(r);
    SDL_SetTextureBlendMode(prev, SDL_BLENDMODE_ADD);
    SDL_SetTextureColorModFloat(prev, 0.25f, 0.25f, 0.25f);
    const float w = float(kLevelW[i]), h = float(kLevelH[i]);
    for (int k = 0; k < 4; ++k) {
      SDL_FRect d{(k & 1) ? 0.5f : -0.5f, (k & 2) ? 0.5f : -0.5f, w, h};
      SDL_RenderTexture(r, prev, nullptr, &d);
    }
    SDL_SetTextureColorModFloat(prev, 1, 1, 1);
    SDL_SetTextureBlendMode(prev, SDL_BLENDMODE_NONE);
  }
  SDL_SetRenderTarget(r, old_target);
  SDL_SetRenderLogicalPresentation(r, lw, lh, mode);
  SDL_SetTextureScaleMode(picture, scale);
  SDL_SetTextureBlendMode(picture, blend);
}

// CRT++ played by the program (crt.h Live): what it asked for this frame, and the eased state.
struct LiveState {
  Live asked;
  float push[4] = {};          // eased: up 0.15 s, back 0.5 s
  float burst = 0;             // a moment's burst, falls over ~0.7 s
  float spin = 1;              // the twist's direction (a symmetry change flips it)
  float cx = 0.5f, cy = 0.5f;  // the trails' centre, eased toward the light
  float col_c = 0, col_s = 0;  // the picture's colour as a mean hue vector (eased over ~1 s)
  float col_hue = -1;          // its hue 0..1 once seen (-1 = none yet)
  float hue = -1;              // the tint's hue used (eased round the circle)
} g_live;

// The trails' numbers this frame: the settings, then the player's pushes, the burst, the centre and the colour.
struct Trail {
  float length, zoom, twist, hue, tint, cycle, threshold, gain, trails, cx, cy;
};
Trail LiveTrail(const Psy& p, float dt) {
  Trail t{p.length, p.zoom, p.twist, p.hue, p.tint, p.cycle, p.threshold, p.gain, p.trails, 0.5f, 0.5f};
  LiveState& s = g_live;
  const bool live = s.asked.on && settings::Num("crt_psy_live", 1) != 0;
  for (int i = 0; i < 4; ++i) {   // the right stick's pushes: rise quickly, settle back gently
    const float want = live ? std::clamp(s.asked.push[i], 0.0f, 1.0f) : 0.0f;
    const float k = 1 - std::exp(-dt / (want > s.push[i] ? 0.15f : 0.5f));
    s.push[i] += (want - s.push[i]) * k;
  }
  if (live && s.asked.moment) s.burst = 1;
  if (live && s.asked.flip) s.spin = -s.spin;
  s.burst *= std::exp(-dt / 0.25f);
  s.asked.moment = s.asked.flip = false;
  // where the trails stream from: the light, followed closely; a jump (the cursor wrapped) is taken at once
  const float tx = live && s.asked.centre_known ? s.asked.cx : 0.5f, ty = live && s.asked.centre_known ? s.asked.cy : 0.5f;
  if (std::fabs(tx - s.cx) > 0.3f || std::fabs(ty - s.cy) > 0.3f) s.cx = tx, s.cy = ty;
  const float kc = 1 - std::exp(-dt / 0.08f);
  s.cx += (tx - s.cx) * kc, s.cy += (ty - s.cy) * kc;
  t.cx = s.cx, t.cy = s.cy;
  // The pushes, each the trail's side of the synth's own (synth8_play.cpp RunPushes): right Pulse = the trails'
  // colours turn and strengthen; left Slow-mo = long, lingering trails; up Rush = trails surge outward from the
  // light; down Shrink = trails pulled inward, spiralling.
  const float* m = s.push;
  t.length = p.length * (1 + 7.0f * m[1]);
  t.threshold = p.threshold * (1 - 0.6f * m[1]);
  t.zoom = p.zoom + 2.6f * m[2] - 1.8f * m[3] + 1.2f * s.burst;
  t.twist = p.twist + s.spin * (2.2f * m[3] + 0.5f * m[0]);
  t.cycle = p.cycle + 0.45f * m[0];
  t.tint = std::min(0.95f, p.tint + 0.4f * m[0]);
  t.gain = p.gain * (1 + 1.5f * s.burst);
  t.trails = p.trails * (1 + 0.5f * std::max({m[0], m[1], m[2], m[3]}) + 0.4f * s.burst);
  // the tint follows the synth's own colour (crt_psy_follow; crt_psy_follow_shift turns it round the circle)
  if (live && settings::Num("crt_psy_follow", 1) != 0 && s.col_hue >= 0) {
    float want = s.col_hue + float(settings::Num("crt_psy_follow_shift", 0));
    want -= std::floor(want);
    if (s.hue < 0) s.hue = want;
    float d = want - s.hue;
    d -= std::round(d);   // the short way round
    s.hue += d * (1 - std::exp(-dt / 0.6f));
    s.hue -= std::floor(s.hue);
    t.hue = s.hue;
  } else {
    s.hue = -1;
  }
  return t;
}

// CRT++: the picture through the trails and the bleed into g_out (see Psy).
void RunPsy(SDL_Renderer* r, SDL_Texture* picture) {
  const uint64_t now = SDL_GetTicksNS();
  const float dt = g_psy_last ? std::clamp(float(double(now - g_psy_last) / 1e9), 0.0f, 0.1f) : 0.02f;
  g_psy_last = now;
  SDL_Texture* old_target = SDL_GetRenderTarget(r);
  int lw = 0, lh = 0;
  SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
  SDL_GetRenderLogicalPresentation(r, &lw, &lh, &mode);
  auto target = [r](SDL_Texture* t) {
    SDL_SetRenderTarget(r, t);
    SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
  };
  // the picture at 1280 x 800 (an ST-sized one in whole pixels)
  SDL_ScaleMode scale = SDL_SCALEMODE_NEAREST;
  SDL_BlendMode blend = SDL_BLENDMODE_NONE;
  SDL_GetTextureScaleMode(picture, &scale);
  SDL_GetTextureBlendMode(picture, &blend);
  float pw = 0, ph = 0;
  SDL_GetTextureSize(picture, &pw, &ph);
  SDL_SetTextureScaleMode(picture, pw >= kPsyW ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
  SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_NONE);
  target(g_cur);
  Blit(r, picture);
  SDL_SetTextureScaleMode(picture, scale);
  SDL_SetTextureBlendMode(picture, blend);

  const Trail p = LiveTrail(g_psy, dt);
  struct {
    float move[4], tint[4], hue[4], weigh[4], centre[4];
  } tu{};
  tu.move[0] = std::exp(-p.zoom * dt);
  tu.move[1] = p.twist * dt;
  tu.move[2] = p.length > 0 ? std::pow(0.5f, dt / p.length) : 0.0f;
  tu.move[3] = p.threshold;
  tu.centre[0] = p.cx, tu.centre[1] = p.cy;
  // the tint colour from its hue (fully saturated); its amount is given per 50 Hz frame
  const float h6 = p.hue * 6;
  auto chan = [h6](float o) { return std::clamp(std::fabs(std::fmod(h6 + o, 6.0f) - 3) - 1, 0.0f, 1.0f); };
  tu.tint[0] = chan(0), tu.tint[1] = chan(4), tu.tint[2] = chan(2);
  // How the trail's brightness is measured for the tint (the slider should only change the
  // colour). The tinted trail feeds back into itself, so with plain luminance a colour's own brightness was its gain:
  // green / cyan / yellow (> 1) grew to white within seconds, red / magenta barely faded. Weights w with
  // w . colour = the default blue's luminance (every colour fades as blue does) and w . white = 1 (a white flash as
  // bright in every colour): the luminance weights plus the smallest change across the colour (none at 0.66).
  {
    const float lw[3] = {0.3f, 0.59f, 0.11f};
    auto at = [](float h, float o) { return std::clamp(std::fabs(std::fmod(h * 6 + o, 6.0f) - 3) - 1, 0.0f, 1.0f); };
    const float b[3] = {at(0.66f, 0), at(0.66f, 4), at(0.66f, 2)};  // the colour at 0.66
    const float ref = lw[0] * b[0] + lw[1] * b[1] + lw[2] * b[2];
    const float* c = tu.tint;
    float lum = lw[0] * c[0] + lw[1] * c[1] + lw[2] * c[2], sum = c[0] + c[1] + c[2];
    float sq = c[0] * c[0] + c[1] * c[1] + c[2] * c[2], spread = sq - sum * sum / 3;
    float k = spread > 1e-4f ? (ref - lum) / spread : 0;
    for (int i = 0; i < 3; ++i) tu.weigh[i] = lw[i] + k * (c[i] - sum / 3);
  }
  tu.tint[3] = 1 - std::pow(1 - std::clamp(p.tint, 0.0f, 0.999f), dt * 50);
  const float turn = 6.2831853f * p.cycle * dt;
  tu.hue[0] = std::cos(turn), tu.hue[1] = std::sin(turn), tu.hue[2] = float(kPsyW) / kPsyH * 0.92f, tu.hue[3] = p.gain;
  SDL_Texture* prev = g_trail[g_trail_at];
  g_trail_at ^= 1;
  target(g_trail[g_trail_at]);
  SDL_SetGPURenderStateFragmentUniforms(g_trail_state, 0, &tu, sizeof(tu));
  SDL_SetGPURenderState(r, g_trail_state);
  Blit(r, prev);
  SDL_SetGPURenderState(r, nullptr);

  float mu[4] = {p.trails, g_psy.bleed * 10.0f / kPsyW, g_psy.keep, 0};
  target(g_out);
  SDL_SetGPURenderStateFragmentUniforms(g_mix_state, 0, mu, sizeof(mu));
  SDL_SetGPURenderState(r, g_mix_state);
  Blit(r, g_trail[g_trail_at]);
  SDL_SetGPURenderState(r, nullptr);
  SDL_SetRenderTarget(r, old_target);
  SDL_SetRenderLogicalPresentation(r, lw, lh, mode);
}

}  // namespace

void SetLive(const Live& live) {
  // moments / flips stay asked until the next RunPsy takes them (a frame drawn without CRT++ doesn't lose them)
  const bool moment = g_live.asked.moment || live.moment, flip = g_live.asked.flip || live.flip;
  g_live.asked = live;
  g_live.asked.moment = moment, g_live.asked.flip = flip;
}

void FeedColours(const uint32_t* pixels, int pitch, int x0, int y0, int w, int h) {
  if (!pixels || w <= 0 || h <= 0) return;
  // the bright, saturated pixels' hues as a weighted vector (every 4th pixel each way)
  float c = 0, s = 0, total = 0;
  for (int y = y0; y < y0 + h; y += 4)
    for (int x = x0; x < x0 + w; x += 4) {
      const uint32_t v = pixels[size_t(y) * pitch + x];
      const float r = ((v >> 16) & 255) / 255.f, g = ((v >> 8) & 255) / 255.f, b = (v & 255) / 255.f;
      const float mx = std::max({r, g, b}), mn = std::min({r, g, b});
      if (mx < 0.25f) continue;
      const float sat = (mx - mn) / mx;
      if (sat < 0.3f) continue;
      float hue;   // 0..6
      if (mx == r) hue = std::fmod((g - b) / (mx - mn) + 6, 6.0f);
      else if (mx == g) hue = (b - r) / (mx - mn) + 2;
      else hue = (r - g) / (mx - mn) + 4;
      const float a = hue * (6.2831853f / 6), wgt = sat * mx * mx;
      c += std::cos(a) * wgt, s += std::sin(a) * wgt, total += wgt;
    }
  LiveState& st = g_live;
  const float samples = float((w + 3) / 4) * float((h + 3) / 4);
  if (total < samples * 0.002f) return;   // little colour on screen: keep the last
  // eased over about a second (at 50-60 frames a second); a mix of many colours makes a short vector, which
  // moves the mean slowly: a single strong colour leads
  const float k = 0.03f;
  st.col_c += (c / total - st.col_c) * k;
  st.col_s += (s / total - st.col_s) * k;
  if (st.col_c * st.col_c + st.col_s * st.col_s > 0.01f) {
    float hue = std::atan2(st.col_s, st.col_c) / 6.2831853f;
    st.col_hue = hue - std::floor(hue);
  }
}

SDL_Renderer* CreateRenderer(SDL_Window* window) {
  SDL_PropertiesID props = SDL_CreateProperties();
  SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, window);
  const char* name = SDL_getenv("T2K_RENDERER");  // tests: another renderer (direct3d11, ...)
  SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, name ? name : "gpu");
  SDL_SetBooleanProperty(props, LS_SHADER_PROP, true);
  SDL_Renderer* r = SDL_CreateRendererWithProperties(props);
  SDL_DestroyProperties(props);
  if (!r) {
    LOG("crt: no GPU renderer (%s), using the default one", SDL_GetError());
    r = SDL_CreateRenderer(window, nullptr);
  }
  if (r) LOG("renderer %s", SDL_GetRendererName(r));
  return r;
}

bool Init(SDL_Renderer* renderer) {
  g_device = SDL_GetGPURendererDevice(renderer);
  if (!g_device) return false;
  if (!(SDL_GetGPUShaderFormats(g_device) & LS_SHADER_FORMAT)) {
    LOG("crt: the GPU device takes none of our shaders");
    return false;
  }
  SDL_GPUShaderCreateInfo info{};
  info.code = LS_SHADER_BYTES(crt);
  info.code_size = sizeof(LS_SHADER_BYTES(crt));
  info.entrypoint = LS_SHADER_ENTRY;
  info.format = LS_SHADER_FORMAT;
  info.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
  info.num_samplers = 1 + (kLevels - 1);
  info.num_uniform_buffers = 1;
  g_shader = SDL_CreateGPUShader(g_device, &info);
  if (!g_shader) {
    LOG("crt: shader: %s", SDL_GetError());
    return false;
  }
  if (!MakeGlow(renderer)) {
    LOG("crt: glow textures: %s", SDL_GetError());
    FreeGlow();
    SDL_ReleaseGPUShader(g_device, g_shader), g_shader = nullptr;
    return false;
  }
  if (!MakePsy(renderer)) {
    LOG("crt: CRT++ unavailable: %s", SDL_GetError());
    FreePsy();
  }
  SDL_GPUTextureSamplerBinding bind[kLevels - 1];
  for (int i = 1; i < kLevels; ++i) {
    bind[i - 1].texture = static_cast<SDL_GPUTexture*>(
        SDL_GetPointerProperty(SDL_GetTextureProperties(g_level[i]), SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER, nullptr));
    bind[i - 1].sampler = g_sampler;
  }
  SDL_GPURenderStateCreateInfo state{};
  state.fragment_shader = g_shader;
  state.num_sampler_bindings = kLevels - 1;
  state.sampler_bindings = bind;
  g_state = SDL_CreateGPURenderState(renderer, &state);
  if (!g_state) {
    LOG("crt: render state: %s", SDL_GetError());
    FreeGlow();
    SDL_ReleaseGPUShader(g_device, g_shader), g_shader = nullptr;
    return false;
  }
  LOG("crt: glow levels %s", SDL_GetTextureProperties(g_level[1]) &&
                                     SDL_GetNumberProperty(SDL_GetTextureProperties(g_level[1]),
                                                           SDL_PROP_TEXTURE_FORMAT_NUMBER, 0) == SDL_PIXELFORMAT_RGBA64_FLOAT
                                 ? "in float"
                                 : "in 8 bits");
  {
    SDL_GPUShaderCreateInfo si{};
    si.code = LS_SHADER_BYTES(scar);
    si.code_size = sizeof(LS_SHADER_BYTES(scar));
    si.entrypoint = LS_SHADER_ENTRY;
    si.format = LS_SHADER_FORMAT;
    si.stage = SDL_GPU_SHADERSTAGE_FRAGMENT;
    si.num_samplers = 1;
    si.num_uniform_buffers = 1;
    if ((g_scar_shader = SDL_CreateGPUShader(g_device, &si))) {
      SDL_GPURenderStateCreateInfo st{};
      st.fragment_shader = g_scar_shader;
      g_scar_state = SDL_CreateGPURenderState(renderer, &st);
    }
    if (!g_scar_state) LOG("scar shader: %s", SDL_GetError());
    si.code = LS_SHADER_BYTES(m7);
    si.code_size = sizeof(LS_SHADER_BYTES(m7));
    si.num_uniform_buffers = 0;
    if ((g_m7_shader = SDL_CreateGPUShader(g_device, &si))) {
      SDL_GPURenderStateCreateInfo st{};
      st.fragment_shader = g_m7_shader;
      g_m7_state = SDL_CreateGPURenderState(renderer, &st);
    }
    if (!g_m7_state) LOG("m7 shader: %s", SDL_GetError());
  }
  LoadSettings();
  LOG("crt shader ready, %s", g_mode == 2 ? "CRT++" : g_mode ? "on" : "off");
  return true;
}

void Shutdown() {
  if (g_scar_state) SDL_DestroyGPURenderState(g_scar_state), g_scar_state = nullptr;
  if (g_m7_state) SDL_DestroyGPURenderState(g_m7_state), g_m7_state = nullptr;
  if (g_m7_shader) SDL_ReleaseGPUShader(g_device, g_m7_shader), g_m7_shader = nullptr;
  if (g_scar_shader) SDL_ReleaseGPUShader(g_device, g_scar_shader), g_scar_shader = nullptr;
  if (g_state) SDL_DestroyGPURenderState(g_state), g_state = nullptr;
  FreePsy();
  FreeGlow();
  if (g_shader) SDL_ReleaseGPUShader(g_device, g_shader), g_shader = nullptr;
}

bool Available() { return g_state != nullptr; }

SDL_GPURenderState* M7State() { return g_m7_state; }

void DrawScar(SDL_Renderer* r, SDL_Texture* src, const float corners[4][2], int ww, int wh, float dim,
              const Melt* melt) {
  SDL_Vertex v[4];
  const float px[4] = {0, float(ww), 0, float(ww)}, py[4] = {0, 0, float(wh), float(wh)};
  for (int k = 0; k < 4; ++k) v[k] = SDL_Vertex{{px[k], py[k]}, {1, 1, 1, 1}, {corners[k][0] / ww, corners[k][1] / wh}};
  const int idx[6] = {0, 1, 2, 1, 3, 2};
  SDL_SetTextureBlendMode(src, SDL_BLENDMODE_NONE);
  SDL_SetTextureScaleMode(src, SDL_SCALEMODE_LINEAR);
  if (g_scar_state) {
    float u[12] = {dim, 0, 0, 0, 1.0f / ww, 1.0f / wh, 0, float(ww) / float(wh), 0, 0, 0, 0};
    if (melt) {
      u[1] = melt->wobble, u[2] = melt->blob, u[3] = float(melt->step % 997), u[6] = melt->drip;
      u[8] = melt->spin, u[9] = melt->mosaic, u[10] = melt->cell;
    }
    SDL_SetGPURenderStateFragmentUniforms(g_scar_state, 0, u, sizeof(u));
    SDL_SetGPURenderState(r, g_scar_state);
  }
  SDL_RenderGeometry(r, src, v, 4, idx, 6);
  if (g_scar_state) SDL_SetGPURenderState(r, nullptr);
}
int g_mode_default = 2, g_mode_max = 2;
void SetModeDefault(int def, int max_mode) {
  g_mode_default = def;
  g_mode_max = max_mode;
}
int Mode() { return !g_state ? 0 : g_mode == 2 && !g_mix_state ? 1 : g_mode; }

// Defaults: as tuned on the ST (crt.cpp defaults version 4; CRT++ version 1, the shared values).
void LoadSettings() {
  auto get = [](const char* key, double def) { return float(settings::Num(key, def)); };
  g_mode = std::clamp(int(settings::Num("crt", g_mode_default)), 0, g_mode_max);
  Params& p = g_params;
  p.beam[0] = get("crt_scanlines", 0.45);
  p.beam[1] = get("crt_beam_min", 0.35);
  p.beam[2] = get("crt_beam_max", 1.0);
  p.beam[3] = get("crt_blur", 0.4);
  p.glow[0] = get("crt_mask", 0.35);
  p.glow[1] = get("crt_mask_bleed", 0.5);
  p.glow[2] = get("crt_halation", 0.04);
  p.glow[3] = get("crt_halation_size", 0.98);
  p.shape[0] = get("crt_curvature", 0.02);
  p.shape[2] = get("crt_overflow", 0.85);
  p.shape[3] = get("crt_brightness", 0.01);
  p.colour[0] = get("crt_saturation", 0.95);
  p.colour[1] = get("crt_contrast", 0.35);
  p.colour[2] = get("crt_temperature", 0.3);
  Psy& q = g_psy;
  q.length = get("crt_psy_length", 0.4);
  q.trails = get("crt_psy_trails", 0.9);
  q.zoom = get("crt_psy_zoom", 0.25);
  q.twist = get("crt_psy_twist", 0);
  q.hue = get("crt_psy_hue", 0.66);
  q.tint = get("crt_psy_tint", 0.3);
  q.cycle = get("crt_psy_cycle", 0);
  q.threshold = get("crt_psy_threshold", 0.1);
  q.gain = get("crt_psy_gain", 1);
  q.glow = get("crt_psy_glow", 4);
  q.bleed = get("crt_psy_bleed", 0.5);
  q.saturation = get("crt_psy_saturation", 1.3);
  q.keep = get("crt_psy_keep", 1);
}

void DrawPicture(SDL_Renderer* renderer, SDL_Texture* texture, const SDL_FRect& view, float src_w, float src_h) {
  if (!Mode()) {
    SDL_RenderTexture(renderer, texture, nullptr, &view);
    return;
  }
  SDL_FRect out{};  // the picture's size on the screen, in pixels
  SDL_GetRenderLogicalPresentationRect(renderer, &out);
  if (out.w <= 0 || out.h <= 0) {   // no logical presentation: the whole output
    int ow = 0, oh = 0;
    SDL_GetCurrentRenderOutputSize(renderer, &ow, &oh);
    out = {0, 0, float(ow), float(oh)};
  }
  float tw = 0, th = 0;
  SDL_GetTextureSize(texture, &tw, &th);
  const bool psy = Mode() == 2;
  if (psy) {
    // the trails and the bleed into g_out, which the CRT draws as a supersampled picture of the ST's size
    if (src_w <= 0 || src_h <= 0) src_w = tw, src_h = th;
    RunPsy(renderer, texture);
    texture = g_out, tw = kPsyW, th = kPsyH;
  }
  Params& p0 = g_params;
  p0.colour[3] = 0;
  if (src_w > 0 && src_h > 0 && (src_w != tw || src_h != th)) tw = src_w, th = src_h, p0.colour[3] = 1;
  Params& p = g_params;
  p.src[0] = tw, p.src[1] = th, p.src[2] = 1 / tw, p.src[3] = 1 / th;
  p.dst[0] = out.w, p.dst[1] = out.h;
  Params sent = p;
  if (psy) sent.glow[2] *= g_psy.glow, sent.colour[0] *= g_psy.saturation;
  if (sent.glow[2] > 0) BuildGlow(renderer, texture);
  SDL_SetGPURenderStateFragmentUniforms(g_state, 0, &sent, sizeof(sent));
  SDL_SetGPURenderState(renderer, g_state);
  SDL_RenderTexture(renderer, texture, nullptr, &view);
  SDL_SetGPURenderState(renderer, nullptr);
}

}  // namespace crt
