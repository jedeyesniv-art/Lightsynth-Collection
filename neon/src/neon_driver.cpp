// The Neon driver: replaces the dashboard's main() with a loop that runs only the Neon light synth.
//
// The dashboard's C runtime start-up (0x920A8848) still runs first (heap, static data), then calls main()
// (sub_920A5210). Instead of the dashboard, this sets up D3D the dashboard's way, loads Neon's presets from the
// "neon" XEX resource and calls Neon's own API each frame - what the dashboard's visualizer glue
// (0x9213EB10-0x9213F330) does. Addresses are from the 2.0.1888 Blades dash.xex.

#include "audio.h"
#include "app_requests.h"
#include "neon_menu.h"
#include "readout.h"
#include "show_pad.h"

#include <rex/cvar.h>
#include <rex/graphics/draw_filter.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/logging/api.h>
#include <rex/ppc/context.h>
#include <rex/runtime.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/system/xmemory.h>
#include <rex/ui/presenter.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <tuple>

#ifdef _WIN32
#include <windows.h>  // TerminateProcess
#else
#include <cstdlib>    // _Exit
#endif

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#include "stb_image.h"

REXCVAR_DEFINE_INT32(neon_exit_after, 0, "Neon", "Quit after this many seconds (0 = run until closed); for tests");
REXCVAR_DEFINE_BOOL(neon_fixed_step, false, "Neon", "Tests: time = frame / 60 (preset timing, the fake audio) - the same frames in both builds");
REXCVAR_DEFINE_STRING(neon_shot, "", "Neon", "Tests: F:<file.bmp>[,F:<file.bmp>...] - the guest output after Neon's frame F, saved; quits after the last");
REXCVAR_DECLARE(std::string, neon_show_pad);   // (main.cpp: the Lightshow's stick block)
REXCVAR_DEFINE_INT32(neon_test, 0, "Neon", "Bring-up test: 1 = clear to magenta and Present, no Neon; 2 = magenta clear, then Neon, then Present");
REXCVAR_DEFINE_INT32(neon_dump_frame, -1, "Neon", "Log every GPU draw of this frame (bring-up)");
REXCVAR_DEFINE_BOOL(neon_fix_clear_mask, true, "Neon", "Clears write render target 0 only (see CountDraws)");
REXCVAR_DEFINE_INT32(neon_suppress, 0, "Neon", "Bring-up: draw groups that write nothing (see CountDraws)");
REXCVAR_DEFINE_INT32(neon_edram_base, 0, "Neon", "Bring-up: EDRAM base for Neon's off-screen surface (0 = its own, 0x5A0)");
REXCVAR_DEFINE_INT32(neon_pad, 1, "Neon", "Per-frame pad update: 1 = live pads (Neon's own pad controls), 0 = zeroed pad state (the dashboard's non-interactive mode), -1 = skip (Neon then never fades in: black screen)");
REXCVAR_DEFINE_BOOL(neon_log_bands, false, "Neon", "Log the 20 audio band levels twice a second");
REXCVAR_DEFINE_INT32(neon_command_buffer_mb, 8, "Neon", "D3D command buffer size, MB (dashboard default 2)");
REXCVAR_DEFINE_INT32(neon_command_segment_kb, 512, "Neon", "D3D command buffer segment size, KB (dashboard default 64)");
REXCVAR_DEFINE_BOOL(neon_fill_screen, true, "Neon", "Scale Neon's final image to fill the screen (the console kept a TV-safe border of a few percent)");
REXCVAR_DEFINE_INT32(neon_preset, -1, "Neon", "Preset to start on (-1 = Neon's own choice)");
REXCVAR_DEFINE_INT32(neon_preset_seconds, 0, "Neon", "Go to the next preset every this many seconds (0 = never)");
REXCVAR_DEFINE_BOOL(neon_dump_state, false, "Neon", "Tests: 2 s after each preset change, write every chain's layers (type, a, 16 ints, 16 floats) to logs/state_<preset>.txt");
REXCVAR_DEFINE_INT32(neon_menu_at, 0, "Neon", "Tests: open the settings menu after this many seconds (0 = never)");
REXCVAR_DEFINE_STRING(neon_survey, "", "Neon", "Native-Neon survey: per preset, the GPU draws (shaders, blends, surfaces, resolves) tallied into this file at --neon_exit_after");

// Dashboard functions
REX_EXTERN(sub_920AC2A0);  // malloc(size)
REX_EXTERN(sub_920A4170);  // app InitD3D(app): present parameters from the video mode, device at app+0x44
REX_EXTERN(sub_920B90C8);  // D3DDevice_GetBackBuffer(device, 0) -> surface
REX_EXTERN(sub_920B6550);  // D3DSurface_GetDesc(surface, desc*)
REX_EXTERN(sub_920B4930);  // D3DDevice_Present(device)
REX_EXTERN(sub_920B6128);  // D3D CreateTexture(width, height, depth, levels, usage, format, pool, type)
REX_EXTERN(sub_920BA450);  // D3DDevice_Clear(device, count, rects, flags, color; f1 z, r8 stencil)
// Neon
REX_EXTERN(sub_9243ACD8);  // LoadModules(state**, data, size, 2, textures[2]): allocates Neon's state
REX_EXTERN(sub_9243A5C8);  // Init(state, device, width, height, -, backbuffer, to_backbuffer; f1 aspect)
REX_EXTERN(sub_9243B108);  // ReadPads(pad state 0x334 bytes, 0): XInputGetState for the 4 pads into the buffer
REX_EXTERN(sub_9243A9F8);  // ApplyPads(pad state): per-frame update from the pads (0x9244C2A0)
REX_EXTERN(sub_9243AA20);  // SetAudio(float[24]): 20 band levels 0..1 used
REX_EXTERN(sub_9243AA68);  // SetFrame(frame number)
REX_EXTERN(sub_9243A998);  // RenderFrame(texture or 0): with Init's to_backbuffer=1 it draws straight to the backbuffer
REX_EXTERN(sub_92439608);  // preset count
REX_EXTERN(sub_924395C0);  // current preset
REX_EXTERN(sub_924393F8);  // SelectPreset(n)

void ProfilerMaybeStart();  // profiler.cpp

