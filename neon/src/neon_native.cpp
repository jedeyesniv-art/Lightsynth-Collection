// Native neon.exe (step 1, NATIVE.md): an SDL program. Neon's code is still the recompiled dashboard (ReXGlue's
// runtime, without its GPU plugin, window or UI), started on its guest thread by the runtime; its D3D calls are
// nd3d's, its frames drawn here by nrender on SDL's GPU renderer's device.

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#include <rex/cvar.h>
#include <rex/image_info.h>
#include <rex/logging.h>
#ifdef NEON_LITE
#include "lite_rt.h"   // our own runtime (lite_runtime.cpp; NATIVE.md, step 2)
#include <rex/ppc/func.h>
REX_EXTERN(sub_920A5210);   // the dashboard's main(): our hook (native_driver.cpp)
#else
#include <rex/filesystem.h>
#include <rex/input/input_system.h>
#include <rex/kernel/crt/heap.h>
#include <rex/kernel/init.h>
#include <rex/runtime.h>
#include <rex/system/xthread.h>
#endif

#include <algorithm>
#include <chrono>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else   // the macOS port
#include <mach-o/dyld.h>
#include <unistd.h>
#include "../../src/show_frames.h"   // (the collection's: the macOS Lightshow's frames)
#endif

#include "audio.h"
#include "native.h"
#include "native_ui.h"
#include "neon_core.h"
#include "nrender.h"

extern const rex::PPCImageInfo PPCImageConfig;

REXCVAR_DECLARE(int32_t, neon_exit_after);
REXCVAR_DEFINE_INT32(window_width, 1280, "Neon", "Window width (windowed)");
REXCVAR_DEFINE_INT32(window_height, 720, "Neon", "Window height (windowed)");
REXCVAR_DEFINE_INT32(resolution_scale, 0, "Neon", "Render resolution: Neon's 1280 x 720 (and its layers) x this, 1-4; 0 = the settings' (auto: the largest whole multiple the display holds)");
REXCVAR_DEFINE_BOOL(neon_fill_screen, true, "Neon", "Scale Neon's final image to fill the screen (the console kept a TV-safe border of a few percent)");
REXCVAR_DEFINE_BOOL(neon_from_launcher, false, "Neon", "Started by the Lightsynth Collection's launcher: the menu's last item says Return to launcher");
REXCVAR_DEFINE_STRING(neon_show_pad, "", "Neon", "The Lightshow: a shared memory block the launcher writes the viewer's sticks into; with --neon_pad=0 they go into pad 1's sticks while Neon is on air (show_pad.h). Empty = none.");
REXCVAR_DEFINE_STRING(neon_showcase_pos, "", "Neon", "X,Y: the Lightsynth Collection's Lightshow - the window made there (off-screen), a tool window that never takes the focus");
REXCVAR_DEFINE_STRING(neon_install, "", "Neon", "Install the dashboard file from this dash.xex (or a zip holding it) into game\\ next to neon.exe and quit: exit code 0 = done, 2 = not");
REXCVAR_DEFINE_INT32(neon_dump_frame, -1, "Neon", "Tests: log every command of the frame played as this number (nd3d)");
REXCVAR_DEFINE_INT32(neon_menu_frame, -1, "Neon", "Tests: open the settings menu at Neon's frame N (NEON_MENU_ALL=1: every section open)");
#ifndef _WIN32
REXCVAR_DEFINE_STRING(neon_show_frames, "", "Neon", "macOS: the Lightshow's shared memory block for this window's frames (show_frames.h); empty = none");
#endif
REXCVAR_DEFINE_STRING(neon_shot, "", "Neon", "Tests: F:<file.bmp>[,F:<file.bmp>...] - the window after Neon's frame F, saved; quits after the last");

