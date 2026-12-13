// The native Neon's driver: the dashboard's main() replaced (as neon_driver.cpp does for the emulated build) by a
// loop that runs only Neon, now on nd3d's device: each frame's D3D calls become an nd3d::Frame handed to the
// window's thread (native.h). Addresses are the 2.0.1888 Blades dash.xex's.

#include "audio.h"
#include "native.h"
#include "nd3d.h"
#include "show_pad.h"

#include <rex/cvar.h>
#include <rex/hook.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>

#if defined(__x86_64__) || defined(_M_X64)
#include <immintrin.h>
#endif

#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#include "stb_image.h"

REXCVAR_DEFINE_INT32(neon_exit_after, 0, "Neon", "Quit after this many seconds (0 = run until closed); for tests");
REXCVAR_DEFINE_BOOL(neon_fixed_step, false, "Neon", "Tests: time = frame / 60 (preset timing, the fake audio) - the same frames in both builds");
REXCVAR_DEFINE_INT32(neon_pad, 1, "Neon", "Pads: 1 = live (Neon's own pad controls), 0 = zeroed (the dashboard's non-interactive mode: Neon plays by itself)");
REXCVAR_DEFINE_INT32(neon_preset, -1, "Neon", "Preset to start on (-1 = Neon's own choice)");
REXCVAR_DEFINE_INT32(neon_preset_seconds, 0, "Neon", "Go to the next preset every this many seconds (0 = never)");
REXCVAR_DEFINE_BOOL(neon_log_bands, false, "Neon", "Log the 20 audio band levels twice a second");
REXCVAR_DECLARE(std::string, neon_show_pad);

// Dashboard functions
REX_EXTERN(sub_920AC2A0);  // malloc(size)
REX_EXTERN(sub_920B6128);  // CreateTexture (nd3d's)
REX_EXTERN(sub_920B6100);  // LockRect (nd3d's)
REX_EXTERN(sub_920B4BA8);  // UnlockRect (nd3d's)
// Neon
REX_EXTERN(sub_9243ACD8);  // LoadModules(state**, data, size, 2, textures[2]): allocates Neon's state
REX_EXTERN(sub_9243A5C8);  // Init(state, device, width, height, -, backbuffer, to_backbuffer; f1 aspect)
REX_EXTERN(sub_9243B108);  // ReadPads(pad state 0x334 bytes, 0): XInputGetState for the 4 pads into the buffer
REX_EXTERN(sub_9243A9F8);  // ApplyPads(pad state): per-frame update from the pads (0x9244C2A0)
REX_EXTERN(sub_9243AA20);  // SetAudio(float[24]): 20 band levels 0..1 used
REX_EXTERN(sub_9243AA68);  // SetFrame(frame number)
REX_EXTERN(sub_9243A998);  // RenderFrame(texture or 0): with Init's to_backbuffer=1 it draws to the backbuffer
REX_EXTERN(sub_92439608);  // preset count
REX_EXTERN(sub_924395C0);  // current preset
REX_EXTERN(sub_924393F8);  // SelectPreset(n)

// ---- what the two threads share (native.h)

namespace native {
namespace {
std::mutex g_mutex;
std::condition_variable g_cv;
nd3d::Frame g_ready;
bool g_has_ready = false;
std::atomic<bool> g_stop{false};
Pad g_pads[4];
Info g_info;
std::atomic<int> g_request{kNone}, g_preset_request{-1};
std::atomic<bool> g_pads_blocked{false};
}  // namespace

void SetPads(const Pad pads[4]) {
  std::lock_guard lock(g_mutex);
  for (int i = 0; i < 4; ++i) g_pads[i] = pads[i];
}
bool TakeFrame(nd3d::Frame& out) {
  std::lock_guard lock(g_mutex);
  if (!g_has_ready) return false;
  std::swap(out, g_ready);
  g_has_ready = false;
  g_cv.notify_all();
  return true;
}
void GiveFrame(nd3d::Frame& f) {
  std::unique_lock lock(g_mutex);
  g_cv.wait(lock, [] { return !g_has_ready || g_stop; });
  std::swap(f, g_ready);
  g_has_ready = true;
}
void Stop() {
  g_stop = true;
  g_cv.notify_all();
}
bool Stopping() { return g_stop; }
Info GetInfo() {
  std::lock_guard lock(g_mutex);
  return g_info;
}
void SetInfo(const Info& i) {
  std::lock_guard lock(g_mutex);
  g_info = i;
}
void Ask(Request r) { g_request = r; }
Request TakeRequest() { return Request(g_request.exchange(kNone)); }
void AskPreset(int n) { g_preset_request = n; }
int TakePresetRequest() { return g_preset_request.exchange(-1); }
void BlockPads(bool on) { g_pads_blocked = on; }
bool PadsBlocked() { return g_pads_blocked; }

}  // namespace native

