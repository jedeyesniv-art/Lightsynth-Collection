// neon - ReXGlue recompilation of the Xbox 360 Blades dashboard (2.0.1888), driving only its Neon light synth.

#include "generated/default/neon_init.h"

#include "app_requests.h"
#include "audio.h"
#include "neon_menu.h"
#include "neon_settings.h"
#include "music_picker.h"
#include "readout.h"

#include <rex/cvar.h>
#include <rex/filesystem.h>
#include <rex/logging.h>
#include <rex/rex_app.h>
#include <rex/runtime.h>
#include <rex/system/gpu_plugin.h>
#include <rex/system/interfaces/input.h>
#include <rex/ui/imgui_dialog.h>
#include <rex/ui/keybinds.h>
#include <rex/ui/window.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <mutex>
#include <string>
#include <thread>
#include <utility>

#include <fstream>
#include <iterator>
#include <vector>

#ifdef _WIN32
#include <windows.h>  // EnumDisplaySettingsW, MessageBoxW
#include <dwmapi.h>   // DwmSetWindowAttribute (the Lightshow: cloaked until off-screen)
#else   // the macOS port: no Lightshow window tricks; the display's size from CoreGraphics; restart by exec
#include <CoreGraphics/CoreGraphics.h>
#include <SDL3/SDL.h>
#include <crt_externs.h>
#include <rex/runtime.h>
#include <rex/system/interfaces/graphics.h>
#include <rex/ui/presenter.h>
#include "../../src/show_frames.h"   // (the collection's: the macOS Lightshow's frames)
#include <mach-o/dyld.h>
#include <unistd.h>
#endif
#include "neon_core.h"

REXCVAR_DEFINE_STRING(neon_gpu_backend, "any", "Neon",
                      "Graphics API: any (the plugin's default: D3D12 on Windows), d3d12 or vulkan")
    .allowed({"any", "d3d12", "vulkan"});

REXCVAR_DEFINE_BOOL(neon_from_launcher, false, "Neon",
                    "Started by the Lightsynth Collection's launcher: the menu's last item says Return to launcher");

REXCVAR_DEFINE_STRING(neon_show_pad, "", "Neon",
                      "The Lightshow: a shared memory block the launcher writes the viewer's sticks into; with "
                      "--neon_pad=0 they go into pad 1's sticks while Neon is on air (show_pad.h). Empty = none.");
REXCVAR_DEFINE_STRING(neon_show_frames, "", "Neon",
                      "The macOS Lightshow: a shared memory block the launcher reads Neon's frames from");
REXCVAR_DEFINE_STRING(neon_showcase_pos, "", "Neon",
                      "X,Y: the Lightsynth Collection's Lightshow - the window goes there (off-screen) as soon as it "
                      "exists, as a tool window that never takes the focus (moved from our own process: the launcher "
                      "moving it waited on us while we started up)");

#ifdef _WIN32
std::atomic<HWND> g_showcase_hwnd{nullptr};   // the window (cloaked by ShowHook), for ShowcaseDrawing
HHOOK g_show_hook = nullptr;                   // NeonApp::ShowHook, until our window has been shown
#endif

REXCVAR_DEFINE_STRING(neon_install, "", "Neon",
                      "Install the dashboard file from this dash.xex (or a zip holding it) into game\ next to neon.exe "
                      "(the trimmed build keeps only neon_core.xex) and quit: exit code 0 = done, 2 = not");
REXCVAR_DECLARE(int32_t, neon_exit_after);
REXCVAR_DECLARE(bool, host_present_from_non_ui_thread);
// Lets the sampling profiler (profiler.cpp, --neon_profile) find the UI thread.
void ProfilerNoteUiThread();
REXCVAR_DECLARE(bool, present_letterbox);

class NeonApp : public rex::ReXApp {
 public:
  using rex::ReXApp::ReXApp;