namespace {

// (not rex::filesystem::GetExecutableFolder: it aborts outside the SDK's own app start-up)
std::filesystem::path ExeDir() {
#ifdef _WIN32
  wchar_t path[MAX_PATH * 4] = {};
  GetModuleFileNameW(nullptr, path, DWORD(std::size(path)));
  return std::filesystem::path(path).parent_path();
#else
  char path[4096] = {};
  uint32_t n = sizeof path;
  if (_NSGetExecutablePath(path, &n) != 0) return std::filesystem::current_path();
  return std::filesystem::weakly_canonical(path).parent_path();
#endif
}

// The dashboard file (neon_core::XexName()): game\ next to the exe, the exe's folder, or Private\ / Private\Neon\
// up the tree (as the emulated build's OnConfigurePaths). Empty if none.
std::filesystem::path FindGameData() {
  const auto exe = ExeDir();
  std::vector<std::filesystem::path> dirs = {exe / "game", exe};
  for (auto d = exe; d.has_relative_path(); d = d.parent_path()) {
    dirs.push_back(d / "Private");
    dirs.push_back(d / "Private" / "Neon");
    if (d == d.parent_path()) break;
  }
  for (const auto& d : dirs)
    if (std::filesystem::exists(d / neon_core::XexName())) return d;
#ifdef NEON_TRIMMED
  // No neon_core.xex yet: made from the first dash.xex found the same way, into game\ next to the exe.
  for (const auto& d : dirs)
    if (std::filesystem::exists(d / "dash.xex")) {
      if (const std::string problem = neon_core::Install(d / "dash.xex", exe / "game"); !problem.empty()) {
        REXLOG_ERROR("{}: {}", (d / "dash.xex").string(), problem);
        return {};
      }
      REXLOG_INFO("{} made from {}", neon_core::XexName(), (d / "dash.xex").string());
      return exe / "game";
    }
#endif
  return {};
}

// --neon_dump_frame: one frame's commands, into the log.
void DumpFrame(const nd3d::Frame& f) {
  REXLOG_INFO("dump: frame {}: {} commands, {} vertices, {} states, {} texel bytes", f.number, f.cmds.size(),
              f.vertices.size(), f.states.size(), f.texels.size());
  static const char* names[] = {"create", "destroy", "upload", "target", "clear", "resolve", "draw"};
  for (const nd3d::Cmd& c : f.cmds) {
    if (c.op != nd3d::Op::kDraw) {
      REXLOG_INFO("dump: {} {:X} {} {} {}", names[int(c.op)], c.a, c.b, c.c, c.d);
      continue;
    }
    const nd3d::DrawState& s = f.states[c.c];
    const nd3d::Vertex& v = f.vertices[c.a];
    REXLOG_INFO("dump: draw {} verts ps {} tex {:X} {:X} {:X} blend {} {} {} v0 ({:.3f} {:.3f} {:.3f}) {:08X} "
                "({:.3f} {:.3f}) ({:.3f} {:.3f})", c.b, s.pixel_shader, s.texture[0], s.texture[1], s.texture[2],
                s.blend, s.src, s.dst, v.x, v.y, v.z, v.argb, v.s0, v.t0, v.s1, v.t1);
    if (c.b <= 6)
      for (uint32_t i = 1; i < c.b; ++i) {
        const nd3d::Vertex& w = f.vertices[c.a + i];
        REXLOG_INFO("dump:   v{} ({:.3f} {:.3f} {:.3f}) {:08X} ({:.3f} {:.3f}) ({:.3f} {:.3f})", i, w.x, w.y, w.z, w.argb,
                    w.s0, w.t0, w.s1, w.t1);
      }
    std::string vs, ps;
    for (auto& r : s.vs) vs += fmt::format(" [{:.3g} {:.3g} {:.3g} {:.3g}]", r[0], r[1], r[2], r[3]);
    for (auto& r : s.ps) ps += fmt::format(" [{:.3g} {:.3g} {:.3g} {:.3g}]", r[0], r[1], r[2], r[3]);
    REXLOG_INFO("dump:   vs{} | ps{}", vs, ps);
  }
}

void Fail(const std::string& text) {
  REXLOG_ERROR("{}", text);
  rex::FlushLogging();
#ifdef _WIN32
  if (REXCVAR_GET(neon_exit_after) <= 0) {
    const std::wstring w = std::filesystem::path(std::u8string(text.begin(), text.end())).wstring();
    MessageBoxW(nullptr, w.c_str(), L"Neon", MB_OK | MB_ICONERROR);
  }
  TerminateProcess(GetCurrentProcess(), 1);
#else
  if (REXCVAR_GET(neon_exit_after) <= 0) SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, "Neon", text.c_str(), nullptr);
  _exit(1);
#endif
}

