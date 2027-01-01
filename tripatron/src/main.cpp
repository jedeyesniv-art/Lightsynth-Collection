// tripatron.exe - Trip-A-Tron (Jeff Minter, Atari ST 1988) for the Lightsynth Collection: the original program on
// Llamatron's ST machine (68000 on Musashi, TOS / GEM at a high level), played with a pad and by the music.
// Our fork of Llamasoft on the ST (2026-11-23); its other games, the carousel launcher, the
// remaster, Steam and the Falcon were taken out. Started by the collection's launcher:
//   tripatron.exe [--program=TRIP.PRG] [--from-launcher=lightsynth] [--showcase] [--window] [--window-size=WxH]
// Finds Trip-A-Tron's folder (TRIP1.TOS: games.cpp), installs it into userdata\tripatron the first time, runs it.
// Back (pad) opens the settings (the collection's menu); the F-keys are Trip-A-Tron's own.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>  // (the Lightshow: our window as a tool window)
#endif

#include <algorithm>
#include <climits>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "../../src/user_data.h"   // (the collection's)
#ifndef _WIN32
#include "show_frames.h"   // (the macOS Lightshow: our frames to the launcher)
#endif
#include "platform.h"
#include "cpu.h"
#include "crash.h"
#include "crt.h"
#include "cspace.h"
#include "disk.h"
#include "flash_guard.h"
#include "games.h"
#include "glyphs.h"
#include "input.h"
#include "log.h"
#include "machine.h"
#include "music.h"
#include "pad.h"
#include "savestate.h"
#include "settings.h"
#include "settings_menu.h"
#include "show_pad.h"
#include "tripatron.h"

namespace fs = std::filesystem;

namespace {

struct Options {
  std::string disk;        // --disk=<folder or image>: Trip-A-Tron's files (else found: games.cpp)
  std::string program;     // --program=TRIP.PRG (Trip-A-Tron, the default) | YAK.PRG (Colourspace ST)
  std::string log;         // --log=<file>
  std::string userdata;    // --userdata=<dir>: saves, settings and log there (tests: keep the player's own)
  bool trace_tos = false;  // --trace-tos
  bool fullscreen = true;  // --window / --fullscreen
  int window_w = 0, window_h = 0;  // --window-size=WxH
  bool match_refresh = true;  // --refresh=desktop: keep the desktop's refresh rate in fullscreen
  int cpu_speed = 8;        // --cpu=N: CPU speed multiple while performing (1 = the ST's 8 MHz)
  int cpu_all = 0;          // --cpu-all=N: this CPU speed all the time (tests)
  int cpu_all_from = 0;     // --cpu-all-from=F: ... from frame F only
  int watch_step = 10;      // --watch-step=N: log the --watch words every N frames
  // --aspect=square (320x200 with square pixels: 16:10) or pal (as on a UK TV: pixel aspect 0.92)
  bool pal_aspect = true;
  int menu_at = -1;            // --menu-at=N: open the settings after N frames (tests)
  // --showcase: the Lightsynth Collection's Lightshow mixes our window's picture in from the background: no pads, keys
  // or mouse reach us; Trip-A-Tron starts itself (a click on its title, Esc on the Control Panel) and the music plays it.
  bool showcase = false;
  bool show_fill = true;   // --showcase-fit=fill (the picture covers the window, its edges cut) | whole (bars)
  // --showcase-pos=X,Y: the Lightshow - the window made there (off-screen), hidden until placed, never focused, no
  // taskbar button (the launcher used to move it: a cross-process call that waited 300 ms on a program starting up)
  int show_x = INT_MIN, show_y = 0;
  // --menushot=N:<file.bmp> at the menu's Nth frame (tests; MENU_ALL=1 opens every section, MENU_SELECT=N)
  std::map<int, std::string> menushots;
  bool headless = false;   // --headless: no window or audio (tests)
  int frames = 0;          // --frames=N: quit after N frames
  std::string wav;         // --wav=<file>: also write the audio to a WAV file (tests)
  std::string music;       // --music=<file>: Trip-A-Tron hears this file instead of the PC (tests)
  int trip_music = -1;     // --trip-music=0|1|2: the music mode for this run
  std::map<int, std::string> shots;   // --shot=N:<file.bmp>: the ST's picture
  std::string lumalog;                // --lumalog=<file>: the picture's luminance per frame (tools/flash_check.py)
  std::map<int, std::string> rshots;  // --rshot=N:<file.bmp>: the screen as shown (CRT look included)
  // --press=N:<what>[:frames]: from frame N hold a key (SDL scancode name), "j0"/"j1" + fire|up|down|left|right,
  // "pad" + an SDL gamepad button name, or the test pad (g...: see RunTrip), mleft / mright / mx<dx> / my<dy>
  struct Press {
    int frame, length;
    std::string what;
  };
  std::vector<Press> presses;
  // --poke=N:<hex text offset | @hex address>:<hex word>: write a word into memory at frame N (tests)
  struct Poke {
    int frame;
    uint32_t offset;
    uint16_t value;
  };
  std::vector<Poke> pokes;
  std::vector<uint32_t> watches;  // --watch=<hex text offset | @hex address>[,...]
  int profile_from = -1, profile_to = -1;  // --profile=N:M:<file>
  std::string profile_file;
  int palette_from = -1, palette_to = -1;  // --palette-log=N:M
  int dump_frame = -1;     // --dump=N:<file>: RAM at frame N
  std::string dump_file;
  int dump_every = 0;      // --dump-every=K:<prefix>
  std::string dump_prefix;
  // --state-save=N:<file> / --state-load=N:<file>: a savestate written / loaded before frame N (tests)
  int state_save_frame = -1, state_load_frame = -1;
  std::string state_save_file, state_load_file;
};

bool Arg(const std::string& a, const char* name, std::string* value) {
  std::string prefix = std::string("--") + name + "=";
  if (a.rfind(prefix, 0) != 0) return false;
  *value = a.substr(prefix.size());
  return true;
}

Options ParseArgs(int argc, char** argv) {
  Options o;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i], v;
    if (Arg(a, "disk", &v)) o.disk = v;
    else if (Arg(a, "log", &v)) o.log = v;
    else if (Arg(a, "userdata", &v)) o.userdata = v;
    else if (Arg(a, "frames", &v)) o.frames = std::atoi(v.c_str());
    else if (Arg(a, "wav", &v)) o.wav = v;
    else if (Arg(a, "shot", &v)) o.shots[std::atoi(v.c_str())] = v.substr(v.find(':') + 1);
    else if (Arg(a, "lumalog", &v)) o.lumalog = v;
    else if (Arg(a, "rshot", &v)) o.rshots[std::atoi(v.c_str())] = v.substr(v.find(':') + 1);
    else if (Arg(a, "press", &v)) {
      size_t c1 = v.find(':'), c2 = v.find(':', c1 + 1);
      o.presses.push_back({std::atoi(v.c_str()), c2 == std::string::npos ? 3 : std::atoi(v.c_str() + c2 + 1),
                           v.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1)});
    }
    else if (Arg(a, "poke", &v)) {
      size_t c1 = v.find(':'), c2 = v.find(':', c1 + 1);
      bool abs = v[c1 + 1] == '@';  // @<hex>: an absolute address
      uint32_t off = uint32_t(std::strtoul(v.c_str() + c1 + 1 + (abs ? 1 : 0), nullptr, 16)) | (abs ? 0x80000000u : 0);
      o.pokes.push_back({std::atoi(v.c_str()), off, uint16_t(std::strtoul(v.c_str() + c2 + 1, nullptr, 16))});
    }
    else if (Arg(a, "cpu-all-from", &v)) o.cpu_all_from = std::atoi(v.c_str());
    else if (Arg(a, "watch-step", &v)) o.watch_step = std::max(1, std::atoi(v.c_str()));
    else if (Arg(a, "cpu-all", &v)) o.cpu_all = std::atoi(v.c_str());
    else if (Arg(a, "palette-log", &v)) {
      o.palette_from = std::atoi(v.c_str());
      o.palette_to = std::atoi(v.c_str() + v.find(':') + 1);
    }
    else if (Arg(a, "watch", &v)) {
      for (size_t p = 0; p < v.size(); p = v.find(',', p) == std::string::npos ? v.size() : v.find(',', p) + 1)
        o.watches.push_back(v[p] == '@' ? 0x80000000u | uint32_t(std::strtoul(v.c_str() + p + 1, nullptr, 16))
                                        : uint32_t(std::strtoul(v.c_str() + p, nullptr, 16)));
    }
    else if (Arg(a, "dump", &v)) {
      o.dump_frame = std::atoi(v.c_str());
      o.dump_file = v.substr(v.find(':') + 1);
    } else if (Arg(a, "state-save", &v)) {
      o.state_save_frame = std::atoi(v.c_str()), o.state_save_file = v.substr(v.find(':') + 1);
    } else if (Arg(a, "state-load", &v)) {
      o.state_load_frame = std::atoi(v.c_str()), o.state_load_file = v.substr(v.find(':') + 1);
    } else if (Arg(a, "dump-every", &v)) {
      o.dump_every = std::atoi(v.c_str());
      o.dump_prefix = v.substr(v.find(':') + 1);
    }
    else if (Arg(a, "profile", &v)) {
      size_t c1 = v.find(':'), c2 = v.find(':', c1 + 1);
      o.profile_from = std::atoi(v.c_str()), o.profile_to = std::atoi(v.c_str() + c1 + 1);
      o.profile_file = v.substr(c2 + 1);
    }
    else if (a == "--trace-tos") o.trace_tos = true;
    else if (a == "--fullscreen") o.fullscreen = true;
    else if (a == "--window") o.fullscreen = false;
    else if (Arg(a, "menushot", &v)) o.menushots[std::atoi(v.c_str())] = v.substr(v.find(':') + 1);
    else if (Arg(a, "music", &v)) o.music = v;
    else if (Arg(a, "trip-music", &v)) o.trip_music = std::atoi(v.c_str());
    else if (Arg(a, "from-launcher", &v)) {}   // (the collection's launcher: our menu says "Return to launcher")
    else if (Arg(a, "menu-at", &v)) o.menu_at = std::atoi(v.c_str());
    else if (a == "--showcase") o.showcase = true;
    else if (Arg(a, "showcase-pos", &v)) std::sscanf(v.c_str(), "%d,%d", &o.show_x, &o.show_y);
    else if (Arg(a, "showcase-fit", &v)) o.show_fill = v != "whole";
    else if (Arg(a, "show-pad", &v)) show_pad::Open(v);   // the Lightshow's viewer (show_pad.h)