namespace {

constexpr uint32_t DashApp = 0x924739B0;        // the dashboard's application object
constexpr uint32_t NeonResource = 0x924E0680;   // XEX resource "neon": a XUIZ archive (yak1.jpg, modules.ox)
constexpr uint32_t NeonResourceEnd = 0x9253CD62;

uint8_t* Guest(uint32_t address) {
  return rex::Runtime::instance()->memory()->TranslateVirtual<uint8_t*>(address);
}
uint32_t Load32(uint32_t address) {
  const uint8_t* p = Guest(address);
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
void Store32(uint32_t address, uint32_t value) {
  uint8_t* p = Guest(address);
  p[0] = uint8_t(value >> 24), p[1] = uint8_t(value >> 16), p[2] = uint8_t(value >> 8), p[3] = uint8_t(value);
}
void StoreFloat(uint32_t address, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, 4);
  Store32(address, bits);
}

uint32_t Call(PPCFunc* function, PPCContext& ctx, uint8_t* base, uint32_t r3 = 0, uint32_t r4 = 0,
              uint32_t r5 = 0, uint32_t r6 = 0, uint32_t r7 = 0, uint32_t r8 = 0, uint32_t r9 = 0,
              uint32_t r10 = 0) {
  ctx.r3.u64 = r3, ctx.r4.u64 = r4, ctx.r5.u64 = r5, ctx.r6.u64 = r6;
  ctx.r7.u64 = r7, ctx.r8.u64 = r8, ctx.r9.u64 = r9, ctx.r10.u64 = r10;
  function(ctx, base);
  return ctx.r3.u32;
}

uint32_t GuestAlloc(PPCContext& ctx, uint8_t* base, uint32_t size) {
  const uint32_t p = Call(sub_920AC2A0, ctx, base, size);
  if (p != 0)
    std::memset(Guest(p), 0, size);
  return p;
}

// A file in the XUIZ archive (big-endian): "XUIZ", version, data size, 2 words, header size at +0x10, entry
// count u16 at +0x14, then entries {size u32, offset u32, name length u8, UTF-16 name}; offsets count from the
// end of the entry table.
bool FindXuizFile(uint32_t archive, uint32_t archive_end, const char16_t* wanted, uint32_t& data, uint32_t& size) {
  if (std::memcmp(Guest(archive), "XUIZ", 4) != 0)
    return false;
  const uint8_t* count_p = Guest(archive + 0x14);
  const uint32_t count = uint32_t(count_p[0]) << 8 | count_p[1];
  uint32_t p = archive + 0x16;
  struct Entry {
    uint32_t size, offset;
    bool match;
  };
  Entry found{};
  bool any = false;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t entry_size = Load32(p), entry_offset = Load32(p + 4);
    const uint32_t name_length = *Guest(p + 8);
    bool match = true;
    for (uint32_t c = 0; c < name_length; ++c) {
      const uint8_t* ch = Guest(p + 9 + c * 2);
      if (wanted[c] == 0 || char16_t(ch[0] << 8 | ch[1]) != wanted[c])
        match = false;
    }
    match = match && wanted[name_length] == 0;
    if (match) {
      found = {entry_size, entry_offset, true};
      any = true;
    }
    p += 9 + name_length * 2;
  }
  if (!any)
    return false;
  data = p + found.offset;
  size = found.size;
  return data + size <= archive_end;
}


// --neon_shot: "F:file,F:file" and the presenter's guest output as a 24-bit BMP.
std::map<uint32_t, std::string> ParseShots(const std::string& s) {
  std::map<uint32_t, std::string> shots;
  for (size_t at = 0; at < s.size();) {
    const size_t end = std::min(s.find(',', at), s.size());
    const std::string item = s.substr(at, end - at);
    if (const size_t c = item.find(':'); c != std::string::npos)
      shots[uint32_t(std::atoi(item.c_str()))] = item.substr(c + 1);
    at = end + 1;
  }
  return shots;
}

void SaveGuestOutput(const std::string& file) {
  auto* graphics = rex::Runtime::instance()->graphics_system();
  rex::ui::Presenter* presenter = graphics ? graphics->presenter() : nullptr;
  rex::ui::RawImage image;
  if (!presenter || !presenter->CaptureGuestOutput(image) || image.width == 0) {
    REXLOG_ERROR("neon: no guest output to save for {}", file);
    return;
  }
  const uint32_t w = image.width, h = image.height, row = (w * 3 + 3) & ~3u;
  std::vector<uint8_t> out(54 + size_t(row) * h);
  auto put32 = [&](size_t at, uint32_t v) { std::memcpy(&out[at], &v, 4); };
  out[0] = 'B', out[1] = 'M';
  put32(2, uint32_t(out.size())), put32(10, 54), put32(14, 40), put32(18, w), put32(22, h);
  out[26] = 1, out[28] = 24;
  put32(34, row * h);
  for (uint32_t y = 0; y < h; ++y) {
    const uint8_t* src = image.data.data() + size_t(y) * image.stride;
    uint8_t* dst = &out[54 + size_t(h - 1 - y) * row];
    for (uint32_t x = 0; x < w; ++x)
      dst[x * 3] = src[x * 4 + 2], dst[x * 3 + 1] = src[x * 4 + 1], dst[x * 3 + 2] = src[x * 4];
  }
  if (FILE* f = std::fopen(file.c_str(), "wb")) {
    std::fwrite(out.data(), 1, out.size(), f);
    std::fclose(f);
    REXLOG_INFO("neon: saved {} ({}x{})", file, w, h);
  }
}