  static std::unique_ptr<rex::ui::WindowedApp> Create(rex::ui::WindowedAppContext& ctx) {
    auto app = std::unique_ptr<NeonApp>(new NeonApp(ctx, "neon", PPCImageConfig));
    instance_ = app.get();
    // The Lightshow: our window is cloaked the moment it is shown (it opens big in the middle of the screen and may
    // only move off-screen once drawing: ShowcaseDrawing). A hook on this (the UI) thread's messages, before the
    // window exists: WM_SHOWWINDOW comes just before a window becomes visible.
#ifdef _WIN32
    if (!REXCVAR_GET(neon_showcase_pos).empty())
      g_show_hook = SetWindowsHookExW(WH_CALLWNDPROC, ShowHook, nullptr, GetCurrentThreadId());
#endif
    return app;
  }
#ifdef _WIN32
  static LRESULT CALLBACK ShowHook(int code, WPARAM wp, LPARAM lp) {
    const auto* m = reinterpret_cast<const CWPSTRUCT*>(lp);
    if (code == HC_ACTION && m->message == WM_SHOWWINDOW && m->wParam && !GetParent(m->hwnd) &&
        !GetWindow(m->hwnd, GW_OWNER)) {
      const BOOL cloak = TRUE;
      DwmSetWindowAttribute(m->hwnd, DWMWA_CLOAK, &cloak, sizeof cloak);
      g_showcase_hwnd = m->hwnd;
      REXLOG_INFO("showcase: window cloaked as it is shown");
      UnhookWindowsHookEx(g_show_hook);
      g_show_hook = nullptr;
    }
    return CallNextHookEx(nullptr, code, wp, lp);
  }
#endif
  static NeonApp* instance() { return instance_; }
  // The presenter showing the guest's output (the macOS Lightshow reads its frames back); null before graphics.
  rex::ui::Presenter* GuestPresenter() const {
    rex::Runtime* r = runtime();
    return r && r->graphics_system() ? r->graphics_system()->presenter() : nullptr;
  }

  // The on-screen readout (readout.cpp): created and destroyed on the UI thread.
  void ToggleReadout() {
    app_context().CallInUIThread([this] {
      if (readout_)
        readout_.reset();
      else if (imgui_drawer() != nullptr)
        readout_ = neon_readout::CreateReadoutDialog(imgui_drawer());
    });
  }