// Pad 1 = the first SDL gamepad merged with the keyboard, laid out like the pad: arrows = d-pad, WASD / IJKL =
// sticks, Space B X Y = A B X Y, Q E = LB RB, Enter = Start, Tab = Back.
native::Pad ReadPad(SDL_Gamepad* pad, const bool* keys, bool keyboard) {
  native::Pad p;
  auto stick = [](Sint16 v) { return int16_t(v == -32768 ? -32767 : v); };
  if (pad) {
    p.connected = true;
    struct { SDL_GamepadButton b; uint16_t bit; } map[] = {
        {SDL_GAMEPAD_BUTTON_DPAD_UP, 0x1},       {SDL_GAMEPAD_BUTTON_DPAD_DOWN, 0x2},
        {SDL_GAMEPAD_BUTTON_DPAD_LEFT, 0x4},     {SDL_GAMEPAD_BUTTON_DPAD_RIGHT, 0x8},
        {SDL_GAMEPAD_BUTTON_START, 0x10},        {SDL_GAMEPAD_BUTTON_BACK, 0x20},
        {SDL_GAMEPAD_BUTTON_LEFT_STICK, 0x40},   {SDL_GAMEPAD_BUTTON_RIGHT_STICK, 0x80},
        {SDL_GAMEPAD_BUTTON_LEFT_SHOULDER, 0x100}, {SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER, 0x200},
        {SDL_GAMEPAD_BUTTON_SOUTH, 0x1000},      {SDL_GAMEPAD_BUTTON_EAST, 0x2000},
        {SDL_GAMEPAD_BUTTON_WEST, 0x4000},       {SDL_GAMEPAD_BUTTON_NORTH, 0x8000},
    };
    for (auto& m : map)
      if (SDL_GetGamepadButton(pad, m.b)) p.buttons |= m.bit;
    p.lt = uint8_t(std::clamp(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFT_TRIGGER) / 128, 0, 255));
    p.rt = uint8_t(std::clamp(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) / 128, 0, 255));
    p.lx = stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX));
    p.ly = int16_t(-stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY)));   // (XInput: up is +)
    p.rx = stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTX));
    p.ry = int16_t(-stick(SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_RIGHTY)));
  }
  if (keyboard && keys) {
    p.connected = true;
    struct { SDL_Scancode k; uint16_t bit; } map[] = {
        {SDL_SCANCODE_UP, 0x1},     {SDL_SCANCODE_DOWN, 0x2},  {SDL_SCANCODE_LEFT, 0x4}, {SDL_SCANCODE_RIGHT, 0x8},
        {SDL_SCANCODE_RETURN, 0x10}, {SDL_SCANCODE_TAB, 0x20}, {SDL_SCANCODE_Q, 0x100},  {SDL_SCANCODE_E, 0x200},
        {SDL_SCANCODE_SPACE, 0x1000}, {SDL_SCANCODE_B, 0x2000}, {SDL_SCANCODE_X, 0x4000}, {SDL_SCANCODE_Y, 0x8000},
    };
    for (auto& m : map)
      if (keys[m.k]) p.buttons |= m.bit;
    auto axis = [&](SDL_Scancode neg, SDL_Scancode pos, int16_t now) -> int16_t {
      const int v = (keys[pos] ? 32767 : 0) - (keys[neg] ? 32767 : 0);
      return v ? int16_t(v) : now;
    };
    p.lx = axis(SDL_SCANCODE_A, SDL_SCANCODE_D, p.lx);
    p.ly = axis(SDL_SCANCODE_S, SDL_SCANCODE_W, p.ly);
    p.rx = axis(SDL_SCANCODE_J, SDL_SCANCODE_L, p.rx);
    p.ry = axis(SDL_SCANCODE_K, SDL_SCANCODE_I, p.ry);
  }
  return p;
}