#ifndef _WIN32
    else if (Arg(a, "show-frames", &v)) show_frames::Open(v);
#endif
    else if (Arg(a, "program", &v)) o.program = v;
    else if (Arg(a, "aspect", &v)) o.pal_aspect = v != "square";
    else if (Arg(a, "window-size", &v)) std::sscanf(v.c_str(), "%dx%d", &o.window_w, &o.window_h);
    else if (Arg(a, "cpu", &v)) o.cpu_speed = std::max(1, std::atoi(v.c_str()));
    else if (Arg(a, "refresh", &v)) o.match_refresh = v != "desktop";
    else if (a == "--headless") o.headless = true;
    else LOG("unknown option %s", a.c_str());
  }
  return o;
}

fs::path ExeDir() { return games::ExeDir(); }

void SaveRenderShot(SDL_Renderer* r, const std::string& path) {
  // The whole window (with the logical presentation on, only the picture's rectangle would be read).
  int lw = 0, lh = 0;
  SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
  SDL_GetRenderLogicalPresentation(r, &lw, &lh, &mode);
  SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
  SDL_Surface* shot = SDL_RenderReadPixels(r, nullptr);
  SDL_SetRenderLogicalPresentation(r, lw, lh, mode);
  if (SDL_Surface* s = shot) {
    if (SDL_SaveBMP(s, path.c_str())) LOG("screenshot %s", path.c_str());
    SDL_DestroySurface(s);
  }
}

// --lumalog (tests: ..\tools\flash_check.py): the picture's mean relative luminance (WCAG 2.x: linear sRGB, 0..1),
// whole and per quarter (top left, top right, bottom left, bottom right), one line per frame (as the collection's
// synth8_main.cpp).
void LogLuma(std::FILE* o, int frame, const uint32_t* px, int w, int h) {
  static float lin[256];
  static bool init = false;
  if (!init) {
    for (int i = 0; i < 256; ++i) {
      const float c = i / 255.f;
      lin[i] = c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
    }
    init = true;
  }
  double q[4] = {0, 0, 0, 0};
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint32_t p = px[size_t(y) * w + x];
      q[(y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0)] +=
          0.2126f * lin[(p >> 16) & 0xFF] + 0.7152f * lin[(p >> 8) & 0xFF] + 0.0722f * lin[p & 0xFF];
    }
  const double n = (std::max)(1.0, double(w) * h / 4);
  std::fprintf(o, "%d %.4f %.4f %.4f %.4f %.4f\n", frame, (q[0] + q[1] + q[2] + q[3]) / (4 * n), q[0] / n, q[1] / n,
               q[2] / n, q[3] / n);
}

void SaveShot(const st::Machine& m, const std::string& path) {
  SDL_Surface* s = SDL_CreateSurfaceFrom(m.FrameWidth(), m.FrameHeight(), SDL_PIXELFORMAT_ARGB8888,
                                         const_cast<uint32_t*>(m.Frame()), m.FrameWidth() * 4);
  if (s && SDL_SaveBMP(s, path.c_str())) LOG("screenshot %s", path.c_str());
  SDL_DestroySurface(s);
}

