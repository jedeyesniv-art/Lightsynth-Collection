// neon_menu.cpp - see neon_menu.h.
#include "neon_menu.h"

#include "lsmenu.h"
#include "neon_pixfont.h"
#include "neon_settings.h"

#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ui/imgui_dialog.h>

#include <imgui.h>

#include <atomic>
#include <string>

#ifdef _WIN32
#include <windows.h>
#include <xinput.h>
#else
#include <SDL3/SDL.h>   // (the macOS port: the menu reads pads and keys through SDL)
#endif


namespace neon_menu {
namespace {

enum Action : int { kListen = lsmenu::kGameAction, kFiles, kFolder };

Host g_host;
std::atomic<bool> g_open{false};
std::atomic<uint64_t> g_closed_at{0};
// The settings a restart applies, as Neon started with them.
std::string g_started_scale, g_started_gpu;
uint64_t g_restart_at = 0;   // a restart asked for (after the toast has shown)

#ifdef _WIN32
// The host's XInput (pad 1 = the first connected), loaded once; the guest's pads are the SDK's.
using XInputGetStateFn = DWORD(WINAPI*)(DWORD, XINPUT_STATE*);
XInputGetStateFn XInputGet() {
  static XInputGetStateFn fn = [] {
    HMODULE m = LoadLibraryW(L"xinput1_4.dll");
    if (!m) m = LoadLibraryW(L"xinput9_1_0.dll");
    return m ? reinterpret_cast<XInputGetStateFn>(GetProcAddress(m, "XInputGetState")) : nullptr;
  }();
  return fn;
}

bool OurWindowInFront() {
  DWORD pid = 0;
  GetWindowThreadProcessId(GetForegroundWindow(), &pid);
  return pid == GetCurrentProcessId();
}

// The menu's input as the other programs read it: d-pad / left stick, A selects, B / Back closes; keyboard arrows,
// Enter / Z, Esc / Backspace.
lsmenu::Nav ReadNav() {
  lsmenu::Nav n;
  if (XInputGetStateFn get = XInputGet())
    for (DWORD i = 0; i < 4; ++i) {
      XINPUT_STATE s{};
      if (get(i, &s) != ERROR_SUCCESS) continue;
      const WORD b = s.Gamepad.wButtons;
      const SHORT lx = s.Gamepad.sThumbLX, ly = s.Gamepad.sThumbLY;   // (XInput: up is positive)
      n.up = (b & XINPUT_GAMEPAD_DPAD_UP) || ly > 20000;
      n.down = (b & XINPUT_GAMEPAD_DPAD_DOWN) || ly < -20000;
      n.left = (b & XINPUT_GAMEPAD_DPAD_LEFT) || lx < -20000;
      n.right = (b & XINPUT_GAMEPAD_DPAD_RIGHT) || lx > 20000;
      n.ok = b & XINPUT_GAMEPAD_A;
      n.back = (b & XINPUT_GAMEPAD_B) || (b & XINPUT_GAMEPAD_BACK);
      n.cancel = b & XINPUT_GAMEPAD_BACK;
      break;
    }
  if (OurWindowInFront()) {
    auto key = [](int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; };
    n.up |= key(VK_UP);
    n.down |= key(VK_DOWN);
    n.left |= key(VK_LEFT);
    n.right |= key(VK_RIGHT);
    n.ok |= key(VK_RETURN) || key('Z');
    n.back |= key(VK_ESCAPE) || key(VK_BACK);
    n.cancel |= key(VK_ESCAPE);
  }
  return n;
}
#else
// macOS: the first SDL gamepad and the keyboard while our window has the focus - the same mapping.
lsmenu::Nav ReadNav() {
  lsmenu::Nav n;
  int count = 0;
  if (SDL_JoystickID* ids = SDL_GetGamepads(&count)) {
    for (int i = 0; i < count; ++i) {
      SDL_Gamepad* pad = SDL_GetGamepadFromID(ids[i]);
      if (!pad) pad = SDL_OpenGamepad(ids[i]);   // (stays open: the SDK's input driver shares it)
      if (!pad) continue;
      auto b = [pad](SDL_GamepadButton k) { return SDL_GetGamepadButton(pad, k); };
      const int lx = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTX), ly = SDL_GetGamepadAxis(pad, SDL_GAMEPAD_AXIS_LEFTY);
      n.up = b(SDL_GAMEPAD_BUTTON_DPAD_UP) || ly < -20000;   // (SDL: down is positive)
      n.down = b(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || ly > 20000;
      n.left = b(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || lx < -20000;
      n.right = b(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || lx > 20000;
      n.ok = b(SDL_GAMEPAD_BUTTON_SOUTH);
      n.back = b(SDL_GAMEPAD_BUTTON_EAST) || b(SDL_GAMEPAD_BUTTON_BACK);
      n.cancel = b(SDL_GAMEPAD_BUTTON_BACK);
      break;
    }
    SDL_free(ids);
  }
  if (SDL_GetKeyboardFocus()) {
    const bool* k = SDL_GetKeyboardState(nullptr);
    n.up |= k[SDL_SCANCODE_UP];
    n.down |= k[SDL_SCANCODE_DOWN];
    n.left |= k[SDL_SCANCODE_LEFT];
    n.right |= k[SDL_SCANCODE_RIGHT];
    n.ok |= k[SDL_SCANCODE_RETURN] || k[SDL_SCANCODE_Z];
    n.back |= k[SDL_SCANCODE_ESCAPE] || k[SDL_SCANCODE_BACKSPACE];
    n.cancel |= k[SDL_SCANCODE_ESCAPE];
  }
  return n;
}
#endif

// After a change: the live settings now, the restart ones asked for.
void ApplyChanges(uint64_t now) {
  // vsync: the GPU plugin's (by name, as main.cpp sets its settings), read every frame - so it changes live
  static std::string vsync_was = neon_settings::Str("vsync", "1");
  if (const std::string v = neon_settings::Str("vsync", "1"); v != vsync_was) {
    vsync_was = v;
    rex::cvar::SetFlagByName("vsync", v == "0" ? "false" : "true");
    REXLOG_INFO("neon: vsync {}", v == "0" ? "off" : "on");
  }
  static std::string readout_was = neon_settings::Str("readout", "0");
  if (const std::string r = neon_settings::Str("readout", "0"); r != readout_was) {
    readout_was = r;
    if (g_host.set_readout) g_host.set_readout(r == "1");
  }
  if (!g_restart_at && (neon_settings::Str("render_scale", "auto") != g_started_scale ||
                        neon_settings::Str("gpu", neon_settings::kDefaultGpu) != g_started_gpu)) {
    lsmenu::Toast("Restarting Neon with the new setting...", now);
    g_restart_at = now + 900000000ull;
  }
}

class MenuDialog : public rex::ui::ImGuiDialog {
 public:
  explicit MenuDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) { current_ = this; }
  ~MenuDialog() override {
    if (current_ == this) current_ = nullptr;
  }
  static inline MenuDialog* current_ = nullptr;

 protected:
  void OnDraw(ImGuiIO& io) override {
    const uint64_t now = lsmenu::NowNs();
    if (lsmenu::IsOpen()) {
      const int act = lsmenu::Update(ReadNav(), now);
      switch (act) {
        case lsmenu::kClose: break;
        case lsmenu::kQuit: if (g_host.quit) g_host.quit(); break;
        case lsmenu::kToggleFullscreen:
          if (g_host.toggle_fullscreen) g_host.toggle_fullscreen();
          break;
        case kListen: if (g_host.listen_to_pc) g_host.listen_to_pc(); break;
        case kFiles: case kFolder: if (g_host.pick_music) g_host.pick_music(act == kFolder); break;
        default: break;
      }
      ApplyChanges(now);
      if (!lsmenu::IsOpen()) {
        g_open = false;
        g_closed_at = now;
      }
    }
    if (g_restart_at && now >= g_restart_at && g_host.restart) {
      g_restart_at = 0;
      g_host.restart();
    }
    pixfont::BeginFrame();
    lsmenu::Draw(int(io.DisplaySize.x), int(io.DisplaySize.y));
    lsmenu::DrawToast(int(io.DisplaySize.x), int(io.DisplaySize.y), now);
    pixfont::EndFrame();
    if (!lsmenu::Shown() && !g_restart_at) Close();   // (deletes it; it was made with new)
  }
};

}  // namespace

void Install(bool from_launcher, Host host) {
  g_host = std::move(host);
  g_started_scale = neon_settings::Str("render_scale", "auto");
  g_started_gpu = neon_settings::Str("gpu", neon_settings::kDefaultGpu);
  lsmenu::SetAccent(80 / 255.f, 200 / 255.f, 1.f);   // the dashboard's blue (the launcher's Neon colour)
  lsmenu::SetPausedNote(false);                     // the light show goes on behind the menu
  lsmenu::SetFullscreenQuery([] { return g_host.is_fullscreen && g_host.is_fullscreen(); });
  lsmenu::Page p;
  p.Button("Resume", lsmenu::kClose, true);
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
  p.Info("Start", "Reset the layers");
  p.Info("Back / Esc", "This menu");
  p.Info("Keyboard", "Arrows, WASD, IJKL, Space B X Y, Q E");
  p.Info("Music files", "Drop them on the window");
  p.Header("PICTURE");
  p.Button("Fullscreen", lsmenu::kToggleFullscreen);
  p.Choice("Render resolution", "render_scale", {"auto", "1", "2", "3", "4"},
           {"Auto (fits the screen)", "720p (1x)", "1440p (2x)", "4K (3x)", "5K (4x)"});
  p.Choice("VSync", "vsync", {"1", "0"}, {"On", "Off"});
#ifdef __APPLE__
  p.Choice("Graphics API", "gpu", {"vulkan"}, {"Vulkan (Metal)"});
#else
  p.Choice("Graphics API", "gpu", {"d3d12", "vulkan"}, {"Direct3D 12", "Vulkan"});
#endif
  p.Info("Resolution and API", "Neon restarts to change them");
  p.Header("");
  p.Button(from_launcher ? "Return to launcher" : "Quit Neon", lsmenu::kQuit, true);
  lsmenu::SetPage("NEON - SETTINGS", std::move(p));
}

void Open(rex::ui::ImGuiDrawer* drawer) {
  if (!drawer) return;
  if (!MenuDialog::current_) new MenuDialog(drawer);   // (deletes itself when the menu has slid away)
  lsmenu::Open(std::getenv("NEON_MENU_ALL") != nullptr);   // (tests: every section open)
  g_open = true;
  REXLOG_INFO("neon: settings menu opened");
}

bool IsOpen() { return g_open; }

bool BlockPads() { return g_open || lsmenu::NowNs() < g_closed_at.load() + 500000000ull; }

}  // namespace neon_menu
