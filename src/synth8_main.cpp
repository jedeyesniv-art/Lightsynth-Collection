// synth8_main.cpp - the collection's 8-bit light synths, each on its machine's libretro core (a DLL next to the
// program), performed by the player and / or by the music (performer.h):
//
//   psychedelia.exe   Psychedelia (Commodore 64, 1984)   vice_x64_libretro.dll   Psychedelia (1984)(Llamasoft).d64
//   colourspace.exe   Colourspace (Atari 800, 1985)       atari800_libretro.dll   Colourspace A.atr
//
// One program; it is the title its file is named after (or --title=psychedelia|colourspace). Options:
//   [disk image]                          (found next to the program, in game\, or in Private\ up the tree)
//   --headless --frames=N                 run N frames without a window (tests; default 1200)
//   --shot=F:<file.bmp>                   save the picture after frame F (repeatable)
//   --joy=F:<dirs>[:len]                  hold the joystick from frame F: any of u d l r f (fire); default 6 frames
//   --key=F:<retrok number or name>[:len] hold a key from frame F (names: a-z 0-9 space return f1-f8 ...)
//   --music=<file>                        listen to this file instead of the PC (tests)
//   --set=key=value / --opt=key=value     a setting / a core option for this run
//   --userdata=<dir>, --winsize=WxH, --frameshot=F:<bmp>, --menu=F (menu open at F), --from-launcher
// The PC keyboard is the machine's keyboard (the manuals apply), except Esc / F10 = settings menu, F11 = fullscreen.
// The Atari's own Esc (a preset key) is the key left of 1, where the Atari has it. (The C64 has none.)
// Pad: stick / d-pad = joystick, A = fire, LB / RB = previous / next preset, X = symmetry, Y = pattern,
// Start = music mode (off / pulse / full), Back = menu.
#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>
#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>
#include <vector>

#include "../third_party/vice-libretro/libretro-common/include/libretro.h"
#ifndef _WIN32
#include "show_frames.h"   // (the macOS Lightshow: our frames to the launcher)
#endif
#include "platform.h"
#include "controls.h"
#include "crt.h"
#include "flash_guard.h"
#include "crt_menu.h"
#include "lr_host.h"
#include "menu.h"
#include "music.h"
#include "performer.h"
#include "show_pad.h"
#include "synth8_hud.h"
#include "synth8_play.h"
#include "runlog.h"
#include "settings.h"
#include "user_data.h"
#include "volume.h"

namespace fs = std::filesystem;

namespace {

struct Title {
  const char* id;           // settings / logs / volume name
  const char* name;         // window title, menu
  const char* core;         // the core DLL
  std::vector<const char*> content;   // disk image names to look for
  std::vector<std::pair<const char*, const char*>> options;   // core options
  const play::Instrument& (*instrument)();
  float accent[3];
  double speed_x, speed_y;  // cursor speed, screen units a second (measured; the performer's estimate)
  double width, height;
  const char* defaults;     // settings file text
  // The Lightshow (--showcase): the part of the core's frame that is the light synth - no border, no text line
  // (x, y, w, h in the frame's pixels; measured 2026-11-23 from 20 showcase frames each).
  int show_crop[4];
};

const char* kPsyDefaults = R"(# Psychedelia (Commodore 64) settings.
fullscreen = 1
vsync = 1
# Music: 0 = off, 1 = pulse (the music moves the cursor and fires), 2 = full (and makes choices at clear moments).
music_mode = 2
)";

const char* kCsDefaults = R"(# Colourspace (Atari 800) settings.
fullscreen = 1
vsync = 1
# Music: 0 = off, 1 = pulse (the music moves the cursor and fires), 2 = full (and makes choices at clear moments).
music_mode = 2
)";

const Title kTitles[] = {
    {"psychedelia", "Psychedelia", "vice_x64_libretro" LS_CORE_EXT,
     {"Psychedelia (1984)(Llamasoft).d64", "psychedelia.d64", "psychedelia.prg"},
     {{"vice_c64_model", "C64 PAL auto"}, {"vice_joyport", "2"}, {"vice_autostart", "enabled"},
      {"vice_drive_true_emulation", "disabled"}, {"vice_autoloadwarp", "enabled"}, {"vice_statusbar", "disabled"},
      {"vice_statusbar_startup", "disabled"}, {"vice_statusbar_messages", "disabled"},
      {"vice_physical_keyboard_pass_through", "enabled"}, {"vice_crop", "disabled"},
      // (the core's own hotkeys: End restarted the C64, right Ctrl moved the joystick to the other port)
      {"vice_mapper_reset", "---"}, {"vice_mapper_joyport_switch", "---"}, {"vice_mapper_statusbar", "---"},
      {"vice_mapper_vkbd", "---"}, {"vice_mapper_select", "---"},
      {"vice_mapper_start", "---"}, {"vice_mapper_a", "---"}, {"vice_mapper_x", "---"}, {"vice_mapper_y", "---"},
      {"vice_mapper_l", "---"}, {"vice_mapper_r", "---"}, {"vice_mapper_l2", "---"}, {"vice_mapper_r2", "---"},
      {"vice_mapper_l3", "---"}, {"vice_mapper_r3", "---"}, {"vice_retropad_options", "disabled"}},
     play::Psychedelia, {0.4f, 1.f, 0.5f}, 80, 48, 320, 200, kPsyDefaults,
     // VICE's 384 x 272: the C64 screen at (32, 35); its last text row (24) is Psychedelia's message line
     // (WriteLastLineBufferToScreen: screen RAM + $3C0), so 24 rows of 8 lines
     {32, 35, 320, 192}},
    {"colourspace", "Colourspace", "atari800_libretro" LS_CORE_EXT,
     {"Colourspace A.atr", "colourspace.atr", "colourspace.xex"},
     {{"atari800_system", "400/800 (OS B)"}, {"atari800_ntscpal", "PAL"}, {"atari800_internalbasic", "disabled"},
      {"atari800_sioaccel", "enabled"}, {"atari800_opt1", "disabled"}, {"atari800_resolution", "336x240"}},
     play::Colourspace, {1.f, 0.55f, 0.2f}, 80, 48, 320, 192, kCsDefaults,
     // the 336 x 240 frame: the status line (BUFFER LENGTH, RUNNING PRESET...) on lines 17-24, the drawing below
     {10, 25, 320, 184}},
};