// Bring-up watchdog, on a host thread so it works even if the guest is stuck: frame rate and GPU draws every
// 2 s (or which call of the frame loop the guest is stuck in), and the --neon_exit_after time limit.
std::atomic<uint32_t> g_frame{0}, g_step{0}, g_draws{0};
// yak1.jpg's texture memory, and the draws sampling it (any of the 16 texture fetch constants; watchdog log)
std::atomic<uint32_t> g_yak_physical{0}, g_yak_draws{0};
// Host time spent in each part of the frame loop, in microseconds (reported per frame by the watchdog).
enum TimedPart { kPads, kRender, kPresent, kOther, kFenceWait, kBufferWait, kTimedParts };
std::atomic<uint64_t> g_time_us[kTimedParts] = {};
struct PartTimer {
  TimedPart part;
  std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
  ~PartTimer() {
    g_time_us[part] += uint64_t(
        std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count());
  }
};
// --neon_dump_frame=n: log every GPU draw of guest frame n (Xenos registers: RB_SURFACE_INFO 0x2000,
// RB_COLOR_INFO 0x2001 (EDRAM base, format), RB_COLOR_MASK 0x2104, RB_BLENDCONTROL0 0x2201, RB_MODECONTROL
// 0x2208 (4 draw, 6 resolve), texture fetch constant 0 0x4800-0x4805 (base address in 0x4801), resolves: RB_COPY_CONTROL
// 0x2318, RB_COPY_DEST_BASE 0x2319, _PITCH 0x231A, _INFO 0x231B).
std::atomic<uint32_t> g_dump_frame{~0u};
// --neon_survey: per preset (g_survey_preset, -1 = not counting: the first second after a change), every GPU draw
// tallied by its kind and state; written by WriteSurvey when --neon_exit_after is reached.
struct SurveyPreset {
  uint32_t frames = 0, draws = 0, clears = 0, resolves = 0, backbuffer = 0;
  std::map<std::pair<uint64_t, uint64_t>, uint32_t> shaders;   // (vs, ps) hash -> draws
  std::map<std::string, uint32_t> states;  // "surface pitch / format, blend, mode, tex0 format" -> draws
};
std::mutex g_survey_mutex;
std::map<int32_t, SurveyPreset> g_survey;
std::atomic<int32_t> g_survey_preset{-1};
bool g_surveying = false;
void SurveyDraw(const rex::graphics::DrawFilterInfo& info) {
  const int32_t preset = g_survey_preset.load(std::memory_order_relaxed);
  if (preset < 0) return;
  const uint32_t* r = info.registers;
  std::lock_guard lock(g_survey_mutex);
  SurveyPreset& s = g_survey[preset];
  if (r[0x2208] == 6) {  // RB_MODECONTROL 6 = resolve (copy out of EDRAM)
    ++s.resolves;
    ++s.states[fmt::format("resolve copy {:08X} dest_info {:08X} pitch {:08X}", r[0x2318], r[0x231B], r[0x231A])];
    return;
  }
  const bool clear = (r[0x2104] & 0xFFF0) != 0;
  if (clear) ++s.clears; else ++s.draws;
  if ((r[0x2000] & 0x3FFF) == 0x500) ++s.backbuffer;
  if (!clear) ++s.shaders[{info.vertex_shader_hash, info.pixel_shader_hash}];
  ++s.states[fmt::format("{} pitch {:X} fmt {:X} mask {:04X} blend {:08X} colorctl {:08X} depth {:08X} cull {:08X} "
                         "tex0 {}",
                         clear ? "clear" : "draw", r[0x2000] & 0x3FFF, (r[0x2001] >> 16) & 0xF, r[0x2104] & 0xFFFF,
                         r[0x2201], r[0x2202], r[0x2200], r[0x2205],
                         (r[0x4800] & 3) == 2 ? fmt::format("{:X}x{:X} fmt {:X}", (r[0x4802] & 0x1FFF) + 1,
                                                            ((r[0x4802] >> 13) & 0x1FFF) + 1, r[0x4801] & 0x3F)
                                              : std::string("none"))];
}
void WriteSurvey() {
  const std::string path = REXCVAR_GET(neon_survey);
  FILE* f = path.empty() ? nullptr : std::fopen(path.c_str(), "w");
  if (!f) return;
  std::lock_guard lock(g_survey_mutex);
  std::map<std::pair<uint64_t, uint64_t>, uint32_t> all_shaders;
  std::map<std::string, uint32_t> all_states;
  for (auto& [preset, s] : g_survey) {
    const double n = std::max(1u, s.frames);
    std::fprintf(f, "preset %d: %u frames, per frame %.1f draws, %.1f clears, %.1f resolves, %.1f onto the backbuffer, "
                 "%zu shader pairs\n", preset, s.frames, s.draws / n, s.clears / n, s.resolves / n, s.backbuffer / n,
                 s.shaders.size());
    for (auto& [k, c] : s.shaders) {
      std::fprintf(f, "  vs %016llX ps %016llX  %.1f\n", (unsigned long long)k.first, (unsigned long long)k.second, c / n);
      all_shaders[k] += c;
    }
    for (auto& [k, c] : s.states) all_states[k] += c;
  }
  std::fprintf(f, "\nALL: %zu shader pairs\n", all_shaders.size());
  for (auto& [k, c] : all_shaders) {
    uint32_t presets = 0;
    for (auto& [p, s] : g_survey) presets += s.shaders.count(k) != 0;
    std::fprintf(f, "  vs %016llX ps %016llX  draws %u  presets %u\n", (unsigned long long)k.first,
                 (unsigned long long)k.second, c, presets);
  }
  std::fprintf(f, "\nALL: %zu states\n", all_states.size());
  for (auto& [k, c] : all_states) std::fprintf(f, "  %8u  %s\n", c, k.c_str());
  std::fclose(f);
}
bool fix_clear_mask = true, fill_screen = true;
uint32_t suppress = 0, edram_base = 0;
void DumpDrawInputs(const uint32_t* r);
uint32_t CountDraws(const rex::graphics::DrawFilterInfo& info, rex::graphics::DrawRegisterWrite* writes,
                    uint32_t max_writes) {
  const uint32_t n = g_draws.fetch_add(1, std::memory_order_relaxed);
  if (g_surveying) SurveyDraw(info);
  if (const uint32_t yak = g_yak_physical.load(std::memory_order_relaxed); yak != 0) {
    for (uint32_t t = 0; t < 16; ++t) {
      if ((info.registers[0x4800 + t * 6] & 3) == 2 && (info.registers[0x4801 + t * 6] & 0x1FFFF000) == yak) {
        g_yak_draws.fetch_add(1, std::memory_order_relaxed);
        break;
      }
    }
  }
  // D3D's clears write all four render targets (RB_COLOR_MASK 0xFFFF) while only target 0 is set up: targets
  // 1-3 are left at RB_COLOR1-3_INFO 0, i.e. EDRAM base 0 - the backbuffer. Write target 0 only.
  uint32_t write_count = 0;
  if (fix_clear_mask && (info.registers[0x2104] & 0xFFF0) != 0 && info.registers[0x2003] == 0 &&
      info.registers[0x2004] == 0 && info.registers[0x2005] == 0 && max_writes > 0)
    writes[write_count++] = {0x2104, info.registers[0x2104] & 0xF};
  // Fill the screen: Neon's final composite (the one non-clear draw onto the 1280x720 backbuffer, pitch 0x500) is
  // a quad with corners (+-320, +-246, 0) projected by vertex constants c0.x, c1.y and w = c3.w (100): it covers
  // ~97% x ~95% of the screen, a TV-safe-area border. Scale both axes alike until the tighter one fills; the other
  // loses a sliver at its edges, so nothing is stretched.
  if (fill_screen && (info.registers[0x2000] & 0x3FFF) == 0x500 && info.registers[0x2208] == 4 &&
      (info.registers[0x2104] & 0xFFF0) == 0 && write_count + 2 <= max_writes) {
    auto as_float = [](uint32_t bits) {
      float v;
      std::memcpy(&v, &bits, 4);
      return v;
    };
    auto as_bits = [](float v) {
      uint32_t bits;
      std::memcpy(&bits, &v, 4);
      return bits;
    };
    const float cx = as_float(info.registers[0x4000]), cy = as_float(info.registers[0x4005]);
    const float w = as_float(info.registers[0x400F]);
    const float cover_x = std::fabs(cx) * 320.0f / w, cover_y = std::fabs(cy) * 246.0f / w;
    if (w > 0.0f && cover_x > 0.8f && cover_x < 1.0f && cover_y > 0.8f && cover_y < 1.0f) {
      const float scale = 1.0f / std::min(cover_x, cover_y);
      writes[write_count++] = {0x4000, as_bits(cx * scale)};
      writes[write_count++] = {0x4005, as_bits(cy * scale)};
    }
  }
  // --neon_edram_base: move Neon's off-screen surface (RB_COLOR_INFO base 0x5A0, right after the 2x MSAA
  // 1280x720 backbuffer at 0) to another EDRAM base, for its draws, clears and resolves alike.
  if (edram_base != 0 && (info.registers[0x2001] & 0xFFF) == 0x5A0 && write_count < max_writes)
    writes[write_count++] = {0x2001, (info.registers[0x2001] & ~0xFFFu) | edram_base};
  // --neon_suppress (bring-up bisection): draws in the chosen groups write nothing (RB_COLOR_MASK 0).
  // 1 = Neon's draws into its off-screen surface, 2 = draws onto the backbuffer (pitch 1280) other than clears,
  // 4 = clears of the off-screen surface. Resolves are left alone.
  if (suppress != 0 && info.registers[0x2208] == 4 && write_count < max_writes) {
    const bool backbuffer = (info.registers[0x2000] & 0x3FFF) == 0x500;
    const bool clear = (info.registers[0x2104] & 0xFFF0) != 0;
    const uint32_t group = backbuffer ? (clear ? 0 : 2) : (clear ? 4 : 1);
    if (suppress & group)
      writes[write_count++] = {0x2104, 0};
  }
  if (g_frame.load(std::memory_order_relaxed) == g_dump_frame.load(std::memory_order_relaxed)) {
    const uint32_t* r = info.registers;
    REXLOG_INFO("neon draw {}: vs {:016X} ps {:016X} surf {:08X} color {:08X} mask {:08X} blend {:08X} mode {:08X} "
                "tex0 {:08X} {:08X} {:08X} copy {:08X} dest {:08X} {:08X} {:08X}",
                n, info.vertex_shader_hash, info.pixel_shader_hash, r[0x2000], r[0x2001], r[0x2104], r[0x2201],
                r[0x2208], r[0x4800], r[0x4801], r[0x4802], r[0x2318], r[0x2319], r[0x231A], r[0x231B]);
    // viewport scale/offset x y z (PA_CL_VPORT 0x210F-0x2114), PA_CL_VTE_CNTL 0x2206, window scissor
    // 0x2081/0x2082, screen scissor 0x200E/0x200F, window offset 0x2080, PA_SU_SC_MODE_CNTL 0x2205 (cull),
    // RB_DEPTHCONTROL 0x2200, RB_COLORCONTROL 0x2202 (alpha test), RB_COLOR1-3_INFO 0x2003-0x2005, RB_DEPTH_INFO 0x2002
    auto f = [r](uint32_t i) {
      float v;
      std::memcpy(&v, &r[i], 4);
      return v;
    };
    REXLOG_INFO("neon draw state: vport {:.1f} {:.1f} {:.1f} {:.1f} {:.3f} {:.3f} vte {:08X} wscissor {:08X} {:08X} "
                "sscissor {:08X} {:08X} woffset {:08X} mode {:08X} depth {:08X} colorctl {:08X} rt1-3 {:08X} {:08X} {:08X} "
                "depthinfo {:08X}",
                f(0x210F), f(0x2110), f(0x2111), f(0x2112), f(0x2113), f(0x2114), r[0x2206], r[0x2081], r[0x2082],
                r[0x200E], r[0x200F], r[0x2080], r[0x2205], r[0x2200], r[0x2202], r[0x2003], r[0x2004], r[0x2005],
                r[0x2002]);
    if (r[0x2208] == 4) {
      DumpDrawInputs(r);
      // float constants: vertex c0-c7 (0x4000), pixel c0-c3 (0x4400, D3D's pixel constants start at 256)
      std::string vc, pc;
      for (uint32_t i = 0; i < 36; ++i)
        vc += fmt::format(" {:.3g}", f(0x4000 + i));
      for (uint32_t i = 0; i < 16; ++i)
        pc += fmt::format(" {:.3g}", f(0x4400 + i));
      pc += " | c30 c31";   // the shaders' literal constants (native Neon assumed 1 / 0)
      for (uint32_t i = 120; i < 128; ++i)
        pc += fmt::format(" {:.3g}", f(0x4400 + i));
      REXLOG_INFO("neon draw consts: vs{} | ps{}", vc, pc);
      std::string slots;  // texture fetch constants 0-3: 6 dwords each from 0x4800; base in dword 1
      for (uint32_t t = 0; t < 4; ++t)
        slots += fmt::format(" [{}] {:08X} {:08X} {:08X}", t, r[0x4800 + t * 6], r[0x4801 + t * 6], r[0x4802 + t * 6]);
      REXLOG_INFO("neon draw textures:{}", slots);
    }
  }
  return write_count;
}

