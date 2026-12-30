// native_ui.cpp - see native_ui.h.
#include "native_ui.h"

#include "audio.h"
#include "menu.h"
#include "music_picker.h"
#include "native.h"
#include "pixfont.h"
#include "settings.h"

#include <rex/logging.h>

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <crt_externs.h>   // (the macOS port: _NSGetArgv for the restart)
#include <mach-o/dyld.h>
#include <unistd.h>
#endif

namespace native_ui {
namespace {

enum Action : int { kListen = menu::kGameAction, kFiles, kFolder };

const char kDefaults[] =
    "# Neon settings (the settings menu: Back / Esc). key = value; '#' starts a comment.\n"
    "\n"
    "# Render resolution: auto (the largest whole multiple of 1280x720 the screen holds: 1080p -> 720p, 1440p ->\n"
    "# 1440p, 4K -> 4K), or 1 (720p), 2 (1440p), 3 (4K), 4. Lower is lighter on the graphics card. Neon restarts.\n"
    "render_scale = auto\n"
    "\n"
    "# 1 = wait for the display (no tearing); 0 = don't.\n"
    "vsync = 1\n"
    "\n"
    "# 1 = start fullscreen (F11 toggles).\n"
    "fullscreen = 1\n"
    "\n"
    "# 1 = the readout (preset, music, frames a second) over the picture.\n"
    "readout = 0\n";

Host g_host;
std::string g_started_scale;
uint64_t g_restart_at = 0;
uint64_t g_closed_at = 0;

std::mutex g_mutex;                         // the messages and the dropped items (other threads add to them)
std::vector<std::string> g_messages;
std::vector<std::filesystem::path> g_dropped;
std::atomic<bool> g_picker_open{false};
std::atomic<bool> g_quitting{false};

// The readout's frames a second: Neon's frames counted over the last second.
uint32_t g_fps_frame = 0;
uint64_t g_fps_at = 0;
int g_fps = 0;

uint64_t Now() { return SDL_GetTicksNS(); }

// Start Neon again with the same command line, then end this one with exit code 75 - the launcher follows the new
// process (a setting that applies only at start changed).
void Restart() {
  REXLOG_INFO("neon: restarting for the new settings");
#ifndef _WIN32
  // macOS: the same program and arguments in this process (exec keeps the process id, so the launcher, waiting on
  // it, just goes on waiting)
  char path[4096] = {};
  uint32_t size = sizeof path;
  rex::FlushLogging();
  if (_NSGetExecutablePath(path, &size) == 0) execv(path, *_NSGetArgv());
  REXLOG_ERROR("neon: restart failed");
  return;
#else
  wchar_t exe[MAX_PATH] = {};
  GetModuleFileNameW(nullptr, exe, MAX_PATH);
  std::wstring cmd = GetCommandLineW();
  STARTUPINFOW si{};
  si.cb = sizeof(si);
  PROCESS_INFORMATION pi{};
  AllowSetForegroundWindow(ASFW_ANY);
  if (!CreateProcessW(exe, cmd.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &si, &pi)) {
    REXLOG_ERROR("neon: restart failed ({})", GetLastError());
    return;
  }
  CloseHandle(pi.hThread);
  CloseHandle(pi.hProcess);
  rex::FlushLogging();
  TerminateProcess(GetCurrentProcess(), 75);
#endif
}

// After a menu change: the live settings now, a restart for the render resolution.
void ApplyChanges(uint64_t now) {
  static std::string vsync_was = settings::Str("vsync", "1");
  if (const std::string v = settings::Str("vsync", "1"); v != vsync_was) {
    vsync_was = v;
    SDL_SetRenderVSync(g_host.renderer, v == "0" ? 0 : 1);
    REXLOG_INFO("neon: vsync {}", v == "0" ? "off" : "on");
  }
  if (!g_restart_at && settings::Str("render_scale", "auto") != g_started_scale) {
    menu::Toast("Restarting Neon with the new setting...", now);
    g_restart_at = now + 900000000ull;
  }
}

// Music chosen while running: played on a thread of its own (it reads the disk; folders are searched).
void PlayMusic(std::vector<std::filesystem::path> sources) {
  std::thread([sources = std::move(sources)] {
    const bool playing = neon_audio::PlayFiles(sources);
    Message(playing ? "Playing: " + neon_audio::NowPlaying() : "No music that can be played there");
  }).detach();
}

}  // namespace

void LoadSettings(const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  settings::SetDefaultText(kDefaults);
  settings::Load(path.string());
}

int RenderScale() {
  const std::string s = settings::Str("render_scale", "auto");
  return s == "auto" ? 0 : std::atoi(s.c_str());
}
bool Vsync() { return settings::Str("vsync", "1") != "0"; }
bool Fullscreen() { return settings::Str("fullscreen", "1") != "0"; }

void Start(const Host& host) {
  g_host = host;
  g_started_scale = settings::Str("render_scale", "auto");
  menu::SetAccent(80 / 255.f, 200 / 255.f, 1.f);   // the dashboard's blue (the launcher's Neon colour)
  menu::SetPausedNote(false);                     // the light show goes on behind the menu
  menu::Page p;
  p.Button("Resume", menu::kClose, true);
  p.Header("NEON");
  p.Choice("Readout (preset, music, fps)", "readout", {"0", "1"}, {"Off", "On"});
  p.Button("Listen to the PC", kListen, true);
  p.Button("Play music files...  (O)", kFiles, true);
  p.Button("Play a music folder...  (Shift+O)", kFolder, true);
  p.Header("CONTROLS");
  p.Info("D-pad left / right", "Preset");
  p.Info("D-pad up / down", "Bank");
  p.Info("Left stick", "Zoom (up / down), roll");
  p.Info("Right stick", "Tumble, spin");
  p.Info("A / B held", "Effect ramps");
  p.Info("LB held", "Play controller 2's part");
  p.Info("Controllers 2, 3, 4", "Feedback, boingy, tunnels");
  p.Info("Start", "Reset the layers");
  p.Info("Back / Esc", "This menu");
  p.Info("Keyboard", "Arrows, WASD, IJKL, Space B X Y, Q E");
  p.Info("Music files", "Drop them on the window");
  p.Header("PICTURE");
  p.Button("Fullscreen", menu::kToggleFullscreen);
  p.Choice("Render resolution", "render_scale", {"auto", "1", "2", "3", "4"},
           {"Auto (fits the screen)", "720p (1x)", "1440p (2x)", "4K (3x)", "5K (4x)"});
  p.Choice("VSync", "vsync", {"1", "0"}, {"On", "Off"});
  p.Info("Render resolution", "Neon restarts to change it");
  p.Header("");
  p.Button(host.from_launcher ? "Return to launcher" : "Quit Neon", menu::kQuit, true);
  menu::SetPage("NEON - SETTINGS", std::move(p));
}

void OpenMenu() {
  if (menu::IsOpen()) return;
  menu::Open(std::getenv("NEON_MENU_ALL") != nullptr);   // (tests: every section open)
  REXLOG_INFO("neon: settings menu opened");
}

bool MenuOpen() { return menu::IsOpen(); }

bool PadsBlocked() { return menu::IsOpen() || Now() < g_closed_at + 500000000ull; }

bool Update(SDL_Gamepad* pad, const bool* keys) {
  const uint64_t now = Now();
  bool quit = false;
  if (menu::IsOpen()) {
    switch (const int act = menu::Update(menu::ReadNav(pad, keys), now)) {
      case menu::kQuit: quit = true; break;
      case menu::kToggleFullscreen: ToggleFullscreen(); break;
      case kListen: ListenToPc(); break;
      case kFiles: case kFolder: PickMusic(act == kFolder); break;
      default: break;
    }
    ApplyChanges(now);
    if (!menu::IsOpen()) g_closed_at = now;
  }
  if (g_restart_at && now >= g_restart_at) {
    g_restart_at = 0;
    Restart();
  }
  {
    std::lock_guard lock(g_mutex);
    for (const std::string& m : g_messages) menu::Toast(m, now);
    g_messages.clear();
  }
  return quit;
}

void Draw(int out_w, int out_h) {
  SDL_Renderer* ren = g_host.renderer;
  const uint64_t now = Now();
  const native::Info info = native::GetInfo();
  if (now >= g_fps_at + SDL_NS_PER_SECOND) {
    g_fps = int(info.frame - g_fps_frame);
    g_fps_frame = info.frame, g_fps_at = now;
  }
  if (settings::Str("readout", "0") == "1" && !menu::Shown()) {
    const float unit = std::max(2.f, std::round(out_h / 360.f));
    const pixfont::Col c{80 / 255.f, 200 / 255.f, 1.f};
    float y = unit * 6;
    auto line = [&](const std::string& s) {
      pixfont::Text(ren, s, unit * 6, y, unit, c, 0.9f, -1, 0.6f);
      y += unit * 11;
    };
    char text[160];
    std::snprintf(text, sizeof text, "PRESET %d OF %d   BANK %d  SLOT %d", info.preset + 1, info.preset_count,
                  info.bank + 1, info.slot + 1);
    line(text);
    line("MUSIC: " + neon_audio::NowPlaying());
    std::snprintf(text, sizeof text, "%d FPS", g_fps);
    line(text);
    line("D-PAD PRESET / BANK   BACK OR ESC: MENU");
  }
  menu::Draw(ren, out_w, out_h);
  menu::DrawToast(ren, out_w, out_h, now);
}

void Message(const std::string& text) {
  std::lock_guard lock(g_mutex);
  g_messages.push_back(text);
}

// Each item of a drop is an event of its own, all within one pass of the event loop: gathered for 250 ms and
// played as one playlist, in the order dropped.
void Dropped(const std::filesystem::path& path) {
  std::lock_guard lock(g_mutex);
  g_dropped.push_back(path);
  if (g_dropped.size() == 1)
    std::thread([] {
      std::this_thread::sleep_for(std::chrono::milliseconds(250));
      std::vector<std::filesystem::path> sources;
      {
        std::lock_guard lock(g_mutex);
        sources.swap(g_dropped);
      }
      if (!g_quitting) PlayMusic(std::move(sources));
    }).detach();
}

void PickMusic(bool folder) {
  if (g_picker_open.exchange(true)) return;
#ifdef _WIN32
  void* owner = SDL_GetPointerProperty(SDL_GetWindowProperties(g_host.window), SDL_PROP_WINDOW_WIN32_HWND_POINTER,
                                       nullptr);
#else
  void* owner = nullptr;
#endif
  std::thread([owner, folder] {
    std::vector<std::filesystem::path> chosen = neon_picker::PickMusic(owner, folder);
    g_picker_open = false;
    if (!chosen.empty() && !g_quitting) PlayMusic(std::move(chosen));
  }).detach();
}

void ListenToPc() {
  std::thread([] {
    Message(neon_audio::ListenToPc() ? "Listening to the PC" : "Can't listen to the PC's sound");
  }).detach();
}

void ToggleFullscreen() {
  const bool on = !(SDL_GetWindowFlags(g_host.window) & SDL_WINDOW_FULLSCREEN);
  SDL_SetWindowFullscreen(g_host.window, on);
  settings::Save("fullscreen", on ? "1" : "0");
  REXLOG_INFO("neon: fullscreen {}", on ? "on" : "off");
}

void ToggleReadout() {
  settings::Save("readout", settings::Str("readout", "0") == "1" ? "0" : "1");
}

void Shutdown() {
  g_quitting = true;
  pixfont::Shutdown();
}

}  // namespace native_ui