void SaveWav(const std::string& path, const std::vector<float>& samples, int rate, int channels = 1) {
  FILE* f = std::fopen(path.c_str(), "wb");
  if (!f) return;
  auto u32 = [&](uint32_t v) { std::fwrite(&v, 4, 1, f); };
  auto u16 = [&](uint16_t v) { std::fwrite(&v, 2, 1, f); };
  uint32_t bytes = uint32_t(samples.size() * 2);
  std::fwrite("RIFF", 1, 4, f), u32(36 + bytes), std::fwrite("WAVEfmt ", 1, 8, f);
  u32(16), u16(1), u16(uint16_t(channels)), u32(uint32_t(rate)), u32(uint32_t(rate * 2 * channels)), u16(uint16_t(2 * channels)), u16(16);
  std::fwrite("data", 1, 4, f), u32(bytes);
  for (float x : samples) u16(uint16_t(int16_t(std::clamp(x, -1.0f, 1.0f) * 32767)));
  std::fclose(f);
  LOG("wrote %s (%zu samples)", path.c_str(), samples.size());
}

void LogDisplayModes() {
  SDL_DisplayID display = SDL_GetPrimaryDisplay();
  if (const SDL_DisplayMode* d = SDL_GetDesktopDisplayMode(display))
    LOG("display: desktop %dx%d @ %.3f Hz", d->w, d->h, d->refresh_rate);
  int n = 0;
  const SDL_DisplayMode* desk = SDL_GetDesktopDisplayMode(display);
  if (SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display, &n); modes && desk) {
    std::string rates;  // the refresh rates at the desktop resolution
    for (int i = 0; i < n; ++i)
      if (modes[i]->w == desk->w && modes[i]->h == desk->h)
        rates += std::to_string(modes[i]->refresh_rate).substr(0, 6) + " ";
    LOG("display refresh rates at %dx%d: %s", desk->w, desk->h, rates.c_str());
    SDL_free(modes);
  }
}

// Fullscreen in a mode whose refresh rate is a whole multiple of the game's (100 Hz, 50 Hz...) at the desktop
// resolution: then every game frame is shown the same number of times - smooth motion at the original speed.
void ChooseFullscreenMode(SDL_Window* window, double game_hz) {
  SDL_DisplayID display = SDL_GetDisplayForWindow(window);
  const SDL_DisplayMode* desk = SDL_GetDesktopDisplayMode(display);
  if (!desk) return;
  int n = 0;
  SDL_DisplayMode** modes = SDL_GetFullscreenDisplayModes(display, &n);
  const SDL_DisplayMode* best = nullptr;
  for (int i = 0; i < n; ++i) {
    const SDL_DisplayMode* m = modes[i];
    if (m->w != desk->w || m->h != desk->h || m->refresh_rate > desk->refresh_rate + 0.5f) continue;
    int k = int(std::lround(m->refresh_rate / game_hz));
    if (k < 1 || std::fabs(m->refresh_rate / k - game_hz) > game_hz * 0.005) continue;
    if (!best || m->refresh_rate > best->refresh_rate) best = m;  // the fastest such mode (least latency)
  }
  if (best) {
    SDL_SetWindowFullscreenMode(window, best);
    LOG("fullscreen mode %dx%d @ %.3f Hz (%d refreshes per game frame)", best->w, best->h, best->refresh_rate,
        int(std::lround(best->refresh_rate / game_hz)));
  } else {
    LOG("no display mode at a multiple of %.2f Hz: fullscreen at the desktop rate", game_hz);
  }
  SDL_free(modes);
}

float DisplayRefresh(SDL_Window* window) {
  const SDL_DisplayMode* m = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(window));
  return m ? m->refresh_rate : 0.0f;
}

// --profile: instruction counts per 16-byte block of the text, [0] = main loop, [1] = interrupts.
std::map<uint32_t, std::array<uint64_t, 2>> g_profile_counts;
uint32_t g_profile_base = 0;
void ProfileHook(uint32_t pc, int ipl) {
  uint32_t off = (pc & 0xFFFFFF) - g_profile_base;
  if (off < 0x60000) ++g_profile_counts[off >> 4][ipl >= 4];
}

void WriteProfile(const std::string& path) {
  FILE* f = std::fopen(path.c_str(), "w");
  if (!f) return;
  for (const auto& [block, n] : g_profile_counts)
    std::fprintf(f, "%06X %llu %llu\n", block << 4, (unsigned long long)n[0], (unsigned long long)n[1]);
  std::fclose(f);
  LOG("profile written to %s", path.c_str());
}

uint8_t PressBits(const std::string& what, int* port) {
  *port = what.size() > 1 && what[1] == '0' ? 0 : 1;
  std::string b = what.substr(2);
  return b == "fire" ? st::kJoyFire : b == "up" ? st::kJoyUp : b == "down" ? st::kJoyDown
         : b == "left" ? st::kJoyLeft : b == "right" ? st::kJoyRight : 0;
}

// The window, the audio, the disk.
struct Context {
  Options* opt = nullptr;
  fs::path save_dir;   // userdata\tripatron while it runs
  fs::path userdata;   // the userdata folder itself: savestates
  std::string disk_path;
  std::map<std::string, disk::Bytes> disk_files;  // as on the disk
  bool trip = true;          // Trip-A-Tron (its own pad, music and overlay: tripatron.cpp); else Colourspace ST
  std::string title = "Trip-A-Tron";
  std::string state_id = "tripatron";   // its savestates' id (userdata\states\<id>): the game's id
  SDL_Window* window = nullptr;
  SDL_Renderer* renderer = nullptr;
  SDL_Texture* texture = nullptr;
  SDL_Texture* texture_wide = nullptr;  // medium resolution, 640 x 200 (its tool screens)
  SDL_AudioStream* audio = nullptr;
  int view_h = st::kScreenH;
  double mode_hz = 50;  // the rate the fullscreen display mode was picked for
  std::vector<float> wav;
};

constexpr int kRate = 48000;

// The disk's files with the saved ones (userdata\: high scores the games wrote) over them.
std::map<std::string, disk::Bytes> FilesWithSaves(const Context& c) {
  std::map<std::string, disk::Bytes> files = c.disk_files;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(c.save_dir, ec)) {
    if (!e.is_regular_file(ec)) continue;   // (a folder there: only Windows refuses to open one)
    std::string name = e.path().filename().string();
    std::transform(name.begin(), name.end(), name.begin(), ::toupper);
    std::string ext = name.size() > 4 ? name.substr(name.size() - 4) : "";
    if (ext == ".LOG" || ext == ".TXT") continue;  // our log and settings, not game files
    disk::Bytes d;
    if (FILE* f = std::fopen(e.path().string().c_str(), "rb")) {
      d.resize(size_t(fs::file_size(e.path(), ec)));
      d.resize(std::fread(d.data(), 1, d.size(), f));
      std::fclose(f);
      files[name] = std::move(d);
      LOG("using saved %s", name.c_str());
    }
  }
  return files;
}