  // Dashboard files (neon_core::XexName(): neon_core.xex in the trimmed build, else dash.xex), first match: game\
  // next to the exe (the portable folder), the exe's own folder, or the nearest Private\ (or Private\Neon\)
  // searching up from the exe (the repo layout). The trimmed build that finds only a dash.xex makes its
  // neon_core.xex from it, in game\ next to the exe. --neon_install=<dash.xex or zip> does that and quits.
  // Shader cache in userdata\ next to the exe when that folder can be created (else the SDK default).
  void OnConfigurePaths(rex::PathConfig& paths) override {
    const auto exe_dir = rex::filesystem::GetExecutableFolder();
    if (const std::string source = REXCVAR_GET(neon_install); !source.empty()) {
      const std::string problem =
          neon_core::Install(std::filesystem::path(std::u8string(source.begin(), source.end())), exe_dir / "game");
      if (problem.empty())
        REXLOG_INFO("install: {} written to {}", neon_core::XexName(), (exe_dir / "game").string());
      else
        REXLOG_ERROR("install: {}", problem);
      std::fprintf(stderr, "%s\n", problem.empty() ? "installed" : problem.c_str());
      rex::FlushLogging();
#ifdef _WIN32
      ExitProcess(problem.empty() ? 0 : 2);
#else
      std::_Exit(problem.empty() ? 0 : 2);
#endif
    }
    std::vector<std::filesystem::path> dirs = {exe_dir / "game", exe_dir};
    for (auto dir = exe_dir; dir.has_relative_path(); dir = dir.parent_path()) {
      dirs.push_back(dir / "Private");
      dirs.push_back(dir / "Private" / "Neon");
      if (dir == dir.parent_path()) break;
    }
    if (paths.game_data_root.empty())
      for (const auto& dir : dirs)
        if (std::filesystem::exists(dir / neon_core::XexName())) {
          paths.game_data_root = dir;
          break;
        }
#ifdef NEON_TRIMMED
    if (paths.game_data_root.empty() || !std::filesystem::exists(paths.game_data_root / neon_core::XexName())) {
      std::vector<std::filesystem::path> where = dirs;
      if (!paths.game_data_root.empty()) where.insert(where.begin(), paths.game_data_root);
      for (const auto& dir : where)
        if (std::filesystem::exists(dir / "dash.xex")) {
          const auto out_dir = paths.game_data_root.empty() ? exe_dir / "game" : paths.game_data_root;
          const std::string problem = neon_core::Install(dir / "dash.xex", out_dir);
          if (problem.empty()) {
            REXLOG_INFO("{} made from {}", neon_core::XexName(), (dir / "dash.xex").string());
            paths.game_data_root = out_dir;
          } else {
            REXLOG_ERROR("{}: {}", (dir / "dash.xex").string(), problem);
          }
          break;
        }
    }
#endif
    game_data_root_ = paths.game_data_root;

    const auto sdk_user_dir = rex::filesystem::GetUserFolder() / "neon";
    std::error_code error;
    if (paths.user_data_root == sdk_user_dir) {
      std::filesystem::create_directories(exe_dir / "userdata", error);
      if (!error && std::filesystem::is_directory(exe_dir / "userdata")) {
        if (paths.cache_root == sdk_user_dir / "cache")
          paths.cache_root = exe_dir / "userdata" / "cache";
        paths.user_data_root = exe_dir / "userdata";
      }
    }
    // The settings menu's choices (userdata/neon_settings.txt); a command line / config file value wins.
    neon_settings::Load(exe_dir / "userdata" / "neon_settings.txt");
    if (rex::cvar::GetFlagSource("fullscreen") == rex::cvar::Source::kDefault)
      rex::cvar::SetFlagByName("fullscreen", neon_settings::Num("fullscreen", 1) != 0 ? "true" : "false");
  }

  // Every address in neon_driver.cpp belongs to one file: dash.xex of the Xbox 360 "Blades" dashboard 2.0.1888.
  // Say so plainly when it's missing or a different file, instead of failing somewhere obscure later.
  bool SetupEnvironment() override {
    if (!ReXApp::SetupEnvironment())
      return false;
    if (const std::string problem = neon_core::Check(game_data_root_ / neon_core::XexName()); !problem.empty()) {
      REXLOG_ERROR("{}: {}", neon_core::XexName(), problem);
#ifdef _WIN32
      const std::wstring text = std::filesystem::path(std::u8string(problem.begin(), problem.end())).wstring();
      if (REXCVAR_GET(neon_exit_after) <= 0)  // (tests: no box to wait on)
        MessageBoxW(nullptr, text.c_str(), L"Neon", MB_OK | MB_ICONERROR);
#else
      if (REXCVAR_GET(neon_exit_after) <= 0)
        SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Neon", problem.c_str(), nullptr);
#endif
      return false;
    }
    return true;
  }

  std::filesystem::path game_data_root_;

  void OnLoadXexImage(std::string& xex_image) override {
    xex_image = std::string("game:\\") + neon_core::XexName();
  }

