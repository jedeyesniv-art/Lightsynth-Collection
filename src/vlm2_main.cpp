// vlm2.exe: VLM-2 (Nuon, 2000) running natively (src/vlm2_engine) on the PC's music. Its data: vlm2.dat (the RCA's of
// 2002, shipped), or a player's firmware (the Samsung DVD-N501's update: the zip as downloaded, or the NUON.CD in it):
// --firmware=<file>, else next to the exe, in game\, or Private\VLM2\ up the tree. The setting player picks.
// Settings: userdata\vlm2_settings.txt, the menu (Esc / Back; src/vlm2_menu): auto change (off / VLM-2's own on the
// music / a timer, 10 s steps), beat detection, the remaster (off = as the Nuon: 176 x 120, 20 a second, 4:3) and,
// remastered, the resolution, widescreen, 60 / 20 a second, soft / sharp trails. Controls: vlm2_menu.h; also F 60 /
// 20 a second, W widescreen, D trails, F11 fullscreen.
// Remastered (src/vlm2_hd): the picture drawn at the window's size (or the resolution set; capped at 2160 rows on
// the GPU, 1080 on the CPU), on the GPU (src/vlm2_gpu, through SDL's GPU renderer's device) when it can, else on the
// CPU (--hd-cpu); 60 a second = previews between the N501's frames, which stay as they are.
// Options: --userdata=<dir>, --from-launcher, --set=key=value (this run only), --effect=E, --music=<file> (tests: a
// file instead of the PC's sound). Window tests: --winsize=WxH (windowed), --menu=F (the menu open, every section, at
// shown frame F), --frameshot=F:<bmp> (the window after shown frame F, then quit).
// Headless tests (no settings): --headless --frames=N --music=<file> --effect=E --shot=F:<bmp> (F = frame, 20 a
// second) [--hd=WxH: the shots at that size; --fps=20; --hd-cpu].
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>  // (the Lightshow: our window as a tool window)
#endif

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <string>
#include <vector>

#ifndef _WIN32
#include "show_frames.h"   // (the macOS Lightshow: our frames to the launcher)
#endif
#include "platform.h"
#include "controls.h"
#include "menu.h"
#include "music.h"
#include "runlog.h"
#include "settings.h"
#include "user_data.h"
#include "show_pad.h"
#include "vlm2_engine.h"
#include "vlm2_firmware.h"
#include "vlm2_hd.h"
#include "shader_code.h"
#include "vlm2_menu.h"
#include "vlm2_state.h"

namespace fs = std::filesystem;

namespace {

const char* kDefaults = R"(# VLM-2 settings (the menu: Esc / Back).

# 1 = start fullscreen (F11 toggles and saves it).
fullscreen = 1
# 1 = wait for the display when presenting (no tearing).
vsync = 1
# Auto change: off, music (VLM-2's own, on the music's power) or timer (every auto_seconds, 10 s steps).
auto_change = off
auto_seconds = 60
# What the timer picks: random or next.
auto_order = random
# Beat detection, as the N501 remote's RAQ button: 0 off, 1 RAQ 1, 2 RAQ 2.
beat_detect = 2
# whose VLM-2: rca (2002, the newest) or n501 (Samsung's, 2000: needs its firmware, nuon.zip); from the next start
player = rca
# the RCA's frames a second: 20 (as it starts) or 30 (its hidden L + R and the stick); effects step once a frame
speed = 20
# 1 = with the music's own auto change, quiet music picks among the quiet effects (as the RCA); 0 = any
quiet_picks = 1
# what the ten llama effects draw (the RCA's firmware only): 0 one at random, 1 the llama, 4 - 19 its other shapes
shape = 0
# 1 = remastered (high resolution, 60 a second, widescreen); 0 = as the player (the N501 176 x 120, the RCA 352 x 240; 20 a second, 4:3).
remaster = 1
# Remastered: the picture's rows (auto = the window's; lower for slower PCs), widescreen 1 / 0, smooth 1 = 60
# pictures a second / 0 = 20, softening 1 = trails soft as the N501's / 0 = sharp.
resolution = auto
widescreen = 1
smooth = 1
softening = 1
# nearest = no bilinear filter in what is fed back from picture to picture (a look of its own); smooth = as the player
feedback_filter = smooth
# Picture scaling to the window: smooth (bilinear) or sharp (nearest pixel).
picture_filter = smooth
# easier on the eyes (vlm2_tone.h), in hundredths: how much colour and light, how dark the corners
colour = 100
brightness = 100
vignette = 0
)";