// After a settings change: every module rereads its settings.
void ApplySettings() {
  trip::LoadSettings();
  cspace::LoadSettings();
  crt::LoadSettings();
}

// A savestate's picture: the frame as shown.
savestate::Info StatePicture(const st::Machine& m) {
  savestate::Info pic;
  pic.w = m.FrameWidth(), pic.h = m.FrameHeight();
  pic.pixels.assign(m.Frame(), m.Frame() + pic.w * pic.h);
  return pic;
}

// Runs Trip-A-Tron (TRIP.PRG from the save folder, where the installer wrote it) until the player leaves.
void RunTrip(Context& c, const std::string& program_name) {
  Options& opt = *c.opt;
  std::string error;
  disk::Program program;
  std::map<std::string, disk::Bytes> files = FilesWithSaves(c);  // saved files too (the installer's output)
  auto it = files.find(program_name);
  if (it == files.end() || !disk::LoadPrg(it->second, &program, &error)) {
    if (error.empty()) error = program_name + " not found";
    std::string msg = c.disk_path + ":\n" + error;
    LOG("%s", msg.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, c.title.c_str(), msg.c_str(), c.window);
    return;
  }
  LOG("starting %s: %zu bytes, %zu relocations", program_name.c_str(), program.text.size(), program.relocs.size());

  auto machine_owner = std::make_unique<st::Machine>();
  st::Machine& machine = *machine_owner;
  machine.trace_tos = opt.trace_tos;
  if (c.trip) {
    machine.Reserve(trip::kKmlReserve);   // (our music KML lives there: tripatron.cpp InjectKml)
    if (auto g = files.find("DEMO2.KML"); g != files.end()) trip::SetGuestBank(g->second);
  }
  if (!machine.Load(program, std::move(files), c.save_dir.string(), &error)) {
    LOG("load failed: %s", error.c_str());
    return;
  }
  input::Reset();
  trip::Reset();
  cspace::Reset();
  if (!c.trip) {
    cspace::SetShowcase(opt.showcase);
    if (opt.trip_music >= 0) cspace::SetMusicMode(opt.trip_music);
  }
  pad::Reset();
  if (!opt.music.empty()) music::StartTestFile(opt.music);
  if (opt.trip_music >= 0) trip::SetMusicMode(opt.trip_music);
  machine.SetSampleRate(kRate);
  LOG("cpu speed while performing x%d", opt.cpu_speed);

  SDL_Window* window = c.window;
  SDL_Renderer* renderer = c.renderer;
  SDL_Texture* texture = c.texture;
  SDL_AudioStream* audio = c.audio;
  const int view_h = c.view_h;
  // (the Lightshow's fill: the picture covers the window, its edges cut - SDL's overscan presentation)
  if (renderer)
    SDL_SetRenderLogicalPresentation(renderer, st::kScreenW, view_h,
                                     opt.showcase && opt.show_fill ? SDL_LOGICAL_PRESENTATION_OVERSCAN
                                                                   : SDL_LOGICAL_PRESENTATION_LETTERBOX);
  if (audio) SDL_ClearAudioStream(audio);

  uint64_t start = SDL_GetTicksNS();
  double frames_due = 0;
  int frame = 0, vsyncs = 0, lock_k = -1;
  // Timing stats, logged every 10 s: game frames and presents per second, longest gap between presents.
  uint64_t stats_start = SDL_GetTicksNS(), last_present = 0, worst_gap = 0;
  int stats_frames = 0, stats_presents = 0;
  bool running = true;
  // The settings (Back, Esc; F1 is Trip-A-Tron's own key): the emulation is suspended while they are open.
  bool menu_resync = false;  // closed: the frame clock starts again from now
  int menu_ticks = 0;
  auto open_menu = [&]() {
    menu::Open(c.title.c_str());
    machine.Audio().clear();
    if (audio) SDL_ClearAudioStream(audio);
    menu_ticks = -1;  // the menu's frames, counted from 0 (tests)
  };
  int menu_at = opt.menu_at;  // (tests)
  auto menu_result = [&](menu::Result r) {
    if (r == menu::Result::kClose) {
      trip::Resync();
      menu::Close();
      menu_resync = true;
    } else if (r == menu::Result::kQuit) {
      menu::Close();
      LOG("left from the settings");
      running = false;
    }
  };
  // Savestates (savestate.h): the menu's SAVE STATES rows, done between frames.
  menu::SetStatePeek([&c](int slot, savestate::Info* info) {
    return savestate::Peek(savestate::SlotPath(c.userdata, c.state_id, slot), c.state_id, info);
  });
  auto do_state = [&](bool save, int slot) {
    const fs::path path = savestate::SlotPath(c.userdata, c.state_id, slot);
    std::string error;
    const savestate::Info picture = save ? StatePicture(machine) : savestate::Info{};
    const bool ok = save ? savestate::Save(path, machine, c.state_id, program_name, &error, &picture)
                         : savestate::Load(path, machine, c.state_id, program_name, &error);
    if (!ok) LOG("savestate: slot %d not %s: %s", slot, save ? "saved" : "loaded", error.c_str());
    if (ok && !save) {  // a moment from elsewhere: no sound queued from before, the frame clock from now
      machine.Audio().clear(), machine.AudioSide().clear();
      if (audio) SDL_ClearAudioStream(audio);
      menu_resync = true;
    }
    return ok;
  };
  // Every event: the settings first (opening them; while open they read the pad / keys themselves).
  auto dispatch = [&](const SDL_Event& e) {
    if (menu::IsOpen()) {
      // Releases still reach the ST (no key left held down); pads connecting too.
      if (e.type == SDL_EVENT_KEY_UP || e.type == SDL_EVENT_GAMEPAD_ADDED || e.type == SDL_EVENT_GAMEPAD_REMOVED)
        input::HandleEvent(e, &machine);
      return;
    }
    if (e.type == SDL_EVENT_GAMEPAD_BUTTON_DOWN && e.gbutton.button == SDL_GAMEPAD_BUTTON_BACK) {
      open_menu();
      return;
    }
    // The keyboard's way in: Esc, as in every program of the collection. Trip-A-Tron's own Esc (the Control Panel,
    // leaving its editors) is Shift + Esc.
    if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_ESCAPE &&
        !(c.trip && (e.key.mod & SDL_KMOD_SHIFT))) {
      open_menu();
      return;
    }
    input::HandleEvent(e, &machine);
  };
  float mouse_x = 0, mouse_y = 0;  // ST mouse movement not sent yet
  if (window) SDL_SetWindowRelativeMouseMode(window, true);
  // Colourspace ST: the picture shown goes through the flash guard (flash_guard.h; Trip-A-Tron has its own
  // calm settings). shown_px = the last frame's picture as shown.
  FlashGuard flash_guard;
  const uint32_t* shown_px = machine.Frame();
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      if (opt.showcase && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_KEY_UP ||
                           e.type == SDL_EVENT_MOUSE_MOTION || e.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                           e.type == SDL_EVENT_MOUSE_BUTTON_UP || e.type == SDL_EVENT_MOUSE_WHEEL))
        continue;  // (--showcase: nothing from the player)
      if (e.type == SDL_EVENT_MOUSE_MOTION) {  // the ST mouse
        mouse_x += e.motion.xrel * 0.25f, mouse_y += e.motion.yrel * 0.25f;
        continue;
      }
      if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat &&
          (e.key.scancode == SDL_SCANCODE_F11 ||
           (e.key.scancode == SDL_SCANCODE_RETURN && (e.key.mod & SDL_KMOD_ALT)))) {
        SDL_SetWindowFullscreen(window, !(SDL_GetWindowFlags(window) & SDL_WINDOW_FULLSCREEN));
        continue;
      }
      if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && e.key.scancode == SDL_SCANCODE_F9) {
        crt::Toggle();
        continue;
      }
      dispatch(e);
    }
    if (menu::IsOpen()) {  // the menu's own frame: it reads the pad / keys
      ++menu_ticks;
      menu::Update(input::FirstPad());
      menu_result(menu::TakeResult());
    }
    if (menu::StateRequest req; menu::TakeStateRequest(&req) && do_state(req.save, req.slot) && !req.save) {
      trip::Resync();  // loaded: back to the program at once
      menu::Close();
    }
    if (frame % 50 == 0 && settings::Reload()) {  // edited while running
      trip::LoadSettings();
      crt::LoadSettings();
    }

    // Pacing. If the display's refresh is a whole multiple k of the ST's frame rate, one frame every k vsyncs
    // (presents block on vsync): even motion. Otherwise frames are due by the wall clock (at most a few at once
    // after a stall), shown on the next refresh.
    int run = 1;
    if (menu::IsOpen()) {
      run = 0;
    } else if (!opt.headless) {
      double hz = machine.FrameHz();
      if (opt.match_refresh && window && std::fabs(hz - c.mode_hz) > 1) {
        ChooseFullscreenMode(window, hz);
        c.mode_hz = hz;
      }
      double refresh = DisplayRefresh(window);
      int k = refresh > 0 ? int(std::lround(refresh / hz)) : 0;
      if (k < 1 || std::fabs(refresh / k - hz) > hz * 0.005) k = 0;
      double t = double(SDL_GetTicksNS() - start) / 1e9;
      if (menu_resync) frames_due = t * hz, vsyncs = 0, menu_resync = false;  // the menu was open
      if (k != lock_k) {
        LOG("pacing: %s (display %.3f Hz, game %.3f Hz)", k ? "locked to vsync" : "by the clock", refresh, hz);
        lock_k = k;
        vsyncs = 0;
        frames_due = t * hz;
      }
      if (k) {
        run = vsyncs++ % k == 0 ? 1 : 0;
      } else {
        if (t * hz - frames_due > 6) frames_due = t * hz;  // resync after a stall
        run = std::max(0, std::min(int(t * hz - frames_due), 3));
        // Present only new frames, and wait for the next one in between: on a variable refresh display the screen
        // then refreshes at the ST's 50 Hz - smooth.
        if (run == 0) {
          double wait = (frames_due + 1 - t * hz) / hz;
          if (wait > 0) SDL_DelayPrecise(uint64_t(std::min(wait, 0.02) * 1e9));
          continue;
        }
      }
    }
    if (menu_at >= 0 && frame >= menu_at && !menu::IsOpen()) {  // (tests: --menu-at)
      menu_at = -1;
      open_menu();
    }
    for (int i = 0; i < run && running && !menu::IsOpen(); ++i) {
      frames_due += 1;
      if (frame == opt.state_save_frame || frame == opt.state_load_frame) {  // (tests)
        const bool save = frame == opt.state_save_frame;
        std::string error;
        const fs::path path(save ? opt.state_save_file : opt.state_load_file);
        bool ok = save ? savestate::Save(path, machine, c.state_id, program_name, &error)
                       : savestate::Load(path, machine, c.state_id, program_name, &error);
        LOG("state test: %s at frame %d: %s", save ? "save" : "load", frame, ok ? "ok" : error.c_str());
      }
      SDL_MouseButtonFlags mb = opt.headless || opt.showcase ? 0 : SDL_GetMouseState(nullptr, nullptr);
      uint8_t buttons = uint8_t((mb & SDL_BUTTON_LMASK ? 2 : 0) | (mb & SDL_BUTTON_RMASK ? 1 : 0));
      // Scripted mouse and pad (tests): mleft, mright, mx<dx>, my<dy> (per frame); pad: gl<degrees>@<deflection>
      // (left stick), gr<degrees>@<deflection> / gry<value> (right stick), glt, grt, grt@<0..1> (triggers), ga gb
      // gx gy glb grb gstart gback gup gdown gleft gright gl3 gr3 (buttons).
      trip::TestPad tp;
      bool test_pad = false;
      for (const auto& p : opt.presses) {
        if (frame < p.frame || frame >= p.frame + p.length) continue;
        if (p.what.rfind("gl", 0) == 0 && p.what.size() > 2 && p.what[2] != 't' && p.what != "gl3") {
          double deg = std::atof(p.what.c_str() + 2), mag = std::atof(p.what.c_str() + p.what.find('@') + 1);
          tp.lx = float(std::cos(deg * 3.14159265 / 180) * mag), tp.ly = float(std::sin(deg * 3.14159265 / 180) * mag);
          test_pad = true;
        }
        if (p.what.rfind("gry", 0) == 0) tp.ry = float(std::atof(p.what.c_str() + 3)), test_pad = true;
        if (p.what.rfind("gr", 0) == 0 && p.what.find('@') != std::string::npos && p.what.rfind("grt", 0) != 0) {
          double deg = std::atof(p.what.c_str() + 2), mag = std::atof(p.what.c_str() + p.what.find('@') + 1);
          tp.rx = float(std::cos(deg * 3.14159265 / 180) * mag), tp.ry = float(std::sin(deg * 3.14159265 / 180) * mag);
          test_pad = true;
        }
        static const std::pair<const char*, SDL_GamepadButton> kButtons[] = {
            {"ga", SDL_GAMEPAD_BUTTON_SOUTH},          {"gb", SDL_GAMEPAD_BUTTON_EAST},
            {"gx", SDL_GAMEPAD_BUTTON_WEST},           {"gy", SDL_GAMEPAD_BUTTON_NORTH},
            {"gstart", SDL_GAMEPAD_BUTTON_START},      {"gback", SDL_GAMEPAD_BUTTON_BACK},
            {"gup", SDL_GAMEPAD_BUTTON_DPAD_UP},       {"gdown", SDL_GAMEPAD_BUTTON_DPAD_DOWN},
            {"gleft", SDL_GAMEPAD_BUTTON_DPAD_LEFT},   {"gright", SDL_GAMEPAD_BUTTON_DPAD_RIGHT},
            {"glb", SDL_GAMEPAD_BUTTON_LEFT_SHOULDER}, {"grb", SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
            {"gl3", SDL_GAMEPAD_BUTTON_LEFT_STICK},    {"gr3", SDL_GAMEPAD_BUTTON_RIGHT_STICK}};
        for (const auto& [name, b] : kButtons)
          if (p.what == name) tp.buttons |= 1u << b, test_pad = true;
        if (p.what == "glt") tp.lt = 1, test_pad = true;
        if (p.what == "grt") tp.rt = 1, test_pad = true;
        if (p.what.rfind("grt@", 0) == 0) tp.rt = float(std::atof(p.what.c_str() + 4)), test_pad = true;
        if (p.what == "mleft") buttons |= 2;
        if (p.what == "mright") buttons |= 1;
        if (p.what.rfind("mx", 0) == 0) mouse_x += float(std::atof(p.what.c_str() + 2));
        if (p.what.rfind("my", 0) == 0) mouse_y += float(std::atof(p.what.c_str() + 2));
      }
      if (test_pad) {
        pad::SetTest({true, tp.lx, tp.ly, tp.rx, tp.ry, tp.lt, tp.rt, tp.buttons});
        trip::SetTestPad(tp);
        cspace::SetTestPad(tp);
      }
      pad::Poll(input::FirstPad());
      int dx = int(mouse_x), dy = int(mouse_y);
      mouse_x -= float(dx), mouse_y -= float(dy);
      if (opt.showcase && c.trip) {  // starts itself: a left click on the title, then Esc on the Control Panel
        static int title_frames = 0, panel_frames = 0, state_was = -99;
        const int state = trip::State(machine);
        if (state != state_was) LOG("showcase: Trip-A-Tron state %d at frame %d", state, frame), state_was = state;
        // (8: "press left button for mouse"; 1: the title) - a click, again every 60 frames while it stays
        if (state == 8 || state == 1) {
          if (++title_frames % 60 >= 25 && title_frames % 60 < 30) buttons = 2;
        } else {
          title_frames = 0;
        }
        if (state == 2 && ++panel_frames == 25) machine.KeyEvent(0x01, true);
        if (state == 2 && panel_frames == 28) machine.KeyEvent(0x01, false);
        if (state != 2) panel_frames = 0;
      }
      if (c.trip) trip::Update(&machine, input::FirstPad(), dx, dy, buttons);
      else {
        cspace::Update(&machine, input::FirstPad(), dx, dy, buttons);
        // Its strobes (T continuous, Q single) turn colour 0 white ($777) for 2-5 frames - 10 a second for T: the
        // calm background makes them a glow / a soft pulse (photosensitivity, PLAN.md; tools/flash_check.py).
        static const bool raw_strobe = SDL_getenv("CST_RAW_STROBE") != nullptr;  // tests: the guard alone
        machine.SetCalmBackground(!raw_strobe);
      }
      for (const auto& p : opt.presses) {  // scripted input (tests)
        if (frame < p.frame || frame >= p.frame + p.length) continue;
        if (p.what[0] == 'j') {
          int port;
          uint8_t bits = PressBits(p.what, &port);
          machine.SetJoystick(port, bits);
        } else if (p.what.rfind("pad", 0) == 0) {  // pad<button>: SDL gamepad button name (back...)
          if (frame != p.frame && frame != p.frame + p.length - 1) continue;
          SDL_Event be{};
          be.type = frame == p.frame ? SDL_EVENT_GAMEPAD_BUTTON_DOWN : SDL_EVENT_GAMEPAD_BUTTON_UP;
          be.gbutton.button = uint8_t(SDL_GetGamepadButtonFromString(p.what.c_str() + 3));
          dispatch(be);
        } else if (p.what[0] != 'g' && p.what[0] != 'm' && (frame == p.frame || frame == p.frame + p.length - 1)) {
          SDL_Scancode sc = SDL_GetScancodeFromName(p.what.c_str());
          SDL_Event ke{};
          ke.type = frame == p.frame ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
          ke.key.scancode = sc;
          input::HandleEvent(ke, &machine);
        }
      }
      for (const auto& p : opt.pokes) {
        if (p.frame != frame) continue;
        uint8_t* at = machine.Ram() + ((p.offset & 0x80000000u) ? (p.offset & 0xFFFFFF) : machine.TextBase() + p.offset);
        at[0] = uint8_t(p.value >> 8), at[1] = uint8_t(p.value);
      }
      if (opt.dump_every > 0 && frame % opt.dump_every == 0) {
        std::string path = opt.dump_prefix + std::to_string(frame) + ".bin";
        if (FILE* f = std::fopen(path.c_str(), "wb")) std::fwrite(machine.Ram(), 1, machine.RamSize(), f), std::fclose(f);
      }
      if (frame == opt.dump_frame) {
        if (FILE* f = std::fopen(opt.dump_file.c_str(), "wb")) {
          std::fwrite(machine.Ram(), 1, machine.RamSize(), f);
          std::fclose(f);
          LOG("RAM dumped to %s", opt.dump_file.c_str());
        }
      }
      if (frame == opt.profile_from) g_profile_base = machine.TextBase(), cpu::g_profile = ProfileHook;
      if (frame == opt.profile_to) cpu::g_profile = nullptr, WriteProfile(opt.profile_file);
      // The faster CPU while performing (state 0): its drawing keeps up; the rest runs at the ST's own speed.
      const bool forced = opt.cpu_all && frame >= opt.cpu_all_from;
      machine.SetCpuSpeed(forced ? opt.cpu_all : c.trip && trip::State(machine) == 0 ? opt.cpu_speed : 1);
      if (!machine.RunFrame()) running = false;
      ++frame;
      ++stats_frames;
      machine.TakeSwaps();
      machine.TakeVbls();
      if (frame >= opt.palette_from && frame <= opt.palette_to) {
        std::string line;
        for (int i = 0; i < 16; ++i) {
          char buf[8];
          std::snprintf(buf, sizeof(buf), " %03X", machine.Palette()[i]);
          line += buf;
        }
        if (machine.CalmBackground()) {
          char buf[48];
          const float* cc = machine.CalmColour();
          std::snprintf(buf, sizeof(buf), "  shown 0: %.2f %.2f %.2f", cc[0], cc[1], cc[2]);
          line += buf;
        }
        LOG("frame %d palette:%s", frame, line.c_str());
      }
      if (!opt.watches.empty() && frame % opt.watch_step == 0) {
        std::string line;
        for (uint32_t w : opt.watches) {
          bool abs = w & 0x80000000u;  // @<hex>: an absolute address
          w &= 0x7FFFFFFFu;
          const uint8_t* at = machine.Ram() + (abs ? 0 : machine.TextBase()) + w;
          char buf[32];
          std::snprintf(buf, sizeof(buf), " %s%X=%d", abs ? "@" : "", w, int16_t(at[0] << 8 | at[1]));
          line += buf;
        }
        LOG("frame %d:%s", frame, line.c_str());
      }
      auto shot = opt.shots.find(frame);
      if (shot != opt.shots.end()) SaveShot(machine, shot->second);
      shown_px = c.trip || machine.FrameWidth() != st::kScreenW
                     ? machine.Frame()
                     : flash_guard.Apply(machine.Frame(), unsigned(machine.FrameWidth()),
                                         unsigned(machine.FrameHeight()), frame / 50.0);
      static std::FILE* lumalog = opt.lumalog.empty() ? nullptr : std::fopen(opt.lumalog.c_str(), "w");
      if (lumalog) LogLuma(lumalog, frame, shown_px, machine.FrameWidth(), machine.FrameHeight());
      if (opt.frames && frame >= opt.frames) running = false;
    }

    std::vector<float>& samples = machine.Audio();
    std::vector<float>& side = machine.AudioSide();
    if (!samples.empty()) {  // the master volume (squared: 0.5 = -12 dB)
      double v = std::clamp(settings::Get("volume", 1.0), 0.0, 1.0);
      float gain = float(v * v);
      if (gain != 1.0f)
        for (float& x : samples) x = std::clamp(x * gain, -1.0f, 1.0f);
    }
    if (!opt.wav.empty()) c.wav.insert(c.wav.end(), samples.begin(), samples.end());
    if (audio && !samples.empty()) {
      // Keep about 50 ms queued: play up to 0.5% faster or slower (vsync-locked, the ST runs at the display's
      // rate), and drop audio if we got far ahead (after a stall).
      int queued = SDL_GetAudioStreamQueued(audio) / int(2 * sizeof(float));  // (stereo frames)
      if (queued > kRate / 5) SDL_ClearAudioStream(audio), queued = 0;
      const double target = kRate * 0.05;
      SDL_SetAudioStreamFrequencyRatio(audio, float(std::clamp(1.0 + (queued - target) / target * 0.005, 0.995, 1.005)));
      static std::vector<float> lr;
      lr.resize(samples.size() * 2);
      for (size_t i = 0; i < samples.size(); ++i) lr[2 * i] = lr[2 * i + 1] = samples[i];
      SDL_PutAudioStreamData(audio, lr.data(), int(lr.size() * sizeof(float)));
    }
    samples.clear();
    side.clear();

    if (renderer) {
      // Medium resolution (640 wide: some tool screens) has its own texture, drawn into the same picture.
      SDL_Texture* shown = machine.FrameWidth() > st::kScreenW && c.texture_wide ? c.texture_wide : texture;
      SDL_UpdateTexture(shown, nullptr, shown_px, machine.FrameWidth() * 4);
      SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
      SDL_RenderClear(renderer);
      SDL_FRect view{0, 0, float(st::kScreenW), float(view_h)};
      crt::DrawPicture(renderer, shown, view);
      const char* hint = menu::IsOpen() || opt.showcase ? nullptr : c.trip ? input::Hint(&machine) : cspace::Hint();
      if (hint) {  // 8x8 font in the logical space, lines at the top (its Control Panel fills the bottom)
        std::vector<std::string> lines;
        for (const char* p = hint; *p;) {
          const char* nl = std::strchr(p, '\n');
          lines.emplace_back(p, nl ? nl : p + std::strlen(p));
          p = nl ? nl + 1 : p + std::strlen(p);
        }
        float y = 4.0f;
        for (const std::string& line : lines) {
          float w = float(line.size() * 8), x = (st::kScreenW - w) / 2;
          SDL_FRect box{x - 4, y - 1, w + 8, 10};
          SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
          SDL_RenderFillRect(renderer, &box);
          SDL_SetRenderDrawColor(renderer, 255, 255, 255, 255);
          glyphs::Text(renderer, x, y, line);
          y += 10;
        }
      }
      if (!menu::IsOpen() && !opt.showcase && c.trip) trip::DrawOverlay(renderer, float(view_h));
      if (menu::IsOpen()) {
        menu::Render(renderer);
        auto ms = opt.menushots.find(menu_ticks);
        if (ms != opt.menushots.end()) SaveRenderShot(renderer, ms->second);
      }
      auto rshot = opt.rshots.find(frame);
      if (rshot != opt.rshots.end() && !menu::IsOpen()) SaveRenderShot(renderer, rshot->second);
#ifndef _WIN32
      show_frames::Publish(renderer);   // (the macOS Lightshow: none without --show-frames)
#endif
      SDL_RenderPresent(renderer);
      uint64_t now = SDL_GetTicksNS();
      if (last_present) worst_gap = std::max(worst_gap, now - last_present);
      last_present = now;
      ++stats_presents;
      if (now - stats_start >= 10'000'000'000ull) {
        double secs = double(now - stats_start) / 1e9;
        LOG("timing: %.2f frames/s, %.2f presents/s, longest present gap %.1f ms", stats_frames / secs,
            stats_presents / secs, double(worst_gap) / 1e6);
        stats_start = now, stats_frames = stats_presents = 0, worst_gap = 0;
      }
    }
  }
  menu::Close();
  menu::SetStatePeek(nullptr);
  if (window) SDL_SetWindowRelativeMouseMode(window, false);
  if (audio) SDL_ClearAudioStream(audio);
  LOG("%s ended after %d frames", program_name.c_str(), frame);
}