// Is controller i somebody's? From when it is used, 3 frames running, while no controller before it does the same:
// Steam can show one controller twice, and its double would play controller 2's part along with 1's.
bool JoinedAlone(const native::Pad pads[4], int i, int& frames) {
  if (frames >= 3) return true;
  uint16_t others = 0;
  bool still = true;
  auto over = [](const native::Pad& p, int by) {
    return std::abs(p.lx) > by || std::abs(p.ly) > by || std::abs(p.rx) > by || std::abs(p.ry) > by;
  };
  for (int k = 0; k < i; ++k) others |= pads[k].buttons, still = still && !over(pads[k], 9000);
  frames = (pads[i].buttons & ~others) || (still && over(pads[i], 20000)) ? frames + 1 : 0;
  return frames >= 3;
}

}  // namespace

int main(int argc, char** argv) {
  rex::cvar::Init(argc, argv);
  rex::cvar::ApplyEnvironment();
#ifdef NEON_LITE
  REXLOG_INFO("Neon " NEON_VERSION " (native, own runtime) build {} {}", __DATE__, __TIME__);
#else
  rex::InitLoggingEarly();
  {
    rex::LogConfig log = rex::BuildLogConfig("info", {});
    log.app_name = "neon";
    log.log_dir = ExeDir() / "logs";
    rex::ApplyLogCvarOverrides(log);
    rex::InitLogging(log);
  }
  REXLOG_INFO("Neon " NEON_VERSION " (native) build {} {}", __DATE__, __TIME__);
#endif

  if (const std::string source = REXCVAR_GET(neon_install); !source.empty()) {
    const std::string problem =
        neon_core::Install(std::filesystem::path(std::u8string(source.begin(), source.end())), ExeDir() / "game");
    std::fprintf(stderr, "%s\n", problem.empty() ? "installed" : problem.c_str());
    rex::FlushLogging();
    return problem.empty() ? 0 : 2;
  }

  const std::filesystem::path game = FindGameData();
  if (game.empty()) Fail(std::string("Neon needs the dashboard file: ") + neon_core::Help());
  if (const std::string problem = neon_core::Check(game / neon_core::XexName()); !problem.empty())
    Fail(neon_core::XexName() + std::string(": ") + problem);
  std::error_code ec;
  std::filesystem::create_directories(ExeDir() / "userdata", ec);
  native_ui::LoadSettings(ExeDir() / "userdata" / "neon_settings.txt");
  // --fullscreen on the command line wins over the settings (the launcher passes --fullscreen=false)
  bool fullscreen = native_ui::Fullscreen();
  for (int i = 1; i < argc; ++i)
    if (std::strncmp(argv[i], "--fullscreen", 12) == 0) fullscreen = rex::cvar::Query<bool>("fullscreen");

  SDL_SetLogOutputFunction([](void*, int, SDL_LogPriority, const char* m) { REXLOG_INFO("SDL: {}", m); }, nullptr);
  if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD)) Fail(std::string("SDL: ") + SDL_GetError());

  // The window, and SDL's GPU renderer (D3D12; DXIL shaders) whose device nrender draws on.
  int show_x = INT_MIN, show_y = 0;
  std::sscanf(REXCVAR_GET(neon_showcase_pos).c_str(), "%d,%d", &show_x, &show_y);
  const bool placed = show_x != INT_MIN;