// Byte statistics of a block of physical memory (as the GPU sees it): non-zero bytes and the largest byte.
std::string MemoryStats(uint32_t physical, uint32_t size) {
  const uint8_t* p = rex::Runtime::instance()->memory()->TranslatePhysical<const uint8_t*>(physical & 0x1FFFFFFF);
  uint32_t nonzero = 0, max = 0;
  for (uint32_t i = 0; i < size; ++i) {
    nonzero += p[i] != 0;
    max = std::max<uint32_t>(max, p[i]);
  }
  return fmt::format("{:08X}+{:X}: {} non-zero bytes, max {:02X}, first {:02X} {:02X} {:02X} {:02X} {:02X} {:02X} {:02X} {:02X}",
                     physical, size, nonzero, max, p[0], p[1], p[2], p[3], p[4], p[5], p[6], p[7]);
}

// For the dumped frame: the inputs of each kind of draw - the vertex stream (vertex fetch constant 95, registers
// 0x48BE/0x48BF: address in dwords | type, size in dwords) and texture 0 (64x64 or 512x512 RGBA8).
void DumpDrawInputs(const uint32_t* r) {
  const uint32_t vertex_address = r[0x48BE] & ~3u, vertex_dwords = (r[0x48BF] >> 2) & 0xFFFFFF;
  REXLOG_INFO("neon draw inputs: vertices {}", MemoryStats(vertex_address, std::min(vertex_dwords * 4, 0x400u)));
  if ((r[0x2000] & 0x3FFF) == 0x500 && vertex_address != 0) {  // onto the backbuffer: the raw vertex words
    const uint8_t* v = rex::Runtime::instance()->memory()->TranslatePhysical<const uint8_t*>(vertex_address & 0x1FFFFFFF);
    std::string words;
    for (uint32_t i = 0; i < std::min(vertex_dwords, 40u); ++i)
      words += fmt::format(" {:02X}{:02X}{:02X}{:02X}", v[i * 4], v[i * 4 + 1], v[i * 4 + 2], v[i * 4 + 3]);
    REXLOG_INFO("neon draw inputs: {} vertex dwords:{}", vertex_dwords, words);
  }
  const uint32_t texture = r[0x4801] & ~0xFFFu, dims = r[0x4802];
  const uint32_t width = (dims & 0x1FFF) + 1, height = ((dims >> 13) & 0x1FFF) + 1;
  if (texture != 0 && width <= 2048 && height <= 2048)
    REXLOG_INFO("neon draw inputs: texture {}x{} {}", width, height, MemoryStats(texture, width * height * 4));
}

