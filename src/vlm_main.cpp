// vlm_main.cpp - Jeff Minter's Virtual Light Machine (Atari Jaguar CD, 1995) on PC, listening to whatever the PC plays.
//
// VLM runs natively (vlm_engine: the Jaguar's GPU, DSP and 68K work in our own code, from the VLM core inside
// VirtualLightMachine.jag read at start - vlm_cart.h), its music the PC's (music.h: WASAPI loopback) as the Jaguar CD
// drive delivered the CD's audio, 44.1 kHz stereo. Widescreen and the rest of the remaster: vlm_geom.h.
// vlm.exe is ours alone. The same source built as vlmcheck.exe (VLM_WITH_EMULATOR) also has VLM on the Virtual
// Jaguar core (third_party/virtualjaguar, static; GPL-3), --engine=emulated, and every check of our engine against
// it (VLM_BLITCHECK / VLM_PICCHECK / VLM_PADCHECK ...): a test tool, never shipped.
//
//   vlm.exe [VirtualLightMachine.jag]     (found next to the program, in game\, or up the tree)
//   --headless --frames=N                 run N frames without a window (tests; default 1200)
//   --shot=F:<file.bmp>                   save the picture after frame F (repeatable)
//   --press=F:<btn>[:len]                 hold a pad button from frame F (b, a, y = Jaguar B / A / C,
//                                         up / down / left / right; default 6 frames)
//   --cmd=F:<what>                        at frame F: next, prev, bank+, bank-, random, auto, wide=N (tests)
//   --music=<file>                        listen to this file instead of the PC (decoded, fed at the game's pace)
//   --aspect=W:H                          widescreen at this aspect (headless tests)
//   --set=key=value                       a setting for this run (not saved)
//   --userdata=<dir>                      save folder (default userdata next to the program)
//   --winsize=WxH / --frameshot=F:<bmp>   a window of this size / save the window after frame F, then quit (tests)
//   --menu=F                              open the menu (every section) at frame F (tests)
//   --from-launcher                      started by the collection's launcher
// vlmcheck.exe only: --engine=native|emulated (default native), --key=F:<k>[:len] (the Jaguar keypad), --wav=,
// --core=key=value (a Virtual Jaguar option), --plain-blit=0 (every blit on the accurate blitter), --ramdump=F:<file>,
// --crytest=F.
// Settings: userdata\vlm_settings.txt. Keys: Esc / Back = settings menu, F11 = fullscreen.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>  // (the Lightshow: our window as a tool window)
#endif

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#ifndef _WIN32
#include "show_frames.h"   // (the macOS Lightshow: our frames to the launcher)
#endif
#include "platform.h"
#include "controls.h"
#include "crt.h"
#include "host.h"   // (vlm.exe: its types only - the pad, the picture)
#include "menu.h"
#include "music.h"
#include "runlog.h"
#include "settings.h"
#include "user_data.h"
#include "vlm_cart.h"
#include "vlm_engine.h"
#include "vlm_pad.h"
#include "vlm_picture.h"
#include "vlm_fx.h"
#include "vlm_menu.h"
#include "show_pad.h"
#include "volume.h"

#ifdef VLM_WITH_EMULATOR
#include "vlm_blitcheck.h"
extern "C" int (*vjHostLineIn)(int16_t* left, int16_t* right);
// Speed (2026-11-28, the Steam Deck could not hold 60 fps): 6.0 -> ~2.8 ms a frame here, the picture bit-identical
// on all 90 effects. (1) The core's RISC idle-loop skip (bit-exact by its design): VLM's GPU spends ~58% of its
// instructions polling a flag in its RAM ($F03A88); the core's GPU skip had been off for good since VLM starts the
// GPU with G_CTRL = $11 (GO | SINGLE_GO) - fixed in the core (gpu.c). (2) vjHostPlainBlitFast: the plain 16bpp
// blits (VLM's clears and intensity-shaded feedback copies, ~95% of its blitter pixels) on a tight loop, the rest on
// the accurate blitter (the core's fast blitter as a whole smears VLM's scaled / rotated feedback: not used).
extern "C" int vjHostPlainBlitFast;
extern "C" unsigned int m68k_get_reg(void* context, int reg);   // tests: VLM_DEBUG=1 (reg 16 = M68K_REG_PC)
extern "C" uint32_t GPUGetPC(void);
extern "C" uint32_t DSPGetPC(void);
extern "C" uint8_t jagMemSpace[];   // (tests)
extern "C" uint16_t TOMReadWord(uint32_t offset, uint32_t who);
extern "C" uint8_t GPUReadByte(uint32_t offset, uint32_t who);   // (tests: VLM_DEBUG reads the interactor)
#endif

namespace fs = std::filesystem;

namespace {

const char* kDefaults = R"(# Virtual Light Machine settings.

# 1 = start fullscreen (F11 toggles and saves it).
fullscreen = 1
# 1 = wait for the display when presenting (no tearing).
vsync = 1
# How loud the music reaches VLM (1 = as the PC plays it). VLM's triggers were tuned for a CD at full level.
music_gain = 1.0
# Picture scaling to the window: smooth (bilinear) or sharp (nearest pixel).
picture_filter = smooth
# 1 = widescreen: the picture as wide as the window (16:9, 16:10, 21:9 ...: VLM's own canvas made wider; native
# engine only); 0 = the Jaguar's 4:3.
widescreen = 1
)";

struct Shot { int frame; std::string path; };
struct Press { int frame; int btn; int len; bool key; };

int BtnByName(const std::string& n) {
  static const char* names[] = {"b", "y", "select", "start", "up", "down", "left", "right",
                                "a", "x", "l", "r", "l2", "r2", "l3", "r3"};
  for (int i = 0; i < 16; ++i)
    if (n == names[i]) return i;
  return -1;
}

int KeyByName(const std::string& n) {
  if (n.size() == 1 && n[0] >= '0' && n[0] <= '9') return n[0] - '0';
  if (n == "*") return 10;
  if (n == "#") return 11;
  return -1;
}