#ifdef _WIN32
  SDL_Window* win = SDL_CreateWindow("Neon", std::max(320, REXCVAR_GET(window_width)),
                                     std::max(180, REXCVAR_GET(window_height)),
                                     SDL_WINDOW_RESIZABLE | (placed ? SDL_WINDOW_HIDDEN | SDL_WINDOW_NOT_FOCUSABLE : 0));
  if (!win) Fail(std::string("SDL window: ") + SDL_GetError());
  if (placed) {
    if (HWND h = static_cast<HWND>(
            SDL_GetPointerProperty(SDL_GetWindowProperties(win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr)))
      SetWindowLongPtrW(h, GWL_EXSTYLE, (GetWindowLongPtrW(h, GWL_EXSTYLE) | WS_EX_TOOLWINDOW) & ~WS_EX_APPWINDOW);
    SDL_SetWindowPosition(win, show_x, show_y);
    SDL_ShowWindow(win);
  }
#else
  // macOS (the Lightshow): borderless, so macOS leaves it where it is put - past the screens' edge, where it still
  // draws at full rate; its frames reach the launcher through show_frames, not a window capture
  SDL_Window* win = SDL_CreateWindow("Neon", std::max(320, REXCVAR_GET(window_width)),
                                     std::max(180, REXCVAR_GET(window_height)),
                                     placed ? SDL_WINDOW_HIDDEN | SDL_WINDOW_NOT_FOCUSABLE | SDL_WINDOW_BORDERLESS
                                            : SDL_WINDOW_RESIZABLE);
  if (!win) Fail(std::string("SDL window: ") + SDL_GetError());
  if (placed) {
    SDL_SetWindowPosition(win, show_x, show_y);
    SDL_ShowWindow(win);
  }
  show_frames::Open(REXCVAR_GET(neon_show_frames));
#endif
  SDL_Renderer* ren = nullptr;
  {
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetPointerProperty(props, SDL_PROP_RENDERER_CREATE_WINDOW_POINTER, win);
    SDL_SetStringProperty(props, SDL_PROP_RENDERER_CREATE_NAME_STRING, "gpu");
#ifdef __APPLE__
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN, true);
#else
    SDL_SetBooleanProperty(props, SDL_PROP_RENDERER_CREATE_GPU_SHADERS_DXIL_BOOLEAN, true);
#endif
    ren = SDL_CreateRendererWithProperties(props);
    SDL_DestroyProperties(props);
  }
#ifdef __APPLE__
  if (!ren) Fail(std::string("Neon needs Metal (SDL's GPU renderer): ") + SDL_GetError());
#else
  if (!ren) Fail(std::string("Neon needs Direct3D 12 (SDL's GPU renderer): ") + SDL_GetError());
#endif
  SDL_SetRenderVSync(ren, native_ui::Vsync() ? 1 : 0);
  nrender::Renderer neon;
#ifdef __APPLE__
  if (!neon.Create(SDL_GetGPURendererDevice(ren))) Fail("Neon's renderer couldn't start (MSL shaders on Metal)");
#else
  if (!neon.Create(SDL_GetGPURendererDevice(ren))) Fail("Neon's renderer couldn't start (DXIL shaders on D3D12)");
#endif
  int scale = REXCVAR_GET(resolution_scale);
  if (scale <= 0) scale = native_ui::RenderScale();
  if (scale <= 0) {
    const SDL_DisplayMode* m = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
    scale = m ? int(std::floor(std::min(m->w / 1280.0, m->h / 720.0) + 0.01)) : 1;
  }
  neon.SetScale(std::clamp(scale, 1, 4));
  neon.SetFillScreen(REXCVAR_GET(neon_fill_screen));
  REXLOG_INFO("neon: renderer {}, render resolution {}x ({}x{})", SDL_GetRendererName(ren), neon.Scale(),
              neon.BackbufferWidth(), neon.BackbufferHeight());
  if (!placed && fullscreen) SDL_SetWindowFullscreen(win, true);
  native_ui::Start({win, ren, REXCVAR_GET(neon_from_launcher)});