void StartWatchdog() {
  g_dump_frame = uint32_t(REXCVAR_GET(neon_dump_frame));
  fix_clear_mask = REXCVAR_GET(neon_fix_clear_mask);
  fill_screen = REXCVAR_GET(neon_fill_screen);
  suppress = uint32_t(REXCVAR_GET(neon_suppress));
  edram_base = uint32_t(REXCVAR_GET(neon_edram_base)) & 0xFFF;
  g_surveying = !REXCVAR_GET(neon_survey).empty();
  rex::graphics::SetDrawRegisterFilter(CountDraws);
  const int32_t exit_after = REXCVAR_GET(neon_exit_after);
  std::thread([exit_after] {
    const auto start = std::chrono::steady_clock::now();
    uint32_t last_frame = ~0u, last_draws = 0, last_yak_draws = 0;
    uint64_t last_time_us[kTimedParts] = {};
    for (;;) {
      std::this_thread::sleep_for(std::chrono::seconds(2));
      const uint32_t frame = g_frame.load(), step = g_step.load(), draws = g_draws.load();
      if (frame == last_frame)
        REXLOG_WARN("neon watchdog: stuck in frame {} step {} (1 audio, 2 frame, 3 render, 4 present)", frame, step);
      else {
        const double frames = std::max(1u, frame - last_frame);
        double ms[kTimedParts];
        for (int i = 0; i < kTimedParts; ++i) {
          const uint64_t t = g_time_us[i].load();
          ms[i] = (t - last_time_us[i]) / 1000.0 / frames;
          last_time_us[i] = t;
        }
        REXLOG_INFO("neon watchdog: frame {}, {:.1f} fps, {} GPU draws; ms per frame: pads {:.2f} render {:.2f} "
                    "present {:.2f} other {:.2f}; GPU waits: fence {:.2f} buffer {:.2f}; yak draws {}",
                    frame, (frame - last_frame) / 2.0, draws - last_draws, ms[kPads], ms[kRender], ms[kPresent],
                    ms[kOther], ms[kFenceWait], ms[kBufferWait], g_yak_draws.load() - last_yak_draws);
        last_yak_draws = g_yak_draws.load();
      }
      last_frame = frame, last_draws = draws;
      if (exit_after > 0 && std::chrono::steady_clock::now() - start >= std::chrono::seconds(exit_after)) {
        REXLOG_INFO("neon: --neon_exit_after={} reached, quitting", exit_after);
        g_survey_preset = -1;
        WriteSurvey();
        rex::FlushLogging();
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), 0);
#else
        std::_Exit(0);
#endif
      }
    }
  }).detach();
}

// Neon's pad record for controller 1 (0xA4 bytes per pad, filled by sub_9243B108): buttons held at +0x3C and
// newly pressed at +0x60 (big-endian XInput bits).
constexpr uint32_t PadHeld = 0x3C, PadPressed = 0x60;
uint16_t Load16(uint32_t address) {
  const uint8_t* p = Guest(address);
  return uint16_t(p[0] << 8 | p[1]);
}

// What the readout shows. Neon's preset grid (sub_92438608: D-pad up/down = bank state+0x6A970, 0-7;
// left/right = slot state+0x6A96C, 0-15) and its preset list (SelectPreset, sub_924393F8: entry n = bytes slot,
// bank at state+0x6A984+2n; count at state+0x6AB84).
void PublishReadout(uint32_t state, uint32_t pad_state, std::chrono::steady_clock::time_point frame_start,
                    std::chrono::steady_clock::time_point& last_frame_start) {
  // frames counted over half-second windows (last_frame_start = the window's start)
  static float fps = 0.0f;
  static uint32_t frames_in_window = 0;
  ++frames_in_window;
  if (const double window = std::chrono::duration<double>(frame_start - last_frame_start).count(); window >= 0.5) {
    fps = float(frames_in_window / window);
    frames_in_window = 0;
    last_frame_start = frame_start;
  }

  neon_readout::Info info;
  info.bank = int(Load32(state + 0x6A970));
  info.slot = int(Load32(state + 0x6A96C));
  info.preset_count = int(Load32(state + 0x6AB84));
  for (int n = 0; n < info.preset_count && n < 256; ++n) {
    const uint8_t* entry = Guest(state + 0x6A984 + n * 2);
    if (entry[0] == info.slot && entry[1] == info.bank) {
      info.preset = n;
      break;
    }
  }
  info.buttons = Load16(pad_state + PadHeld);
  // the preset grid position in the log when it changes (D-pad / arrows, or a preset chosen by number)
  static int last_bank = -1, last_slot = -1;
  if (info.bank != last_bank || info.slot != last_slot) {
    REXLOG_INFO("neon: bank {} slot {} (preset {} of {})", info.bank + 1, info.slot + 1, info.preset + 1,
                info.preset_count);
    last_bank = info.bank, last_slot = info.slot;
  }
  info.fps = fps;
  info.music = neon_audio::NowPlaying();
  neon_readout::Publish(info);
}