bool WriteBmp(const std::string& path, const host::Frame& f) {
  if (f.width == 0) return false;
  std::ofstream o(path, std::ios::binary);
  if (!o) return false;
  uint32_t w = f.width, h = f.height, size = 54 + w * h * 4;
  uint8_t hdr[54] = {'B', 'M'};
  auto put32 = [&](int at, uint32_t v) { std::memcpy(hdr + at, &v, 4); };
  put32(2, size); put32(10, 54); put32(14, 40); put32(18, w); put32(22, uint32_t(-int32_t(h)));
  hdr[26] = 1; hdr[28] = 32;
  o.write(reinterpret_cast<char*>(hdr), 54);
  o.write(reinterpret_cast<const char*>(f.pixels.data()), std::streamsize(w) * h * 4);
  return true;
}

// The Jaguar's picture: 326 x 240 shown as 4:3, so a pixel is this wide for its height.
constexpr float kPixelAspect = (4.f / 3.f) * 240.f / 326.f;

// Widescreen: the columns more each side for a window of this aspect (none at 4:3 or narrower).
int SideFor(float aspect) {
  const int cols = int(aspect * 240.f / kPixelAspect + 0.5f);
  return std::clamp((cols - 326 + 1) / 2, 0, vlm_engine::Engine::kMaxSide);
}

#ifdef VLM_WITH_EMULATOR
bool WriteWav(const std::string& path, const std::vector<int16_t>& s, uint32_t rate) {
  std::ofstream o(path, std::ios::binary);
  if (!o) return false;
  uint32_t data = uint32_t(s.size() * 2), v;
  uint16_t v16;
  o.write("RIFF", 4); v = 36 + data; o.write((char*)&v, 4); o.write("WAVEfmt ", 8);
  v = 16; o.write((char*)&v, 4); v16 = 1; o.write((char*)&v16, 2); v16 = 2; o.write((char*)&v16, 2);
  o.write((char*)&rate, 4); v = rate * 4; o.write((char*)&v, 4); v16 = 4; o.write((char*)&v16, 2);
  v16 = 16; o.write((char*)&v16, 2); o.write("data", 4); o.write((char*)&data, 4);
  o.write(reinterpret_cast<const char*>(s.data()), data);
  return true;
}
#endif

std::string FindCart(const std::string& given) {
  if (!given.empty()) return given;
  fs::path d(SDL_GetBasePath());
  for (int up = 0; up < 4 && !d.empty(); ++up, d = d.parent_path()) {
    for (const fs::path& p : {d / "VirtualLightMachine.jag", d / "game" / "VirtualLightMachine.jag"})
      if (fs::exists(p)) return p.string();
    if (d == d.parent_path()) break;
  }
  return {};
}

// The line-in: the music for the coming frame, 44.1 kHz stereo (vlmcheck's core takes it one pair per I2S word clock).
std::deque<int16_t> g_line;   // interleaved L R
float g_gain = 1.0f;
uint64_t g_line_taken = 0, g_line_short = 0;

#ifdef VLM_WITH_EMULATOR
int LineIn(int16_t* l, int16_t* r) {
  if (g_line.size() < 2) { ++g_line_short; return 0; }
  *l = g_line.front(); g_line.pop_front();
  *r = g_line.front(); g_line.pop_front();
  ++g_line_taken;
  return 1;
}
#endif

// Once a frame, before the core runs it: this frame's share of 44100 pairs a second (fraction carried).
void FeedLine(double fps) {
  static double carry = 0;
  const double want = 44100.0 / fps + carry;
  const int n = int(want);
  carry = want - n;
  static std::vector<int16_t> buf;
  buf.resize(size_t(n) * 2);
  music::PullStereo(buf.data(), size_t(n), 44100);
  for (int16_t s : buf)
    g_line.push_back(int16_t(std::clamp(int(float(s) * g_gain), -32768, 32767)));
  // never more than ~3 frames queued (the word clock and our frame clock drift apart)
  const size_t max = size_t(3 * 44100.0 / fps) * 2;
  while (g_line.size() > max) g_line.pop_front();
}

}  // namespace

int main(int argc, char** argv) {
  std::string cart_path, wav, userdata, music_file;
  // --showcase: the Lightshow - no pad or keys (the window is in the background, but SDL reads pads anyway), no effect
  // names, a random effect at once and random changes every 30 s.
  bool headless = false, from_launcher = false, showcase = false;
  bool plain_blit = true;   // --plain-blit=0: all blits on the accurate blitter (tests)
  bool show_fill = true;   // --showcase-fit=fill (the picture covers the window, its edges cut) | whole (4:3, bars)
  // --showcase-pos=X,Y: the Lightshow - the window made there (off-screen), hidden until placed, never focused, no
  // taskbar button (the launcher used to move it: a cross-process call that waited 300 ms on a program starting up)
  int show_x = INT_MIN, show_y = 0;
  int frames = -1, win_w = 0, win_h = 0;
  float test_aspect = 0;   // --aspect=W:H (tests)
  int menu_frame = -1, cry_test = -1, pic_logged = 0;
  bool pic_check = std::getenv("VLM_PICCHECK") != nullptr;
  uint64_t pic_frames = 0, pic_exact = 0, pic_late = 0;
  std::vector<Shot> shots, frameshots, ramdumps;
  std::vector<Press> presses;
  std::vector<std::pair<std::string, std::string>> sets;
  std::vector<std::pair<std::string, std::string>> core_opts;   // --core=key=value: a Virtual Jaguar option (tests)
  std::vector<std::pair<int, std::string>> cmds;   // --cmd=F:next|prev|bank+|bank-|random|auto
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto val = [&](const char* p) { return a.substr(std::strlen(p)); };
    auto frame_file = [&](const char* p) {
      const std::string v = val(p);
      return Shot{std::atoi(v.substr(0, v.find(':')).c_str()), fs::absolute(v.substr(v.find(':') + 1)).string()};
    };
    auto press = [&](const char* p, bool key) {
      auto v = val(p);
      auto c1 = v.find(':'), c2 = v.find(':', c1 + 1);
      const std::string name = v.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1);
      int b = key ? KeyByName(name) : BtnByName(name);
      if (b < 0) return false;
      presses.push_back({std::atoi(v.substr(0, c1).c_str()), b,
                         c2 == std::string::npos ? 6 : std::atoi(v.substr(c2 + 1).c_str()), key});
      return true;
    };
    if (a == "--headless") headless = true;
    else if (a == "--plain-blit=0") plain_blit = false;
    else if (a == "--from-launcher") from_launcher = true;
    else if (a == "--showcase") showcase = true;
    else if (a.rfind("--showcase-pos=", 0) == 0) std::sscanf(a.c_str() + 15, "%d,%d", &show_x, &show_y);
    else if (a.rfind("--showcase-fit=", 0) == 0) show_fill = a.substr(15) != "whole";
    else if (a.rfind("--show-pad=", 0) == 0) show_pad::Open(a.substr(11));   // the Lightshow's viewer
    else if (a.rfind("--engine=", 0) == 0) sets.push_back({"engine", a.substr(9)});
    else if (a.rfind("--aspect=", 0) == 0) {   // tests: widescreen at this aspect (W:H) headless
      float aw = 4, ah = 3;
      std::sscanf(a.c_str() + 9, "%f:%f", &aw, &ah);
      test_aspect = ah > 0 ? aw / ah : 0;
    }