#ifdef NEON_LITE
  // Our runtime: the image from the core file, Neon's thread straight into our main() hook (native_driver.cpp) -
  // no dashboard start-up.
  const std::u8string core = (game / neon_core::XexName()).u8string();
  if (const std::string problem = neon_lite::Load(std::string(core.begin(), core.end())); !problem.empty())
    Fail(std::string("Neon couldn't start: ") + problem);
  neon_lite::Start(sub_920A5210);
#else
  // The runtime: the dashboard's code, no GPU, no window of its own. Neon starts on its guest thread (the dashboard's
  // C start-up, then our main(): native_driver.cpp).
  rex::Runtime runtime(game, ExeDir() / "userdata", {}, ExeDir() / "userdata" / "cache", {});
  {
    rex::RuntimeConfig config;
    config.kernel_init = rex::kernel::InitializeKernel;
    // (the dashboard's start-up runs an input poll of its own: it needs an input system; tool mode = no devices -
    // Neon's pads come through native_driver.cpp's XInput hooks)
    config.input_factory = [](bool) -> std::unique_ptr<rex::system::IInputSystem> {
      return rex::input::CreateDefaultInputSystem(true);
    };
    if (XFAILED(runtime.Setup(PPCImageConfig, std::move(config)))) Fail("Neon's runtime didn't start");
  }
  if (PPCImageConfig.register_modules) PPCImageConfig.register_modules(runtime.kernel_state());
  if (XFAILED(runtime.LoadXexImage(std::string("game:\\") + neon_core::XexName())))
    Fail(std::string("Couldn't load ") + neon_core::XexName());
  if (PPCImageConfig.rexcrt_heap &&
      !rex::kernel::crt::InitHeap(REXCVAR_GET(rexcrt_heap_size_mb), runtime.memory()))
    Fail("Neon's heap couldn't be made");
  auto guest = runtime.PrepareModuleLaunch();
  if (!guest) Fail("Neon's thread couldn't start");
  guest->Resume();
