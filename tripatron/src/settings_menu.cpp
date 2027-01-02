// settings_menu.cpp - see settings_menu.h. Trip-A-Tron's settings, shown in the Lightsynth Collection's menu
// (lsmenu.h). Llamatron's own panel (every game's sections, remapping, ADD TO STEAM) was removed with its other games
// (the collection's fork, 2026-11-23).
#include "settings_menu.h"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <vector>

#include "lsmenu.h"
#include "log.h"
#include "savestate.h"
#include "settings.h"

namespace menu {
namespace {

// Savestates: a save / load asked for (main takes it).
StateRequest g_state_request;
bool g_state_requested = false;
std::function<bool(int, savestate::Info*)> g_state_peek;

enum class Kind { kToggle, kSlider, kChoice, kInfo };  // kInfo: a line to read (choices[0])

struct Item {
  const char* section;  // "tripatron" (settings), "tripkeys" (the controls, to read); Colourspace ST: "cspkeys"
                        // (its pad: cspace.cpp), "cspboard" (its own keys: SPACE.TXT)
  const char* label;
  const char* key;
  Kind kind;
  double def = 0, lo = 0, hi = 1, step = 0.05;
  std::vector<const char*> choices = {};  // kChoice: the names of 0, 1, 2...
  const char* help = "";
};

// The defaults here must match the ones where each setting is read (tripatron.cpp).
const std::vector<Item>& Items() {
  static const std::vector<Item> items = {
      {"tripatron", "REACT TO MUSIC", "trip_music", Kind::kChoice, 0, 0, 2, 1, {"OFF", "PULSE", "FULL"},
       "Follows whatever the PC is playing ({START} / F12). Full also changes palettes and effects on the beat."},
      {"tripatron", "CALM FLASHES", "trip_calm_background", Kind::kToggle, 1, 0, 1, 1, {},
       "Background flashes and strobes softened into slow pulses."},
      {"tripatron", "LIGHT SPEED", "trip_stick_speed", Kind::kSlider, 5, 1, 12, 0.5, {},
       "How fast the left stick moves the light source."},
      {"tripatron", "SPIROGRAPH SIZE", "trip_spiro_size", Kind::kSlider, 0.9, 0.2, 1, 0.05, {},
       "How far the right stick reaches across the screen."},
      {"tripatron", "FLOW", "trip_flow", Kind::kSlider, 0, 0, 1, 0.1, {},
       "Inertia on the left stick: 0 = direct; higher = the light glides into and out of its moves."},
      {"tripatron", "PAINT PRESSURE", "trip_pressure", Kind::kToggle, 1, 0, 1, 1, {},
       "{RT}'s squeeze sets how thickly patterns flow: a light touch for sparse pulses, full for a stream."},
      {"tripatron", "RUMBLE ON BEATS", "trip_rumble", Kind::kToggle, 1, 0, 1, 1, {},
       "With REACT TO MUSIC on: a light rumble on each beat."},
      {"tripatron", "GYRO", "trip_gyro", Kind::kToggle, 0, 0, 1, 1, {},
       "Turn the pad to move the light, like a pen (pads with a gyro: Steam Deck, PlayStation, Switch)."},
      {"tripatron", "GYRO SPEED", "trip_gyro_speed", Kind::kSlider, 1, 0.2, 3, 0.1, {},
       "How far the light moves as the pad turns."},

      {"tripkeys", "LEFT STICK", "", Kind::kInfo, 0, 0, 1, 1, {"MOVE THE LIGHT"},
       "Moves the light source (LIGHT SPEED, STICK CURVE and FLOW above). On the panel: the pointer."},
      {"tripkeys", "RIGHT STICK", "", Kind::kInfo, 0, 0, 1, 1, {"SPIROGRAPH"},
       "The stick's position is the light's place on the screen. While a starfield runs it flies it: up faster, down backwards, left / right spin."},
      {"tripkeys", "{RT}", "", Kind::kInfo, 0, 0, 1, 1, {"PAINT"},
       "Squeeze lightly for sparse pulses, fully for a stream (PAINT PRESSURE). With a starfield: a speed boost."},
      {"tripkeys", "{L3} HOLD", "", Kind::kInfo, 0, 0, 1, 1, {"RIGHT BUTTON"},
       "The mouse's right button, as set in Global Parameters: VECTOR locks the light into a straight line, CENTRE brings it back, KML #128 runs that."},
      {"tripkeys", "{R3}", "", Kind::kInfo, 0, 0, 1, 1, {"LATCH PAINTING"},
       "Painting stays on until you press {R3} again."},
      {"tripkeys", "D-PAD LEFT / RIGHT", "", Kind::kInfo, 0, 0, 1, 1, {"STEP EFFECT"},
       "The previous / next effect key that does something in the loaded demo (its name shows at the top)."},
      {"tripkeys", "D-PAD UP / DOWN", "", Kind::kInfo, 0, 0, 1, 1, {"STEP SYMMETRY"},
       "Up: the next of the eight symmetries, down: the previous (the ST's cursor keys)."},
      {"tripkeys", "{LB} / {RB} TAP", "", Kind::kInfo, 0, 0, 1, 1, {"STEP PALETTE"},
       "The previous / next palette (the numeric pad)."},
      {"tripkeys", "{LB} HOLD", "", Kind::kInfo, 0, 0, 1, 1, {"EFFECT WHEEL"},
       "Point the right stick at a key and let go of {LB} to choose it. D-pad left / right: the Q, A and Z rows. Each key says what it does."},
      {"tripkeys", "{RB} HOLD", "", Kind::kInfo, 0, 0, 1, 1, {"SYMMETRY WHEEL"},
       "The eight symmetries round the stick; let go of {RB} to choose. Hold {Y} as well to set the pre-symmetry instead."},
      {"tripkeys", "{Y} TAP", "", Kind::kInfo, 0, 0, 1, 1, {"CONTROL PANEL"},
       "The Control Panel up / down (the ST's Esc: Shift + Esc on the keyboard)."},
      {"tripkeys", "{Y} HOLD", "", Kind::kInfo, 0, 0, 1, 1, {"PLOT ROUTINE"},
       "Shows the six stages ON / OFF: {LB} pre-sym, {A} remap, {X} cube, {B} shear, {START} resize, {RB} post-sym switch them. D-pad up / down: the pre-symmetry."},
      {"tripkeys", "{A}", "", Kind::kInfo, 0, 0, 1, 1, {"SURPRISE ME"},
       "A random effect, symmetry and palette."},
      {"tripkeys", "{X}", "", Kind::kInfo, 0, 0, 1, 1, {"PANIC"},
       "Stops all patterns (the Space bar)."},
      {"tripkeys", "{B}", "", Kind::kInfo, 0, 0, 1, 1, {"NUMBER ROW"},
       "Steps through the number row: random palettes in the first demo, the lasers in the other one."},
      {"tripkeys", "{LT}", "", Kind::kInfo, 0, 0, 1, 1, {"OTHER DEMO"},
       "Loads the other demo (Yak's F10): the starfields (A and Z rows) and lasers (B), or back to the patterns."},
      {"tripkeys", "{START}", "", Kind::kInfo, 0, 0, 1, 1, {"MUSIC MODE"},
       "Off / pulse / full: reacts to whatever the PC is playing (REACT TO MUSIC above)."},
      {"tripkeys", "GYRO", "", Kind::kInfo, 0, 0, 1, 1, {"MOVE THE LIGHT"},
       "With GYRO on: turn the pad like a pen (pads with a gyro; not through Steam Input)."},
      {"tripkeys", "{BACK} / ESC", "", Kind::kInfo, 0, 0, 1, 1, {"SETTINGS"},
       "This panel. {BACK} again: carry on; {B}: leave to the disks."},
      {"tripkeys", "SHIFT + ESC", "", Kind::kInfo, 0, 0, 1, 1, {"TRIP-A-TRON'S ESC"},
       "Where its manual says Esc: the Control Panel up / down, out of the editors."},
      {"tripkeys", "PANEL: D-PAD", "", Kind::kInfo, 0, 0, 1, 1, {"JUMP TO AN ICON"},
       "On the Control Panel: from icon to icon; the hint names it with what {A} and {X} do there."},
      {"tripkeys", "PANEL: {A} / {X}", "", Kind::kInfo, 0, 0, 1, 1, {"LEFT / RIGHT CLICK"},
       "The mouse buttons: most icons do one thing with each (the bottom row: {A} on / off, {X} its settings)."},
      {"tripkeys", "PANEL: {B}", "", Kind::kInfo, 0, 0, 1, 1, {"BACK"},
       "Out of any tool screen to the Control Panel; closes alerts and the Sym / Cube panels; on the bare panel, puts it away."},
      {"tripkeys", "PANEL: {LB} HOLD", "", Kind::kInfo, 0, 0, 1, 1, {"SLOW POINTER"},
       "For the small buttons. In the tool screens the d-pad nudges the pointer a pixel at a time."},
      {"tripkeys", "PANEL: {Y}", "", Kind::kInfo, 0, 0, 1, 1, {"ESC"},
       "Puts the panel away; leaves the keyboard-driven screens (KML editor, Starfield edit)."},

      // Colourspace ST (cspace.cpp; keep alike)
      {"csp", "REACT TO MUSIC", "cst_music", Kind::kChoice, 2, 0, 2, 1, {"OFF", "PULSE", "FULL"},
       "Follows whatever the PC is playing ({START}): the light moves and paints with it; full also changes presets, palettes, shapes and symmetry."},
      {"cspkeys", "LEFT STICK", "", Kind::kInfo, 0, 0, 1, 1, {"MOVE THE LIGHT"}},
      {"cspkeys", "RIGHT STICK", "", Kind::kInfo, 0, 0, 1, 1, {"PLACE THE LIGHT"}},
      {"cspkeys", "{RT}", "", Kind::kInfo, 0, 0, 1, 1, {"PAINT"}},
      {"cspkeys", "{R3}", "", Kind::kInfo, 0, 0, 1, 1, {"LATCH PAINTING"}},
      {"cspkeys", "{LB} / {RB}", "", Kind::kInfo, 0, 0, 1, 1, {"STEP PRESET"}},
      {"cspkeys", "D-PAD UP / DOWN", "", Kind::kInfo, 0, 0, 1, 1, {"STEP SYMMETRY"}},
      {"cspkeys", "D-PAD LEFT / RIGHT", "", Kind::kInfo, 0, 0, 1, 1, {"STEP SHAPE"}},
      {"cspkeys", "{A}", "", Kind::kInfo, 0, 0, 1, 1, {"SURPRISE ME"}},
      {"cspkeys", "{B}", "", Kind::kInfo, 0, 0, 1, 1, {"STROBE"}},
      {"cspkeys", "{X}", "", Kind::kInfo, 0, 0, 1, 1, {"EXTRA SYMMETRY"}},
      {"cspkeys", "{Y}", "", Kind::kInfo, 0, 0, 1, 1, {"NEXT PALETTE"}},
      {"cspkeys", "{LT}", "", Kind::kInfo, 0, 0, 1, 1, {"PICTURE ON / OFF"}},
      {"cspkeys", "{START}", "", Kind::kInfo, 0, 0, 1, 1, {"MUSIC MODE"}},
      {"cspkeys", "{L3}", "", Kind::kInfo, 0, 0, 1, 1, {"STARFIELD ON / OFF"}},
      {"cspkeys", "{BACK}", "", Kind::kInfo, 0, 0, 1, 1, {"SETTINGS"}},
      {"cspboard", "ESC", "", Kind::kInfo, 0, 0, 1, 1, {"SETTINGS"}},
      {"cspboard", "MOUSE", "", Kind::kInfo, 0, 0, 1, 1, {"LIGHT"}},
      {"cspboard", "LEFT BUTTON", "", Kind::kInfo, 0, 0, 1, 1, {"PAINT"}},
      {"cspboard", "{Z X C V B N}", "", Kind::kInfo, 0, 0, 1, 1, {"SYMMETRY"}},
      {"cspboard", "{W}", "", Kind::kInfo, 0, 0, 1, 1, {"EXTRA SYMMETRY"}},
      {"cspboard", "{A S D F G H J K}", "", Kind::kInfo, 0, 0, 1, 1, {"SHAPES"}},
      {"cspboard", "{L E R}", "", Kind::kInfo, 0, 0, 1, 1, {"EXTRA MODES"}},
      {"cspboard", "{F1-F10}, 1-0", "", Kind::kInfo, 0, 0, 1, 1, {"PRESETS"}},
      {"cspboard", "KEYPAD 1-9", "", Kind::kInfo, 0, 0, 1, 1, {"PALETTES"}},
      {"cspboard", "{;}", "", Kind::kInfo, 0, 0, 1, 1, {"STARFIELD"}},
      {"cspboard", "{'}", "", Kind::kInfo, 0, 0, 1, 1, {"STREAKS"}},
      {"cspboard", "DELETE", "", Kind::kInfo, 0, 0, 1, 1, {"STAR MODE"}},
      {"cspboard", "{#}", "", Kind::kInfo, 0, 0, 1, 1, {"STAR SYMMETRY"}},
      {"cspboard", "INSERT", "", Kind::kInfo, 0, 0, 1, 1, {"GRAVITY"}},
      {"cspboard", "BACKSPACE", "", Kind::kInfo, 0, 0, 1, 1, {"PIXEL SIZE"}},
      {"cspboard", "{Q}", "", Kind::kInfo, 0, 0, 1, 1, {"STROBE (SOFT)"}},
      {"cspboard", "{T}", "", Kind::kInfo, 0, 0, 1, 1, {"STROBE ON / OFF"}},
      {"cspboard", "{[}", "", Kind::kInfo, 0, 0, 1, 1, {"BACKGROUND"}},
      {"cspboard", "{]}", "", Kind::kInfo, 0, 0, 1, 1, {"FOREGROUND"}},
      {"cspboard", "UNDO ( ) - + _", "", Kind::kInfo, 0, 0, 1, 1, {"DISK: AVOID"}},

  };
  return items;
}

std::function<void()> g_apply;
SDL_Window* g_window = nullptr;
Result g_ls_result = Result::kNone;

// "REACT TO MUSIC" -> "React to music"; button names in braces stay as they are ("{LB} TAP" -> "LB tap").
std::string Sentence(const std::string& s) {
  std::string out;
  bool brace = false;
  for (char ch : s) {
    if (ch == '{') { brace = true; continue; }
    if (ch == '}') { brace = false; continue; }
    out += brace ? ch : char(std::tolower(static_cast<unsigned char>(ch)));
  }
  // (Start and Back as the collection's other programs write them)
  for (const auto& [from, to] : {std::pair<std::string, std::string>{"START", "Start"}, {"BACK", "Back"}})
    for (size_t at; (at = out.find(from)) != std::string::npos;) out.replace(at, from.size(), to);
  if (!out.empty()) out[0] = char(std::toupper(static_cast<unsigned char>(out[0])));
  return out;
}

void BuildLightsynthPage(const std::string& title) {
  const bool csp = title == "Colourspace ST";
  if (csp) lsmenu::SetAccent(1.f, 85 / 255.f, 95 / 255.f);   // Colourspace ST's coral red (the launcher's too)
  else lsmenu::SetAccent(1.f, 210 / 255.f, 60 / 255.f);   // Trip-A-Tron's gold (the launcher's too)
  lsmenu::SetPausedNote(true);
  lsmenu::Page p;
  p.Button("Resume", lsmenu::kClose, true);
  auto num = [](double v) {
    char b[32];
    std::snprintf(b, sizeof b, "%g", v);
    return std::string(b);
  };
  auto add_rows = [&](const char* section) {
    for (const Item& it : Items()) {
      if (std::string(it.section) != section) continue;
      const std::string label = Sentence(it.label);
      if (it.kind == Kind::kInfo) {
        p.Info(label, it.choices.empty() ? "" : Sentence(it.choices[0]));
      } else if (it.kind == Kind::kToggle) {
        p.Choice(label, it.key, {"0", "1"}, {"Off", "On"})->def_value = num(it.def);
      } else if (it.kind == Kind::kChoice) {
        std::vector<std::string> values, names;
        for (size_t k = 0; k < it.choices.size(); ++k) values.push_back(num(double(k))), names.push_back(Sentence(it.choices[k]));
        p.Choice(label, it.key, values, names)->def_value = num(it.def);
      } else if (it.kind == Kind::kSlider) {
        p.Number(label, it.key, it.lo, it.hi, it.step, it.step < 0.1 ? "%.2f" : it.step < 1 ? "%.1f" : "%.0f", it.def);
      }
    }
  };
  if (csp) {
    p.Header("COLOURSPACE ST");
    add_rows("csp");
    p.Header("CONTROLS");
    add_rows("cspkeys");
    p.Header("KEYBOARD");
    add_rows("cspboard");
  } else {
    p.Header("TRIP-A-TRON");
    add_rows("tripatron");
    p.Header("CONTROLS");
    add_rows("tripkeys");
  }
  p.Header("PICTURE");
  p.Button("Fullscreen", lsmenu::kToggleFullscreen);
  p.Choice("CRT look", "crt", {"0", "1", "2"}, {"Off", "CRT+", "CRT++"})->def_value = "2";
  if (!csp) {   // (Colourspace ST makes no sound)
    p.Header("SOUND");
    p.Number("Volume", "volume", 0, 1, 0.05, "%.2f", 1);
  }
  if (g_state_peek) {
    p.Header("SAVE STATES");
    p.Choice("Slot", "state_slot", {"0", "1", "2", "3"}, {"1", "2", "3", "4"});
    p.Button("Save state", lsmenu::kSaveState, true);
    p.Button("Load state", lsmenu::kLoadState, true);
  }
  p.Header("");
  p.Button("Return to launcher", lsmenu::kQuit, true);
  std::string t = title.empty() ? "TRIP-A-TRON" : title;
  for (char& ch : t) ch = char(std::toupper(static_cast<unsigned char>(ch)));
  lsmenu::SetPage(t + " - SETTINGS", std::move(p));
}

void LightsynthUpdate(SDL_Gamepad* pad) {
  const lsmenu::Nav nav = lsmenu::ReadNav(pad, SDL_GetKeyboardState(nullptr));
  const int act = lsmenu::Update(nav, SDL_GetTicksNS());
  switch (act) {
    case lsmenu::kClose: g_ls_result = Result::kClose; break;
    case lsmenu::kQuit: g_ls_result = Result::kQuit; break;
    case lsmenu::kToggleFullscreen:
      if (g_window) SDL_SetWindowFullscreen(g_window, !(SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN));
      break;
    case lsmenu::kSaveState: case lsmenu::kLoadState:   // main does it between frames (TakeStateRequest)
      g_state_request = {act == lsmenu::kSaveState, int(settings::Get("state_slot", 0)) + 1};
      g_state_requested = true;
      g_ls_result = Result::kClose;   // (the button closed the menu: back to the program)
      break;
    default: break;
  }
}

}  // namespace

Result TakeResult() {
  const Result r = g_ls_result;
  g_ls_result = Result::kNone;
  return r;
}

void SetApply(std::function<void()> apply) {
  g_apply = std::move(apply);
  lsmenu::SetApply([] { if (g_apply) g_apply(); });
}
void SetWindow(SDL_Window* window) { g_window = window; }

void Open(const std::string& title) {
  BuildLightsynthPage(title);
  g_ls_result = Result::kNone;
  lsmenu::Open(std::getenv("MENU_ALL") != nullptr);   // (tests: MENU_ALL=1 opens every section)
  LOG("settings opened");
}

void Close() { lsmenu::Close(); }

bool IsOpen() { return lsmenu::IsOpen(); }

void Update(SDL_Gamepad* pad) {
  if (lsmenu::IsOpen()) LightsynthUpdate(pad);
}

void Render(SDL_Renderer* r) {
  if (r && lsmenu::Shown()) {   // at the output's resolution, as the panel
    int lw = 0, lh = 0;
    SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
    SDL_GetRenderLogicalPresentation(r, &lw, &lh, &mode);
    SDL_SetRenderLogicalPresentation(r, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
    int iw = 0, ih = 0;
    SDL_GetRenderOutputSize(r, &iw, &ih);
    lsmenu::Draw(r, iw, ih);
    lsmenu::DrawToast(r, iw, ih, SDL_GetTicksNS());
    SDL_SetRenderLogicalPresentation(r, lw, lh, mode);
    return;
  }
}

bool TakeStateRequest(StateRequest* r) {
  if (!g_state_requested) return false;
  g_state_requested = false;
  *r = g_state_request;
  return true;
}
void SetStatePeek(std::function<bool(int, savestate::Info*)> peek) { g_state_peek = std::move(peek); }

}  // namespace menu