const Title* g_title = &kTitles[0];

// SDL scancode -> RETROK (the keys these machines have).
unsigned RetroKey(SDL_Scancode s) {
  if (s >= SDL_SCANCODE_A && s <= SDL_SCANCODE_Z) return RETROK_a + (s - SDL_SCANCODE_A);
  if (s >= SDL_SCANCODE_1 && s <= SDL_SCANCODE_9) return RETROK_1 + (s - SDL_SCANCODE_1);
  if (s >= SDL_SCANCODE_F1 && s <= SDL_SCANCODE_F8) return RETROK_F1 + (s - SDL_SCANCODE_F1);
  switch (s) {
    case SDL_SCANCODE_0: return RETROK_0;
    case SDL_SCANCODE_RETURN: return RETROK_RETURN;
    case SDL_SCANCODE_BACKSPACE: return RETROK_BACKSPACE;
    case SDL_SCANCODE_TAB: return RETROK_TAB;
    case SDL_SCANCODE_SPACE: return RETROK_SPACE;
    case SDL_SCANCODE_MINUS: return RETROK_MINUS;
    case SDL_SCANCODE_EQUALS: return RETROK_EQUALS;
    case SDL_SCANCODE_LEFTBRACKET: return RETROK_LEFTBRACKET;
    case SDL_SCANCODE_RIGHTBRACKET: return RETROK_RIGHTBRACKET;
    case SDL_SCANCODE_BACKSLASH: return RETROK_BACKSLASH;
    case SDL_SCANCODE_SEMICOLON: return RETROK_SEMICOLON;
    case SDL_SCANCODE_APOSTROPHE: return RETROK_QUOTE;
    case SDL_SCANCODE_GRAVE:   // (the C64's left arrow, Psychedelia's first preset key; Colourspace's is Esc)
      return std::strcmp(g_title->id, "colourspace") == 0 ? RETROK_ESCAPE : RETROK_BACKQUOTE;
    case SDL_SCANCODE_COMMA: return RETROK_COMMA;
    case SDL_SCANCODE_PERIOD: return RETROK_PERIOD;
    case SDL_SCANCODE_SLASH: return RETROK_SLASH;
    case SDL_SCANCODE_CAPSLOCK: return RETROK_CAPSLOCK;
    case SDL_SCANCODE_INSERT: return RETROK_INSERT;
    case SDL_SCANCODE_HOME: return RETROK_HOME;
    case SDL_SCANCODE_PAGEUP: return RETROK_PAGEUP;
    case SDL_SCANCODE_DELETE: return RETROK_DELETE;
    case SDL_SCANCODE_END: return RETROK_END;
    case SDL_SCANCODE_PAGEDOWN: return RETROK_PAGEDOWN;
    case SDL_SCANCODE_RIGHT: return RETROK_RIGHT;
    case SDL_SCANCODE_LEFT: return RETROK_LEFT;
    case SDL_SCANCODE_DOWN: return RETROK_DOWN;
    case SDL_SCANCODE_UP: return RETROK_UP;
    case SDL_SCANCODE_LCTRL: return RETROK_LCTRL;
    case SDL_SCANCODE_LSHIFT: return RETROK_LSHIFT;
    case SDL_SCANCODE_LALT: return RETROK_LALT;
    case SDL_SCANCODE_RCTRL: return RETROK_RCTRL;
    case SDL_SCANCODE_RSHIFT: return RETROK_RSHIFT;
    case SDL_SCANCODE_RALT: return RETROK_RALT;
    case SDL_SCANCODE_NONUSBACKSLASH: return RETROK_LESS;
    default: return 0;
  }
}

unsigned KeyByName(const std::string& n) {
  if (n.size() == 1 && n[0] >= 'a' && n[0] <= 'z') return RETROK_a + (n[0] - 'a');
  if (n.size() == 1 && n[0] >= '0' && n[0] <= '9') return RETROK_0 + (n[0] - '0');
  if (n.size() == 2 && n[0] == 'f' && n[1] >= '1' && n[1] <= '8') return RETROK_F1 + (n[1] - '1');
  if (n == "space") return RETROK_SPACE;
  if (n == "return") return RETROK_RETURN;
  if (n == "esc") return RETROK_ESCAPE;
  if (n == "shift") return RETROK_LSHIFT;
  if (n == "ctrl") return RETROK_LCTRL;
  if (n == "caps") return RETROK_CAPSLOCK;
  return unsigned(std::atoi(n.c_str()));
}

struct Shot { int frame; std::string path; };
struct Hold { int frame, len; unsigned key; int joy; };   // joy: bits 1 u, 2 d, 4 l, 8 r, 16 fire

// The core's frame dimmed by the safe strobe's pulse (play::Frame::light), when it is on.
const lr::Frame& Pulsed(const lr::Frame& f, float light) {
  if (light >= 0.999f) return f;
  static lr::Frame lit;
  lit.width = f.width;
  lit.height = f.height;
  lit.pixels.resize(f.pixels.size());
  const uint32_t k = uint32_t(std::clamp(light, 0.f, 1.f) * 256.f);
  for (size_t i = 0; i < f.pixels.size(); ++i) {
    const uint32_t p = f.pixels[i];
    lit.pixels[i] = ((((p >> 16) & 0xFF) * k >> 8) << 16) | ((((p >> 8) & 0xFF) * k >> 8) << 8) | ((p & 0xFF) * k >> 8);
  }
  return lit;
}