// Neon's texture 0: yak1.jpg from the neon resource. Neon keeps it as its texture number 17 (GX texture objects at
// state+8, 0x1C bytes each; this one at state+0x1E4) - also what sub_92449160 binds when an effect's texture is
// missing. No preset draws it by default (a sweep of all 100 found none); on screen it is unverified. The dashboard loads it through XUI (sub_92111228), which we
// don't start; here stb_image decodes it and the pixels go into a linear A8R8G8B8 texture made by the dashboard's
// own D3D. Returns the texture (0 if anything fails: Neon copes, as with its always-empty texture 1).
uint32_t LoadYakTexture(PPCContext& ctx, uint8_t* base) {
  uint32_t jpeg = 0, jpeg_size = 0;
  if (!FindXuizFile(NeonResource, NeonResourceEnd, u"yak1.jpg", jpeg, jpeg_size)) {
    REXLOG_WARN("neon: yak1.jpg not found in the neon resource");
    return 0;
  }
  int width = 0, height = 0, channels = 0;
  stbi_uc* pixels = stbi_load_from_memory(Guest(jpeg), int(jpeg_size), &width, &height, &channels, 4);
  if (pixels == nullptr) {
    REXLOG_WARN("neon: yak1.jpg doesn't decode ({})", stbi_failure_reason());
    return 0;
  }
  constexpr uint32_t LinearA8R8G8B8 = 0x18280086;  // D3DFMT_LIN_A8R8G8B8
  const uint32_t texture = Call(sub_920B6128, ctx, base, uint32_t(width), uint32_t(height), 1, 1, 0, LinearA8R8G8B8, 0, 3);
  if (texture != 0) {
    // The texture's GPU fetch constant is at +0x10 (after the D3DResource header): dword 0 holds the row pitch
    // in 32-texel units (bits 22-30; linear rows are padded to 256 bytes), dword 1 the physical address (bits
    // 12-31, under the 0xE0000000 mapping alias) and format k_8_8_8_8 with an 8-in-32 swap - so each texel is a
    // big-endian 0xAARRGGBB word, as the Xbox CPU would write it.
    const uint32_t fetch0 = Load32(texture + 0x10), fetch1 = Load32(texture + 0x14);
    // The address field is the texture's address in the 0xE0000000 (4 KB-page physical) range; that range maps to
    // physical memory 0x1000 further on (Xenia's heap offset), which is where the GPU reads it - at draw time the
    // fetch constant holds physical + 0x1000. Written at the field's value, every row landed 4 KB early: the
    // picture wrapped, with black, transparent bars (presets 11 and 29, against native Neon, 2026-12-11).
    const uint32_t pitch = ((fetch0 >> 22) & 0x1FF) * 32, physical = (fetch1 & 0x1FFFF000) + 0x1000;
    uint8_t* texels = rex::Runtime::instance()->memory()->TranslatePhysical<uint8_t*>(physical);
    for (int y = 0; y < height; ++y) {
      for (int x = 0; x < width; ++x) {
        const stbi_uc* rgba = pixels + (y * width + x) * 4;
        uint8_t* texel = texels + (y * pitch + x) * 4;
        texel[0] = rgba[3], texel[1] = rgba[0], texel[2] = rgba[1], texel[3] = rgba[2];
      }
    }
    REXLOG_INFO("neon: yak1.jpg {}x{} in texture {:08X} (memory {:08X}, pitch {})", width, height, texture,
                physical, pitch);
    g_yak_physical = physical;
  } else {
    REXLOG_WARN("neon: yak1.jpg texture creation failed");
  }
  stbi_image_free(pixels);
  return texture;
}

// --neon_dump_state (tests: comparing with Gridrunner Revolution's engine): the bank state+0x1D4D4 - chain pointers
// from +8 (bank+4 = the preset's +0x48); a chain: layer count at +0, layer pointers from +8; a layer:
// type +0, a +4, ints +832, floats +1024, on +1236 (sub_92437F00 applies a preset into them).
void DumpState(uint32_t state, int preset) {
  FILE* f = std::fopen(fmt::format("logs/state_{}.txt", preset).c_str(), "w");
  if (!f) return;
  const uint32_t bank = state + 0x1D4D4;   // bank 0 (sub_9243A1E8 -> sub_92439328 -> sub_92438A78: banks of 40 bytes; every dashboard preset uses 0)
  std::fprintf(f, "dashboard preset %d bank %08X out %d\n", preset, bank, bank ? int(Load32(bank + 4)) : -1);
  for (int c = 0; bank && c < 8; ++c) {
    const uint32_t chain = Load32(bank + 8 + c * 4);
    if (!chain) continue;
    const int count = int(Load32(chain));
    std::fprintf(f, "chain %d: %d layers\n", c, count);
    for (int k = 0; k < count && k < 32; ++k) {
      const uint32_t layer = Load32(chain + 8 + k * 4);
      if (!layer) continue;
      std::fprintf(f, "  type %d a %d on %d i", int(Load32(layer)), int(Load32(layer + 4)), int(Load32(layer + 1236)));
      for (int i = 0; i < 16; ++i) std::fprintf(f, " %d", int(Load32(layer + 832 + i * 4)));
      std::fprintf(f, " f");
      for (int i = 0; i < 16; ++i) {
        const uint32_t bits = Load32(layer + 1024 + i * 4);
        float v;
        std::memcpy(&v, &bits, 4);
        std::fprintf(f, " %g", v);
      }
      std::fprintf(f, "\n");
    }
  }
  std::fclose(f);
}