#ifndef _WIN32
    else if (a.rfind("--show-frames=", 0) == 0) show_frames::Open(a.substr(14));
#endif
    else if (a.rfind("--frames=", 0) == 0) frames = std::atoi(val("--frames=").c_str());
    else if (a.rfind("--wav=", 0) == 0) wav = fs::absolute(val("--wav=")).string();
    else if (a.rfind("--music=", 0) == 0) music_file = fs::absolute(val("--music=")).string();
    else if (a.rfind("--userdata=", 0) == 0) userdata = val("--userdata=");
    else if (a.rfind("--winsize=", 0) == 0) std::sscanf(val("--winsize=").c_str(), "%dx%d", &win_w, &win_h);
    else if (a.rfind("--frameshot=", 0) == 0) frameshots.push_back(frame_file("--frameshot="));
    else if (a.rfind("--menu=", 0) == 0) menu_frame = std::atoi(a.c_str() + 7);   // tests: the menu open (all sections)
    else if (a.rfind("--shot=", 0) == 0) shots.push_back(frame_file("--shot="));
    else if (a.rfind("--ramdump=", 0) == 0) ramdumps.push_back(frame_file("--ramdump="));
    else if (a.rfind("--crytest=", 0) == 0) cry_test = std::atoi(a.c_str() + 10);
    else if (a.rfind("--press=", 0) == 0) { if (!press("--press=", false)) { std::fprintf(stderr, "bad %s\n", a.c_str()); return 1; } }
    else if (a.rfind("--key=", 0) == 0) { if (!press("--key=", true)) { std::fprintf(stderr, "bad %s\n", a.c_str()); return 1; } }
    else if (a.rfind("--cmd=", 0) == 0) {
      const std::string v = val("--cmd=");
      cmds.push_back({std::atoi(v.c_str()), v.substr(v.find(':') + 1)});
    } else if (a.rfind("--core=", 0) == 0) {
      const std::string v = val("--core=");
      const size_t eq = v.find('=');
      if (eq != std::string::npos) core_opts.push_back({v.substr(0, eq), v.substr(eq + 1)});
    } else if (a.rfind("--set=", 0) == 0) {
      const std::string v = val("--set=");
      const size_t eq = v.find('=');
      if (eq != std::string::npos) sets.push_back({v.substr(0, eq), v.substr(eq + 1)});
    } else if (a.rfind("--", 0) == 0) { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 1; }
    else cart_path = fs::absolute(a).string();
  }

  if (!SDL_Init(SDL_INIT_VIDEO | (headless ? 0 : SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  const fs::path base(SDL_GetBasePath());
  const fs::path udir = userdata.empty() ? UserDataDir(base) : fs::absolute(userdata);
  fs::create_directories(udir);
  if (from_launcher) runlog::Start(udir, "vlm");
  settings::SetDefaultText(kDefaults);
  settings::Load((udir / "vlm_settings.txt").string());
  if (showcase)   // (this run only)
    for (const auto& [k, v] : {std::pair<const char*, const char*>{"show_names", "0"}, {"fullscreen", "0"},
                               {"auto_fx", "30"}, {"auto_order", "random"}})
      settings::Set(k, v);
  for (auto& [k, v] : sets) settings::Set(k, v);
  volume::Init(udir, "vlm");
  vlm_menu::Install(from_launcher);

  cart_path = FindCart(cart_path);
  std::string err;
  std::vector<uint8_t> cart, core;
  if (!cart_path.empty()) {
    std::ifstream f(cart_path, std::ios::binary);
    std::vector<uint8_t> jag((std::istreambuf_iterator<char>(f)), {});
    vlm_cart::Info info;
    cart = vlm_cart::Build(jag, &info, &err);
    core = info.core;
    if (!cart.empty())
      std::fprintf(stderr, "vlm: core %u bytes from %s, audio entry $%06X\n", info.core_size, cart_path.c_str(),
                   info.audio_entry);
  } else {
    err = "Put VirtualLightMachine.jag next to the program.";
  }
  // The engine: ours (native) or, in vlmcheck.exe only, VLM on the emulated Jaguar.
#ifdef VLM_WITH_EMULATOR
  const bool native = settings::Str("engine", "native") != "emulated";
#else
  constexpr bool native = true;
#endif
  static vlm_engine::Engine engine;
  host::Frame native_frame;
  auto start_native = [&]() {
    const int last_bank = settings::Num("hidden_bank", 1) != 0 ? 9 : 8;
    return engine.Start(core, std::clamp(int(settings::Num("fx_bank", 0)), 0, last_bank),
                        std::clamp(int(settings::Num("fx_effect", 4)), 1, 9), &err);
  };
  bool loaded = false;
  if (native) {
    loaded = !cart.empty() && start_native();
  }
#ifdef VLM_WITH_EMULATOR
  else {
    host::SetOption("virtualjaguar_risc_idle_skip", "enabled");   // (speed: see vjHostPlainBlitFast above)
    vjHostPlainBlitFast = plain_blit ? 1 : 0;
    for (auto& [k, v] : core_opts) host::SetOption(k, v);
    loaded = !cart.empty() && host::LoadBytes(std::move(cart), cart_path, udir.string(), &err);
  }
#endif
  if (!loaded) {
    std::fprintf(stderr, "load: %s\n", err.c_str());
    if (!headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Virtual Light Machine", err.c_str(), nullptr);
    return 1;
  }
  if (native) std::fprintf(stderr, "loaded: the native engine\n");
  if (native && test_aspect > 0) engine.SetWide(SideFor(test_aspect));   // (tests: headless widescreen)
#ifdef VLM_WITH_EMULATOR
  if (!native) std::fprintf(stderr, "loaded: %.3f fps, %.0f Hz audio\n", host::Fps(), host::SampleRate());
  vjHostLineIn = LineIn;
  if (std::getenv("VLM_BLITCHECK") && !native) vlm_blitcheck::Install(core);
#endif
  // What VLM shows and has chosen, from either engine.
  auto picture = [&]() -> const host::Frame& {
#ifdef VLM_WITH_EMULATOR
    if (!native) return host::LastFrame();
#endif
    native_frame.width = unsigned(engine.Width()), native_frame.height = vlm_picture::kHeight;
    native_frame.pixels = engine.Picture();
    return native_frame;
  };
  auto current = [&]() {
#ifdef VLM_WITH_EMULATOR
    if (!native) return vlm_fx::Current();
#endif
    return vlm_fx::Choice{engine.Bank(), engine.Effect()};
  };
  auto select = [&](vlm_fx::Choice c) {
#ifdef VLM_WITH_EMULATOR
    if (!native) return vlm_fx::Select(c);
#endif
    engine.Select(c.bank, c.effect);
    return true;
  };
  if (!music_file.empty()) music::StartTestFile(music_file);
  else music::StartLoopback();

  auto scripted = [&](int f, vlm_menu::Commands& c) {
    for (auto& p : presses)
      if (f >= p.frame && f < p.frame + p.len) {
        if (p.key) c.jaguar.keypad |= uint16_t(1u << p.btn);
        else {
          c.jaguar.buttons |= uint16_t(1u << p.btn);
          if (p.btn != host::START && p.btn != host::SELECT) c.interact = true;   // (as the left stick / A B C)
        }
      }
    for (auto& [at, what] : cmds)
      if (at == f) {
        if (what == "next") c.effect_step = 1;
        else if (what == "prev") c.effect_step = -1;
        else if (what == "bank+") c.bank_step = 1;
        else if (what == "bank-") c.bank_step = -1;
        else if (what == "random") c.random = true;
        else if (what == "auto") c.toggle_auto = true;
        else if (what.rfind("wide=", 0) == 0 && native) engine.SetWide(std::atoi(what.c_str() + 5));   // (tests)
      }
  };
#ifdef VLM_WITH_EMULATOR
  const double fps = !native && host::Fps() > 0 ? host::Fps() : 60.0;
#else
  constexpr double fps = 60.0;
#endif

  // Effects: the player's steps, random, auto change (by time or every 32 beats); the last one chosen is kept in the
  // settings and comes back at the next start. A choice waits until VLM has taken the previous one.
  struct {
    bool have = false;
    vlm_fx::Choice want;
    double since_change = 0;
    int beats = 0;
    bool started = false;
  } fx;
  auto choose = [&](vlm_fx::Choice c) {
    fx.want = c;
    fx.have = true;
    fx.since_change = 0;
    fx.beats = 0;
  };
  bool show_held = false;   // the Lightshow's viewer holds us on air (show_pad Block::held): no auto change
  float trail_rx = 0, trail_ry = 0;   // the right stick for CRT++'s trails (the pad's, or the viewer's in the show)
  bool fx_moment = false;             // an effect was chosen: CRT++'s burst
  auto effects = [&](const vlm_menu::Commands& cmd, const music::Frame& mf, int frame, uint64_t now) {
    const bool hidden = settings::Num("hidden_bank", 1) != 0;
    const vlm_fx::Choice cur = fx.have ? fx.want : current();
    if (!fx.started && frame >= 30) {   // VLM is up: the last effect chosen (default: bank 1, effect 4 as "audio")
      fx.started = true;
      choose({std::clamp(int(settings::Num("fx_bank", 0)), 0, hidden ? 9 : 8),
              std::clamp(int(settings::Num("fx_effect", 4)), 1, 9)});
    }
    if (cmd.effect_step) choose(vlm_fx::Step(cur, cmd.effect_step, hidden));
    if (cmd.bank_step) choose(vlm_fx::StepBank(cur, cmd.bank_step, hidden));
    if (cmd.random) choose(vlm_fx::Random(cur));
    const std::string auto_fx = settings::Str("auto_fx", "60");
    if (cmd.toggle_auto) {
      const std::string next = auto_fx == "0" ? settings::Str("auto_fx_last", "60") : "0";
      if (auto_fx != "0") settings::Save("auto_fx_last", auto_fx);
      settings::Save("auto_fx", next);
      menu::Toast(next == "0" ? "Auto change: off" : "Auto change: on", now);
    }
    fx.since_change += 1.0 / fps;
    if (mf.beat) ++fx.beats;
    if (fx.started && !fx.have && auto_fx != "0" && !show_held) {
      const bool due = auto_fx == "beats" ? fx.beats >= 32 : fx.since_change >= std::atof(auto_fx.c_str());
      if (due && !mf.silent)
        choose(settings::Str("auto_order", "random") == "next" ? vlm_fx::Next(cur)   // (banks 1-8)
                                                               : vlm_fx::Random(cur));
    }
    if (fx.have && select(fx.want)) {
      fx.have = false;
      settings::Save("fx_bank", std::to_string(fx.want.bank));
      settings::Save("fx_effect", std::to_string(fx.want.effect));
      fx_moment = true;   // (CRT++: a burst of trail)
      if (settings::Num("show_names", 1) != 0) menu::Toast(vlm_fx::Name(fx.want), now);
      std::fprintf(stderr, "effect: %s\n", vlm_fx::Name(fx.want).c_str());
    }
  };

  // VLM mode (vlm_mode = VLM_MODE: the d-pad moves the interactor, A / B / C trigger the envelopes); VLM_VLMMODE=1
  // for tests.
  bool player_vlm_mode = false;
  auto vlm_mode_on = [&]() {
    if (native) engine.SetVlmMode();
#ifdef VLM_WITH_EMULATOR
    else jagMemSpace[0x1AE02A] = 0, jagMemSpace[0x1AE02B] = 1;   // (big-endian word)
#endif
  };
  auto step = [&](vlm_menu::Commands cmd, int frame, uint64_t now) {
    static const bool force_vlm_mode = std::getenv("VLM_VLMMODE") != nullptr;
    // The player's left stick / A / B / C: VLM mode from the first touch on (as the Jaguar's Option; not from the
    // start - VLM mode centres the interactor, which changes the effects' resting picture). Not before VLM is up.
    if (cmd.interact && frame >= 30 && !player_vlm_mode) {
      player_vlm_mode = true;
      if (!showcase) menu::Toast("VLM mode: the left stick steers the effect", now);
    }
    if ((force_vlm_mode && frame >= 30) || player_vlm_mode) vlm_mode_on();
    // The Lightshow's viewer (--show-pad): the right stick = the Jaguar d-pad - VLM's own interactor (vlm.s symadj:
    // it moves pixcon / piycon with inertia, px / py, which the interactive effects follow). symadj only does that
    // in VLM mode (vlm_mode $1AE02A = 1, "VLM controls active", the CD player's Option); we run in 0 (audio
    // control): VLM mode is set once the viewer's block is open.
    show_held = false;
    trail_rx = cmd.rx, trail_ry = cmd.ry;   // CRT++'s trails (below, crt.h Live)
    if (show_pad::Block sp; show_pad::Read(&sp)) {
      trail_rx = sp.rx, trail_ry = sp.ry;   // the viewer's stick: the interactor and the trails
      show_held = sp.held != 0;   // (held on air: no auto change)
      vlm_mode_on();
      if (sp.ry > 0.35f) cmd.jaguar.buttons |= uint16_t(1u << host::UP);
      if (sp.ry < -0.35f) cmd.jaguar.buttons |= uint16_t(1u << host::DOWN);
      if (sp.rx < -0.35f) cmd.jaguar.buttons |= uint16_t(1u << host::LEFT);
      if (sp.rx > 0.35f) cmd.jaguar.buttons |= uint16_t(1u << host::RIGHT);
    }
    g_gain = float(settings::Num("music_gain", 1.0));
    const music::Frame mf = music::Analyse(1.0 / fps);
    FeedLine(fps);
    effects(cmd, mf, frame, now);
    if (native) {   // this frame's music, then the frame
      static std::vector<int16_t> pairs;
      pairs.assign(g_line.begin(), g_line.end());
      g_line.clear();
      engine.Push(pairs.data(), pairs.size() / 2);
      const uint16_t b = cmd.jaguar.buttons;   // the RetroPad as the core maps it: A, B, Y = Jaguar A, B, C
      auto on = [&](int bit) { return (b >> bit & 1) != 0; };
      engine.SetPad((on(host::A) ? vlm_pad::kA : 0) | (on(host::B) ? vlm_pad::kB : 0) |
                    (on(host::Y) ? vlm_pad::kC : 0) | (on(host::UP) ? vlm_pad::kUp : 0) |
                    (on(host::DOWN) ? vlm_pad::kDown : 0) | (on(host::LEFT) ? vlm_pad::kLeft : 0) |
                    (on(host::RIGHT) ? vlm_pad::kRight : 0));
      std::string why;
      if (!engine.Frame(&why)) std::fprintf(stderr, "native: %s\n", why.c_str());
      if (std::getenv("VLM_DEBUG") && frame % 60 == 0) {
        vlm_machine::Machine& m = engine.Machine();
        std::fprintf(stderr, "f%d native: pixcon %08X piycon %08X px %08X py %08X mode %04X env a/b/c %04X %04X %04X\n",
                     frame, m.R32(0x199B98), m.R32(0x199BB4), m.R32(0x199BF4), m.R32(0x199BF0), m.R16(vlm_pad::kVlmMode),
                     m.R16(0x1E80C2), m.R16(0x1E80C0), m.R16(0x1E80BE));
      }
      return;
    }
#ifdef VLM_WITH_EMULATOR
    host::SetInput(0, cmd.jaguar);
    static const bool pad_check = std::getenv("VLM_PADCHECK") != nullptr;
    static std::vector<uint8_t> before;
    if (pad_check) before.assign(jagMemSpace, jagMemSpace + 0x200000);
    host::RunFrame();
    if (pad_check) {   // tests: our vertical blank (vlm_pad) on the RAM before the frame, against the core's 68K
      struct VecBus : vlm_params::Bus {
        std::vector<uint8_t>& r;
        explicit VecBus(std::vector<uint8_t>& v) : r(v) {}
        uint8_t R8(uint32_t a) override { return r[a & 0x1FFFFF]; }
        void W8(uint32_t a, uint8_t v) override { r[a & 0x1FFFFF] = v; }
      } bus(before);
      static uint64_t n = 0, exact = 0, skipped = 0, logged = 0;
      static uint32_t last_pad = 0;
      static uint64_t pad_early = 0, blank_drift = 0;
      auto r32 = [](uint32_t a) {
        return uint32_t(jagMemSpace[a]) << 24 | jagMemSpace[a + 1] << 16 | jagMemSpace[a + 2] << 8 | jagMemSpace[a + 3];
      };
      // (an effect load pending or made - action - skips symadj and copies the block anew)
      const uint32_t prev_pad = last_pad;
      last_pad = r32(0x1AE00C);
      if (frame < 40 || bus.R32(0x1AE524) || r32(0x1AE524) || std::memcmp(&before[0x1AE550], jagMemSpace + 0x1AE550, 24)) {
        ++skipped;
      } else {
        static std::vector<uint8_t> keep;
        keep = before;
        vlm_pad::Blank(bus, prev_pad);   // (the core: the frame before's reading)
        ++n;
        auto matches = [&]() {
          return !std::memcmp(&before[0x199B98], jagMemSpace + 0x199B98, 0x60) &&
                 !std::memcmp(&before[0x1E80BE], jagMemSpace + 0x1E80BE, 6);
        };
        bool same = matches();
        if (!same && prev_pad != last_pad) {   // the core took the new reading at this blank already?
          std::vector<uint8_t> tried = before;
          before = keep;
          vlm_pad::Blank(bus, last_pad);
          if (matches()) same = true, ++pad_early;
          else before = tried;
        }
        if (!same) {   // the emulator's frame held no blank, or two (its frame clock against the Jaguar's blanks)
          std::vector<uint8_t> tried = before;
          before = keep;
          if (matches()) {
            same = true, ++blank_drift;
          } else {
            vlm_pad::Blank(bus, prev_pad);
            vlm_pad::Blank(bus, last_pad);
            if (matches()) same = true, ++blank_drift;
            else before = tried;
          }
        }
        if (same) ++exact;
        else if (logged++ < 10) {
          std::fprintf(stderr, "padcheck: frame %d pad %08X mode %d differs:", frame, r32(0x1AE00C),
                       int(jagMemSpace[0x1AE02B]));
          for (uint32_t a = 0x199B98; a < 0x199BF8; a += 4)
            if (std::memcmp(&before[a], jagMemSpace + a, 4))
              std::fprintf(stderr, " $%06X ours %08X core %08X", a, bus.R32(a), r32(a));
          for (uint32_t a = 0x1E80BE; a < 0x1E80C4; a += 2)
            if (std::memcmp(&before[a], jagMemSpace + a, 2))
              std::fprintf(stderr, " $%06X ours %04X core %04X", a, bus.R16(a), r32(a) >> 16);
          std::fprintf(stderr, "\n");
        }
      }
      if (frame == frames - 1)
        std::fprintf(stderr,
                     "padcheck: %llu blanks, %llu exact (%llu with the pad read a blank early, %llu with no blank or "
                     "two in the emulator's frame), %llu skipped (effect loads)\n",
                     (unsigned long long)n, (unsigned long long)exact, (unsigned long long)pad_early,
                     (unsigned long long)blank_drift, (unsigned long long)skipped);
    }
#endif
  };

  if (headless) {
    if (frames < 0) frames = 1200;
    std::vector<int16_t> wav_samples;
    const uint64_t t0 = SDL_GetTicksNS();
    for (int f = 0; f < frames; ++f) {
      vlm_menu::Commands c;
      scripted(f, c);
      step(c, f, SDL_GetTicksNS());
      for (auto& s : shots)
        if (s.frame == f && !WriteBmp(s.path, picture())) std::fprintf(stderr, "shot %s failed\n", s.path.c_str());
#ifdef VLM_WITH_EMULATOR
      auto& au = host::Audio();
      if (!wav.empty()) wav_samples.insert(wav_samples.end(), au.begin(), au.end());
      au.clear();
      if (pic_check && !native) {   // tests: our picture (vlm_picture) of the RAM after the frame before, against the core's
        static std::vector<uint8_t> prev;
        const host::Frame& lf = host::LastFrame();
        if (!prev.empty() && lf.width == vlm_picture::kWidth && lf.height == vlm_picture::kHeight) {
          struct SnapBus : vlm_params::Bus {
            std::vector<uint8_t>& r;
            explicit SnapBus(std::vector<uint8_t>& v) : r(v) {}
            uint8_t R8(uint32_t a) override {
              a &= 0xFFFFFF;
              return a < 0x200000 ? r[a] : (a >= 0xF03000 && a < 0xF04000) ? r[0x200000 + a - 0xF03000] : 0;
            }
            void W8(uint32_t, uint8_t) override {}
          } bus(prev);
          static vlm_picture::Display d;
          d.Blank(bus);
          static uint16_t clut_before = 0;     // the palette as this picture's vertical blank set it (the RAM's
          d.shown.logo_colour = clut_before;   // clut_sha is already taken and cleared by the core's 68K)
          clut_before = TOMReadWord(0xF00482, 0);
          static std::vector<uint32_t> ours(vlm_picture::kWidth * vlm_picture::kHeight);
          d.Render(bus, ours.data());
          uint64_t bad = 0;
          for (size_t i = 0; i < ours.size(); ++i) bad += (ours[i] & 0xFFFFFF) != (lf.pixels[i] & 0xFFFFFF);
          ++pic_frames;
          if (bad) {   // the core still showing the other screen (a frame that took more than one blank)?
            static std::vector<uint32_t> other(ours.size());
            d.Render(bus, other.data(), bus.R32(0xF03F40));
            bool same = true;
            for (size_t i = 0; i < other.size() && same; ++i) same = (other[i] & 0xFFFFFF) == (lf.pixels[i] & 0xFFFFFF);
            if (same) {
              ++pic_late;
              bad = 0;

            }
          }
          if (!bad) ++pic_exact;
          else if (pic_logged++ < 12) {
            size_t first = 0;
            while ((ours[first] & 0xFFFFFF) == (lf.pixels[first] & 0xFFFFFF)) ++first;
            std::fprintf(stderr,
                         "piccheck: frame %d: %llu pixels differ, first (%d, %d) ours %06X core %06X; skale %u logo "
                         "mode %04X at %u,%u colour %04X\n",
                         f, (unsigned long long)bad, int(first % vlm_picture::kWidth), int(first / vlm_picture::kWidth),
                         (unsigned)(ours[first] & 0xFFFFFF), (unsigned)(lf.pixels[first] & 0xFFFFFF),
                         (unsigned)d.shown.skale, (unsigned)d.shown.logo_mode, (unsigned)d.shown.logo_x,
                         (unsigned)d.shown.logo_y, (unsigned)d.shown.logo_colour);
            std::fprintf(stderr, "piccheck:   beastie 0:");
            for (uint32_t o = 0; o < 32; o += 2) std::fprintf(stderr, " %04X", (unsigned)bus.R16(0x1AE048 + o));
            std::fprintf(stderr, "  skale now %u\n", (unsigned)bus.R16(0x1AF06C));
          }
        }
        prev.assign(jagMemSpace, jagMemSpace + 0x200000);
        for (uint32_t a = 0xF03000; a < 0xF04000; ++a) prev.push_back(GPUReadByte(a, 0));
      }
      if (f == cry_test)   // tests: every CRY value, one per shown pixel from (24, 69), into both screens
        for (uint32_t scr : {0x100000u, 0x148000u})
          for (uint32_t i = 0; i < 65536; ++i) {
            const uint32_t a = scr + ((69 + i / 326) * 384 + 24 + i % 326) * 2;
            jagMemSpace[a] = uint8_t(i >> 8), jagMemSpace[a + 1] = uint8_t(i);
          }
      for (auto& s : ramdumps)   // tests: main RAM (2 MB) after frame F (the native VLM's picture checks)
        if (s.frame == f)
          if (FILE* o = std::fopen(s.path.c_str(), "wb")) {
            std::fwrite(jagMemSpace, 1, 0x200000, o);
            std::fclose(o);
          }
      if (std::getenv("VLM_DEBUG") && f % 60 == 0 && !native) {
        const vlm_fx::Choice c = vlm_fx::Current();
        // (the interactor: vlm.s pixcon / piycon, moved by the d-pad)
        auto r32 = [](uint32_t a) {
          return uint32_t(jagMemSpace[a]) << 24 | jagMemSpace[a + 1] << 16 | jagMemSpace[a + 2] << 8 | jagMemSpace[a + 3];
        };
        std::fprintf(stderr, "f%d pc=%06X gpu pc=%06X dsp pc=%06X; %s; pixcon %08X piycon %08X pad_now %08X mode %04X\n",
                     f, m68k_get_reg(nullptr, 16) & 0xFFFFFF, GPUGetPC(), DSPGetPC(), vlm_fx::Name(c).c_str(),
                     r32(0x199B98), r32(0x199BB4), r32(0x1AE00C), r32(0x1AE02A) >> 16);
      }
#endif
      if ((f + 1) % 600 == 0)
        std::fprintf(stderr, "frame %d: %.1f s, picture %ux%u, line-in %llu pairs taken, %llu short\n", f + 1,
                     (SDL_GetTicksNS() - t0) / 1e9, picture().width, picture().height,
                     (unsigned long long)g_line_taken, (unsigned long long)g_line_short);
    }
#ifdef VLM_WITH_EMULATOR
    if (!wav.empty()) WriteWav(wav, wav_samples, uint32_t(host::SampleRate()));
    if (std::getenv("VLM_BLITCHECK")) vlm_blitcheck::Report();
    if (pic_check)
      std::fprintf(stderr, "piccheck: %llu pictures, %llu exact (%llu of them the other screen: the core a blank late)\n", (unsigned long long)pic_frames,
                   (unsigned long long)pic_exact, (unsigned long long)pic_late);
    if (!native) host::Unload();
#endif
    SDL_Quit();
    return 0;
  }

  SDL_Window* win = SDL_CreateWindow("Virtual Light Machine", win_w > 0 ? win_w : 1280, win_h > 0 ? win_h : 960,
                                     SDL_WINDOW_RESIZABLE | (win_w > 0 ? 0 : SDL_WINDOW_HIGH_PIXEL_DENSITY) | (show_x != INT_MIN ? SDL_WINDOW_HIDDEN | SDL_WINDOW_NOT_FOCUSABLE | LS_SHOWCASE_WINDOW_EXTRA : 0));
  if (win && show_x != INT_MIN) {   // the Lightshow: off-screen from the start (the launcher never moves it)
    // a tool window (no taskbar button), set while hidden, in our own process - not SDL's UTILITY flag: that makes
    // an owned window (a hidden parent), which the launcher's search for our window passes over
#ifdef _WIN32
    if (HWND h = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(win),
                                                         SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)))
      SetWindowLongPtrW(h, GWL_EXSTYLE, (GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW);
#endif
    SDL_SetWindowPosition(win, show_x, show_y);
    SDL_ShowWindow(win);
  }
  SDL_Renderer* ren = win ? crt::CreateRenderer(win) : nullptr;
  if (!ren) { std::fprintf(stderr, "window: %s\n", SDL_GetError()); return 1; }
  crt::SetModeDefault(2, 2);   // a light synth: CRT++ (trails, glow) unless chosen otherwise
  if (!crt::Init(ren)) std::fprintf(stderr, "crt: unavailable on renderer %s\n", SDL_GetRendererName(ren));
  if (settings::Num("fullscreen", 1) != 0 && win_w <= 0) SDL_SetWindowFullscreen(win, true);
  SDL_SetRenderVSync(ren, settings::Num("vsync", 1) != 0 ? 1 : 0);
  SDL_HideCursor();
  SDL_Texture* tex = nullptr;
  SDL_Texture* crt_scene = nullptr;
  unsigned tw = 0, th = 0;
  SDL_Gamepad* pad = nullptr;
  bool running = true, prev_back = false;
  uint32_t prev_held = 0;
  const double frame_ns = 1e9 / fps;
  uint64_t next = SDL_GetTicksNS();
  int frame = 0;
  if (!music::Active()) menu::Toast("Can't listen to the PC's sound (WASAPI loopback)", SDL_GetTicksNS());
  auto set_fullscreen = [&](bool on) {
    SDL_SetWindowFullscreen(win, on);
    settings::Save("fullscreen", on ? "1" : "0");
  };
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      else if (showcase && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_GAMEPAD_ADDED)) continue;   // (no input)
      else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_ESCAPE && !menu::IsOpen()) menu::Open();
      else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11 && !e.key.repeat)
        set_fullscreen(!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
      else if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) SDL_HideCursor();
      else if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) SDL_ShowCursor();
      else if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad) pad = SDL_OpenGamepad(e.gdevice.which);
      else if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad && SDL_GetGamepadID(pad) == e.gdevice.which) {
        SDL_CloseGamepad(pad);
        pad = nullptr;
      }
    }
    const uint64_t now = SDL_GetTicksNS();
    {
      const bool back = pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK);
      const uint32_t held = controls::Held(pad), pressed = held & ~prev_held;
      prev_held = held;
      if (!menu::IsOpen() && back && !prev_back) menu::Open();
      prev_back = back;
      if (menu::IsOpen()) {
        menu::Nav nav = menu::ReadNav(pad, SDL_GetKeyboardState(nullptr));
        for (int b = 0; b < controls::kButtonCount; ++b)
          if (pressed >> b & 1) { nav.new_button = b; break; }
        switch (menu::Update(nav, now)) {
          case menu::kQuit: running = false; break;
          case menu::kToggleFullscreen: set_fullscreen(!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN)); break;
          case vlm_menu::kReset:
            player_vlm_mode = false;   // (a restart: audio control again)
            if (native) start_native();
#ifdef VLM_WITH_EMULATOR
            else host::Reset();
#endif
            menu::Toast("Restarting the light machine", now);
            break;
          default: break;
        }
        next = now;
      }
    }
    // VLM keeps listening while the menu is open (it is a light show, not a game): frames run on.
    int todo = 0;
    while (now >= next && todo < 4) { next += uint64_t(frame_ns); ++todo; }
    if (now > next + uint64_t(frame_ns * 8)) next = now;
    for (int k = 0; k < todo; ++k) {
      vlm_menu::Commands c;
      if (!menu::IsOpen()) c = vlm_menu::Read(pad, showcase ? nullptr : SDL_GetKeyboardState(nullptr), now);
      if (showcase && frame == 30) c.random = true;   // a random effect to start with
      scripted(frame, c);
      step(c, frame, now);
#ifdef VLM_WITH_EMULATOR
      host::Audio().clear();   // VLM passes the line-in through: the PC already plays the music
#endif
      ++frame;
      if (frame == menu_frame) menu::Open(true);
      if (frames >= 0 && frame >= frames) running = false;
    }
    const host::Frame& f = picture();
    if (f.width) {
      if (!tex || tw != f.width || th != f.height) {
        if (tex) SDL_DestroyTexture(tex);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, int(f.width), int(f.height));
        tw = f.width;
        th = f.height;
      }
      SDL_UpdateTexture(tex, nullptr, f.pixels.data(), int(f.width * 4));
      SDL_SetTextureScaleMode(tex, settings::Str("picture_filter", "smooth") == "sharp" ? SDL_SCALEMODE_NEAREST
                                                                                         : SDL_SCALEMODE_LINEAR);
    }
    int ww = 0, wh = 0;
    SDL_GetRenderOutputSize(ren, &ww, &wh);
    if (native && wh > 0) {   // widescreen: VLM's canvas as wide as the window (applied for the next frame)
      const int want = settings::Num("widescreen", 1) != 0 ? SideFor(float(ww) / float(wh)) : 0;
      if (want != engine.Side()) engine.SetWide(want);
    }
    // 4:3 picture, as big as fits; the Lightshow's fill: as big as covers the window (the edges cut)
    // (the picture's own aspect: 4:3 at 326 columns; widescreen more)
    const float aspect = f.width ? float(f.width) * kPixelAspect / float(f.height) : 4.f / 3.f;
    float h = float(wh), w = h * aspect;
    if (showcase && show_fill ? w < ww : w > ww) { w = float(ww); h = w / aspect; }
    const SDL_FRect view{(ww - w) / 2, (wh - h) / 2, w, h};
    crt::LoadSettings();
    // CRT++ played by the VLM (crt.h Live): the right stick pushes the trails (right: colours turn, left: long
    // trails, up: surge outward, down: spiral in), a new effect bursts, their tint follows the colours drawn. The
    // trails stay centred (VLM has no light of its own to follow).
    if (crt::Mode() == 2 && f.width) {
      crt::Live live;
      live.on = true;
      auto past = [](float v) { return std::clamp((std::fabs(v) - 0.15f) / 0.85f, 0.0f, 1.0f); };
      live.push[0] = trail_rx > 0 ? past(trail_rx) : 0, live.push[1] = trail_rx < 0 ? past(trail_rx) : 0;
      live.push[2] = trail_ry > 0 ? past(trail_ry) : 0, live.push[3] = trail_ry < 0 ? past(trail_ry) : 0;
      live.moment = fx_moment;
      fx_moment = false;
      crt::SetLive(live);
      crt::FeedColours(f.pixels.data(), int(f.width), 0, 0, int(f.width), int(f.height));
    }
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    if (tex) {
      if (crt::Mode() > 0) crt::DrawPicture(ren, tex, view, float(tw), float(th));
      else SDL_RenderTexture(ren, tex, nullptr, &view);
    }
    if (menu::Shown()) menu::Draw(ren, ww, wh);
    if (!showcase) menu::DrawToast(ren, ww, wh, SDL_GetTicksNS());   // (the Lightshow: the picture only)
    for (auto& s : frameshots)
      if (s.frame >= 0 && frame > s.frame) {
        if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) {
          SDL_SaveBMP(sf, s.path.c_str());
          SDL_DestroySurface(sf);
        }
        s.frame = -1;
        if (std::all_of(frameshots.begin(), frameshots.end(), [](const Shot& x) { return x.frame < 0; })) running = false;
      }
#ifndef _WIN32
    show_frames::Publish(ren);   // (the macOS Lightshow: none without --show-frames)
#endif
    SDL_RenderPresent(ren);
  }
  if (tex) SDL_DestroyTexture(tex);
  if (crt_scene) SDL_DestroyTexture(crt_scene);
#ifdef VLM_WITH_EMULATOR
  if (!native) host::Unload();
#endif
  crt::Shutdown();
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