// The picture as shown: the core's frame, dimmed by the safe strobe's pulse (play::Frame::light) when it is on, then
// through the flash guard (flash_guard.h; t = the frame's time in seconds). SYNTH8_RAW_STROBE=1: neither (tests).
const lr::Frame& Lit(const lr::Frame& f, float light, double t) {
  static const bool raw = std::getenv("SYNTH8_RAW_STROBE") != nullptr;
  static FlashGuard guard;
  static lr::Frame guarded;
  const lr::Frame& pulsed = Pulsed(f, light);
  if (raw || !pulsed.width) return pulsed;
  const uint32_t* px = guard.Apply(pulsed.pixels.data(), pulsed.width, pulsed.height, t);
  if (px == pulsed.pixels.data()) return pulsed;
  static int logged = 0;
  if (guard.Engaged() >= logged + 50 || logged == 0) {   // (every 50 frames held)
    std::fprintf(stderr, "flash guard: %d frames held back from flashing\n", guard.Engaged());
    logged = guard.Engaged();
  }
  guarded.width = pulsed.width;
  guarded.height = pulsed.height;
  guarded.pixels.assign(px, px + pulsed.pixels.size());
  return guarded;
}

// --lumalog (tests: tools/flash_check.py): the picture's mean relative luminance (WCAG 2.x: linear sRGB, 0..1),
// whole and per quarter (top left, top right, bottom left, bottom right), one line per frame.
void LogLuma(std::FILE* o, int frame, const lr::Frame& f) {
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
  const unsigned w = f.width, h = f.height;
  for (unsigned y = 0; y < h; ++y)
    for (unsigned x = 0; x < w; ++x) {
      const uint32_t p = f.pixels[size_t(y) * w + x];
      q[(y >= h / 2 ? 2 : 0) + (x >= w / 2 ? 1 : 0)] +=
          0.2126f * lin[(p >> 16) & 0xFF] + 0.7152f * lin[(p >> 8) & 0xFF] + 0.0722f * lin[p & 0xFF];
    }
  const double n = (std::max)(1.0, double(w) * h / 4);   // (windows.h's max macro)
  std::fprintf(o, "%d %.4f %.4f %.4f %.4f %.4f\n", frame, (q[0] + q[1] + q[2] + q[3]) / (4 * n), q[0] / n, q[1] / n,
               q[2] / n, q[3] / n);
}

bool WriteBmp(const std::string& path, const lr::Frame& f) {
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

std::string FindContent(const std::string& given) {
  if (!given.empty()) return given;
  fs::path d(SDL_GetBasePath());
  for (int up = 0; up < 4; ++up, d = d.parent_path()) {
    for (const char* n : g_title->content)
      for (const fs::path& p : {d / n, d / "game" / n, d / "Private" / n, d / "Private" / "Antic Colourspace" / n})
        if (fs::exists(p)) return p.string();
    if (d == d.parent_path()) break;
  }
  return {};
}

enum MenuAction { kReset = menu::kGameAction };
enum Fn { kNone, kFire, kFireLock, kKeep, kPrevPreset, kNextPreset, kBank, kRandom, kStyle, kLook, kOneShot,
          kMusicMode, kFnCount };

void InstallMenu(bool from_launcher) {
  // (A / B swapped 2026-11-24 to match Trip-A-Tron: A = surprise me in all three, B = an
  // accent) A random, B one-shot, X style, Y look, LB / RB preset, LT bank, RT fire (half pressed: pulsed),
  // Start music, L3 keep the right stick's values, R3 fire lock. Fixed: left stick = joystick, right stick =
  // pulse / size, d-pad up / down = symmetry, left / right = shape, Back = menu.
  //                                             a        b         x       y      lb           rb           lt     rt     start       ls     rs
  const int defaults[controls::kButtonCount] = {kRandom, kOneShot, kStyle, kLook, kPrevPreset, kNextPreset, kBank, kFire, kMusicMode, kKeep, kFireLock};
  const bool cs = std::string(g_title->id) == "colourspace";
  controls::Setup({{"fire", "Fire"},
                   {"fire_lock", "Fire lock on / off"},
                   {"keep", "Keep pulse and size"},
                   {"prev_preset", "Previous preset"},
                   {"next_preset", "Next preset"},
                   {"bank", cs ? "Next preset bank" : "(no preset banks)"},
                   {"random", "Random preset, symmetry, shape"},
                   {"style", cs ? "Explosion mode on / off" : "Line mode on / off"},
                   {"look", cs ? "Next screen mode" : "Next pixel shape"},
                   {"one_shot", cs ? "Strobe (while held)" : "Burst"},
                   {"music_mode", "Music mode"}},
                  defaults);
  // Once: bindings saved as the old defaults (A one-shot, B random - a "reset to defaults" saves every button)
  // take the new ones; anything else the player chose stays.
  if (settings::Num("binds_layout", 1) < 2) {
    if (settings::Str("bind_a", "") == "one_shot" && settings::Str("bind_b", "") == "random") {
      settings::Save("bind_a", "random");
      settings::Save("bind_b", "one_shot");
    }
    settings::Save("binds_layout", "2");
  }
  menu::SetAccent(g_title->accent[0], g_title->accent[1], g_title->accent[2]);
  menu::SetPausedNote(false);
  menu::Page p;
  p.Button("Resume", menu::kClose, true);
  p.Header("MUSIC");
  p.Choice("The music plays along", "music_mode", {"2", "1", "0"},
           {"Full (presets, symmetry too)", "Pulse (cursor and fire)", "Off"});
  p.Button("Restart the machine", kReset, true);
  p.Header("CONTROLS");
  p.Info("Left stick", "Move the cursor");
  p.Info("Fire on a trigger", "Half pressed: pulses, faster as you squeeze; fully: held");
  p.Info("Right stick", "Pulse / slow-mo / rush / shrink");
  p.Info("D-pad up / down", "Symmetry");
  p.Info("D-pad left / right", cs ? "Lightform" : "Shape");
  p.Info("Back / Esc / F10", "This menu");
  p.Info("Keyboard", cs ? "The Atari's keys (left of 1: Esc, F2-F4: Option Select Start)" : "The C64's keys");
  p.Binds();
  p.Header("PICTURE");
  p.Button("Fullscreen", menu::kToggleFullscreen);
  p.Choice("Picture scaling", "picture_filter", {"smooth", "sharp"}, {"Smooth (bilinear)", "Sharp pixels"});
  p.Choice("Readouts beside the picture", "readouts", {"1", "0"}, {"On", "Off"});
  crt_menu::Add(p, 2, 2);
  p.Header("");
  p.Button(from_launcher ? "Return to launcher" : "Quit", menu::kQuit, true);
  std::string title = g_title->name;
  for (auto& ch : title) ch = char(std::toupper(static_cast<unsigned char>(ch)));
  menu::SetPage(title + " - SETTINGS", std::move(p));
}

}  // namespace