bool Arg(const char* a, const char* name, std::string& v) {
  const size_t n = strlen(name);
  if (strncmp(a, name, n)) return false;
  if (a[n] == '=') { v = a + n + 1; return true; }
  if (!a[n]) { v.clear(); return true; }
  return false;
}

fs::path ExeDir() {
  const char* b = SDL_GetBasePath();
  return b ? fs::u8path(b) : fs::current_path();
}

// vlm2.dat (the RCA's VLM-2 of 2002, shipped) or a whole firmware; n501: the Samsung's alone (the setting player).
fs::path FindFirmware(bool n501 = false) {
  const std::vector<const char*> names = n501 ? std::vector<const char*>{"nuon.zip", "NUON.CD", "nuon.bin"}
                                              : std::vector<const char*>{"vlm2.dat", "vlm2.bin", "nuon.zip", "NUON.CD", "nuon.bin"};
  const fs::path exe = ExeDir();
  for (const fs::path& d : {exe, exe / "game", UserDataDir(exe) / "game"})
    for (const char* n : names)
      if (fs::exists(d / n)) return d / n;
  // any other zip / .cd beside it (a browser's "nuon (1).zip", another name): the first that holds the firmware
  for (const fs::path& d : {exe, exe / "game", UserDataDir(exe) / "game"}) {
    std::error_code ec;
    for (auto& e : fs::directory_iterator(d, ec)) {
      std::string ext = e.path().extension().string();
      for (char& c : ext) c = char(tolower(c));
      if (ext != ".zip" && ext != ".cd") continue;
      if (fs::file_size(e.path(), ec) > 64u << 20) continue;
      vlm2::Firmware fw;
      std::string err;
      if (vlm2::LoadFirmware(e.path(), fw, err) && !(n501 && fw.newer)) return e.path();
    }
  }
  for (fs::path d = exe; !d.empty(); d = d.parent_path()) {
    for (const char* n : names)
      if (fs::exists(d / "Private" / "VLM2" / n)) return d / "Private" / "VLM2" / n;
    if (d == d.parent_path()) break;
  }
  return {};
}

void SaveBmp(const fs::path& path, const uint8_t* rgb, int w, int h) {
  SDL_Surface* s = SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGB24, const_cast<uint8_t*>(rgb), w * 3);
  if (s) { SDL_SaveBMP(s, reinterpret_cast<const char*>(path.u8string().c_str())); SDL_DestroySurface(s); }
}

// The picture as the settings ask for it.
struct Look {
  bool remaster = true, wide = true, smooth = true, soft = true, sharp_scale = false, nearest = false;
  vlm2::Tone tone;
  int rows = 0;  // 0 = the window's
  bool operator==(const Look&) const = default;
};
Look ReadLook() {
  Look l;
  l.remaster = settings::Num("remaster", 1) != 0;
  l.wide = settings::Num("widescreen", 1) != 0;
  l.smooth = settings::Num("smooth", 1) != 0;
  l.soft = settings::Num("softening", 1) != 0;
  l.nearest = settings::Str("feedback_filter", "smooth") == "nearest";
  l.tone = {float(std::clamp(settings::Num("colour", 100), 0.0, 100.0) / 100),
            float(std::clamp(settings::Num("brightness", 100), 20.0, 100.0) / 100),
            float(std::clamp(settings::Num("vignette", 0), 0.0, 100.0) / 100)};
  l.sharp_scale = settings::Str("picture_filter", "smooth") == "sharp";
  const std::string r = settings::Str("resolution", "auto");
  l.rows = r == "auto" ? 0 : std::clamp(atoi(r.c_str()), 120, 4320);
  return l;
}

}  // namespace

