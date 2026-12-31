// vlm2_menu.h - VLM-2's settings page and controls (the shared menu.h / controls.h).
#pragma once
#include <SDL3/SDL.h>

#include "menu.h"

namespace vlm2_menu {

enum Action { kNone = menu::kGameAction };

// Registers the controls functions and the menu page. from_launcher: the last item says "Return to launcher";
// on_gpu: the PICTURE section says where the high-resolution picture is drawn.
// rca: the firmware is the RCA's (its other shapes, its two speeds).
void Install(bool from_launcher, bool on_gpu, bool rca, bool have_n501);

// This frame's input (not while the menu is open).
struct Commands {
  int effect_step = 0;        // -1 / +1 / -10 / +10, on the press (repeating while held)
  bool random = false;
  bool cycle_auto = false;    // off -> with the music -> on a timer -> off
  bool cycle_beat = false;    // beat detection off -> RAQ 1 -> RAQ 2 -> off
  bool toggle_remaster = false;
  bool toggle_hold = false;     // this effect stays (the RCA's remote had both)
  bool toggle_freeze = false;   // the stick stays where it is
  int stick_x = 0, stick_y = 0;  // VLM-2's stick (both sticks added), -128..127, up +
};
// VLM-2 has one stick (its parameters 1 and 2, which the effects' programs read): more than one stick drives it as
// their sum, clamped - the same way round they reach further, against each other they cancel.
inline int StickSum(int a, int b) { const int s = a + b; return s < -128 ? -128 : s > 127 ? 127 : s; }
// Pad: d-pad left / right = effect, up / down = ten effects (repeating while held), both sticks = VLM-2's stick,
// bound buttons (defaults: LB / RB effect, Y random, A / Start auto change, X beat detection, B remaster on / off,
// RT hold the effect, LT freeze the stick).
// Keys: arrows, R / Space random, A / Enter auto change, B beat detection, H remaster on / off, E hold the effect,
// S freeze the stick.
Commands Read(SDL_Gamepad* pad, const bool* keys, uint64_t now_ns);

}  // namespace vlm2_menu