#endif

  std::map<uint32_t, std::string> shots;
  {
    const std::string s = REXCVAR_GET(neon_shot);
    for (size_t at = 0; at < s.size();) {
      const size_t end = std::min(s.find(',', at), s.size());
      const std::string item = s.substr(at, end - at);
      if (const size_t c = item.find(':'); c != std::string::npos)
        shots[uint32_t(atoi(item.c_str()))] = item.substr(c + 1);
      at = end + 1;
    }
  }

  SDL_Gamepad* held[4] = {};   // the controllers, in the order they came (one unplugged leaves its place free)
  int alone[4] = {};           // 2 - 4: frames used by themselves (JoinedAlone)
  SDL_Texture* picture = nullptr;
  SDL_GPUTexture* picture_gpu = nullptr;
  nd3d::Frame frame;
  const auto start = std::chrono::steady_clock::now();
  const int exit_after = REXCVAR_GET(neon_exit_after);
  const uint64_t neon_frame_ns = SDL_NS_PER_SECOND / 60;   // Neon animates per frame: 60 a second, as the 360
  uint64_t next = SDL_GetTicksNS();
  uint32_t played = 0;
  int exit_code = 0;
  bool run = true;
  // the speed, into the log every 5 seconds: Neon's frames, the pictures shown, what a frame costs this thread
  uint64_t speed_at = SDL_GetTicksNS(), play_ns = 0, play_worst = 0;
  uint32_t speed_played = 0, shown = 0;
  while (run) {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      switch (e.type) {
        case SDL_EVENT_QUIT: run = false; break;
        case SDL_EVENT_GAMEPAD_ADDED:
          for (int i = 0; i < 4; ++i)
            if (!held[i]) { held[i] = SDL_OpenGamepad(e.gdevice.which), alone[i] = 0; break; }
          break;
        case SDL_EVENT_GAMEPAD_REMOVED:
          for (SDL_Gamepad*& p : held)
            if (p && SDL_GetGamepadID(p) == e.gdevice.which) SDL_CloseGamepad(p), p = nullptr;
          break;
        case SDL_EVENT_WINDOW_FOCUS_GAINED: SDL_HideCursor(); break;
        case SDL_EVENT_WINDOW_FOCUS_LOST: SDL_ShowCursor(); break;
        case SDL_EVENT_KEY_DOWN:
          if (e.key.repeat || placed) break;
          if (e.key.key == SDLK_F11 || (e.key.key == SDLK_RETURN && (e.key.mod & SDL_KMOD_ALT)))
            native_ui::ToggleFullscreen();
          else if (native_ui::MenuOpen()) break;   // (the menu reads its own keys)
          else if (e.key.key == SDLK_ESCAPE) native_ui::OpenMenu();
          else if (e.key.key == SDLK_O) native_ui::PickMusic((e.key.mod & SDL_KMOD_SHIFT) != 0);
          else if (e.key.key == SDLK_F1) native_ui::ToggleReadout();
          break;
        case SDL_EVENT_DROP_FILE:
          if (e.drop.data) native_ui::Dropped(neon_audio::PathFromUtf8(e.drop.data));
          break;
        default: break;
      }
    }
    if (exit_after > 0 && std::chrono::steady_clock::now() - start >= std::chrono::seconds(exit_after)) {
      REXLOG_INFO("neon: --neon_exit_after={} reached, quitting", exit_after);
      run = false;
    }
    switch (native::TakeRequest()) {
      case native::kQuit: run = false; break;
      case native::kOpenMenu: if (!placed) native_ui::OpenMenu(); break;
      default: break;
    }
    const bool focused = (SDL_GetWindowFlags(win) & SDL_WINDOW_INPUT_FOCUS) != 0;
    const bool* keys = focused && !placed ? SDL_GetKeyboardState(nullptr) : nullptr;
    if (int32_t(played) == REXCVAR_GET(neon_menu_frame)) native_ui::OpenMenu();
    if (!placed && native_ui::Update(held[0], keys)) run = false;
    native::BlockPads(native_ui::PadsBlocked());
    native::Pad pads[4];
    pads[0] = ReadPad(placed ? nullptr : held[0], keys, !placed);
    for (int i = 1; i < 4; ++i)
      if (held[i] && !placed) {
        pads[i] = ReadPad(held[i], nullptr, false);
        if (!JoinedAlone(pads, i, alone[i])) pads[i] = {};
      }
    native::SetPads(pads);

    // Neon's frames at 60 a second (each new one played when due; a long stall skips ahead)
    const uint64_t now = SDL_GetTicksNS();
    if (now > next + SDL_NS_PER_SECOND / 4) next = now;
    if (now >= next && native::TakeFrame(frame)) {
      const bool dump = int32_t(played) == REXCVAR_GET(neon_dump_frame);
      if (dump) DumpFrame(frame), neon.DumpResolves((ExeDir() / "logs").string());
      const uint64_t play_from = SDL_GetTicksNS();
      neon.Play(frame);
      const uint64_t took = SDL_GetTicksNS() - play_from;
      play_ns += took, play_worst = std::max(play_worst, took);
      if (dump) neon.DumpResolves({});
      if (dump) {   // the layers it resolved into and the backbuffer, as BMPs (logs\layer_<id>.bmp)
        std::set<uint32_t> ids = {nd3d::kBackbufferId};
        for (uint32_t id = 2; id < 0x40; ++id) ids.insert(id);   // (the textures Neon uploaded; missing ones skipped)
        for (const nd3d::Cmd& c : frame.cmds)
          if (c.op == nd3d::Op::kResolve || c.op == nd3d::Op::kTarget) ids.insert(c.a);
        for (uint32_t id : ids) neon.Save(id, (ExeDir() / "logs" / fmt::format("layer_{:X}.bmp", id)).string().c_str());
      }
      ++played;
      next += neon_frame_ns;
    }
    if (SDL_GPUTexture* t = neon.Backbuffer(); t && t != picture_gpu) {   // wrapped for SDL's renderer
      if (picture) SDL_DestroyTexture(picture);
      SDL_PropertiesID props = SDL_CreateProperties();
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_FORMAT_NUMBER, SDL_PIXELFORMAT_RGBA32);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_ACCESS_NUMBER, SDL_TEXTUREACCESS_STATIC);
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_WIDTH_NUMBER, neon.BackbufferWidth());
      SDL_SetNumberProperty(props, SDL_PROP_TEXTURE_CREATE_HEIGHT_NUMBER, neon.BackbufferHeight());
      SDL_SetPointerProperty(props, SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER, t);
      picture = SDL_CreateTextureWithProperties(ren, props);
      SDL_DestroyProperties(props);
      picture_gpu = t;
      if (!picture) REXLOG_ERROR("neon: wrapping the picture: {}", SDL_GetError());
      // Opaque: the backbuffer's alpha is Neon's own (the layers' alpha matters to its shaders), not coverage -
      // blended, the sky of preset 2 (alpha 0) came out black.
      else SDL_SetTextureBlendMode(picture, SDL_BLENDMODE_NONE);
    }
    int ow = 0, oh = 0;
    SDL_GetRenderOutputSize(ren, &ow, &oh);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    if (picture && played > 0) {   // 16:9 as big as fits
      const float s = std::min(ow / 16.0f, oh / 9.0f);
      const SDL_FRect r{(ow - 16 * s) / 2, (oh - 9 * s) / 2, 16 * s, 9 * s};
      SDL_SetTextureScaleMode(picture, SDL_SCALEMODE_LINEAR);
      SDL_RenderTexture(ren, picture, nullptr, &r);
    }
    if (!placed) native_ui::Draw(ow, oh);   // (the Lightshow: no text over the picture - readout, messages)
    // (named by the Neon frame shown: the last one played, played - 1 - as the emulated build's --neon_shot)
    if (auto s = played > 0 ? shots.find(played - 1) : shots.end(); s != shots.end()) {
      if (SDL_Surface* sf = SDL_RenderReadPixels(ren, nullptr)) {
        SDL_SaveBMP(sf, s->second.c_str());
        SDL_DestroySurface(sf);
        REXLOG_INFO("neon: frame {} saved to {}", played - 1, s->second);
      }
      shots.erase(s);
      if (shots.empty()) run = false;
    }