void NeonTraceMark(const char* text);   // trim_trace.cpp

namespace {

constexpr uint32_t NeonResource = 0x924E0680;   // XEX resource "neon": a XUIZ archive (yak1.jpg, modules.ox)
constexpr uint32_t NeonResourceEnd = 0x9253CD62;

uint8_t* g_base = nullptr;
uint8_t* Guest(uint32_t a) { return g_base + a; }
uint32_t Load32(uint32_t a) {
  const uint8_t* p = Guest(a);
  return uint32_t(p[0]) << 24 | uint32_t(p[1]) << 16 | uint32_t(p[2]) << 8 | p[3];
}
uint16_t Load16(uint32_t a) {
  const uint8_t* p = Guest(a);
  return uint16_t(p[0] << 8 | p[1]);
}
void Store32(uint32_t a, uint32_t v) {
  uint8_t* p = Guest(a);
  p[0] = uint8_t(v >> 24), p[1] = uint8_t(v >> 16), p[2] = uint8_t(v >> 8), p[3] = uint8_t(v);
}
void Store16(uint32_t a, uint16_t v) {
  uint8_t* p = Guest(a);
  p[0] = uint8_t(v >> 8), p[1] = uint8_t(v);
}
void StoreFloat(uint32_t a, float v) {
  uint32_t bits;
  std::memcpy(&bits, &v, 4);
  Store32(a, bits);
}

uint32_t Call(PPCFunc* function, PPCContext& ctx, uint8_t* base, uint32_t r3 = 0, uint32_t r4 = 0, uint32_t r5 = 0,
              uint32_t r6 = 0, uint32_t r7 = 0, uint32_t r8 = 0, uint32_t r9 = 0, uint32_t r10 = 0) {
  ctx.r3.u64 = r3, ctx.r4.u64 = r4, ctx.r5.u64 = r5, ctx.r6.u64 = r6;
  ctx.r7.u64 = r7, ctx.r8.u64 = r8, ctx.r9.u64 = r9, ctx.r10.u64 = r10;
  function(ctx, base);
  return ctx.r3.u32;
}
uint32_t GuestAlloc(PPCContext& ctx, uint8_t* base, uint32_t size) {
  const uint32_t p = Call(sub_920AC2A0, ctx, base, size);
  if (p) std::memset(Guest(p), 0, size);
  return p;
}

// A file in the XUIZ archive (as neon_driver.cpp).
bool FindXuizFile(uint32_t archive, uint32_t archive_end, const char16_t* wanted, uint32_t& data, uint32_t& size) {
  if (std::memcmp(Guest(archive), "XUIZ", 4) != 0) return false;
  const uint32_t count = Load16(archive + 0x14);
  uint32_t p = archive + 0x16;
  bool any = false;
  uint32_t found_size = 0, found_offset = 0;
  for (uint32_t i = 0; i < count; ++i) {
    const uint32_t entry_size = Load32(p), entry_offset = Load32(p + 4);
    const uint32_t name_length = *Guest(p + 8);
    bool match = true;
    for (uint32_t c = 0; c < name_length; ++c)
      if (wanted[c] == 0 || char16_t(Load16(p + 9 + c * 2)) != wanted[c]) match = false;
    if (match && wanted[name_length] == 0) found_size = entry_size, found_offset = entry_offset, any = true;
    p += 9 + name_length * 2;
  }
  if (!any) return false;
  data = p + found_offset;
  size = found_size;
  return data + size <= archive_end;
}

// Neon's texture 0: yak1.jpg (see neon_driver.cpp), into a texture through nd3d's own CreateTexture / LockRect.
uint32_t LoadYakTexture(PPCContext& ctx, uint8_t* base) {
  uint32_t jpeg = 0, jpeg_size = 0;
  if (!FindXuizFile(NeonResource, NeonResourceEnd, u"yak1.jpg", jpeg, jpeg_size)) return 0;
  int w = 0, h = 0, channels = 0;
  stbi_uc* pixels = stbi_load_from_memory(Guest(jpeg), int(jpeg_size), &w, &h, &channels, 4);
  if (!pixels) return 0;
  const uint32_t texture = Call(sub_920B6128, ctx, base, uint32_t(w), uint32_t(h), 1, 1, 0, 0x18280086, 0, 3);
  const uint32_t locked = GuestAlloc(ctx, base, 16);
  if (texture && locked) {
    Call(sub_920B6100, ctx, base, texture, 0, locked, 0, 0);
    const uint32_t bits = Load32(locked + 4);
    for (int i = 0; i < w * h; ++i) {   // big-endian 0xAARRGGBB words
      const stbi_uc* rgba = pixels + i * 4;
      uint8_t* t = Guest(bits + i * 4);
      t[0] = rgba[3], t[1] = rgba[0], t[2] = rgba[1], t[3] = rgba[2];
    }
    Call(sub_920B4BA8, ctx, base, texture, 0);
  }
  stbi_image_free(pixels);
  return texture;
}

constexpr uint32_t PadHeld = 0x3C, PadPressed = 0x60;   // pad 1's record: held / newly pressed buttons

void NeonMain(PPCContext& ctx, uint8_t* base) {
  g_base = base;
  NeonTraceMark("main");   // (--neon_trace_calls: what follows is Neon's own - Tools\reach.py)
#if defined(__x86_64__) || defined(_M_X64)
  REXLOG_INFO("neon: main, host MXCSR {:08X}", _mm_getcsr());   // (the float mode the guest code runs in)
#endif
  // Tests: NEON_DUMP_IMAGE=<file> saves the image as Neon's main finds it (what the dashboard's start-up wrote:
  // Tools\startup_diff.py).
  if (const char* path = std::getenv("NEON_DUMP_IMAGE"))
    if (FILE* f = std::fopen(path, "wb")) {
      std::fwrite(base + 0x92000000u, 1, 0x7F5000, f);
      std::fclose(f);
    }
  nd3d::Install(base);
  const uint32_t device = nd3d::MakeDevice(ctx, base);
  REXLOG_INFO("neon: native D3D device {:08X}", device);

  uint32_t modules = 0, modules_size = 0;
  if (!FindXuizFile(NeonResource, NeonResourceEnd, u"modules.ox", modules, modules_size)) {
    REXLOG_ERROR("neon: modules.ox not found in the neon resource");
    native::Ask(native::kQuit);
    return;
  }
  const uint32_t scratch = GuestAlloc(ctx, base, 0x100);
  const uint32_t state_slot = scratch, textures = scratch + 0x10, audio = scratch + 0x80;
  Store32(textures, LoadYakTexture(ctx, base));
  if (int32_t hr = int32_t(Call(sub_9243ACD8, ctx, base, state_slot, modules, modules_size, 2, textures)); hr < 0) {
    REXLOG_ERROR("neon: LoadModules failed ({:08X})", uint32_t(hr));
    native::Ask(native::kQuit);
    return;
  }
  const uint32_t state = Load32(state_slot);
  const uint32_t pad_state = GuestAlloc(ctx, base, 0x334);
  const uint32_t width = nd3d::kBackbufferWidth, height = nd3d::kBackbufferHeight;
  ctx.f1.f64 = double(float(width) / float(height));
  if (int32_t hr = int32_t(Call(sub_9243A5C8, ctx, base, state, device, width, height, 0, nd3d::Backbuffer(), 1));
      hr < 0) {
    REXLOG_ERROR("neon: Init failed ({:08X})", uint32_t(hr));
    native::Ask(native::kQuit);
    return;
  }
  REXLOG_INFO("neon: initialised, {} presets", Call(sub_92439608, ctx, base));

  const int32_t pad = REXCVAR_GET(neon_pad);
  const int32_t preset_seconds = REXCVAR_GET(neon_preset_seconds);
  int32_t next_preset = REXCVAR_GET(neon_preset);
  double next_preset_time = 0.0;
  neon_audio::Start();
  const bool log_bands = REXCVAR_GET(neon_log_bands);
  const auto start = std::chrono::steady_clock::now();
  int last_bank = -1, last_slot = -1;

  for (uint32_t frame = 0; !native::Stopping(); ++frame) {
    const double seconds = REXCVAR_GET(neon_fixed_step)
                               ? frame / 60.0
                               : std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    // Preset choices take effect after the first frame (Neon counts its presets on the first RenderFrame).
    if (frame > 0) {
      if (const int asked = native::TakePresetRequest(); asked >= 0) next_preset = asked, next_preset_time = 0;
      if (next_preset >= 0 && seconds >= next_preset_time) {
        Call(sub_924393F8, ctx, base, uint32_t(next_preset));
        REXLOG_INFO("neon: preset {} of {}", Call(sub_924395C0, ctx, base), Call(sub_92439608, ctx, base));
        next_preset = preset_seconds > 0 ? next_preset + 1 : -1;
        next_preset_time = seconds + preset_seconds;
      }
      if (next_preset < 0 && preset_seconds > 0) {
        next_preset = int32_t(Call(sub_924395C0, ctx, base)) + 1;
        next_preset_time = seconds + preset_seconds;
      }
    }
    float bands[24] = {};
    neon_audio::GetBands(bands, seconds);
    for (int i = 0; i < 24; ++i) StoreFloat(audio + i * 4, bands[i]);
    if (log_bands && frame % 30 == 0) {
      std::string levels;
      for (int i = 0; i < neon_audio::BandCount; ++i)
        levels += " 0123456789"[1 + std::clamp(int(bands[i] * 10.0f), 0, 9)];
      REXLOG_INFO("neon bands |{}| {}", levels, neon_audio::NowPlaying());
    }

    if (pad == 1) Call(sub_9243B108, ctx, base, pad_state, 0);
    if (native::PadsBlocked()) std::memset(Guest(pad_state), 0, 0x334);   // (the menu has the pads)
    if (pad == 0 && show_pad::Open(REXCVAR_GET(neon_show_pad))) show_pad::Apply(Guest(pad_state));
    Call(sub_9243A9F8, ctx, base, pad_state);
    // Start + Back quits; Back alone (not while Start or LB is held) opens the settings menu.
    const uint16_t pressed = Load16(pad_state + PadPressed), held = Load16(pad_state + PadHeld);
    if ((held & 0x0030) == 0x0030 && (pressed & 0x0030)) native::Ask(native::kQuit);
    else if ((pressed & 0x0020) && !(held & 0x0110)) native::Ask(native::kOpenMenu);

    Call(sub_9243AA20, ctx, base, audio);
    Call(sub_9243AA68, ctx, base, frame);
    Call(sub_9243A998, ctx, base, 0);

    nd3d::Frame& f = nd3d::Recording();
    f.number = frame;
    native::GiveFrame(f);
    f.Clear();
    nd3d::FrameTaken();

    native::Info info;
    info.bank = int(Load32(state + 0x6A970));
    info.slot = int(Load32(state + 0x6A96C));
    info.preset_count = int(Load32(state + 0x6AB84));
    for (int n = 0; n < info.preset_count && n < 256; ++n)
      if (Guest(state + 0x6A984 + n * 2)[0] == info.slot && Guest(state + 0x6A984 + n * 2)[1] == info.bank) {
        info.preset = n;
        break;
      }
    info.buttons = held;
    info.frame = frame;
    native::SetInfo(info);
    if (info.bank != last_bank || info.slot != last_slot) {
      REXLOG_INFO("neon: bank {} slot {} (preset {} of {})", info.bank + 1, info.slot + 1, info.preset + 1,
                  info.preset_count);
      last_bank = info.bank, last_slot = info.slot;
    }
  }
}

}  // namespace