// An installer (Trip-A-Tron's TRIP1.TOS) writes the program and its data files to a blank disk: here that's the
// game's save folder. Run once, unseen and fast, until the program is written (the last file; then it waits).
bool Install(Context& c, const games::Game& g, const std::map<std::string, disk::Bytes>& files) {
  disk::Program program;
  std::string error;
  auto it = files.find(g.install);
  if (it == files.end() || !disk::LoadPrg(it->second, &program, &error)) return false;
  LOG("installing %s into %s", g.name.c_str(), c.save_dir.string().c_str());
  auto machine = std::make_unique<st::Machine>();
  if (!machine->Load(program, files, c.save_dir.string(), &error)) return false;
  machine->SetCpuSpeed(8);
  machine->SetSampleRate(kRate);
  for (int frame = 0; frame < 30000; ++frame) {
    if (!machine->RunFrame()) break;
    machine->Audio().clear();
    if (frame % 25) continue;
    std::error_code ec;
    if (fs::exists(c.save_dir / g.program, ec)) {
      LOG("installed after %d frames", frame);
      return true;
    }
    SDL_Event e;
    while (SDL_PollEvent(&e))
      if (e.type == SDL_EVENT_QUIT) return false;
    if (c.renderer) {  // a word while it works
      SDL_SetRenderLogicalPresentation(c.renderer, 320, 200, SDL_LOGICAL_PRESENTATION_LETTERBOX);
      SDL_SetRenderDrawColor(c.renderer, 0, 0, 0, 255);
      SDL_RenderClear(c.renderer);
      SDL_SetRenderDrawColor(c.renderer, 200, 200, 210, 255);
      std::string msg = "INSTALLING " + g.name;
      SDL_RenderDebugText(c.renderer, 160 - 4 * float(msg.size()), 96,
                          (msg + std::string(size_t((frame / 25) % 4), '.')).c_str());
      SDL_RenderPresent(c.renderer);
    }
  }
  return false;
}