#ifndef _WIN32
    if (show_frames::Active()) show_frames::Publish(ren);   // (the Lightshow: this frame to the launcher)
#endif
    SDL_RenderPresent(ren);
    ++shown;
    if (const uint64_t t = SDL_GetTicksNS(); t - speed_at >= 5 * SDL_NS_PER_SECOND) {
      const double secs = double(t - speed_at) / SDL_NS_PER_SECOND;
      const uint32_t n = played - speed_played;
      REXLOG_INFO("neon: speed: {:.1f} frames a second, {:.1f} shown; preset {}; drawing calls {:.2f} ms a frame, worst {:.2f}",
                  n / secs, shown / secs, native::GetInfo().preset + 1, n ? play_ns / 1e6 / n : 0.0, play_worst / 1e6);
      speed_at = t, speed_played = played, shown = 0, play_ns = play_worst = 0;
    }
  }

  // Neon's thread is left where it waits (the runtime's shutdown has crashed at exit in the SDK builds before).
  native::Stop();
  native_ui::Shutdown();
  neon.Destroy();
  if (picture) SDL_DestroyTexture(picture);
  SDL_DestroyRenderer(ren);
  SDL_DestroyWindow(win);
  SDL_Quit();
  REXLOG_INFO("neon: quit");
  rex::FlushLogging();
#ifdef _WIN32
  TerminateProcess(GetCurrentProcess(), UINT(exit_code));
#else
  _exit(exit_code);
#endif
  return exit_code;
}