int main(int argc, char** argv) {
  std::string firmware, music_file, userdata, v;
  bool headless = false, from_launcher = false;
  int frames = -1, effect = -1, hd_w = 0, hd_h = 0, win_w = 0, win_h = 0, menu_frame = -1;
  bool hd_cpu = false;
  int hd_steps = 3;  // headless: 3 = 60 pictures a second, 1 = the N501's 20
  // --showcase: the Lightshow - no pad, keys, menu or text; a random effect at once, a new one every 30 s, the
  // remaster on. --showcase-pos=X,Y: the window made there (off-screen), hidden until placed, never focused, no
  // taskbar button (as the VLM's). --show-pad=<name>: the viewer's right stick = VLM-2's stick (show_pad.h).
  bool showcase = false;
  int show_x = INT_MIN, show_y = 0;
  std::string install;  // --install=<file>: the launcher's drop - the firmware into game\ (exit 0), or why not (2)
  std::map<int, std::string> shots, frameshots;
  std::vector<std::pair<std::string, std::string>> sets;
  bool half = false, auto_music = false;
  int test_shape = 1, speed = 3;
  bool nearest = false;
  for (int i = 1; i < argc; ++i) {
    if (Arg(argv[i], "--firmware", v)) firmware = v;
    else if (Arg(argv[i], "--music", v)) music_file = v;
    else if (Arg(argv[i], "--headless", v)) headless = true;
    else if (Arg(argv[i], "--frames", v)) frames = atoi(v.c_str());
    else if (Arg(argv[i], "--effect", v)) effect = atoi(v.c_str());
    else if (Arg(argv[i], "--half", v)) half = true;   // (tests: the RCA's at the N501's size)
    else if (Arg(argv[i], "--auto-music", v)) auto_music = true;   // (tests: headless)
    else if (Arg(argv[i], "--shape", v)) test_shape = atoi(v.c_str());
    else if (Arg(argv[i], "--nearest", v)) nearest = true;   // (tests: headless)
    else if (Arg(argv[i], "--speed", v)) speed = v == "30" ? 2 : 3;   // (tests: headless)
    else if (Arg(argv[i], "--hd-cpu", v)) hd_cpu = true;
    else if (Arg(argv[i], "--fps", v)) hd_steps = atoi(v.c_str()) == 20 ? 1 : 3;
    else if (Arg(argv[i], "--hd", v)) sscanf(v.c_str(), "%dx%d", &hd_w, &hd_h);
    else if (Arg(argv[i], "--userdata", v)) userdata = v;
    else if (Arg(argv[i], "--from-launcher", v)) from_launcher = true;
    else if (Arg(argv[i], "--winsize", v)) sscanf(v.c_str(), "%dx%d", &win_w, &win_h);
    else if (Arg(argv[i], "--menu", v)) menu_frame = atoi(v.c_str());
    else if (Arg(argv[i], "--showcase", v)) showcase = true;
    else if (Arg(argv[i], "--showcase-pos", v)) sscanf(v.c_str(), "%d,%d", &show_x, &show_y);
    else if (Arg(argv[i], "--showcase-fit", v)) {}  // (the remaster fills any window: nothing to fit)
    else if (Arg(argv[i], "--show-pad", v)) show_pad::Open(v);
#ifndef _WIN32
    else if (Arg(argv[i], "--show-frames", v)) show_frames::Open(v);
#endif
    else if (Arg(argv[i], "--install", v)) install = v;
    else if (Arg(argv[i], "--set", v)) {
      const size_t e = v.find('=');
      if (e != std::string::npos) sets.emplace_back(v.substr(0, e), v.substr(e + 1));
    }
    else if (Arg(argv[i], "--shot", v) || Arg(argv[i], "--frameshot", v)) {
      const size_t c = v.find(':');
      auto& m = strncmp(argv[i], "--frameshot", 11) == 0 ? frameshots : shots;
      if (c != std::string::npos) m[atoi(v.substr(0, c).c_str())] = v.substr(c + 1);
    }
  }

  if (!install.empty()) {  // the launcher's drop: a copy of the file, as it is, in game\ - if it holds the firmware
    const fs::path src = fs::u8path(install);
    vlm2::Firmware f;
    std::string why;
    if (!vlm2::LoadFirmware(src, f, why)) {
      fprintf(stderr, "That isn't a VLM-2 player's firmware (%s)\n", why.c_str());
      return 2;
    }
    std::string ext = src.extension().string();
    for (char& c : ext) c = char(tolower(c));
    // (an installed copy's own folder isn't the player's: user_data.h)
    const fs::path udata = UserDataDir(ExeDir());
    const fs::path game = udata == ExeDir() / "userdata" ? ExeDir() / "game" : udata / "game";
    const fs::path dst = game / (f.newer ? "vlm2.bin" : ext == ".cd" ? "NUON.CD" : ext == ".zip" ? "nuon.zip" : "nuon.bin");
    std::error_code ec;
    fs::create_directories(dst.parent_path(), ec);
    if (!fs::equivalent(src, dst, ec)) fs::copy_file(src, dst, fs::copy_options::overwrite_existing, ec);
    if (ec) {
      fprintf(stderr, "Couldn't copy it into %s: %s\n", dst.parent_path().u8string().c_str(), ec.message().c_str());
      return 3;
    }
    fprintf(stderr, "VLM-2 is ready (%s)\n", dst.filename().u8string().c_str());
    return 0;
  }

  vlm2::Engine eng;
  std::string err;
  const fs::path n501 = headless || !firmware.empty() ? fs::path() : FindFirmware(true);
  fs::path fw = firmware.empty() ? FindFirmware() : fs::u8path(firmware);
  if (!n501.empty()) {   // (the setting, before the rest of them are loaded: the Samsung's, for who has it and asks)
    settings::Load(((userdata.empty() ? UserDataDir(ExeDir()) : fs::absolute(fs::u8path(userdata))) / "vlm2_settings.txt").string());
    if (settings::Str("player", "rca") == "n501") fw = n501;
  }
  const bool loaded = !fw.empty() && eng.Load(fw, err, half);
  if (!loaded) {
    if (fw.empty()) err = "vlm2.dat is missing";
    fprintf(stderr, "vlm2: %s\n", err.c_str());
    if (headless) return 1;
  }
  eng.rate = 48000;
  eng.SetFrameFields(speed);
  eng.SetNearest(nearest);
  eng.SetShape(test_shape);
  eng.SetQuietPicks(auto_music);
  eng.SetAutoChange(auto_music ? 1 : 0);

  if (!music_file.empty()) music::StartTestFile(music_file);
  else music::StartLoopback();

  const int view_w = eng.ViewW(), view_h = eng.ViewH();
  std::vector<uint8_t> rgb(size_t(view_w) * view_h * 3);
  vlm2::HdRenderer hd;
  hd.SetNearest(nearest);
  std::vector<int16_t> buf;
  int made = 0;
  bool silent = true;
  // one 60 Hz field: the music's share, the engine's field
  auto field = [&]() -> bool {
    silent = music::Analyse(1.0 / 60).silent;
    eng.SetSilent(silent);
    buf.resize(800 * 2);
    music::PullStereo(buf.data(), 800, 48000);
    eng.Push(buf.data(), 800);
    if (!eng.Field()) return false;
    ++made;
    return true;
  };

  if (headless) {
    if (effect >= 0) eng.SetEffect(effect);
    else eng.SetEffect(int(SDL_rand(eng.EffectCount())));
    if (frames < 0) frames = 200;
    std::vector<uint8_t> rgba;
    if (hd_w > 0 && hd_h > 0) {
      if (!hd_cpu) hd.UseGpu(nullptr);
      hd.Configure(hd_w, hd_h);
      eng.SetHd(&hd, hd_steps);
      eng.SetSmallPicture(false);   // (the shots are the HD picture)
      rgba.resize(size_t(hd_w) * hd_h * 4);
    }
    while (made < frames) {
      const int was = eng.Effect();
      const bool one = field();
      if (auto_music && eng.Effect() != was)
        printf("%.1f s: effect %d, level %d%s\n", made / 20.0, eng.Effect(), eng.SlowLevel(), eng.Quiet() ? ", quiet" : "");
      if (!one) continue;
      if (auto s = shots.find(made); s != shots.end()) {
        if (!rgba.empty()) {
          hd.Rgba(rgba.data(), hd_w * 4);
          SDL_Surface* sf = SDL_CreateSurfaceFrom(hd_w, hd_h, SDL_PIXELFORMAT_RGBA32, rgba.data(), hd_w * 4);
          if (sf) { SDL_SaveBMP(sf, s->second.c_str()); SDL_DestroySurface(sf); }
        } else {
          eng.PictureRgb(rgb.data());
          SaveBmp(fs::u8path(s->second), rgb.data(), view_w, view_h);
        }
      }
    }
    printf("vlm2: %d frames, effect %d\n", made, eng.Effect());
    return 0;
  }

  // A crash: where, into the log (module + offset; then the stack's words that point into code)
#ifdef _WIN32
  SetUnhandledExceptionFilter([](EXCEPTION_POINTERS* ep) -> LONG {
    auto where = [](uintptr_t a) {
      HMODULE m = nullptr;
      char name[MAX_PATH] = "?";
      if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                             reinterpret_cast<LPCSTR>(a), &m)) {
        GetModuleFileNameA(m, name, MAX_PATH);
        const char* s = strrchr(name, '\\');
        fprintf(stderr, "  %s+0x%llx\n", s ? s + 1 : name, (unsigned long long)(a - uintptr_t(m)));
        return true;
      }
      return false;
    };
    fprintf(stderr, "vlm2: crashed, exception 0x%08lx at\n", ep->ExceptionRecord->ExceptionCode);
    where(uintptr_t(ep->ExceptionRecord->ExceptionAddress));
    fprintf(stderr, "vlm2: the stack:\n");
    const auto* sp = reinterpret_cast<const uintptr_t*>(ep->ContextRecord->Rsp);
    for (int i = 0, n = 0; i < 2048 && n < 24; ++i) {
      MEMORY_BASIC_INFORMATION mi;
      if (!VirtualQuery(reinterpret_cast<const void*>(sp[i]), &mi, sizeof mi) || !(mi.Protect & 0xF0)) continue;
      if (where(sp[i])) ++n;  // (executable pages only: return addresses, mostly)
    }
    return EXCEPTION_CONTINUE_SEARCH;
  });
