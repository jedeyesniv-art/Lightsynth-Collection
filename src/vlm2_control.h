// VLM-2 native: the controller - what the Presentation Engine does on MPE3 once per frame before it sends the
// renderer its job (VLMTick -> the controller): the audio analysis (a slew-limited spectrum, 7 bands with attack /
// decay envelopes, an overall envelope, two beat channels), then the effect's parameter program, which rewrites
// fields of the effect's descriptor in place (the descriptor is state: ops 1, 5, 6, 9 and 10 add to what is there).
// Written from what the PE computes (validated against vlm2rec --mpe3 dumps by vlm2test --mpe3), not from its code.
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

#include "vlm2_bank.h"

namespace vlm2 {

// The audio buffer the PE shares with the renderer (0x800 bytes, words): what each part holds.
enum AudioWord : int {
  kAudScaled = 0,     // 128: the gain-scaled samples / spectrum of the last tick (+0x000)
  kAudRaw = 128,      // 128: the same, unscaled (+0x200)
  kAudSlew = 256,     // 128: the slew-limited copy of the scaled part (+0x400)
  kAudLevel = 384,    // 8: band levels (+0x600; 7 used)
  kAudEnv = 392,      // 8: band envelopes (+0x620; 7 used)
  kAudOverall = 400,  // the overall envelope (+0x640)
  kAudBeatA = 401,    // beat channel A (+0x644): bits 0x30000 = locked / pulse on, low 14 bits the pulse
  kAudBeatB = 402,    // beat channel B (+0x648)
};

struct BeatChannel {
  // 0 time of the last edge (or, after a fall, the high time), 1-3 the last three intervals (ring by w[6]),
  // 5 their mean, 6 count / ring index, 7 flags (1 high, 2 a fall to measure, 4 locked, 8 pulse on, 16 rising),
  // 8 the beat-post word seen last, 9 the time of the last pulse, 10 the pulse level (0..0x3FFF)
  int32_t w[11] = {};
};

struct Control {
  int32_t audio[512] = {};
  int32_t slew_rate = 0;     // set by op 2
  int32_t preset = 0;        // band preset 0-4 (op 2)
  uint32_t beat_cfg = 0;     // the beat channels' pulse rates: A low 16 bits, B high (op 2)
  BeatChannel chan[2];
  uint32_t beat_post = 0;    // parameter 3: VLMBeat ORs in parameter 5 on a locked beat; the controller clears it
  uint32_t beat_mode = 2;    // parameter 5 (kvlmBeatDetect): 0 off, 1 RAQ 1 (A), 2 RAQ 2 (B), 3 both
  uint32_t beat_flag = 0;    // VLMBeat's beat flag (cleared each frame)
  std::vector<uint8_t> bands;  // the firmware's band presets: 5 x 26 big-endian words (Firmware::bands)
};

// VLMBeat: what the PE does with each "CD Beat" level report (on the N501 from the audio DSP; here once a field):
// two beat detectors (per channel: a level above its decaying peak after a 0.3 s refractory time = a beat; the
// tempo from the interval, smoothed; locked while a beat's tempo is within 20% of the smoothed one), the AGC (once
// a second: the gain halves above its target 0x4000 / fast level, grows x1.5 below) and the auto change (mode 1: on
// a level step / a strong beat / 10 locked beats; mode 2: every 30 s). A locked beat posts parameter 5 into
// parameter 3 for the controller's beat channels.
struct BeatState {
  int32_t ch[2][8] = {};      // per channel: 0 peak, 1 interval, 2 last beat, 3 refractory end, 4 average,
                              // 5 smoothed tempo, 6 tempo, 7 locked beats in a row
  int32_t fast = 0, slow = 0, slow_step = 0;  // the total level's fast / slow averages; slow >> 5 as last seen
  uint32_t lock = 0;          // bit per channel
  int32_t change = 0;         // an auto change is wanted (mode 1)
  int32_t strong = 0;         // locked beats (> 3 in a row) counted toward a change
  int32_t agc_next = 0, agc_target = 0;
  int32_t gain = 0x100;       // parameter 0
  int32_t auto_gain = 1;      // parameter 6
  int32_t click = 0;          // parameter 7 (the beat click; no sound here)
  int32_t mode = 0;           // auto change: 0 manual, 1 power random, 2 time random
  bool quiet_on = false;      // the RCA's: quiet music (slow <= 10 at a beat) picks among the quiet effects
  bool quiet = false;         // ... as it is now (the caller's pick looks)
  int32_t last_change = 0;    // clock of the last auto change
  int32_t change_to = -1;     // set when an auto change picked an effect (the caller takes it, sets it back to -1)
};

// One report: levels a / b for the two detectors, total for the AGC. clock() = the PE clock (90 kHz), read as the
// PE reads it; pick(r) = the next effect from a random number (the PE: (clock ^ fast) mod the effect count / the
// category list).
void VlmBeat(Control& c, BeatState& b, int32_t level_a, int32_t level_b, int32_t total, uint32_t (*clock)(void*),
             void* clock_ctx, int32_t (*pick)(void*, int32_t), void* pick_ctx);

// The analysis on its own (clock[0] / clock[1] = the PE clock, 90 kHz ticks, as the two beat channels read it).
void Analyse(Control& c, const uint32_t clock[2]);

// The effect's program on its descriptor (big-endian bytes, the working copy in the bank); stick in -128..127.
void RunProgram(Control& c, const std::vector<Op>& program, uint8_t* desc, size_t desc_bytes, int stick_x,
                int stick_y);

// One frame: the stick's dead zone, the analysis, clear the beat post and flag, then the program.
void ControllerTick(Control& c, const std::vector<Op>& program, uint8_t* desc, size_t desc_bytes, int stick_x,
                    int stick_y, const uint32_t clock[2]);

}  // namespace vlm2