  // GPU: Xenos emulation through the SDK plugin; --neon_gpu_backend picks its graphics API. Loaded here (as in
  // the Galaga port) so the choice can be passed on.
  void OnPreSetup(rex::RuntimeConfig& config) override {
    if (config.gpu_plugin.empty())
      config.gpu_plugin = "xenos";
    if (!config.graphics) {
      if (rex::cvar::GetFlagSource("neon_gpu_backend") == rex::cvar::Source::kDefault)
        rex::cvar::SetFlagByName("neon_gpu_backend", neon_settings::Str("gpu", neon_settings::kDefaultGpu));
      const std::string backend = REXCVAR_GET(neon_gpu_backend);
      config.graphics = rex::system::LoadGpuPlugin(config.gpu_plugin, backend);
      if (!config.graphics && backend != "any") {
        REXLOG_WARN("GPU backend '{}' unavailable in this build, using the default", backend);
        config.graphics = rex::system::LoadGpuPlugin(config.gpu_plugin);
      }
      if (config.graphics) {
        ApplyGpuDefaults();
        ApplyDesktopResolutionScale();
      }
    }
  }

  // GPU plugin settings (they exist once the plugin is loaded); command line / config file values win.
  // - shared_memory_streaming_blocks (SDK patch 0001): memory the guest keeps rewriting is re-uploaded on use
  //   instead of write-protected. Neon rewrites its vertex buffers every frame: 35 fps -> locked 60 here.
  // - gpu_wait_reg_mem_sleep_us (patch 0002): GPU waits poll in short steps instead of Sleep(1).
  static void ApplyGpuDefaults() {
    const char* vsync = neon_settings::Num("vsync", 1) != 0 ? "true" : "false";   // (the settings menu's)
    for (auto [name, value] : {std::pair{"shared_memory_streaming_blocks", "true"},
                               std::pair{"gpu_wait_reg_mem_sleep_us", "200"}, std::pair{"vsync", vsync}}) {
      if (rex::cvar::GetFlagSource(name) == rex::cvar::Source::kDefault && !rex::cvar::SetFlagByName(name, value))
        REXLOG_WARN("GPU plugin has no {}", name);
    }
  }

  // Render resolution (upscaling): the emulated GPU draws everything - the 1280x720 screen and Neon's 512x512
  // feedback layers alike - at a whole multiple of the native size. The settings menu's render_scale: 1-4, or auto =
  // the largest whole multiple the primary display holds (1080p -> 1x, 1440p -> 2x, 4K -> 3x; it rounded UP before
  // 2026-11-22: a 1080p screen rendered 2560x1440 and stuttered on a low-powered PC). --resolution_scale /
  // --draw_resolution_scale_x / _y (or the config file) win. As in the Galaga port.
  static void ApplyDesktopResolutionScale() {
    constexpr int32_t GuestWidth = 1280, GuestHeight = 720, MaxScale = 7;
    for (const char* name : {"resolution_scale", "draw_resolution_scale_x", "draw_resolution_scale_y"}) {
      if (rex::cvar::GetFlagSource(name) != rex::cvar::Source::kDefault)
        return;
    }
#ifdef _WIN32
    DEVMODEW mode{};
    mode.dmSize = sizeof(mode);
    if (!EnumDisplaySettingsW(nullptr, ENUM_CURRENT_SETTINGS, &mode) || mode.dmPelsWidth == 0 ||
        mode.dmPelsHeight == 0)
      return;
#else   // the main display's mode in real pixels (a Retina "looks like" size is half of them)
    struct { size_t dmPelsWidth = 0, dmPelsHeight = 0; } mode;
    if (CGDisplayModeRef m = CGDisplayCopyDisplayMode(CGMainDisplayID())) {
      mode.dmPelsWidth = CGDisplayModeGetPixelWidth(m);
      mode.dmPelsHeight = CGDisplayModeGetPixelHeight(m);
      CGDisplayModeRelease(m);
    }
    if (mode.dmPelsWidth == 0 || mode.dmPelsHeight == 0) return;
#endif
    const double fit = std::min(double(mode.dmPelsWidth) / GuestWidth, double(mode.dmPelsHeight) / GuestHeight);
    const double chosen = neon_settings::Num("render_scale", 0);   // ("auto" reads as 0)
    const int32_t scale = std::clamp(chosen >= 1 ? int32_t(chosen) : int32_t(std::floor(fit + 0.01)), 1, MaxScale);
    const auto value = std::to_string(scale);
    if (!rex::cvar::SetFlagByName("draw_resolution_scale_x", value) ||
        !rex::cvar::SetFlagByName("draw_resolution_scale_y", value)) {
      REXLOG_WARN("render resolution: couldn't set the scale (GPU plugin settings missing)");
      return;
    }
    REXLOG_INFO("render resolution: {}x (desktop {}x{}, renders {}x{})", scale, mode.dmPelsWidth, mode.dmPelsHeight,
                GuestWidth * scale, GuestHeight * scale);
  }