void NeonMain(PPCContext& ctx, uint8_t* base) {
  StartWatchdog();
  REXLOG_INFO("neon: dashboard start-up done, taking over main()");

  if (int32_t hr = int32_t(Call(sub_920A4170, ctx, base, DashApp)); hr < 0) {
    REXLOG_ERROR("neon: D3D device creation failed ({:08X})", uint32_t(hr));
    return;
  }
  const uint32_t device = Load32(DashApp + 0x44);
  REXLOG_INFO("neon: D3D device {:08X}", device);

  uint32_t modules = 0, modules_size = 0;
  if (!FindXuizFile(NeonResource, NeonResourceEnd, u"modules.ox", modules, modules_size)) {
    REXLOG_ERROR("neon: modules.ox not found in the neon resource");
    return;
  }
  REXLOG_INFO("neon: modules.ox at {:08X}, {} bytes", modules, modules_size);

  // state pointer slot, textures[2]: yak1.jpg and none (the dashboard's second texture is always null)
  const uint32_t scratch = GuestAlloc(ctx, base, 0x100);
  const uint32_t state_slot = scratch, textures = scratch + 0x10, desc = scratch + 0x40, audio = scratch + 0x80;
  Store32(textures, LoadYakTexture(ctx, base));
  if (int32_t hr = int32_t(Call(sub_9243ACD8, ctx, base, state_slot, modules, modules_size, 2, textures)); hr < 0) {
    REXLOG_ERROR("neon: LoadModules failed ({:08X})", uint32_t(hr));
    return;
  }
  const uint32_t state = Load32(state_slot);
  const uint32_t pad_state = GuestAlloc(ctx, base, 0x334);  // the glue's two buffers at +0x54 / +0x388

  const uint32_t backbuffer = Call(sub_920B90C8, ctx, base, device, 0);
  Call(sub_920B6550, ctx, base, backbuffer, desc);
  const uint32_t width = Load32(desc + 0x18), height = Load32(desc + 0x1C);
  REXLOG_INFO("neon: state {:08X}, backbuffer {:08X} {}x{}", state, backbuffer, width, height);

  ctx.f1.f64 = double(float(width) / float(height));
  if (int32_t hr = int32_t(Call(sub_9243A5C8, ctx, base, state, device, width, height, 0, backbuffer, 1)); hr < 0) {
    REXLOG_ERROR("neon: Init failed ({:08X})", uint32_t(hr));
    return;
  }
  REXLOG_INFO("neon: initialised, {} presets, current {}", Call(sub_92439608, ctx, base),
              Call(sub_924395C0, ctx, base));


  const int32_t test = REXCVAR_GET(neon_test);
  const int32_t pad = REXCVAR_GET(neon_pad);
  REXLOG_INFO("neon: pads {}", pad == 1 ? "live" : pad == 0 ? "off (zeroed state)" : "not updated");
  const int32_t preset_seconds = REXCVAR_GET(neon_preset_seconds);
  int32_t next_preset = REXCVAR_GET(neon_preset);
  double next_preset_time = 0.0;

  neon_audio::Start();
  ProfilerMaybeStart();  // with --neon_profile
  const bool log_bands = REXCVAR_GET(neon_log_bands);

  const auto start = std::chrono::steady_clock::now();
  auto last_frame_start = start;
  for (uint32_t frame = 0;; ++frame) {
    const auto frame_start = std::chrono::steady_clock::now();
    const double seconds = REXCVAR_GET(neon_fixed_step) ? frame / 60.0
                                                        : std::chrono::duration<double>(frame_start - start).count();
    // Preset choices take effect after the first frame (Neon counts its presets on the first RenderFrame).
    if (frame > 0 && next_preset >= 0 && seconds >= next_preset_time) {
      Call(sub_924393F8, ctx, base, uint32_t(next_preset));
      REXLOG_INFO("neon: preset {} of {}", Call(sub_924395C0, ctx, base), Call(sub_92439608, ctx, base));
      next_preset = preset_seconds > 0 ? next_preset + 1 : -1;
      next_preset_time = seconds + preset_seconds;
    }
    if (static bool menu_opened = false; !menu_opened && REXCVAR_GET(neon_menu_at) > 0 &&
                                         seconds >= REXCVAR_GET(neon_menu_at)) {  // (tests)
      menu_opened = true;
      neon_app::OpenMenu();
    }
    if (frame > 0 && next_preset < 0 && preset_seconds > 0) {
      next_preset = int32_t(Call(sub_924395C0, ctx, base)) + 1;
      next_preset_time = seconds + preset_seconds;
    }
    if (g_surveying && frame > 0) {  // --neon_survey: count a preset's frames from 1 s after it starts
      static int32_t survey_current = -2;
      static uint32_t survey_since = 0;
      const int32_t current = int32_t(Call(sub_924395C0, ctx, base));
      if (current != survey_current) {
        survey_current = current, survey_since = frame;
        g_survey_preset = -1;
      } else if (frame - survey_since >= 60) {
        g_survey_preset = current;
        std::lock_guard lock(g_survey_mutex);
        ++g_survey[current].frames;
      }
    }
    std::optional<PartTimer> other_timer{PartTimer{kOther}};
    // Neon takes 24 floats and reads the first 20: band levels 0..1, low to high (audio.h).
    float bands[24] = {};
    neon_audio::GetBands(bands, seconds);
    for (int i = 0; i < 24; ++i)
      StoreFloat(audio + i * 4, bands[i]);
    if (log_bands && frame % 30 == 0) {
      std::string levels;
      for (int i = 0; i < neon_audio::BandCount; ++i)
        levels += " 0123456789"[1 + std::clamp(int(bands[i] * 10.0f), 0, 9)];
      REXLOG_INFO("neon bands |{}| {}", levels, neon_audio::NowPlaying());
    }
    other_timer.reset();
    g_frame = frame;
    static bool showcase_moved = false;   // (half a second drawn: the Lightshow's window goes off-screen now)
    if (frame >= 30 && !showcase_moved) showcase_moved = true, neon_app::ShowcaseDrawing();
    else if (showcase_moved) neon_app::ShowcaseUncloak();
    if (test != 0) {
      ctx.f1.f64 = 1.0;
      Call(sub_920BA450, ctx, base, device, 0, 0, 0xF, 0xFFFF00FF);  // target, z, stencil
    }
    if (test != 1) {
      if (pad >= 0) {
        PartTimer timer{kPads};
        g_step = 6;
        if (pad == 1)
          Call(sub_9243B108, ctx, base, pad_state, 0);
        // While the settings menu is open (and just after: the press that closed it) the pads are the menu's:
        // Neon sees them at rest.
        if (neon_menu::BlockPads())
          std::memset(Guest(pad_state), 0, 0x334);
        // The Lightshow: the viewer's sticks into pad 1's record (only with the zeroed, non-interactive pads).
        if (pad == 0 && show_pad::Open(REXCVAR_GET(neon_show_pad)))
          show_pad::Apply(Guest(pad_state));
        Call(sub_9243A9F8, ctx, base, pad_state);
        // Start + Back quits. Back alone (unused by Neon unless LB is held, when it is a layer action) opens the
        // settings menu - not while Start is held, so the quit combination doesn't open it.
        const uint16_t pressed = Load16(pad_state + PadPressed), held = Load16(pad_state + PadHeld);
        if ((held & 0x0030) == 0x0030 && (pressed & 0x0030)) {
          REXLOG_INFO("neon: Start + Back, quitting");
          neon_app::Quit();
        } else if ((pressed & 0x0020) && !(held & 0x0110)) {
          neon_app::OpenMenu();
        }
      }
      PartTimer timer{kRender};
      g_step = 1;
      Call(sub_9243AA20, ctx, base, audio);
      g_step = 2;
      Call(sub_9243AA68, ctx, base, frame);
      g_step = 3;
      Call(sub_9243A998, ctx, base, 0);
    }
    {
      PartTimer timer{kPresent};
      g_step = 4;
      Call(sub_920B4930, ctx, base, device);
      neon_app::ShowFrame();
      g_step = 5;
    }
    if (static std::map<uint32_t, std::string> shots = ParseShots(REXCVAR_GET(neon_shot)); !shots.empty()) {
      if (auto it = shots.find(frame); it != shots.end()) {
        // The guest thread waits here, so the GPU finishes this frame and nothing newer reaches the output.
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        SaveGuestOutput(it->second);
        shots.erase(it);
        if (shots.empty()) {
          REXLOG_INFO("neon: last shot taken, quitting");
          neon_app::Quit();
        }
      }
    }
    PublishReadout(state, pad_state, frame_start, last_frame_start);
    if (REXCVAR_GET(neon_dump_state)) {   // (tests)
      static int dumped_preset = -2;
      static double changed_at = 0.0;
      static int seen_preset = -1;
      const int now_preset = int(Call(sub_924395C0, ctx, base));
      if (now_preset != seen_preset) seen_preset = now_preset, changed_at = seconds;
      if (seconds - changed_at >= 2.0 && dumped_preset != now_preset) {
        dumped_preset = now_preset;
        DumpState(state, now_preset);
      }
    }
    // The front buffer the dashboard's Present resolves into (the last resolve of a frame in the draw dump;
    // contents only reach guest memory with --readback_resolve=full).
    // (no dump asked for: g_dump_frame is ~0u, and ~0u + 2 wraps to 1 - every run used to write the layers at frame 1)
    if (g_dump_frame.load() != ~0u && frame == g_dump_frame.load() + 2) {
      REXLOG_INFO("neon front buffer: {}", MemoryStats(0x1F6F8000, 1280 * 720 * 4));
      // the 512x512 layers Neon resolves into, raw (tiled) - for Tools/untile.py (the resolve destinations of
      // preset 2's dumped frame: 1E95F000 .. 1EF5F000, 1 MB apart; earlier builds had them at 1EF77000 ..)
      for (uint32_t layer = 0x1E95F000; layer <= 0x1EF5F000; layer += 0x100000) {
        const uint8_t* p = rex::Runtime::instance()->memory()->TranslatePhysical<const uint8_t*>(layer);
        if (FILE* f = std::fopen(fmt::format("layer_{:08X}.bin", layer).c_str(), "wb")) {
          std::fwrite(p, 1, 0x100000, f);
          std::fclose(f);
        }
      }
      // NEON_DUMP_PHYS=<hex address>:<hex size>: any other guest memory (e.g. a CPU-written texture), raw
      if (const char* e = std::getenv("NEON_DUMP_PHYS")) {
        const uint32_t at = uint32_t(std::strtoul(e, nullptr, 16));
        const char* colon = std::strchr(e, ':');
        const uint32_t size = colon ? uint32_t(std::strtoul(colon + 1, nullptr, 16)) : 0x10000;
        const uint8_t* p = rex::Runtime::instance()->memory()->TranslatePhysical<const uint8_t*>(at);
        if (FILE* f = std::fopen(fmt::format("phys_{:08X}.bin", at).c_str(), "wb")) {
          std::fwrite(p, 1, size, f);
          std::fclose(f);
        }
      }
    }
    if (frame % 600 == 0)
      REXLOG_INFO("neon: frame {}, preset {} of {}", frame, Call(sub_924395C0, ctx, base), Call(sub_92439608, ctx, base));
  }
}

}  // namespace