// The 360's XInput, from the window's pads. XINPUT_STATE: packet number, then the gamepad {buttons u16,
// triggers u8 u8, sticks s16 x 4}, big-endian.
namespace native {
Pad ReadPad(uint32_t user) {
  std::lock_guard lock(g_mutex);
  return user < 4 ? g_pads[user] : Pad{};
}
}  // namespace native

// XInputGetCapabilities(user, flags, caps)
REX_HOOK_RAW(sub_920A7F90) {
  const native::Pad p = native::ReadPad(ctx.r3.u32);
  ctx.r3.u64 = p.connected ? 0 : 1167;   // ERROR_DEVICE_NOT_CONNECTED
}
// XInputGetState(user, state)
REX_HOOK_RAW(sub_920A7F98) {
  const native::Pad p = native::ReadPad(ctx.r3.u32);
  const uint32_t s = ctx.r4.u32;
  if (!p.connected) {
    ctx.r3.u64 = 1167;
    return;
  }
  static std::atomic<uint32_t> packet{0};
  Store32(s, ++packet);
  Store16(s + 4, p.buttons);
  Guest(s + 6)[0] = p.lt, Guest(s + 7)[0] = p.rt;
  Store16(s + 8, uint16_t(p.lx)), Store16(s + 10, uint16_t(p.ly));
  Store16(s + 12, uint16_t(p.rx)), Store16(s + 14, uint16_t(p.ry));
  ctx.r3.u64 = 0;
}

// The dashboard's main(): called by the C runtime start-up once the heap and static data are ready.
REX_HOOK_RAW(sub_920A5210) {
  NeonMain(ctx, base);
  // Never back into the dashboard: returning ran the C runtime's exit (its atexit functions) while the window
  // thread was still ending the process - in the trimmed build a left-out function, the safety net's error box at
  // every quit. NeonMain returns only once the window is closing (or after asking it to quit); this thread waits
  // for the process to end (TerminateProcess in neon_native.cpp).
  native::Ask(native::kQuit);
  for (;;) std::this_thread::sleep_for(std::chrono::seconds(1));
}