  void OnPostInitLogging() override {
    ProfilerNoteUiThread();
    REXLOG_INFO("Neon " NEON_VERSION " build {} {}", __DATE__, __TIME__);
    REXCVAR_SET(host_present_from_non_ui_thread, true);
    if (!rex::cvar::HasNonDefaultValue("present_letterbox"))
      REXCVAR_SET(present_letterbox, true);
    ApplyKeyboardControls();
  }

  // Keyboard as controller 1, through the SDK's keyboard driver (merged with a real pad), so Neon's own pad
  // handling serves both. Laid out like the pad: arrows = D-pad (presets, banks), WASD / IJKL = sticks,
  // Space B X Y = A B X Y, Q E = LB RB, Enter = Start, Tab = Back (the readout). Triggers, stick clicks and the
  // guide button are unused by Neon. Binds given on the command line or in the config file win.
  static void ApplyKeyboardControls() {
    struct Bind {
      const char* name;
      const char* keys;
    };
    static constexpr Bind Binds[] = {
        {"keybind_dpad_up", "Up"},         {"keybind_dpad_down", "Down"},
        {"keybind_dpad_left", "Left"},     {"keybind_dpad_right", "Right"},
        {"keybind_lstick_up", "W"},        {"keybind_lstick_down", "S"},
        {"keybind_lstick_left", "A"},      {"keybind_lstick_right", "D"},
        {"keybind_rstick_up", "I"},        {"keybind_rstick_down", "K"},
        {"keybind_rstick_left", "J"},      {"keybind_rstick_right", "L"},
        {"keybind_a", "Space"},            {"keybind_b", "B"},
        {"keybind_x", "X"},                {"keybind_y", "Y"},
        {"keybind_left_shoulder", "Q"},    {"keybind_right_shoulder", "E"},
        {"keybind_start", "Return"},       {"keybind_back", "Tab"},
        {"keybind_left_trigger", ""},      {"keybind_right_trigger", ""},
        {"keybind_lstick_press", ""},      {"keybind_rstick_press", ""},
        {"keybind_guide", ""},
    };
    if (rex::cvar::GetFlagSource("mnk_mode") == rex::cvar::Source::kDefault)
      rex::cvar::SetFlagByName("mnk_mode", "true");
    for (const Bind& bind : Binds) {
      if (rex::cvar::GetFlagSource(bind.name) == rex::cvar::Source::kDefault &&
          !rex::cvar::SetFlagByName(bind.name, bind.keys))
        REXLOG_WARN("keyboard controls: couldn't set {}", bind.name);
    }
  }

