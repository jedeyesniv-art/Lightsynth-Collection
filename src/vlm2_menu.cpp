// vlm2_menu.cpp - see vlm2_menu.h.
#include "vlm2_menu.h"

#include "controls.h"
#include "settings.h"

namespace vlm2_menu {
namespace {

// controls:: functions (index 0 = none).
enum Fn { kNoFn, kNextFx, kPrevFx, kNext10, kPrev10, kRandom, kAuto, kBeat, kRemaster, kHold, kFreeze, kFnCount };

// Edges with auto-repeat for held steps (0.45 s, then 8 a second).
struct Repeat {
  bool was = false;
  uint64_t next = 0;
  bool Fire(bool held, uint64_t now) {
    bool fire = false;
    if (held && !was) { fire = true; next = now + 450'000'000ull; }
    else if (held && now >= next) { fire = true; next = now + 125'000'000ull; }
    was = held;
    return fire;
  }
};

bool Remastered() { return settings::Num("remaster", 1) != 0; }

}  // namespace

void Install(bool from_launcher, bool on_gpu, bool rca, bool have_n501) {
  //                                             a      b          x      y        lb       rb       lt      rt      start  ls      rs
  const int defaults[controls::kButtonCount] = {kAuto, kRemaster, kBeat, kRandom, kPrevFx, kNextFx, kFreeze, kHold, kAuto, kNoFn, kNoFn};
  controls::Setup({{"next_fx", "Next effect"},
                   {"prev_fx", "Previous effect"},
                   {"next10_fx", "Ten effects on"},
                   {"prev10_fx", "Ten effects back"},
                   {"random_fx", "Random effect"},
                   {"auto_fx", "Auto change (off / music / timer)"},
                   {"beat_detect", "Beat detection (off / RAQ 1 / RAQ 2)"},
                   {"remaster", "Remaster on / off"},
                   {"hold_fx", "Hold this effect"},
                   {"freeze_stick", "Freeze the stick"}},
                  defaults);
  menu::SetAccent(60 / 255.f, 220 / 255.f, 200 / 255.f);
  menu::SetPausedNote(false);   // the light show goes on behind the menu
  menu::Page p;
  p.Button("Resume", menu::kClose, true);
  p.Header("EFFECTS");
  p.Choice("Auto change", "auto_change", {"off", "music", "timer"},
           {"Off", "With the music (its own)", "On a timer"});
  p.Choice("Quiet music picks", "quiet_picks", {"1", "0"}, {"Quiet effects (as the RCA)", "Any effect"})->when = [] {
    return settings::Str("auto_change", "off") == "music";
  };
  auto timer = [] { return settings::Str("auto_change", "off") == "timer"; };
  p.Number("Change every", "auto_seconds", 10, 600, 10, "%.0f s", 60)->when = timer;
  p.Choice("The timer picks", "auto_order", {"random", "next"}, {"At random", "The next one"})->when = timer;
  p.Choice("Beat detection", "beat_detect", {"0", "1", "2"}, {"Off", "RAQ 1", "RAQ 2"})->def_value = "2";
  if (have_n501)
    p.Choice("VLM-2 from (next start)", "player", {"rca", "n501"}, {"RCA DRC480N, 2002", "Samsung N501, 2000"});
  if (rca) p.Choice("Speed", "speed", {"20", "30"}, {"20 frames a second", "30 - half as fast again"});
  if (rca)   // (ours: the RCA's firmware holds these shapes, but draws none of them)
    p.Choice("Llama effects draw (our extra)", "shape",
             {"0", "1", "19", "5", "4", "6", "7", "8", "9", "10", "11", "12", "13", "14", "15", "16", "17", "18"},
             {"A random shape", "The llama", "The ox", "TEMPEST", "VLM", "The claw", "A zigzag", "A Y", "Four arrows",
              "A cross", "A cross and diamonds", "A cube", "A star", "A snowflake", "A spiral", "A bow tie",
              "Crossed forks", "Two arrowheads"});
  p.Choice("Show the effect number", "show_names", {"1", "0"}, {"Yes", "No"});
  p.Header("PICTURE");
  p.Button("Fullscreen", menu::kToggleFullscreen);
  p.Choice("Remaster", "remaster", {"1", "0"},
           {"On", "Off - as the player"});
  p.Choice("Resolution", "resolution", {"auto", "2160", "1440", "1080", "900", "720", "540", "360"},
           {"As the window", "2160 rows (4K)", "1440 rows", "1080 rows", "900 rows", "720 rows", "540 rows",
            "360 rows"})
      ->when = Remastered;
  p.Choice("Widescreen", "widescreen", {"1", "0"}, {"On", "Off (4:3)"})->when =
      Remastered;
  p.Choice("Pictures a second", "smooth", {"1", "0"}, {"60 - smooth", "As the player draws them"})->when = Remastered;
  p.Choice("Feedback filter", "feedback_filter", {"smooth", "nearest"}, {"Smooth, as the player", "Off - nearest pixel"});
  // (always one row here: one that came and went moved the rest under the pad)
  p.Choice("Trails", "softening", {"1", "0"}, {"Soft, as the N501", "Sharp"})->when = [] {
    return Remastered() && settings::Str("feedback_filter", "smooth") != "nearest";
  };
  p.Info("Trails", "Only with the filter on")->when = [] {
    return Remastered() && settings::Str("feedback_filter", "smooth") == "nearest";
  };
  p.Choice("Picture scaling", "picture_filter", {"smooth", "sharp"}, {"Smooth (bilinear)", "Sharp pixels"});
  p.Info("Drawn on", on_gpu ? "The graphics card" : "The processor");
  p.Header("EASIER ON THE EYES");
  p.Choice("Colour", "colour", {"100", "75", "50", "25", "0"}, {"Full", "75 %", "50 %", "25 %", "None - grey"});
  p.Choice("Brightness", "brightness", {"100", "85", "70", "55", "40"}, {"Full", "85 %", "70 %", "55 %", "40 %"});
  p.Choice("Dark edges", "vignette", {"0", "50", "75", "100"}, {"Off", "Light", "Medium", "Strong"});
  p.Header("CONTROLS");
  p.Info("D-pad left / right", "Effect");
  p.Info("D-pad up / down", "Ten effects on / back");
  p.Info("Sticks", "VLM-2's joystick - both add up (moves many effects)");
  p.Info("Keys", "Arrows, R random, A auto, B beat, H remaster, E hold, S freeze, N filter");
  p.Info("Back / Esc", "This menu");
  p.Binds();
  p.Header("");
  p.Button(from_launcher ? "Return to launcher" : "Quit", menu::kQuit, true);
  menu::SetPage("VLM-2 - SETTINGS", std::move(p));
}

Commands Read(SDL_Gamepad* pad, const bool* keys, uint64_t now) {
  Commands c;
  const uint32_t held = controls::Held(pad);
  auto fn = [&](int f) { return controls::FnHeld(held, f); };
  auto key = [&](SDL_Scancode s) { return keys && keys[s]; };
  auto button = [&](SDL_GamepadButton b) { return pad && SDL_GetGamepadButton(pad, b); };
  if (pad) {  // both sticks are VLM-2's one stick, added: together they reach further, against each other they cancel
    auto ax = [&](SDL_GamepadAxis a) { return int(SDL_GetGamepadAxis(pad, a)) / 256; };  // -128..127
    c.stick_x = StickSum(ax(SDL_GAMEPAD_AXIS_LEFTX), ax(SDL_GAMEPAD_AXIS_RIGHTX));
    c.stick_y = StickSum(-ax(SDL_GAMEPAD_AXIS_LEFTY), -ax(SDL_GAMEPAD_AXIS_RIGHTY));  // up = positive
  }
  static Repeat next, prev, next10, prev10;
  if (next.Fire(fn(kNextFx) || button(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) || key(SDL_SCANCODE_RIGHT), now)) c.effect_step = 1;
  if (prev.Fire(fn(kPrevFx) || button(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || key(SDL_SCANCODE_LEFT), now)) c.effect_step = -1;
  if (next10.Fire(fn(kNext10) || button(SDL_GAMEPAD_BUTTON_DPAD_UP) || key(SDL_SCANCODE_UP), now)) c.effect_step = 10;
  if (prev10.Fire(fn(kPrev10) || button(SDL_GAMEPAD_BUTTON_DPAD_DOWN) || key(SDL_SCANCODE_DOWN), now))
    c.effect_step = -10;
  static bool was[6] = {};
  const bool now_held[6] = {fn(kRandom) || key(SDL_SCANCODE_R) || key(SDL_SCANCODE_SPACE),
                            fn(kAuto) || key(SDL_SCANCODE_A) || key(SDL_SCANCODE_RETURN),
                            fn(kBeat) || key(SDL_SCANCODE_B), fn(kRemaster) || key(SDL_SCANCODE_H),
                            fn(kHold) || key(SDL_SCANCODE_E), fn(kFreeze) || key(SDL_SCANCODE_S)};
  bool* outs[6] = {&c.random, &c.cycle_auto, &c.cycle_beat, &c.toggle_remaster, &c.toggle_hold,
                   &c.toggle_freeze};
  for (int i = 0; i < 6; ++i) {
    *outs[i] = now_held[i] && !was[i];
    was[i] = now_held[i];
  }
  return c;
}

}  // namespace vlm2_menu
