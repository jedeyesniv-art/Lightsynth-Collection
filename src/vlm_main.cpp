// vlm_main.cpp - Jeff Minter's Virtual Light Machine (Atari Jaguar CD, 1995) on PC, listening to whatever the PC plays.
//
// The Virtual Jaguar core (third_party/virtualjaguar, branch llamasoft-vlm) runs the VLM core taken out of
// VirtualLightMachine.jag (vlm_cart.h: started straight in its audio-reactive mode, no CD player front end). The music
// reaches VLM's own DSP analysis (Ian's FFT, vlm/ians.s) through the I2S port, where the Jaguar CD drive delivered
// the CD's audio: the core hook vjHostLineIn hands it the PC's output (music.h: WASAPI loopback), 44.1 kHz stereo.
//
//   vlm.exe [VirtualLightMachine.jag]     (found next to the program, in game\, or up the tree)
//   --headless --frames=N                 run N frames without a window (tests; default 1200)
//   --shot=F:<file.bmp>                   save the picture after frame F (repeatable)
//   --press=F:<btn>[:len]                 hold a pad button from frame F (b, a, y = Jaguar B / A / C, start = Option,
//                                         select = Pause, up / down / left / right; default 6 frames)
//   --key=F:<k>[:len]                     hold a keypad key from frame F (0-9, * or #)
//   --cmd=F:<what>                        at frame F: next, prev, bank+, bank-, random, auto (effects; tests)
//   --music=<file>                        listen to this file instead of the PC (decoded, fed at the game's pace)
//   --wav=<file.wav>                      the core's own audio output (headless)
//   --set=key=value                       a setting for this run (not saved)
//   --userdata=<dir>                      save folder (default userdata next to the program)
//   --winsize=WxH / --frameshot=F:<bmp>   a window of this size / save the window after frame F, then quit (tests)
//   --menu=F                              open the menu (every section) at frame F (tests)
//   --core=key=value                      a Virtual Jaguar core option (tests; e.g. virtualjaguar_risc_idle_skip=disabled)
//   --plain-blit=0                        every blit on the accurate blitter (tests: see kSpeed below)
//   --from-launcher                      started by the collection's launcher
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
#include "host.h"
#include "menu.h"
#include "music.h"
#include "runlog.h"
#include "settings.h"
#include "vlm_cart.h"
#include "vlm_fx.h"
#include "vlm_menu.h"
#include "show_pad.h"
#include "volume.h"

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
extern "C" uint8_t jagMemSpace[];   // (tests: VLM_DEBUG reads the interactor)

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

// The line-in: the music for the coming frame, 44.1 kHz stereo, taken by the core one pair per I2S word clock.
std::deque<int16_t> g_line;   // interleaved L R
float g_gain = 1.0f;
uint64_t g_line_taken = 0, g_line_short = 0;