// D3D command buffer size (neon_config.toml): 8 MB in 512 KB segments instead of the default 2 MB in 64 KB
// segments, as in the Pac-Man and Galaga ports. A frame needing more than its free segments waits mid-frame for
// the GPU (sub_920BB988), which finishes work around the vblank.
void CommandBufferSizeHook(PPCRegister& size, PPCRegister& segments) {
  const uint32_t megabytes = uint32_t(REXCVAR_GET(neon_command_buffer_mb));
  uint32_t segment_kb = uint32_t(REXCVAR_GET(neon_command_segment_kb));
  if (size.u32 != 0x200000 || segments.u32 != 32 || megabytes <= 2 || megabytes > 64) {
    REXLOG_INFO("D3D command buffer: left as is ({} bytes, {} segments)", size.u32, segments.u32);
    return;
  }
  if (segment_kb < 64 || segment_kb > 2048 || (segment_kb & (segment_kb - 1)) != 0)
    segment_kb = 64;
  size.u64 = megabytes * 0x100000;
  segments.u64 = size.u32 / (segment_kb * 1024);
  REXLOG_INFO("D3D command buffer: {} MB in {} segments of {} KB (default 2 MB, 64 KB)", megabytes, segments.u32,
              segment_kb);
}

// The dashboard D3D's two GPU waits (each spins on the low-priority hint "mr r31,r31", then polls the GPU):
// 0x920BAC40 until the GPU passes a fence, 0x920BACF0 until the command buffer has room. Timed for the watchdog.
REX_EXTERN(__imp__sub_920BAC40);
REX_EXTERN(__imp__sub_920BACF0);
REX_HOOK_RAW(sub_920BAC40) {
  PartTimer timer{kFenceWait};
  __imp__sub_920BAC40(ctx, base);
}
REX_HOOK_RAW(sub_920BACF0) {
  PartTimer timer{kBufferWait};
  __imp__sub_920BACF0(ctx, base);
}

// The dashboard's main(): called by the C runtime start-up once the heap and static data are ready.
REX_HOOK_RAW(sub_920A5210) {
  NeonMain(ctx, base);
  ctx.r3.u64 = 0;
}
