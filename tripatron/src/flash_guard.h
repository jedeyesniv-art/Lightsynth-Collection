// flash_guard.h - a safety net against photosensitive flashing in the 8-bit synths' pictures (2026-11-28).
//
// The rule (WCAG 2.x 2.3.1 general flash threshold, as in Ofcom's guidance): a flash is a pair of opposing changes in
// relative luminance of 0.1 or more where the darker state is below 0.8; no more than three flashes in any one second.
// The guard watches the picture as shown - whole and per quarter (each larger than WCAG's small-area allowance) - and
// counts its transitions over the last second. A frame that would make the 6th transition (past 2.5 flashes; the
// limit is 3 - a margin, as where a measured second starts changes the count) in an area
// is not shown as it is: the picture moves toward it only as far as keeps that area within 0.08 of its last extreme
// (a blend from the last picture shown). So a one-frame blink is held over, a strobe turns into a slow fade; pictures
// that stay under the limit pass untouched.
//
// Found by tools/flash_check.py over every Colourspace preset: the stroboscopics (disarmed separately: synth8_play
// PatchStrobe) and a colour flow whose step wraps the background from white ($0F) to black ($00) for one frame at
// each peak (preset 5-15, 4 flashes a second) - colour flows are the player's to program, so this is the general net.
#pragma once

#include <cstdint>
#include <deque>
#include <vector>

class FlashGuard {
 public:
  // The picture to show for this frame (XRGB8888, w x h), t = its time in seconds. Returns px itself when it passes,
  // else the guard's own blended picture (valid until the next call).
  const uint32_t* Apply(const uint32_t* px, unsigned w, unsigned h, double t);
  // Frames held back so far (tests / logs).
  int Engaged() const { return engaged_; }

 private:
  static constexpr int kAreas = 5;   // whole, top left, top right, bottom left, bottom right
  struct Area {
    double ext = -1;   // the last extreme (-1: none yet)
    double lo = 0, hi = 0;   // until the first transition: the darkest and brightest so far
    int dir = 0;       // +1 rising, -1 falling, 0 unknown
    std::deque<double> trans;   // times of transitions in the last second
  };
  void Luma(const uint32_t* px, unsigned w, unsigned h, double out[kAreas]) const;
  bool WouldTurn(const Area& a, double v, double step) const;   // v makes a transition (of `step`) from a's state
  void Update(Area& a, double v, double t);
  Area areas_[kAreas];
  std::vector<uint32_t> shown_, blend_;
  unsigned w_ = 0, h_ = 0;
  int engaged_ = 0;
};