// Trip-A-Tron's folder, its save folder (installed there first), then RunTrip.
void RunEntry(Context& c, const games::Game& g) {
  auto fail = [&](const std::string& msg) {
    LOG("%s", msg.c_str());
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, g.name.c_str(), msg.c_str(), c.window);
  };
  if (g.source.empty())
    return fail(games::IsColourspace(g)
                    ? "Colourspace ST's disk (an .msa or .st image with YAK.PRG on it) wasn't found in game\\ next to "
                      "the program or in a Private\\ folder above it."
                    : "Trip-A-Tron's files (the folder with TRIP1.TOS) weren't found in game\\ next to the program or "
                      "in a Private\\ folder above it.");
  std::string error;
  std::map<std::string, disk::Bytes> files = games::ReadSource(g.source, &error);
  if (files.empty()) return fail(g.source.string() + ":\n" + (error.empty() ? "no files" : error));
  c.save_dir = games::SaveDir(g, c.userdata);
  std::error_code ec;
  fs::create_directories(c.save_dir, ec);
  c.disk_files = files;
  c.disk_path = g.source.string();
  if (!g.install.empty() && !fs::exists(c.save_dir / g.program, ec) && !Install(c, g, files))
    return fail(g.name + " couldn't be installed from " + g.source.string());
  crt::SetGame(g.id);  // its own CRT look
  RunTrip(c, g.program);
  crt::SetGame("");
}

}  // namespace