  void OnCreateDialogs(rex::ui::ImGuiDrawer*) override {
    if (window() != nullptr) {
      window()->SetTitle("Neon (Xbox 360 light synth, PC recomp " NEON_VERSION ")");
      // No mouse cursor over the picture (nothing in Neon uses the mouse); the title bar and borders keep theirs.
      window()->SetCursorVisibility(rex::ui::Window::CursorVisibility::kHidden);
      // The Lightshow: the window goes off-screen once Neon is drawing (ShowcaseDrawing); until then it is cloaked
      // (drawn as usual, shown nowhere: it opened big in the middle of the screen for half a second, seen
      // behind the launcher's window). ShowHook cloaks it as it is shown; this is the fallback.
#ifndef _WIN32
      // macOS: the Lightshow's Neon draws in a borderless window off the screens (macOS keeps a titled window's
      // title bar on a screen); the launcher reads its frames, not the window. Neon's only window is SDL's.
      if (int sx = 0, sy = 0; std::sscanf(REXCVAR_GET(neon_showcase_pos).c_str(), "%d,%d", &sx, &sy) == 2) {
        int count = 0;
        if (SDL_Window** wins = SDL_GetWindows(&count)) {
          if (count > 0) {
            SDL_SetWindowBordered(wins[0], false);
            SDL_SetWindowPosition(wins[0], sx, sy);
            REXLOG_INFO("showcase: window to {},{}, borderless", sx, sy);
          }
          SDL_free(wins);
        }
      }
#endif
#ifdef _WIN32
      if (!REXCVAR_GET(neon_showcase_pos).empty()) {
        g_showcase_hwnd = static_cast<HWND>(window()->GetNativeWindowHandle());
        const BOOL cloak = TRUE;
        if (g_showcase_hwnd) DwmSetWindowAttribute(g_showcase_hwnd, DWMWA_CLOAK, &cloak, sizeof cloak);
      }
#endif
    }
    // The settings menu (Back / Esc; neon_menu.h), the Lightsynth Collection's.
    neon_menu::Host host;
    host.quit = [this] { Quit(); };
    host.toggle_fullscreen = [this] { ToggleFullscreen(); };
    host.is_fullscreen = [this] { return window() != nullptr && window()->IsFullscreen(); };
    host.set_readout = [this](bool on) {
      if (on != (readout_ != nullptr)) ToggleReadout();
    };
    host.pick_music = [this](bool folder) { ShowMusicPicker(folder); };
    host.listen_to_pc = [this] {
      std::thread([this] {
        const bool ok = neon_audio::ListenToPc();
        if (!shutting_down_)
          app_context().CallInUIThread([this, ok] {
            if (imgui_drawer() != nullptr)
              neon_readout::ShowHint(imgui_drawer(), ok ? "Listening to the PC" : "Can't listen to the PC's sound", 2.5);
          });
      }).detach();
    };
    host.restart = [this] { Restart(); };
    neon_menu::Install(REXCVAR_GET(neon_from_launcher), std::move(host));
    if (neon_settings::Str("readout", "0") == "1") ToggleReadout();
  }

  // The settings menu on the UI thread (Esc here; Back on the pad through neon_driver.cpp).
  void OpenMenu() {
    app_context().CallInUIThread([this] {
      if (!neon_menu::IsOpen()) neon_menu::Open(imgui_drawer());
    });
  }

  void ToggleFullscreen() {
    if (window() == nullptr) return;
    window()->SetFullscreen(!window()->IsFullscreen());
    neon_settings::Save("fullscreen", window()->IsFullscreen() ? "1" : "0");
    REXLOG_INFO("fullscreen {}", window()->IsFullscreen() ? "on" : "off");
  }