#endif
  // SDL's own messages (the GPU's errors among them) into our stderr - the log, from the launcher
  SDL_SetLogOutputFunction(
      [](void*, int, SDL_LogPriority, const char* m) { fprintf(stderr, "SDL: %s\n", m); }, nullptr);
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) return 1;
  const fs::path udir = userdata.empty() ? UserDataDir(ExeDir()) : fs::absolute(fs::u8path(userdata));
  fs::create_directories(udir);
  if (from_launcher) runlog::Start(udir, "vlm2");
  settings::SetDefaultText(kDefaults);
  settings::Load((udir / "vlm2_settings.txt").string());
  if (showcase)  // (this run only)
    for (const auto& [k, val] : {std::pair<const char*, const char*>{"show_names", "0"}, {"fullscreen", "0"},
                                 {"auto_change", "timer"}, {"auto_seconds", "30"}, {"auto_order", "random"},
                                 {"remaster", "1"}, {"widescreen", "1"}, {"smooth", "1"}, {"resolution", "auto"}})
      settings::Set(k, val);
  for (auto& [k, val] : sets) settings::Set(k, val);

  const bool test_window = win_w > 0 && win_h > 0;
  const bool placed = show_x != INT_MIN;
  SDL_Window* win = SDL_CreateWindow("VLM-2", test_window ? win_w : 1280, test_window ? win_h : 720,
                                     SDL_WINDOW_RESIZABLE |
                                         (placed ? SDL_WINDOW_HIDDEN | SDL_WINDOW_NOT_FOCUSABLE | LS_SHOWCASE_WINDOW_EXTRA : 0));
  if (win && placed) {  // the Lightshow: off-screen from the start (the launcher never moves it)
    // a tool window (no taskbar button), set while hidden, in our own process - not SDL's UTILITY flag: that makes
    // an owned window (a hidden parent), which the launcher's search for our window passes over
#ifdef _WIN32
    if (HWND h = static_cast<HWND>(
            SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)))
      SetWindowLongPtrW(h, GWL_EXSTYLE, (GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW);
#endif
    SDL_SetWindowPosition(win, show_x, show_y);
    SDL_ShowWindow(win);
  }
  // SDL's GPU renderer (D3D12; DXIL shaders): its device draws the HD picture too, straight into a texture it shows
  SDL_Renderer* ren = nullptr;
  {
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, win);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "gpu");
    SDL_SetBooleanProperty(props, LS_SHADER_PROP, true);
    if (!hd_cpu) ren = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
  }
  if (!ren) ren = SDL_CreateRenderer(win, nullptr);
  SDL_SetRenderVSync(ren, settings::Num("vsync", 1) != 0 ? 1 : 0);
  if (SDL_GPUDevice* dev = hd_cpu ? nullptr : SDL_GetGPURendererDevice(ren)) hd.UseGpu(dev);
  fprintf(stderr, "vlm2: renderer %s, HD picture on the %s\n", SDL_GetRendererName(ren), hd.OnGpu() ? "GPU" : "CPU");
  const int row_cap = hd.OnGpu() ? 2160 : 1080;
  vlm2_menu::Install(from_launcher, hd.OnGpu(), eng.Newer(), !n501.empty());
  if (!test_window && !showcase && settings::Num("fullscreen", 1) != 0) SDL_SetWindowFullscreen(win, true);

  // the effect: --effect, else the last one (not in the Lightshow), else at random
  if (loaded) {
    const int last = showcase ? -1 : int(settings::Num("effect", -1));
    eng.SetEffect(effect >= 0 ? effect % eng.EffectCount()
                  : last >= 0 && last < eng.EffectCount() ? last
                                                           : int(SDL_rand(eng.EffectCount())));
  }

  SDL_Texture* tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGB24, SDL_TEXTUREACCESS_STREAMING, view_w, view_h);
  SDL_Texture* hd_tex = nullptr;         // the HD canvas, remade when its size changes
  SDL_GPUTexture* hd_gpu_tex = nullptr;  // what hd_tex wraps (GPU)
  Look look = ReadLook(), applied;
  bool have_applied = false;
  // The picture's place: 4:3 as big as fits the window - or, widescreen remastered, the window's whole width (up to
  // 4:1). Remastered, the canvas is that size (rows: the resolution set, never more than the window's or the cap).
  SDL_FRect pic{};
  double hd_aspect = 0;
  auto place = [&]() {
    int ow = 0, oh = 0;
    SDL_GetRenderOutputSize(ren, &ow, &oh);
    const double aspect = look.remaster && look.wide && oh > 0 ? std::clamp(double(ow) / oh, 4.0 / 3.0, 4.0) : 4.0 / 3.0;
    const float s = std::min(ow / float(aspect), float(oh));
    pic = {(ow - float(aspect) * s) / 2, (oh - s) / 2, float(aspect) * s, s};
    if (!look.remaster) {
      eng.SetHd(nullptr);
      return;
    }
    int h = std::min({int(pic.h), row_cap, look.rows > 0 ? look.rows : row_cap}) & ~1;
    if (h < 120) h = 120;
    const int w = int(h * aspect) & ~1;
    if (hd.Width() != w || hd.Height() != h || hd_aspect != aspect) {
      hd_aspect = aspect;
      hd.Configure(w, h, aspect);
      if (hd_tex) SDL_DestroyTexture(hd_tex);
      hd_tex = nullptr;
      hd_gpu_tex = nullptr;
      if (!hd.OnGpu()) hd_tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32, SDL_TEXTUREACCESS_STREAMING, w, h);
    }
    hd.SetDiffuse(look.soft);
    eng.SetHd(&hd, look.smooth ? 3 : 1);
  };
  auto apply_look = [&]() {
    look = ReadLook();
    if (have_applied && look == applied) return;
    applied = look;
    eng.SetNearest(look.nearest);
    hd.SetNearest(look.nearest);
    hd.SetTone(look.tone);
    have_applied = true;
    place();
  };
  apply_look();

  SDL_Gamepad* pad = nullptr;
  auto toast = [&](const std::string& s) { menu::Toast(s, SDL_GetTicksNS()); };
  auto show_effect = [&]() {
    if (settings::Num("show_names", 1) == 0) return;
    char b[64];
    snprintf(b, sizeof b, "Effect %d", eng.Effect());
    toast(b);
  };
  auto step = [&](int d) {
    if (!loaded) return;
    const int n = eng.EffectCount();
    eng.SetEffect(((eng.Effect() + d) % n + n) % n);
  };
  auto random = [&]() {
    if (!loaded) return;
    const int n = eng.EffectCount(), cur = eng.Effect();
    int e = int(SDL_rand(n - 1));
    eng.SetEffect(e >= cur ? e + 1 : e);  // never the one on
  };
  auto auto_name = [&]() -> std::string {
    const std::string m = settings::Str("auto_change", "off");
    if (m == "music") return "Auto change: with the music";
    if (m == "timer") return "Auto change: every " + std::to_string(int(settings::Num("auto_seconds", 60))) + " s";
    return "Auto change: off";
  };
  if (!music::Active()) toast("Can't listen to the PC's sound (WASAPI loopback)");
  else if (loaded) show_effect();

  auto set_fullscreen = [&](bool on) {
    SDL_SetWindowFullscreen(win, on);
    if (!test_window) settings::Save("fullscreen", on ? "1" : "0");
  };
  auto flip = [&](const char* key, const char* on, const char* off) {
    const bool now_on = settings::Num(key, 1) == 0;
    settings::Save(key, now_on ? "1" : "0");
    toast(now_on ? on : off);
  };

  const uint64_t field_ns = SDL_NS_PER_SECOND / 60;
  uint64_t next = SDL_GetTicksNS();
  bool run = true, prev_back = false;
  uint32_t prev_held = 0;
  int last_effect = eng.Effect(), shown = 0;
  bool own_was = false;  // the player's own picture was the one shown
  double timer = 0;  // seconds of music since the last change (the auto change timer)
  bool hold = false, frozen = false;   // this effect stays; the stick stays where it was
  int frozen_x = 0, frozen_y = 0;
  eng.SeedShapes(uint32_t(SDL_GetTicksNS()));
  bool show_held = false;  // the Lightshow's viewer holds us on air: no auto change
  std::string last_mode = settings::Str("auto_change", "off");
  while (run) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      switch (e.type) {
        case SDL_EVENT_QUIT: run = false; break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED: place(); break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED: SDL_HideCursor(); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: SDL_ShowCursor(); break;
        case SDL_EVENT_GAMEPAD_ADDED: if (!pad && !showcase) pad = SDL_OpenGamepad(e.gdevice.which); break;
        case SDL_EVENT_GAMEPAD_REMOVED:
          if (pad && SDL_GetGamepadID(pad) == e.gdevice.which) { SDL_CloseGamepad(pad); pad = nullptr; }
          break;
        case SDL_EVENT_KEY_DOWN:
          if (e.key.repeat || showcase) break;  // (the Lightshow: no input)
          if (e.key.key == SDLK_F11) set_fullscreen(!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
          else if (menu::IsOpen()) break;
          else if (e.key.key == SDLK_ESCAPE) menu::Open();
          else if (e.key.key == SDLK_F) flip("smooth", "60 pictures a second", "As many pictures as the player draws");
          else if (e.key.key == SDLK_W) flip("widescreen", "Widescreen", "4:3, as the N501");
          else if (e.key.key == SDLK_N) {
            const bool off = settings::Str("feedback_filter", "smooth") != "nearest";
            settings::Save("feedback_filter", off ? "nearest" : "smooth");
            toast(off ? "Feedback filter off: the nearest pixel" : "Feedback filter on");
          }
          else if (e.key.key == SDLK_D) flip("softening", "Trails soft, as the N501", "Trails sharp");
          break;
        default: break;
      }
    }
    const uint64_t now = SDL_GetTicksNS();
    {  // the menu: Back opens it; while open it has the pad and keys
      const bool back = !showcase && pad && SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK);
      const uint32_t held = controls::Held(pad), pressed = held & ~prev_held;
      prev_held = held;
      if (!menu::IsOpen() && back && !prev_back) menu::Open();
      prev_back = back;
      if (menu::IsOpen()) {
        menu::Nav nav = menu::ReadNav(pad, SDL_GetKeyboardState(nullptr));
        for (int b = 0; b < controls::kButtonCount; ++b)
          if (pressed >> b & 1) { nav.new_button = b; break; }
        switch (menu::Update(nav, now)) {
          case menu::kQuit: run = false; break;
          case menu::kToggleFullscreen: set_fullscreen(!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN)); break;
          default: break;
        }
      } else {
        vlm2_menu::Commands c;
        if (!showcase) c = vlm2_menu::Read(pad, SDL_GetKeyboardState(nullptr), now);
        // The Lightshow's viewer (--show-pad): its right stick is VLM-2's stick too (added, as the pad's two);
        // held on air (A): no auto change.
        show_held = false;
        if (show_pad::Block sp; show_pad::Read(&sp)) {
          c.stick_x = vlm2_menu::StickSum(c.stick_x, int(std::lround(sp.rx * 127)));
          c.stick_y = vlm2_menu::StickSum(c.stick_y, int(std::lround(sp.ry * 127)));
          show_held = sp.held != 0;
        }
        if (c.effect_step) step(c.effect_step);
        if (c.random) random();
        if (c.cycle_auto) {
          const std::string m = settings::Str("auto_change", "off");
          settings::Save("auto_change", m == "off" ? "music" : m == "music" ? "timer" : "off");
          toast(auto_name());
        }
        if (c.cycle_beat) {
          static const char* names[] = {"Beat detection off", "Beat detection: RAQ 1", "Beat detection: RAQ 2"};
          const int b = (int(settings::Num("beat_detect", 2)) + 1) % 3;
          settings::Save("beat_detect", std::to_string(b));
          toast(names[b]);
        }
        if (c.toggle_remaster)
          flip("remaster", "Remastered", ("As the player: " + std::to_string(view_w) + " x " + std::to_string(view_h) + ", 4:3").c_str());
        if (c.toggle_hold) toast((hold = !hold) ? "Holding this effect" : "Hold off");
        if (c.toggle_freeze) {
          frozen = !frozen;
          frozen_x = c.stick_x;
          frozen_y = c.stick_y;
          toast(frozen ? "The stick frozen" : "The stick free");
        }
        if (frozen) c.stick_x = frozen_x, c.stick_y = frozen_y;
        eng.SetStick(c.stick_x, c.stick_y);
      }
    }
    // the settings as they are now (the menu or a key may have changed them)
    apply_look();
    const std::string mode = settings::Str("auto_change", "off");
    if (mode != last_mode) { last_mode = mode; timer = 0; }
    eng.SetAutoChange(mode == "music" && !show_held && !hold ? 1 : 0);
    eng.SetFrameFields(settings::Num("speed", 20) == 30 ? 2 : 3);
    eng.SetQuietPicks(settings::Num("quiet_picks", 1) != 0);
    eng.SetShape(std::clamp(int(settings::Num("shape", 0)), 0, 19));
    eng.SetBeatMode(std::clamp(int(settings::Num("beat_detect", 2)), 0, 2));

    // the fields due (VLM-2 keeps its own 60 Hz clock; a long stall skips ahead)
    if (now - next > SDL_NS_PER_SECOND / 4 && now > next) next = now;
    bool fresh = false, fresh_hd = false;
    while (loaded && next <= now) {
      fresh |= field();
      fresh_hd |= eng.HdFresh();
      next += field_ns;
      if (mode == "timer" && !silent && !show_held && !hold) timer += 1.0 / 60;  // (the timer waits while nothing plays)
    }
    if (loaded && mode == "timer" && timer >= std::clamp(settings::Num("auto_seconds", 60), 10.0, 3600.0)) {
      if (settings::Str("auto_order", "random") == "next") step(1);
      else random();
    }
    if (eng.Effect() != last_effect) {
      last_effect = eng.Effect();
      fprintf(stderr, "vlm2: effect %d (%.1f s)\n", last_effect, double(now) * 1e-9);
      timer = 0;
      if (!showcase) settings::Save("effect", std::to_string(last_effect));
      show_effect();
    }

    if ((fresh_hd || !hd_tex) && look.remaster && hd.OnGpu()) {
      SDL_GPUTexture* t = hd.GpuPicture();
      if (t && t != hd_gpu_tex) {  // a new size: wrap the GPU's texture for the renderer
        if (hd_tex) SDL_DestroyTexture(hd_tex);
        SDL_PropertiesID props = SDL_CreateProperties();
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, hd.Width());
        SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, hd.Height());
        SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, t);
        hd_tex = SDL_CreateTextureWithProperties(ren, props);
        SDL_DestroyProperties(props);
        if (!hd_tex) fprintf(stderr, "vlm2: wrapping the GPU picture: %s\n", SDL_GetError());
        hd_gpu_tex = t;
      }
    } else if (fresh_hd && look.remaster && hd_tex) {
      void* px = nullptr;
      int pitch = 0;
      if (SDL_LockTexture(hd_tex, nullptr, &px, &pitch)) {
        hd.Rgba(static_cast<uint8_t*>(px), pitch);
        SDL_UnlockTexture(hd_tex);
      }
    }
    // The player's own picture: worked out only while it is the one shown. Turning the remaster off shows it at once:
    // it goes on from the newest HD frame.
    const bool own = !look.remaster || !hd_tex;
    eng.SetSmallPicture(own);
    if (loaded && own && (fresh || !own_was)) {  // (its tone here too: the remaster's is the HD renderer's)
      eng.PictureRgb(rgb.data(), look.tone);
      SDL_UpdateTexture(tex, nullptr, rgb.data(), view_w * 3);
    }
    own_was = own;

    int ow = 0, oh = 0;
    SDL_GetRenderOutputSize(ren, &ow, &oh);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    SDL_Texture* show = own ? tex : hd_tex;
    if (loaded) {
      SDL_SetTextureScaleMode(show, look.sharp_scale ? SDL_SCALEMODE_NEAREST : SDL_SCALEMODE_LINEAR);
      SDL_RenderTexture(ren, show, nullptr, &pic);
    } else {  // text on a 480-row grid over the picture
      const float ts = pic.h / 480;
      SDL_SetRenderScale(ren, ts, ts);
      const float tx = pic.x / ts, ty = pic.y / ts;
      SDL_SetRenderDrawColor(ren, 60, 220, 200, 255);
      SDL_RenderDebugText(ren, tx + 16, ty + 220, "VLM-2'S DATA FILE, vlm2.dat, IS NOT HERE");
      SDL_RenderDebugText(ren, tx + 16, ty + 236, "PUT IT IN THE GAME FILES FOLDER, OR NEXT TO vlm2.exe");
      SDL_RenderDebugText(ren, tx + 16, ty + 252, "(A NUON PLAYER'S WHOLE FIRMWARE, AS nuon.zip, WORKS TOO)");
      SDL_RenderDebugText(ren, tx + 16, ty + 268, err.substr(0, 76).c_str());
      SDL_SetRenderScale(ren, 1, 1);
    }
    if (menu::Shown()) menu::Draw(ren, ow, oh);
    if (!showcase) menu::DrawToast(ren, ow, oh, SDL_GetTicksNS());  // (the Lightshow: the picture only)
    ++shown;
    if (shown == menu_frame) menu::Open(true);
    if (auto s = frameshots.find(shown); s != frameshots.end()) {
      if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) {
        SDL_SaveBMP(sf, s->second.c_str());
        SDL_DestroySurface(sf);
      }
      frameshots.erase(s);
      if (frameshots.empty()) run = false;
    }
#ifndef _WIN32
    show_frames::Publish(ren);   // (the macOS Lightshow: none without --show-frames)
#endif
    SDL_RenderPresent(ren);
  }
  if (hd_tex) SDL_DestroyTexture(hd_tex);
  hd.DropGpu();  // (the renderer's device: still there - after it, ~HdGpu waited on a destroyed device and crashed)
  SDL_DestroyTexture(tex);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