int main(int argc, char** argv) {
  Options opt = ParseArgs(argc, argv);
  Context c;
  c.opt = &opt;
  // The log: --log, else userdata\tripatron.log next to the exe.
  std::error_code ec;
  c.userdata = opt.userdata.empty() ? UserDataDir(ExeDir()) : fs::path(opt.userdata);
  c.save_dir = c.userdata;
  fs::create_directories(c.userdata, ec);
  logging::Open(opt.log.empty() ? (c.userdata / "tripatron.log").string().c_str() : opt.log.c_str());
  InstallCrashHandler();

  // Settings (userdata\settings.txt, key=value; reread while running when it changes).
  settings::Load((c.userdata / "settings.txt").string());
  // Fullscreen is borderless at the desktop's mode; setting fullscreen_exclusive=1 switches the display to a refresh
  // rate that is a multiple of the ST's instead.
  if (settings::Get("fullscreen_exclusive", 0) == 0) opt.match_refresh = false;
  menu::SetApply([]() { ApplySettings(); });
  input::SetNoPads(opt.showcase);
  if (opt.showcase && opt.trip_music < 0) opt.trip_music = 2;   // (the music in full charge)
  trip::LoadSettings();
  const games::Game game = games::Find(opt.program, opt.disk);
  c.trip = !games::IsColourspace(game);
  if (!c.trip) c.title = "Colourspace ST";
  c.state_id = game.id;
  settings::Save();  // so every setting is in the file, with its default

  SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");  // the window/taskbar icon: our resource 1
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMEPAD)) {
    LOG("SDL_Init: %s", SDL_GetError());
    return 1;
  }
  input::Init();
  LogDisplayModes();

  // Picture height in a 320-wide space: PAL pixel aspect (14.75 / 8) / 2 = 0.92 -> 200 / 0.92 = 217.
  c.view_h = opt.pal_aspect ? int(std::lround(st::kScreenH * 2.0 * 8.0 / 14.75)) : st::kScreenH;
  if (!opt.headless) {
    c.window = SDL_CreateWindow(c.title.c_str(), opt.window_w > 0 ? opt.window_w : st::kScreenW * 4,
                                opt.window_h > 0 ? opt.window_h : st::kScreenH * 4,
                                SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                                    (opt.show_x != INT_MIN ? SDL_WINDOW_HIDDEN | SDL_WINDOW_NOT_FOCUSABLE | LS_SHOWCASE_WINDOW_EXTRA : 0));
    if (c.window && opt.show_x != INT_MIN) {   // the Lightshow: off-screen from the start (the launcher never moves it)
      // a tool window (no taskbar button), set while hidden, in our own process - not SDL's UTILITY flag: that makes
      // an owned window (a hidden parent), which the launcher's search for our window passes over
#ifdef _WIN32
      if (HWND h = static_cast<HWND>(SDL_GetPointerProperty(SDL_GetWindowProperties(c.window),
                                                           SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)))
        SetWindowLongPtrW(h, GWL_EXSTYLE, (GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW);
#endif
      SDL_SetWindowPosition(c.window, opt.show_x, opt.show_y);
      SDL_ShowWindow(c.window);
    }
    c.renderer = crt::CreateRenderer(c.window);
    if (c.renderer) crt::Init(c.renderer);
    SDL_SetRenderVSync(c.renderer, 1);
    if (opt.match_refresh) ChooseFullscreenMode(c.window, 50.0);
    if (opt.fullscreen) SDL_SetWindowFullscreen(c.window, true);
    menu::SetWindow(c.window);
    c.texture = SDL_CreateTexture(c.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, st::kScreenW,
                                  st::kScreenH);
    SDL_SetTextureScaleMode(c.texture, SDL_SCALEMODE_PIXELART);  // sharp, and even at non-integer scales
    c.texture_wide = SDL_CreateTexture(c.renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                       st::kMaxFrameW, st::kScreenH);
    SDL_SetTextureScaleMode(c.texture_wide, SDL_SCALEMODE_PIXELART);
    SDL_AudioSpec spec{SDL_AUDIO_F32, 2, kRate};
    c.audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
    if (c.audio) SDL_ResumeAudioStreamDevice(c.audio);
    else LOG("no audio: %s", SDL_GetError());
  }

  RunEntry(c, game);

  if (!opt.wav.empty()) SaveWav(opt.wav, c.wav, kRate);
  input::Shutdown();
  if (c.audio) SDL_DestroyAudioStream(c.audio);
  if (c.texture) SDL_DestroyTexture(c.texture);
  if (c.texture_wide) SDL_DestroyTexture(c.texture_wide);
  crt::Shutdown();
  if (c.renderer) SDL_DestroyRenderer(c.renderer);
  if (c.window) SDL_DestroyWindow(c.window);
  SDL_Quit();
  return 0;
}