  // A setting that only applies at start changed (render resolution, graphics API): start Neon again with the same
  // command line, then end this one with exit code 75 - the Lightsynth launcher then follows the new process.
  void Restart() {
    REXLOG_INFO("neon: restarting for the new settings");
#ifndef _WIN32
    // macOS: the same program and arguments in this process (exec keeps the process id, so the launcher, waiting
    // on it, just goes on waiting)
    char exe[4096] = {};
    uint32_t size = sizeof exe;
    rex::FlushLogging();
    if (_NSGetExecutablePath(exe, &size) == 0) execv(exe, *_NSGetArgv());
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

  // ReXApp::OnDestroy destroys the window before the runtime; shut input down first (the SDK exit crash fixed
  // the same way in the Galaga port).
  void OnShutdown() override {
    shutting_down_ = true;
    readout_.reset();
    if (rex::Runtime* rt = runtime(); rt != nullptr && rt->input_system() != nullptr)
      rt->input_system()->Shutdown();
  }

  // Music chosen while running (dropped on the window, or from the picker): played on a thread of its own, as
  // it reads the disk (folders are searched), then a hint says what is playing.
  void PlayMusic(std::vector<std::filesystem::path> sources) {
    std::thread([this, sources = std::move(sources)] {
      const bool playing = neon_audio::PlayFiles(sources);
      const std::string hint = playing ? "Playing: " + neon_audio::NowPlaying() : "No music that can be played there";
      if (!shutting_down_)
        app_context().CallInUIThread([this, hint] {
          if (imgui_drawer() != nullptr)
            neon_readout::ShowHint(imgui_drawer(), hint.c_str(), 2.5);
        });
    }).detach();
  }

  // Files and folders dropped on the window. SDL reports each item of a drop as its own event, all within the
  // same pass of the event loop: they are gathered for 250 ms and played as one playlist, in the order dropped.
  void OnFileDrop(rex::ui::FileDropEvent& e) override {
    // The SDK makes the path from SDL's UTF-8 text as if it were in the ANSI code page; string() turns it back
    // into those bytes (lossless, as it came from them).
    std::filesystem::path path;
    try {
      path = neon_audio::PathFromUtf8(e.filename().string());
    } catch (const std::exception&) {
      path = e.filename();
    }
    std::lock_guard lock(dropped_mutex_);
    dropped_.push_back(std::move(path));
    if (dropped_.size() == 1) {
      std::thread([this] {
        std::this_thread::sleep_for(std::chrono::milliseconds(250));
        std::vector<std::filesystem::path> sources;
        {
          std::lock_guard lock(dropped_mutex_);
          sources.swap(dropped_);
        }
        if (!shutting_down_)
          PlayMusic(std::move(sources));
      }).detach();
    }
  }

  // O: the Windows file picker for music files, Shift+O: for a folder. One at a time; Neon keeps playing behind it.
  void ShowMusicPicker(bool folder) {
    if (window() == nullptr || picker_open_.exchange(true))
      return;
    void* owner = window()->GetNativeWindowHandle();
    std::thread([this, owner, folder] {
      std::vector<std::filesystem::path> chosen = neon_picker::PickMusic(owner, folder);
      picker_open_ = false;
      if (!chosen.empty() && !shutting_down_)
        PlayMusic(std::move(chosen));
    }).detach();
  }

  // Close the window (any thread), the same path as its close button.
  void Quit() {
    app_context().CallInUIThread([this] {
      if (window() != nullptr)
        window()->RequestClose();
    });
  }

  // F11 or Alt+Enter: fullscreen on / off (saved). Esc: the settings menu (it reads the keys while open). Other
  // keys go to the SDK's key bindings (F3 / F4 / F7 overlays). Auto-repeat is ignored, and so are toggles within
  // 500 ms of the last one: switching mode makes SDL send the still-held key again (as in the Galaga port).
  void OnKeyDown(rex::ui::KeyEvent& e) override {
    using rex::ui::VirtualKey;
    const auto now = std::chrono::steady_clock::now();
    const bool fullscreen_key = e.virtual_key() == VirtualKey::kF11 ||
                                (e.virtual_key() == VirtualKey::kReturn && e.is_alt_pressed());
    if (fullscreen_key && window() != nullptr) {
      if (!e.prev_state() && now - last_fullscreen_toggle_ >= std::chrono::milliseconds(500)) {
        last_fullscreen_toggle_ = now;
        ToggleFullscreen();
      }
      e.set_handled(true);
      return;
    }
    if (neon_menu::IsOpen()) {  // the menu reads the keys itself (neon_menu.cpp)
      e.set_handled(true);
      return;
    }
    if (e.virtual_key() == VirtualKey::kEscape) {  // the settings menu (Quit / Return to launcher is its last item)
      if (!e.prev_state()) OpenMenu();
      e.set_handled(true);
      return;
    }
    if (e.virtual_key() == VirtualKey::kO && !e.is_ctrl_pressed() && !e.is_alt_pressed()) {
      if (!e.prev_state())
        ShowMusicPicker(e.is_shift_pressed());
      e.set_handled(true);
      return;
    }
    rex::ui::ProcessKeyEvent(e);  // what ReXApp::OnKeyDown does (it is private)
  }

  std::chrono::steady_clock::time_point last_fullscreen_toggle_{};
  static inline NeonApp* instance_ = nullptr;
  std::unique_ptr<rex::ui::ImGuiDialog> readout_;  // UI thread only
  // Music choosing (PlayMusic, OnFileDrop, ShowMusicPicker): the worker threads they start check shutting_down_
  // before reaching back into the app.
  std::atomic<bool> shutting_down_{false}, picker_open_{false};
  std::mutex dropped_mutex_;
  std::vector<std::filesystem::path> dropped_;
};

void neon_app::ToggleReadout() {
  if (NeonApp* app = NeonApp::instance())
    app->ToggleReadout();
}

void neon_app::OpenMenu() {
  if (NeonApp* app = NeonApp::instance())
    app->OpenMenu();
}

void neon_app::Quit() {
  if (NeonApp* app = NeonApp::instance())
    app->Quit();
}

// --neon_showcase_pos: off-screen once drawing. Moved before its graphics started (at the window's creation), the
// window's captured picture stayed black for good (the Lightsynth launcher's capture, 2026-11-23); moved after, it
// is fine. ASYNCWINDOWPOS: from the guest thread, without waiting for the UI thread.
#ifdef _WIN32
void neon_app::ShowcaseDrawing() {
  int sx = 0, sy = 0;
  if (!g_showcase_hwnd || std::sscanf(REXCVAR_GET(neon_showcase_pos).c_str(), "%d,%d", &sx, &sy) != 2) return;
  SetWindowPos(g_showcase_hwnd, HWND_BOTTOM, sx, sy, 0, 0, SWP_NOSIZE | SWP_NOACTIVATE | SWP_ASYNCWINDOWPOS);
  REXLOG_INFO("showcase: window to {},{} (drawing)", sx, sy);
}

// Once it is off-screen (the async move done): uncloaked, so the launcher's capture sees it. Each frame until then.
void neon_app::ShowcaseUncloak() {
  static bool done = false;
  RECT r{};
  if (done || !g_showcase_hwnd || !GetWindowRect(g_showcase_hwnd, &r)) return;
  if (r.left < GetSystemMetrics(SM_XVIRTUALSCREEN) + GetSystemMetrics(SM_CXVIRTUALSCREEN)) return;   // not there yet
  const BOOL cloak = FALSE;
  DwmSetWindowAttribute(g_showcase_hwnd, DWMWA_CLOAK, &cloak, sizeof cloak);
  done = true;
  REXLOG_INFO("showcase: off-screen, uncloaked");
}
void neon_app::ShowFrame() {}
#else
// macOS: the window went off-screen when it was made (OnCreateDialogs); nothing to move or uncloak later.
void neon_app::ShowcaseDrawing() {}
void neon_app::ShowcaseUncloak() {}

// The frame just presented, to the launcher's block (--neon_show_frames): the presenter's copy of the guest output.
void neon_app::ShowFrame() {
  static const bool on = show_frames::Open(REXCVAR_GET(neon_show_frames));
  NeonApp* app = NeonApp::instance();
  rex::ui::Presenter* presenter = on && app ? app->GuestPresenter() : nullptr;
  if (!presenter) return;
  rex::ui::RawImage image;
  if (presenter->CaptureGuestOutput(image) && image.width && image.height)
    show_frames::PublishRgba(image.data.data(), int(image.width), int(image.height), int(image.stride));
}
#endif

REX_DEFINE_APP(neon, NeonApp::Create)