int LineIn(int16_t* l, int16_t* r) {
  if (g_line.size() < 2) { ++g_line_short; return 0; }
  *l = g_line.front(); g_line.pop_front();
  *r = g_line.front(); g_line.pop_front();
  ++g_line_taken;
  return 1;
}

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
  int menu_frame = -1;
  std::vector<Shot> shots, frameshots;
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
  const fs::path udir = userdata.empty() ? base / "userdata" : fs::absolute(userdata);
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
  std::vector<uint8_t> cart;
  if (!cart_path.empty()) {
    std::ifstream f(cart_path, std::ios::binary);
    std::vector<uint8_t> jag((std::istreambuf_iterator<char>(f)), {});
    vlm_cart::Info info;
    cart = vlm_cart::Build(jag, &info, &err);
    if (!cart.empty())
      std::fprintf(stderr, "vlm: core %u bytes from %s, audio entry $%06X\n", info.core_size, cart_path.c_str(),
                   info.audio_entry);
  } else {
    err = "Put VirtualLightMachine.jag next to the program.";
  }
  host::SetOption("virtualjaguar_risc_idle_skip", "enabled");   // (speed: see vjHostPlainBlitFast above)
  vjHostPlainBlitFast = plain_blit ? 1 : 0;
  for (auto& [k, v] : core_opts) host::SetOption(k, v);
  if (cart.empty() || !host::LoadBytes(std::move(cart), cart_path, udir.string(), &err)) {
    std::fprintf(stderr, "load: %s\n", err.c_str());
    if (!headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Virtual Light Machine", err.c_str(), nullptr);
    return 1;
  }
  std::fprintf(stderr, "loaded: %.3f fps, %.0f Hz audio\n", host::Fps(), host::SampleRate());
  vjHostLineIn = LineIn;
  if (!music_file.empty()) music::StartTestFile(music_file);
  else music::StartLoopback();

  auto scripted = [&](int f, vlm_menu::Commands& c) {
    for (auto& p : presses)
      if (f >= p.frame && f < p.frame + p.len) {
        if (p.key) c.jaguar.keypad |= uint16_t(1u << p.btn);
        else c.jaguar.buttons |= uint16_t(1u << p.btn);
      }
    for (auto& [at, what] : cmds)
      if (at == f) {
        if (what == "next") c.effect_step = 1;
        else if (what == "prev") c.effect_step = -1;
        else if (what == "bank+") c.bank_step = 1;
        else if (what == "bank-") c.bank_step = -1;
        else if (what == "random") c.random = true;
        else if (what == "auto") c.toggle_auto = true;
      }
  };
  const double fps = host::Fps() > 0 ? host::Fps() : 60.0;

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
    const vlm_fx::Choice cur = fx.have ? fx.want : vlm_fx::Current();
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
    if (fx.have && vlm_fx::Select(fx.want)) {
      fx.have = false;
      settings::Save("fx_bank", std::to_string(fx.want.bank));
      settings::Save("fx_effect", std::to_string(fx.want.effect));
      fx_moment = true;   // (CRT++: a burst of trail)
      if (settings::Num("show_names", 1) != 0) menu::Toast(vlm_fx::Name(fx.want), now);
      std::fprintf(stderr, "effect: %s\n", vlm_fx::Name(fx.want).c_str());
    }
  };

  auto step = [&](vlm_menu::Commands cmd, int frame, uint64_t now) {
    // The Lightshow's viewer (--show-pad): the right stick = the Jaguar d-pad - VLM's own interactor (vlm.s symadj:
    // it moves pixcon / piycon with inertia, px / py, which the interactive effects follow). symadj only does that
    // in VLM mode (vlm_mode $1AE02A = 1, "VLM controls active", the CD player's Option); we run in 0 (audio
    // control): VLM mode is set once the viewer's block is open.
    show_held = false;
    trail_rx = cmd.rx, trail_ry = cmd.ry;   // CRT++'s trails (below, crt.h Live)
    if (show_pad::Block sp; show_pad::Read(&sp)) {
      trail_rx = sp.rx, trail_ry = sp.ry;   // the viewer's stick: the interactor and the trails
      show_held = sp.held != 0;   // (held on air: no auto change)
      jagMemSpace[0x1AE02A] = 0, jagMemSpace[0x1AE02B] = 1;   // vlm_mode = VLM_MODE (big-endian word)
      if (sp.ry > 0.35f) cmd.jaguar.buttons |= uint16_t(1u << host::UP);
      if (sp.ry < -0.35f) cmd.jaguar.buttons |= uint16_t(1u << host::DOWN);
      if (sp.rx < -0.35f) cmd.jaguar.buttons |= uint16_t(1u << host::LEFT);
      if (sp.rx > 0.35f) cmd.jaguar.buttons |= uint16_t(1u << host::RIGHT);
    }
    g_gain = float(settings::Num("music_gain", 1.0));
    const music::Frame mf = music::Analyse(1.0 / fps);
    FeedLine(fps);
    effects(cmd, mf, frame, now);
    host::SetInput(0, cmd.jaguar);
    host::RunFrame();
  };

  if (headless) {
    if (frames < 0) frames = 1200;
    std::vector<int16_t> wav_samples;
    const uint64_t t0 = SDL_GetTicksNS();
    for (int f = 0; f < frames; ++f) {
      vlm_menu::Commands c;
      scripted(f, c);
      step(c, f, SDL_GetTicksNS());
      auto& au = host::Audio();
      if (!wav.empty()) wav_samples.insert(wav_samples.end(), au.begin(), au.end());
      au.clear();
      for (auto& s : shots)
        if (s.frame == f && !WriteBmp(s.path, host::LastFrame())) std::fprintf(stderr, "shot %s failed\n", s.path.c_str());
      if (std::getenv("VLM_DEBUG") && f % 60 == 0) {
        const vlm_fx::Choice c = vlm_fx::Current();
        // (the interactor: vlm.s pixcon / piycon, moved by the d-pad)
        auto r32 = [](uint32_t a) {
          return uint32_t(jagMemSpace[a]) << 24 | jagMemSpace[a + 1] << 16 | jagMemSpace[a + 2] << 8 | jagMemSpace[a + 3];
        };
        std::fprintf(stderr, "f%d pc=%06X gpu pc=%06X dsp pc=%06X; %s; pixcon %08X piycon %08X pad_now %08X mode %04X\n",
                     f, m68k_get_reg(nullptr, 16) & 0xFFFFFF, GPUGetPC(), DSPGetPC(), vlm_fx::Name(c).c_str(),
                     r32(0x199B98), r32(0x199BB4), r32(0x1AE00C), r32(0x1AE02A) >> 16);
      }
      if ((f + 1) % 600 == 0)
        std::fprintf(stderr, "frame %d: %.1f s, picture %ux%u, line-in %llu pairs taken, %llu short\n", f + 1,
                     (SDL_GetTicksNS() - t0) / 1e9, host::LastFrame().width, host::LastFrame().height,
                     (unsigned long long)g_line_taken, (unsigned long long)g_line_short);
    }
    if (!wav.empty()) WriteWav(wav, wav_samples, uint32_t(host::SampleRate()));
    host::Unload();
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
          case vlm_menu::kReset: host::Reset(); menu::Toast("Restarting the light machine", now); break;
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
      host::Audio().clear();   // VLM passes the line-in through: the PC already plays the music
      ++frame;
      if (frame == menu_frame) menu::Open(true);
      if (frames >= 0 && frame >= frames) running = false;
    }
    const host::Frame& f = host::LastFrame();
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
    // 4:3 picture, as big as fits; the Lightshow's fill: as big as covers the window (the edges cut)
    float h = float(wh), w = h * 4.f / 3.f;
    if (showcase && show_fill ? w < ww : w > ww) { w = float(ww); h = w * 3.f / 4.f; }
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
  host::Unload();
  crt::Shutdown();
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