int main(int argc, char** argv) {
  std::string content, userdata, music_file, title_arg;
  // --showcase: the Lightshow (mixtest / the launcher's director) - no pad or keys at all (the window is in the
  // background, but SDL reads pads anyway), no readouts, the music in full charge, a random preset once it is ready.
  bool headless = false, from_launcher = false, showcase = false;
  bool show_fill = true;   // --showcase-fit=fill (the picture covers the window, its edges cut) | whole (4:3, bars)
  // --showcase-pos=X,Y: the Lightshow - the window made there (off-screen), hidden until placed, never focused, no
  // taskbar button (the launcher used to move it: a cross-process call that waited 300 ms on a program starting up)
  int show_x = INT_MIN, show_y = 0;
  int frames = -1, win_w = 0, win_h = 0;
  int menu_frame = -1;
  std::vector<Shot> shots, frameshots, ramdumps;   // --ramdump=F:file (tests: the machine's 64 KB after frame F)
  std::FILE* lumalog = nullptr;                     // --lumalog=<file> (tests: the picture's luminance per frame)
  std::vector<Hold> holds;
  std::vector<std::pair<int, std::string>> pads;   // --pad=F:<what> (tests)
  std::vector<std::pair<std::string, std::string>> sets, opts;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto val = [&](const char* p) { return a.substr(std::strlen(p)); };
    auto frame_file = [&](const char* p) {
      const std::string v = val(p);
      return Shot{std::atoi(v.substr(0, v.find(':')).c_str()), fs::absolute(v.substr(v.find(':') + 1)).string()};
    };
    auto kv = [&](const char* p, auto& list) {
      const std::string v = val(p);
      const size_t eq = v.find('=');
      if (eq != std::string::npos) list.push_back({v.substr(0, eq), v.substr(eq + 1)});
    };
    if (a == "--headless") headless = true;
    else if (a == "--from-launcher") from_launcher = true;
    else if (a == "--showcase") showcase = true;
    else if (a.rfind("--showcase-pos=", 0) == 0) std::sscanf(a.c_str() + 15, "%d,%d", &show_x, &show_y);
    else if (a.rfind("--showcase-fit=", 0) == 0) show_fill = val("--showcase-fit=") != "whole";
    else if (a.rfind("--show-pad=", 0) == 0) show_pad::Open(val("--show-pad="));   // the Lightshow's viewer
#ifndef _WIN32
    else if (a.rfind("--show-frames=", 0) == 0) show_frames::Open(val("--show-frames="));
#endif
    else if (a.rfind("--title=", 0) == 0) title_arg = val("--title=");
    else if (a.rfind("--frames=", 0) == 0) frames = std::atoi(val("--frames=").c_str());
    else if (a.rfind("--music=", 0) == 0) music_file = fs::absolute(val("--music=")).string();
    else if (a.rfind("--userdata=", 0) == 0) userdata = val("--userdata=");
    else if (a.rfind("--winsize=", 0) == 0) std::sscanf(val("--winsize=").c_str(), "%dx%d", &win_w, &win_h);
    else if (a.rfind("--frameshot=", 0) == 0) frameshots.push_back(frame_file("--frameshot="));
    else if (a.rfind("--menu=", 0) == 0) menu_frame = std::atoi(a.c_str() + 7);   // tests: the menu open (all sections)
    else if (a.rfind("--shot=", 0) == 0) shots.push_back(frame_file("--shot="));
    else if (a.rfind("--lumalog=", 0) == 0) lumalog = std::fopen(fs::absolute(val("--lumalog=")).string().c_str(), "w");
    else if (a.rfind("--pad=", 0) == 0) {
      const std::string v = val("--pad=");
      pads.push_back({std::atoi(v.c_str()), v.substr(v.find(':') + 1)});
    } else if (a.rfind("--ramdump=", 0) == 0) ramdumps.push_back(frame_file("--ramdump="));
    else if (a.rfind("--set=", 0) == 0) kv("--set=", sets);
    else if (a.rfind("--opt=", 0) == 0) kv("--opt=", opts);
    else if (a.rfind("--joy=", 0) == 0 || a.rfind("--key=", 0) == 0) {
      const bool joy = a[2] == 'j';
      const std::string v = val(joy ? "--joy=" : "--key=");
      const size_t c1 = v.find(':'), c2 = v.find(':', c1 + 1);
      const std::string what = v.substr(c1 + 1, c2 == std::string::npos ? std::string::npos : c2 - c1 - 1);
      Hold h{std::atoi(v.c_str()), c2 == std::string::npos ? 6 : std::atoi(v.substr(c2 + 1).c_str()), 0, 0};
      if (joy) {
        for (char ch : what)
          h.joy |= ch == 'u' ? 1 : ch == 'd' ? 2 : ch == 'l' ? 4 : ch == 'r' ? 8 : ch == 'f' ? 16 : 0;
      } else {
        h.key = KeyByName(what);
      }
      holds.push_back(h);
    } else if (a.rfind("--", 0) == 0) { std::fprintf(stderr, "unknown option %s\n", a.c_str()); return 1; }
    else content = fs::absolute(a).string();
  }
  {
    std::string want = title_arg;
    if (want.empty()) {   // by the program's name
#ifdef _WIN32
      char path[1024] = {};
      GetModuleFileNameA(nullptr, path, sizeof path);
      want = fs::path(path).stem().string();
#else
      want = fs::path(argv[0]).stem().string();
#endif
      for (auto& ch : want) ch = char(std::tolower(static_cast<unsigned char>(ch)));
    }
    for (const Title& t : kTitles)
      if (want == t.id) g_title = &t;
  }

  if (!SDL_Init(SDL_INIT_VIDEO | (headless ? 0 : SDL_INIT_AUDIO | SDL_INIT_GAMEPAD))) {
    std::fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
    return 1;
  }
  const fs::path base(SDL_GetBasePath());
  const fs::path udir = userdata.empty() ? UserDataDir(base) : fs::absolute(userdata);
  fs::create_directories(udir / g_title->id);
  if (from_launcher) runlog::Start(udir, g_title->id);
  settings::SetDefaultText(g_title->defaults);
  settings::Load((udir / (std::string(g_title->id) + "_settings.txt")).string());
  if (showcase) {   // the Lightshow: the music plays it all, nothing on screen but the picture (this run only)
    for (const auto& [k, v] : {std::pair<const char*, const char*>{"music_mode", "2"}, {"readouts", "0"},
                               {"fullscreen", "0"}})
      settings::Set(k, v);
  }
  for (auto& [k, v] : sets) settings::Set(k, v);
  volume::Init(udir, g_title->id);
  InstallMenu(from_launcher);

  content = FindContent(content);
  if (content.empty()) {
    const std::string msg = std::string("Put ") + g_title->content[0] + " next to the program (or in game\\).";
    std::fprintf(stderr, "%s\n", msg.c_str());
    if (!headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, g_title->name, msg.c_str(), nullptr);
    return 1;
  }
  for (auto& [k, v] : g_title->options) lr::SetOption(k, v);
  for (auto& [k, v] : opts) lr::SetOption(k, v);
  std::string err;
  const fs::path system_dir = UserDataDir(base) == base / "userdata" ? base / "system" : udir / "system";
  fs::create_directories(system_dir);
  if (!lr::Load((base / g_title->core).string(), content, system_dir.string(), (udir / g_title->id).string(), &err)) {
    std::fprintf(stderr, "load: %s\n", err.c_str());
    if (!headless) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, g_title->name, err.c_str(), nullptr);
    return 1;
  }
  std::fprintf(stderr, "%s: %s on %s, %.3f fps, %.0f Hz\n", g_title->name, content.c_str(), g_title->core, lr::Fps(),
               lr::SampleRate());
  if (!music_file.empty()) music::StartTestFile(music_file);
  else music::StartLoopback();
  performer::Configure({g_title->speed_x, g_title->speed_y, g_title->width, g_title->height});

  const double fps = lr::Fps() > 0 ? lr::Fps() : 50.0;
  play::SetFrameRate(fps);
  const play::Instrument& ins = g_title->instrument();
  hud::Inputs hud_in;   // this frame's, for the readouts
  const bool cs = std::string(g_title->id) == "colourspace";
  hud_in.shape_label = cs ? "Lightform" : "Pattern";
  hud_in.look_label = cs ? "Screen mode" : "Pixel shape";
  int frame_no = 0;
  float light = 1.f;   // the safe strobe's brightness for the picture (play::Frame::light)
  // One emulated frame. pad: the player's pad (joystick bits, choices, right stick); keys: the PC keyboard.
  auto step = [&](play::PadIn pad, std::vector<unsigned> keys) {
    // The Lightshow's viewer (--show-pad): the right stick plays the four pushes while this synth is on air (the
    // music's pushes give way, as to the player's; let go and they spring back).
    show_pad::Block sp;
    const bool show_on = show_pad::Read(&sp);
    if (show_on && (sp.rx != 0 || sp.ry != 0)) pad.rx = sp.rx, pad.ry = sp.ry;
    const music::Frame mf = music::Analyse(1.0 / fps);
    auto mode = performer::Mode(std::clamp(int(settings::Num("music_mode", 2)), 0, 2));
    // held on air by the viewer (A): the music still plays it, but chooses no new preset / look (full -> pulse)
    if (show_on && sp.held && mode == performer::kFull) mode = performer::kPulse;
    const bool chose = pad.preset_step || pad.symmetry_step || pad.shape_step || pad.bank || pad.random ||
                       pad.style || pad.look || !keys.empty();
    size_t ram_size = 0;
    uint8_t* ram = lr::Memory(&ram_size);
    if (ram_size < 0x10000) ram = nullptr;
    const performer::Out po =
        performer::Step(mf, 1.0 / fps, mode, pad.joy != 0, chose, play::ReadCursor(ins, ram));
    if (po.gesture && mode != performer::kOff) std::fprintf(stderr, "music: gesture %s at frame %d\n", po.gesture, frame_no);
    const play::Frame pf =
        play::Step(ins, ram, pad, po, mode != performer::kOff, mf.beat, frame_no++, SDL_GetTicksNS());
    light = pf.light;
    int joy = pf.joy;
    if ((joy & 15) == 0 && mode != performer::kOff)
      joy |= (po.dy < 0 ? 1 : 0) | (po.dy > 0 ? 2 : 0) | (po.dx < 0 ? 4 : 0) | (po.dx > 0 ? 8 : 0);
    const bool music_fire = !(joy & 16) && po.fire && mode != performer::kOff;
    if (music_fire) joy |= 16;
    hud_in.music = mf;
    hud_in.fire = joy & 16;
    hud_in.music_fire = music_fire;
    hud_in.music_mode = int(mode);
    if (po.moment) {
      hud_in.moment = po.moment;
      hud_in.moment_ns = SDL_GetTicksNS();
    }
    keys.insert(keys.end(), pf.keys.begin(), pf.keys.end());
    uint16_t b = 0;
    if (joy & 1) b |= 1u << RETRO_DEVICE_ID_JOYPAD_UP;
    if (joy & 2) b |= 1u << RETRO_DEVICE_ID_JOYPAD_DOWN;
    if (joy & 4) b |= 1u << RETRO_DEVICE_ID_JOYPAD_LEFT;
    if (joy & 8) b |= 1u << RETRO_DEVICE_ID_JOYPAD_RIGHT;
    if (joy & 16) b |= 1u << RETRO_DEVICE_ID_JOYPAD_B;
    lr::SetButtons(b);
    lr::SetKeys(keys);
    lr::RunFrame();
  };
  // Fire from a trigger by pressure 0..1 (2026-11-24, as Trip-A-Tron's RT): a light squeeze pulses it slowly
  // and sparsely (3 Hz, a quarter on), deeper faster and fuller (10 Hz, three quarters on), fully (> 92%) held. (The
  // music's own pulse, 4-12 Hz at half, shows both machines take pulses that quick.) Once per emulated frame.
  double fire_phase = 0;
  auto squeeze_fire = [&](float squeeze) {
    hud_in.squeeze = 0;
    if (squeeze >= 0.92f) return true;
    if (squeeze <= 0.08f) { fire_phase = 0; return false; }
    const double q = (squeeze - 0.08) / 0.84;
    const bool on = std::fmod(fire_phase, 1.0) < 0.25 + 0.5 * q;   // (phase 0 at the touch: fires at once)
    fire_phase += (3 + 7 * q) / fps;
    hud_in.squeeze = (std::max)(1, int(q * 100));
    return on;
  };
  auto scripted = [&](int f, play::PadIn& pad, std::vector<unsigned>& keys) {
    for (const Hold& h : holds)
      if (f >= h.frame && f < h.frame + h.len) {
        pad.joy |= h.joy;
        if (h.key) keys.push_back(h.key);
      }
    for (const auto& [at, what] : pads) {   // presses at F; rx=v / ry=v hold the right stick from F (rx=0 lets go)
      if (what.rfind("rt=", 0) == 0) {   // rt=v: a fire trigger held at v from F (rt=0 lets go)
        static float rt = 0;
        static int last = -1;
        if (at == f) rt = float(std::atof(what.c_str() + 3));
        if (last != f && squeeze_fire(rt)) pad.joy |= 16;   // (once a frame, however many rt= entries)
        last = f;
        continue;
      }
      if (what.rfind("rx=", 0) == 0 || what.rfind("ry=", 0) == 0) {
        static float rx = 0, ry = 0;
        if (at == f) (what[1] == 'x' ? rx : ry) = float(std::atof(what.c_str() + 3));
        pad.rx = rx;
        pad.ry = ry;
        continue;
      }
      if (at != f) continue;
      if (what == "sym+") pad.symmetry_step = 1;
      else if (what == "sym-") pad.symmetry_step = -1;
      else if (what == "shape+") pad.shape_step = 1;
      else if (what == "shape-") pad.shape_step = -1;
      else if (what == "preset+") pad.preset_step = 1;
      else if (what == "preset-") pad.preset_step = -1;
      else if (what == "bank") pad.bank = true;
      else if (what == "random") pad.random = true;
      else if (what == "style") pad.style = true;
      else if (what == "look") pad.look = true;
      else if (what == "shot") pad.one_shot_down = true;
      else if (what == "shotup") pad.one_shot_up = true;
      else if (what == "lock") pad.fire_lock_toggle = true;
      else if (what == "keep") pad.keep = true;
    }
  };

  if (headless) {
    if (frames < 0) frames = 1200;
    const uint64_t t0 = SDL_GetTicksNS();
    for (int f = 0; f < frames; ++f) {
      play::PadIn pad;
      std::vector<unsigned> keys;
      scripted(f, pad, keys);
      step(pad, keys);
      lr::Audio().clear();
      const lr::Frame& shown = Lit(lr::LastFrame(), light, f / fps);
      if (lumalog && shown.width) LogLuma(lumalog, f, shown);
      for (auto& s : shots)
        if (s.frame == f && !WriteBmp(s.path, shown)) std::fprintf(stderr, "shot %s failed\n", s.path.c_str());
      for (auto& s : ramdumps)
        if (s.frame == f) {
          size_t n = 0;
          if (const uint8_t* m = lr::Memory(&n)) std::ofstream(s.path, std::ios::binary).write(reinterpret_cast<const char*>(m), std::streamsize(n));
        }
      if ((f + 1) % 600 == 0)
        std::fprintf(stderr, "frame %d: %.1f s, picture %ux%u\n", f + 1, (SDL_GetTicksNS() - t0) / 1e9,
                     lr::LastFrame().width, lr::LastFrame().height);
    }
    if (lumalog) std::fclose(lumalog);
    std::fprintf(stderr, "safe strobe: %s\n", play::StrobeDisarmed() ? "the program's stroboscopics disarmed" : "-");
    lr::Unload();
    SDL_Quit();
    return 0;
  }

  SDL_Window* win = SDL_CreateWindow(g_title->name, win_w > 0 ? win_w : 1280, win_h > 0 ? win_h : 960,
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
  crt::SetModeDefault(2, 2);
  if (!crt::Init(ren)) std::fprintf(stderr, "crt: unavailable on renderer %s\n", SDL_GetRendererName(ren));
  if (settings::Num("fullscreen", 1) != 0 && win_w <= 0) SDL_SetWindowFullscreen(win, true);
  SDL_SetRenderVSync(ren, settings::Num("vsync", 1) != 0 ? 1 : 0);
  SDL_HideCursor();
  SDL_AudioSpec spec{SDL_AUDIO_S16, 2, int(lr::SampleRate())};
  SDL_AudioStream* audio = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, nullptr, nullptr);
  if (audio) SDL_ResumeAudioStreamDevice(audio);
  SDL_Texture* tex = nullptr;
  unsigned tw = 0, th = 0;
  SDL_Gamepad* pad_dev = nullptr;
  bool running = true, prev_back = false;
  uint32_t prev_held = 0;
  const double frame_ns = 1e9 / fps;
  uint64_t next = SDL_GetTicksNS();
  int frame = 0;
  if (!music::Active()) menu::Toast("Can't listen to the PC's sound (WASAPI loopback)", SDL_GetTicksNS());
  else if (!showcase) menu::Toast("Esc / Back: menu", SDL_GetTicksNS());
  auto set_fullscreen = [&](bool on) {
    SDL_SetWindowFullscreen(win, on);
    settings::Save("fullscreen", on ? "1" : "0");
  };
  static const char* kModeNames[] = {"Music: off", "Music: pulse (cursor and fire)", "Music: full"};
  while (running) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_EVENT_QUIT) running = false;
      else if (showcase && (e.type == SDL_EVENT_KEY_DOWN || e.type == SDL_EVENT_GAMEPAD_ADDED)) continue;   // (no input)
      else if (e.type == SDL_EVENT_KEY_DOWN && !e.key.repeat && !menu::IsOpen() &&
               (e.key.scancode == SDL_SCANCODE_ESCAPE || e.key.scancode == SDL_SCANCODE_F10)) menu::Open();
      else if (e.type == SDL_EVENT_KEY_DOWN && e.key.scancode == SDL_SCANCODE_F11 && !e.key.repeat)
        set_fullscreen(!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN));
      else if (e.type == SDL_EVENT_WINDOW_FOCUS_GAINED) SDL_HideCursor();
      else if (e.type == SDL_EVENT_WINDOW_FOCUS_LOST) SDL_ShowCursor();
      else if (e.type == SDL_EVENT_GAMEPAD_ADDED && !pad_dev) pad_dev = SDL_OpenGamepad(e.gdevice.which);
      else if (e.type == SDL_EVENT_GAMEPAD_REMOVED && pad_dev && SDL_GetGamepadID(pad_dev) == e.gdevice.which) {
        SDL_CloseGamepad(pad_dev);
        pad_dev = nullptr;
      }
    }
    const uint64_t now = SDL_GetTicksNS();
    const uint32_t held = controls::Held(pad_dev), pressed = held & ~prev_held, released = prev_held & ~held;
    prev_held = held;
    {
      const bool back = pad_dev && SDL_GetGamepadButton(pad_dev, SDL_GAMEPAD_BUTTON_BACK);
      if (!menu::IsOpen() && back && !prev_back) menu::Open();
      prev_back = back;
      if (menu::IsOpen()) {
        menu::Nav nav = menu::ReadNav(pad_dev, SDL_GetKeyboardState(nullptr));
        for (int b = 0; b < controls::kButtonCount; ++b)
          if (pressed >> b & 1) { nav.new_button = b; break; }
        switch (menu::Update(nav, now)) {
          case menu::kQuit: running = false; break;
          case menu::kToggleFullscreen: set_fullscreen(!(SDL_GetWindowFlags(win) & SDL_WINDOW_FULLSCREEN)); break;
          case kReset: lr::Reset(); menu::Toast("Restarting", now); break;
          default: break;
        }
      }
    }
    int todo = 0;
    while (now >= next && todo < 4) { next += uint64_t(frame_ns); ++todo; }
    if (now > next + uint64_t(frame_ns * 8)) next = now;
    for (int k = 0; k < todo; ++k) {
      play::PadIn pad;
      std::vector<unsigned> keys;
      if (!menu::IsOpen()) {
        const bool* ks = SDL_GetKeyboardState(nullptr);
        for (int s = 0; s < SDL_SCANCODE_COUNT; ++s)
          if (ks[s] && !showcase && s != SDL_SCANCODE_F10 && s != SDL_SCANCODE_F11)
            if (unsigned rk = RetroKey(SDL_Scancode(s))) keys.push_back(rk);
        auto fn = [&](int f) { return controls::FnHeld(held, f); };
        auto fn_pressed = [&](int f) { return k == 0 && controls::FnHeld(pressed, f); };
        auto fn_released = [&](int f) { return k == 0 && controls::FnHeld(released, f); };
        if (pad_dev) {
          const int lx = SDL_GetGamepadAxis(pad_dev, SDL_GAMEPAD_AXIS_LEFTX);
          const int ly = SDL_GetGamepadAxis(pad_dev, SDL_GAMEPAD_AXIS_LEFTY);
          if (ly < -12000) pad.joy |= 1;
          if (ly > 12000) pad.joy |= 2;
          if (lx < -12000) pad.joy |= 4;
          if (lx > 12000) pad.joy |= 8;
          auto axis = [&](SDL_GamepadAxis a) {
            const float v = SDL_GetGamepadAxis(pad_dev, a) / 32767.f;
            const float m = std::fabs(v) < 0.15f ? 0.f : (std::fabs(v) - 0.15f) / 0.85f;
            return std::clamp(v < 0 ? -m : m, -1.f, 1.f);
          };
          pad.rx = axis(SDL_GAMEPAD_AXIS_RIGHTX);
          pad.ry = -axis(SDL_GAMEPAD_AXIS_RIGHTY);   // up = bigger
          if (k == 0) {
            auto dpad = [&](SDL_GamepadButton b) {
              static bool was[32] = {};
              const bool on = SDL_GetGamepadButton(pad_dev, b), edge = on && !was[b];
              was[b] = on;
              return edge;
            };
            if (dpad(SDL_GAMEPAD_BUTTON_DPAD_UP)) pad.symmetry_step = 1;
            if (dpad(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) pad.symmetry_step = -1;
            if (dpad(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) pad.shape_step = 1;
            if (dpad(SDL_GAMEPAD_BUTTON_DPAD_LEFT)) pad.shape_step = -1;
          }
        }
        // Fire: a button bound to it holds it; a trigger bound to it plays by pressure (squeeze_fire).
        uint32_t fire_triggers = 0;
        float squeeze = 0;
        if (pad_dev)
          for (int b : {6, 7})   // lt, rt (controls' order)
            if (controls::FnOf(b) == kFire) {
              fire_triggers |= 1u << b;
              squeeze = (std::max)(squeeze, SDL_GetGamepadAxis(pad_dev, b == 6 ? SDL_GAMEPAD_AXIS_LEFT_TRIGGER
                                                                                 : SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 32767.f);
            }
        if (pad_dev && squeeze_fire(squeeze)) pad.joy |= 16;
        if (controls::FnHeld(held & ~fire_triggers, kFire)) pad.joy |= 16, hud_in.squeeze = 0;
        pad.fire_lock_toggle = fn_pressed(kFireLock);
        pad.keep = fn_pressed(kKeep);
        if (fn_pressed(kNextPreset)) pad.preset_step = 1;
        if (fn_pressed(kPrevPreset)) pad.preset_step = -1;
        pad.bank = fn_pressed(kBank);
        pad.random = fn_pressed(kRandom);
        pad.style = fn_pressed(kStyle);
        pad.look = fn_pressed(kLook);
        pad.one_shot_down = fn_pressed(kOneShot);
        pad.one_shot_up = fn_released(kOneShot);
        static int ready_for = 0;   // a fresh look, a second after the program is really running
        if (showcase && k == 0 && play::Ready() && ++ready_for == 50) pad.random = true;
        if (fn_pressed(kMusicMode)) {
          const int m = (int(settings::Num("music_mode", 2)) + 2) % 3;   // full -> pulse -> off -> full
          settings::Save("music_mode", std::to_string(m));
          menu::Toast(kModeNames[m], now);
        }
      }
      scripted(frame, pad, keys);
      step(pad, keys);
      ++frame;
      if (frame == menu_frame) menu::Open(true);
      auto& au = lr::Audio();
      if (audio && !au.empty()) {
        if (SDL_GetAudioStreamQueued(audio) > int(lr::SampleRate()) * 4 / 10) SDL_ClearAudioStream(audio);
        volume::Put(audio, au.data(), au.size());
      }
      au.clear();
      if (frames >= 0 && frame >= frames) running = false;
    }
    const lr::Frame& f = lr::LastFrame();
    // The Lightshow: only the light synth's part of the frame (Title::show_crop: no border, no text line).
    const int* sc = g_title->show_crop;
    const bool cropped = showcase && f.width && f.width >= unsigned(sc[0] + sc[2]) && f.height >= unsigned(sc[1] + sc[3]);
    const unsigned fw = cropped ? unsigned(sc[2]) : f.width, fh = cropped ? unsigned(sc[3]) : f.height;
    if (f.width) {
      if (!tex || tw != fw || th != fh) {
        if (tex) SDL_DestroyTexture(tex);
        tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_XRGB8888, SDL_TEXTUREACCESS_STREAMING, int(fw), int(fh));
        tw = fw;
        th = fh;
      }
      const lr::Frame& shown = Lit(f, light, SDL_GetTicksNS() / 1e9);   // (the safe strobe's pulse, the flash guard)
      SDL_UpdateTexture(tex, nullptr, shown.pixels.data() + (cropped ? size_t(sc[1]) * f.width + size_t(sc[0]) : 0),
                        int(f.width * 4));
      SDL_SetTextureScaleMode(tex, settings::Str("picture_filter", "smooth") == "sharp" ? SDL_SCALEMODE_NEAREST
                                                                                         : SDL_SCALEMODE_LINEAR);
    }
    int ww = 0, wh = 0;
    SDL_GetRenderOutputSize(ren, &ww, &wh);
    float aspect = lr::AspectRatio() > 0 ? float(lr::AspectRatio()) : 4.f / 3.f;
    if (cropped) aspect *= (float(fw) / f.width) / (float(fh) / f.height);   // (the crop's share of the frame)
    float h = float(wh), w = h * aspect;
    // as big as fits; the Lightshow's fill: as big as covers the window (the edges cut)
    if (showcase && show_fill ? w < ww : w > ww) { w = float(ww); h = w / aspect; }
    const SDL_FRect view{(ww - w) / 2, (wh - h) / 2, w, h};
    crt::LoadSettings();
    // CRT++ played by the synth (crt.h Live): the trails stream from the light (the real cursor, in the picture's
    // coordinates: the cursor's area is the show crop's), the player's right stick pushes them (not the music's),
    // a new preset bursts, a new symmetry turns them the other way, and their tint follows the colours drawn.
    if (crt::Mode() == 2 && f.width) {
      size_t ram_size = 0;
      uint8_t* ram = lr::Memory(&ram_size);
      crt::Live live;
      live.on = true;
      if (ram_size >= 0x10000) {
        const performer::Cursor c = play::ReadCursor(ins, ram);
        if (c.known) {
          live.centre_known = true;
          live.cx = cropped ? float(c.x) : (sc[0] + float(c.x) * sc[2]) / f.width;
          live.cy = cropped ? float(c.y) : (sc[1] + float(c.y) * sc[3]) / f.height;
        }
        const play::View pv = play::GetView(ins, ram);
        if (pv.source == 1)
          for (int d = 0; d < 4 && d < play::kDirs; ++d) live.push[d] = pv.m[d];
        static std::string last_preset, last_symmetry;
        if (play::Ready()) {
          live.moment = !last_preset.empty() && pv.preset != last_preset;
          live.flip = !last_symmetry.empty() && pv.symmetry != last_symmetry;
          last_preset = pv.preset, last_symmetry = pv.symmetry;
        }
      }
      crt::SetLive(live);
      if (cropped) crt::FeedColours(f.pixels.data(), int(f.width), sc[0], sc[1], sc[2], sc[3]);
      else crt::FeedColours(f.pixels.data(), int(f.width), sc[0], sc[1], std::min<int>(sc[2], int(f.width) - sc[0]),
                            std::min<int>(sc[3], int(f.height) - sc[1]));
    }
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    if (tex) {
      if (crt::Mode() > 0) crt::DrawPicture(ren, tex, view, float(tw), float(th));
      else SDL_RenderTexture(ren, tex, nullptr, &view);
    }
    const bool readouts = settings::Num("readouts", 1) != 0 && view.x >= 24 * 6 * (std::max)(1.f, float(wh) / 540.f) * 0.8f;
    play::SetPushToasts(!readouts);
    if (readouts) {
      size_t ram_size = 0;
      uint8_t* ram = lr::Memory(&ram_size);
      const play::View pv = play::GetView(ins, ram_size >= 0x10000 ? ram : nullptr);
      hud_in.view = &pv;
      hud::Draw(ren, view, ww, wh, hud_in, g_title->accent[0], g_title->accent[1], g_title->accent[2],
                SDL_GetTicksNS());
      hud_in.view = nullptr;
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
  if (audio) SDL_DestroyAudioStream(audio);
  if (tex) SDL_DestroyTexture(tex);
  lr::Unload();
  crt::Shutdown();
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  return 0;
}
