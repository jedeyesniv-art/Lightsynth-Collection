// cspace.cpp - see cspace.h.
#include "cspace.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <random>
#include <string>
#include <vector>

#include "log.h"
#include "motion.h"
#include "music.h"
#include "settings.h"
#include "show_pad.h"

namespace cspace {
namespace {

// ST keyboard scancodes (SPACE.TXT's keys).
struct Key {
  uint8_t code;
  const char* name;
};
// The 20 presets: F1-F10, then the main keyboard's 1-9, 0.
constexpr Key kPresets[20] = {{0x3B, "1"},  {0x3C, "2"},  {0x3D, "3"},  {0x3E, "4"},  {0x3F, "5"},
                              {0x40, "6"},  {0x41, "7"},  {0x42, "8"},  {0x43, "9"},  {0x44, "10"},
                              {0x02, "11"}, {0x03, "12"}, {0x04, "13"}, {0x05, "14"}, {0x06, "15"},
                              {0x07, "16"}, {0x08, "17"}, {0x09, "18"}, {0x0A, "19"}, {0x0B, "20"}};
// Symmetry: Z X C V B N.
constexpr Key kSymmetries[6] = {{0x2C, "Z"}, {0x2D, "X"}, {0x2E, "C"}, {0x2F, "V"}, {0x30, "B"}, {0x31, "N"}};
// Pattern shapes: A S D F G H J K.
constexpr Key kShapes[8] = {{0x1E, "A"}, {0x1F, "S"}, {0x20, "D"}, {0x21, "F"},
                            {0x22, "G"}, {0x23, "H"}, {0x24, "J"}, {0x25, "K"}};
// Palettes: the numeric pad's 1-9 (ST keypad scancodes).
constexpr Key kPalettes[9] = {{0x6D, "1"}, {0x6E, "2"}, {0x6F, "3"}, {0x6A, "4"}, {0x6B, "5"},
                              {0x6C, "6"}, {0x67, "7"}, {0x68, "8"}, {0x69, "9"}};
constexpr uint8_t kStrobe = 0x10;       // Q: a single strobe
constexpr uint8_t kExtraSym = 0x11;     // W: extra symmetry on / off
constexpr uint8_t kBackground = 0x1A;   // [: the background picture on / off
constexpr uint8_t kStarfield = 0x27;    // ;: the starfield on / off
constexpr uint8_t kPixelSize = 0x0E;    // Backspace: pixel size
// Pattern modes (SPACE.TXT: "some different modes on L, E and R").
constexpr Key kModes[3] = {{0x26, "L"}, {0x12, "E"}, {0x13, "R"}};

// The light's position in YAK.PRG (words, from its text base; found by a RAM diff, 2026-12-11): x 0..319 and
// y 0..199, both wrapping (the program copies it to +$222 / +$224). Read only: Colourspace paints from the mouse's
// movement (button held: a plot at each step), so a light put there by writing it paints nothing - it is steered
// with mouse movement instead.
constexpr uint32_t kCursorX = 0x1068, kCursorY = 0x106A;
constexpr int kW = 320, kH = 200;
// How far the mouse moves the light in a frame at most: the IKBD sends ~260 packets a second of up to 4 pixels.
constexpr int kMaxStep = 16;

// Left stick -> the mouse: pixels per frame at full deflection, response curve, dead zone (Trip-A-Tron's).
constexpr double kSpeed = 5, kCurve = 2, kDeadzone = 0.15;
constexpr double kDt = 1.0 / 50;    // a frame (PAL)

struct Tap {
  uint8_t code;
  int frames;
};
std::vector<Tap> g_taps;    // keys held down, released after `frames`
std::vector<Tap> g_later;   // keys to tap in `frames`
uint32_t g_held = 0;        // pad buttons held last frame
bool g_lock = false;        // R3: painting locked on
float g_fx = 0, g_fy = 0;   // the stick's fractional mouse movement
int g_preset = -1, g_symmetry = -1, g_shape = -1, g_palette = -1;
bool g_extra = false, g_back = true, g_stars = false;
std::string g_hint;
uint64_t g_hint_until = 0;
trip::TestPad g_test_pad;
bool g_test = false;
std::mt19937 g_rng{uint32_t(SDL_GetTicksNS())};

// Music (cst_music: 0 off, 1 pulse - the light's gestures and beats, 2 full - also presets, palettes, symmetry and
// shapes on the music's moments).
int g_music_mode = 2;
bool g_showcase = false;
int g_frame = 0;
motion::Ears g_ears;
motion::Conductor g_conductor{1986};
motion::Hand g_hand(1.5, 1986);   // (ST pixels: 320 x 200 seen as ~1.5 : 1)
motion::Recent g_kinds{2};        // the kinds of change made at the last section starts
int g_lift = 0;                   // frames the button stays up while a hop travels
double g_ax = 0.5, g_ay = 0.5;    // the gestures' centre: where the player last left the light
int g_player_quiet = 1 << 20;     // frames since the player last moved the light or painted
uint64_t g_manual_until = 0;      // a choice of the player's own: no automatic ones until then (ticks)
int g_pulse = 0;                  // frames the beat still holds the button
int g_beats = 0;
int g_dark = 0;                   // frames the picture has been nearly empty (NearlyEmpty)
double g_music_time = 0;
bool g_heard = false;

uint16_t Get16(st::Machine& m, uint32_t a) { return uint16_t(m.Ram()[a] << 8 | m.Ram()[a + 1]); }

// The light's field: 320 x 200, or 160 x 100 with big pixels (the program's own width, +$1C0). Steered as 320 x 200 there
// (until 2027-01-02) the light never arrived: it ran round the edges nearly every frame instead of drawing the gestures.
constexpr uint32_t kSizes = 0x1C0;
int Scale(st::Machine& m) { return Get16(m, m.TextBase() + kSizes) == kW / 2 ? 2 : 1; }

// The mouse movement that takes the light toward (tx, ty) (0..1, wrapping: the shorter way round), at most kMaxStep
// (half of it with big pixels: the same speed on the screen).
void Steer(st::Machine& m, double tx, double ty, int* dx, int* dy) {
  const uint32_t base = m.TextBase();
  const int scale = Scale(m), step = kMaxStep / scale;
  auto toward = [step](double target, int cur, int size) {
    int d = int(std::lround(target * size)) - cur;
    d = ((d % size) + size + size / 2) % size - size / 2;   // -size/2 .. size/2
    return std::clamp(d, -step, step);
  };
  *dx = toward(tx, Get16(m, base + kCursorX), kW / scale), *dy = toward(ty, Get16(m, base + kCursorY), kH / scale);
}

// Colourspace's pixel size lives in several places: the range of its coordinates (kRange: 319, or 159 with big pixels;
// part of a preset) and the sizes its mirrors, its clipping and its wrapping use (kSizes; not part of one). Its preset
// loader ($9AF6) converts the sizes when the range changes - but returns early for a preset with a picture in front
// (+$134E: 1, 2, 11, 17, 20). So from big pixels to one of those everything after was painted in the top left quarter,
// until the next pixel size key (reported with the Linux port, 2027-01-01). Here the conversion it left out, as its own
// ($697C: sizes, centre, light, an empty trail).
constexpr uint32_t kRange = 0x1364, kLoading = 0x2C;
int g_odd_size = 0;   // frames the two have disagreed
void FixPixelSize(st::Machine& m) {
  const uint32_t base = m.TextBase();
  auto get = [&](uint32_t a) { return Get16(m, base + a); };
  auto set = [&](uint32_t a, uint16_t v) { m.Ram()[base + a] = uint8_t(v >> 8), m.Ram()[base + a + 1] = uint8_t(v); };
  const int range = get(kRange), width = get(kSizes);
  const bool big = range == 159 && width == 320, small = range == 319 && width == 160;
  // (two frames running: one may fall in the middle of its own conversion)
  if (!(big || small) || get(kLoading) != 0) {
    g_odd_size = 0;
    return;
  }
  if (++g_odd_size < 2) return;
  g_odd_size = 0;
  static constexpr uint16_t kFull[4] = {320, 199, 200, 60}, kHalf[4] = {160, 99, 100, 30};
  for (uint32_t i = 0; i < 4; ++i) set(kSizes + i * 2, big ? kHalf[i] : kFull[i]);
  for (uint32_t a : {0x1C8u, 0x1CAu, kCursorX, kCursorY})   // the centre, the light
    set(a, uint16_t(big ? get(a) / 2 : get(a) * 2));
  set(0x2E, uint16_t(get(0x1C8) * 2)), set(0x30, uint16_t(get(0x1CA) * 2));
  // $72D2: the trail emptied (+$1440 = its length - 1, 12 bytes a place, an end mark), its painter told to start again
  const uint32_t trail = base + 0x45C, len = (uint32_t(get(0x1440)) + 1) * 12;
  if (trail + len + 12 <= base + 0x1068) {
    std::fill_n(m.Ram() + trail, len, uint8_t(0xFF));
    std::fill_n(m.Ram() + trail + len, 12, uint8_t(0xF0));
    set(4, 1);
  }
  LOG("colourspace: pixel size put right after a preset (%s)", big ? "big" : "small");
}

void TapKey(st::Machine* m, uint8_t code) {
  m->KeyEvent(code, true);
  g_taps.push_back({code, 3});
}

// A key a few frames from now (after a preset: once it has loaded, as it sets its own symmetry and shape).
void TapLater(uint8_t code, int frames) { g_later.push_back({code, frames}); }

void SetHint(const std::string& text, int ms = 1500) {
  g_hint = text;
  g_hint_until = SDL_GetTicks() + uint64_t(ms);
  LOG("colourspace: %s", text.c_str());
}

// Steps *index through n keys (from none: the first / last) and taps the key.
template <size_t N>
void Step(st::Machine* m, int* index, const Key (&keys)[N], int dir) {
  const int n = int(N);
  *index = *index < 0 ? (dir > 0 ? 0 : n - 1) : (*index + dir + n) % n;
  TapKey(m, keys[*index].code);
}

// A random preset, then (once it has loaded) a random symmetry and shape. Never preset 20: the shareware title
// again (its text as the background picture).
// Presets 2, 11 and 17 put a picture in front (tiles, a dome, a cockpit): chosen half as often, and the music
// moves on from one at the next section.
bool IsPicture(int preset) { return preset == 1 || preset == 10 || preset == 16; }
void Surprise(st::Machine* m) {
  int p;
  do p = int(g_rng() % 19); while (p == g_preset || (IsPicture(p) && g_rng() % 2));
  g_preset = p, g_symmetry = int(g_rng() % 6), g_shape = int(g_rng() % 8);
  TapKey(m, kPresets[g_preset].code);
  TapLater(kSymmetries[g_symmetry].code, 25), TapLater(kShapes[g_shape].code, 30);
}

// Nearly nothing on the screen: fewer than kFewLit of its pixels lit. Some presets paint thin dark dots, and with a
// small shape or few reflections (symmetry B most of all) next to nothing is left - for 10 s and more until a section
// happened to change it (about one run in three, 2026-12-30).
constexpr int kFewLit = 300;         // of 320 x 200
constexpr int kDarkFrames = 100;     // 2 s of it: Rescue
bool NearlyEmpty(st::Machine& m) {
  const uint32_t* px = m.Frame();
  const int n = m.FrameWidth() * m.FrameHeight();
  int lit = 0;
  for (int i = 0; i < n; ++i) lit += (px[i] & 0xC0C0C0) != 0;   // (a channel at a quarter or more)
  return double(lit) * kW * kH < double(kFewLit) * n;
}

// The way out of an empty picture: a preset that paints brightly, one of the big shapes, a symmetry with reflections.
void Rescue(st::Machine* m) {
  static constexpr int kBright[] = {2, 4, 6, 9, 17};   // presets 3, 5, 7, 10, 18
  static constexpr int kBig[] = {3, 5, 6};             // shapes F, H, J
  static constexpr int kMirrored[] = {1, 3, 5};        // symmetries X, V, N
  int p;
  do p = kBright[g_rng() % 5]; while (p == g_preset);
  g_preset = p, g_symmetry = kMirrored[g_rng() % 3], g_shape = kBig[g_rng() % 3];
  TapKey(m, kPresets[g_preset].code);
  TapLater(kSymmetries[g_symmetry].code, 25), TapLater(kShapes[g_shape].code, 30);
}

void CycleMusic() {
  g_music_mode = (g_music_mode + 2) % 3;   // full -> pulse -> off -> full (as the 8-bit synths)
  settings::Set("cst_music", g_music_mode);
  settings::Save();
  const bool ok = g_music_mode == 0 || music::StartLoopback();
  static const char* const kNames[3] = {"MUSIC OFF", "MUSIC: PULSE", "MUSIC: FULL"};
  SetHint(std::string(kNames[g_music_mode]) + (ok ? "" : " (CAN'T HEAR THE PC)"), 2500);
}

// The music plays the light (motion.h: the conductor's moods and sections, a gesture per section around the
// centre the player left, strikes on isolated or accented beats, the section's rhythm on the button) and, in full
// mode, the program's choices at section starts: a drop = a surprise (preset, symmetry, shape); a new mood = a
// preset and more; otherwise one or two of palette / shape / symmetry / extra symmetry / pattern mode / pixel size
// / preset, never the kind used last. A breakdown brings the starfield in, the next section takes it away; a peak
// may flick its symmetry on a bar.
void Music(st::Machine* m, const music::Frame& f, bool player, bool placed, int* dx, int* dy, uint8_t* buttons) {
  g_music_time += kDt;
  const uint32_t base = m->TextBase();
  const double field_w = kW / Scale(*m), field_h = kH / Scale(*m);
  const motion::Listen heard = g_ears.Step(f, kDt);
  const motion::Cue c = g_conductor.Step(f, heard, kDt);
  if (player && !placed) {   // the player has it: the gestures start again from wherever they leave the light
    g_ax = Get16(*m, base + kCursorX) / field_w, g_ay = Get16(*m, base + kCursorY) / field_h;
  }
  g_hand.SetAnchor(g_ax, g_ay);
  const double cx = Get16(*m, base + kCursorX) / field_w, cy = Get16(*m, base + kCursorY) / field_h;
  const motion::Pose pose = g_hand.Step(f, heard, c, kDt, cx, cy, kMaxStep * 50.0 / kW);
  if (c.section)
    LOG("music: %s (%s) at %.1f s: %d beats, rhythm %s, intensity %.2f, tempo %.0f", c.drop ? "DROP" : motion::Name(c.mood),
        c.why, g_music_time, c.section_len, motion::Name(c.rhythm), c.intensity, c.tempo > 0 ? 60 / c.tempo : 0.0);
  if (pose.gesture) LOG("music: gesture %s", pose.gesture);
  if (pose.strike_started) LOG("music: strike (punch %.2f, isolation %.2f)", heard.punch, heard.isolation);
  if (pose.hop) g_lift = 12;   // a hop: the button up while the light travels (separate blooms)
  if (!player && !placed) {
    Steer(*m, pose.x, pose.y, dx, dy);
    // (a strike: once the light has stopped short of its line's end, the line is drawn)
    if (pose.striking && *dx == 0 && *dy == 0) g_hand.EndStrike();
    if (g_lift > 0 && *dx == 0 && *dy == 0) g_lift = 0;
    // The button: a strike, or the gesture itself where the music is full (its paint > 0.5; the beats pulse
    // below for the rest), on the section's rhythm - Colourspace plots at each place the light passes, so a
    // rhythm leaves the path dotted in time.
    if (pose.striking || (pose.paint > 0.5f && pose.gate > 0.5f && !f.silent && g_lift == 0)) *buttons |= 2;
  }
  if (g_lift > 0) --g_lift;
  if (f.beat) g_pulse = int((12 + 10 * f.beat_strength) * (0.4f + 0.6f * pose.paint)), ++g_beats;
  if (g_pulse > 0) --g_pulse, *buttons |= 2;
  if (g_music_mode < 2 || SDL_GetTicks() < g_manual_until) {
    g_dark = 0;
    return;
  }
  // (a stray lit frame only takes one back: a thin picture flickers about the limit)
  g_dark = f.silent ? 0 : NearlyEmpty(*m) ? g_dark + 1 : std::max(0, g_dark - 1);
  if (g_dark >= kDarkFrames && !c.section) {
    g_dark = 0;
    Rescue(m);
    LOG("music: nearly nothing on the screen at %.1f s: preset %s, symmetry %s, shape %s", g_music_time,
        kPresets[g_preset].name, kSymmetries[g_symmetry].name, kShapes[g_shape].name);
  }
  if (c.section) {
    // the starfield: in for a breakdown, out again after it
    const bool stars = c.mood == motion::kBreakdown;
    if (stars != g_stars) TapKey(m, kStarfield), g_stars = stars, LOG("music: starfield %s", stars ? "on" : "off");
    if (c.drop || std::string(c.why) == "mood") {
      Surprise(m);
      LOG("music: preset %s, symmetry %s, shape %s", kPresets[g_preset].name, kSymmetries[g_symmetry].name,
          kShapes[g_shape].name);
      if (!c.drop) return;
    }
    if (IsPicture(g_preset)) {   // a picture has had its section
      Surprise(m);
      LOG("music: preset %s (after a picture), symmetry %s, shape %s", kPresets[g_preset].name,
          kSymmetries[g_symmetry].name, kShapes[g_shape].name);
      return;
    }
    if (c.mood == motion::kCalm && g_rng() % 3 == 0) return;   // a calm section sometimes just goes on
    enum { kPreset, kPalette, kShape, kSymmetry, kExtra, kMode, kPixel, kKinds };
    static const double kW[motion::kMoods][kKinds] = {
        // preset palette shape symmetry extra mode pixel
        {2, 3, 1, 1, 0.5, 0.5, 0.5},   // calm
        {1, 3, 2, 2, 1, 1, 1},         // groove
        {1, 2, 3, 2, 1, 2, 1},         // build
        {2, 2, 2, 3, 1.5, 1.5, 1},     // peak
        {2, 3, 1, 1, 1, 0.5, 0.5},     // release
        {1, 2, 1, 1, 0, 0, 1},         // breakdown
    };
    const int n = c.intensity > 0.6f && g_rng() % 2 ? 2 : 1;
    for (int k = 0; k < n; ++k) {
      double w[kKinds];
      for (int i = 0; i < kKinds; ++i) w[i] = kW[c.mood][i] * g_kinds.Weight(i);
      const int pick = motion::Pick(w, kKinds, std::uniform_real_distribution<double>(0, 1)(g_rng));
      g_kinds.Use(pick);
      switch (pick) {
        case kPreset:
          Surprise(m);
          LOG("music: preset %s", kPresets[g_preset].name);
          break;
        case kPalette:
          Step(m, &g_palette, kPalettes, 1 + int(g_rng() % 8));
          LOG("music: palette %s", kPalettes[g_palette].name);
          break;
        case kShape:
          Step(m, &g_shape, kShapes, 1 + int(g_rng() % 7));
          LOG("music: shape %s", kShapes[g_shape].name);
          break;
        case kSymmetry:
          Step(m, &g_symmetry, kSymmetries, 1 + int(g_rng() % 5));
          LOG("music: symmetry %s", kSymmetries[g_symmetry].name);
          break;
        case kExtra:
          TapKey(m, kExtraSym), g_extra = !g_extra;
          LOG("music: extra symmetry %s", g_extra ? "on" : "off");
          break;
        case kMode: {
          const Key& k3 = kModes[g_rng() % 3];
          TapKey(m, k3.code);
          LOG("music: pattern mode %s", k3.name);
          break;
        }
        case kPixel:
          TapKey(m, kPixelSize);
          LOG("music: pixel size");
          break;
        default: break;
      }
    }
  } else if (c.mood == motion::kPeak && c.downbeat && c.section_beats % 8 == 1 && c.section_beats > 1 &&
             g_rng() % 5 < 2) {
    Step(m, &g_symmetry, kSymmetries, 1 + int(g_rng() % 5));   // a peak flicks its symmetry on the bar
    LOG("music: symmetry %s (on the bar)", kSymmetries[g_symmetry].name);
  }
}

}  // namespace

void Reset() {
  g_taps.clear(), g_later.clear();
  g_held = 0, g_lock = false, g_fx = g_fy = 0;
  g_preset = g_symmetry = g_shape = g_palette = -1;
  g_extra = false, g_back = true, g_stars = false;
  SetHint("ESC / BACK: SETTINGS, LEAVE", 8000);
  const char* seed_env = std::getenv("TRIP_SEED");   // (a new show each run; TRIP_SEED=n for tests)
  const uint32_t seed = seed_env ? uint32_t(std::atoi(seed_env)) : uint32_t(SDL_GetTicksNS() ^ SDL_GetPerformanceCounter());
  g_rng.seed(seed);
  g_frame = 0, g_ears = motion::Ears(), g_conductor = motion::Conductor(seed * 2654435761u + 1),
  g_hand = motion::Hand(1.5, seed);
  g_kinds = motion::Recent(2), g_lift = 0;
  g_ax = g_ay = 0.5, g_player_quiet = 1 << 20, g_manual_until = 0, g_pulse = 0, g_beats = 0, g_dark = 0;
  g_music_time = 0, g_heard = false, g_odd_size = 0;
  g_music_mode = std::clamp(int(settings::Get("cst_music", 2)), 0, 2);
}

void LoadSettings() { g_music_mode = std::clamp(int(settings::Get("cst_music", 2)), 0, 2); }

void SetMusicMode(int mode) { g_music_mode = std::clamp(mode, 0, 2); }
void SetShowcase(bool on) { g_showcase = on; }

void SetTestPad(const trip::TestPad& t) { g_test_pad = t, g_test = true; }

const char* Hint() { return !g_hint.empty() && SDL_GetTicks() < g_hint_until ? g_hint.c_str() : nullptr; }

void Update(st::Machine* m, SDL_Gamepad* pad, int mouse_dx, int mouse_dy, uint8_t mouse_buttons) {
  ++g_frame;
  FixPixelSize(*m);
  for (size_t i = 0; i < g_taps.size();) {   // release tapped keys
    if (--g_taps[i].frames > 0) {
      ++i;
      continue;
    }
    m->KeyEvent(g_taps[i].code, false);
    g_taps.erase(g_taps.begin() + long(i));
  }
  for (size_t i = 0; i < g_later.size();) {   // keys due now
    if (--g_later[i].frames > 0) {
      ++i;
      continue;
    }
    TapKey(m, g_later[i].code);
    g_later.erase(g_later.begin() + long(i));
  }
  if (g_showcase && g_frame == 40) {   // the Lightshow: the title picture away, a preset of its own
    TapKey(m, kBackground), g_back = false;
    Surprise(m);
    LOG("showcase: preset %s", kPresets[g_preset].name);
  }
  if (g_music_mode && !music::Active()) music::StartLoopback();   // (once: it remembers a failure)

  const bool test = g_test;
  g_test = false;
  // The Lightshow's viewer (show_pad.h): its right stick places the light; held = no automatic changes.
  show_pad::Block show{};
  const bool show_on = !pad && !test && show_pad::Read(&show);
  if (show_on && show.held) g_manual_until = std::max<uint64_t>(g_manual_until, SDL_GetTicks() + 1000);
  auto axis = [&](SDL_GamepadAxis a) {
    if (show_on && a == SDL_GAMEPAD_AXIS_RIGHTX) return show.rx;
    if (show_on && a == SDL_GAMEPAD_AXIS_RIGHTY) return -show.ry;   // (SDL: down is +)
    if (test) {
      switch (a) {
        case SDL_GAMEPAD_AXIS_LEFTX: return g_test_pad.lx;
        case SDL_GAMEPAD_AXIS_LEFTY: return g_test_pad.ly;
        case SDL_GAMEPAD_AXIS_RIGHTX: return g_test_pad.rx;
        case SDL_GAMEPAD_AXIS_RIGHTY: return g_test_pad.ry;
        case SDL_GAMEPAD_AXIS_LEFT_TRIGGER: return g_test_pad.lt;
        case SDL_GAMEPAD_AXIS_RIGHT_TRIGGER: return g_test_pad.rt;
        default: return 0.0f;
      }
    }
    return pad ? SDL_GetGamepadAxis(pad, a) / 32767.0f : 0.0f;
  };
  uint32_t held = 0;
  if (pad || test)
    for (int b = 0; b < SDL_GAMEPAD_BUTTON_COUNT && b < 32; ++b)
      if (test ? (g_test_pad.buttons >> b & 1) : SDL_GetGamepadButton(pad, SDL_GamepadButton(b))) held |= 1u << b;
  const uint32_t pressed = held & ~g_held;
  g_held = held;
  auto press = [&](SDL_GamepadButton b) { return (pressed >> b & 1) != 0; };
  auto chose = [&]() { g_manual_until = SDL_GetTicks() + 15000; };

  if (press(SDL_GAMEPAD_BUTTON_LEFT_SHOULDER) || press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER)) {
    Step(m, &g_preset, kPresets, press(SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER) ? 1 : -1), chose();
    SetHint(std::string("PRESET ") + kPresets[g_preset].name);
  }
  if (press(SDL_GAMEPAD_BUTTON_DPAD_UP) || press(SDL_GAMEPAD_BUTTON_DPAD_DOWN)) {   // (up = next)
    Step(m, &g_symmetry, kSymmetries, press(SDL_GAMEPAD_BUTTON_DPAD_UP) ? 1 : -1), chose();
    SetHint(std::string("SYMMETRY ") + kSymmetries[g_symmetry].name);
  }
  if (press(SDL_GAMEPAD_BUTTON_DPAD_LEFT) || press(SDL_GAMEPAD_BUTTON_DPAD_RIGHT)) {
    Step(m, &g_shape, kShapes, press(SDL_GAMEPAD_BUTTON_DPAD_RIGHT) ? 1 : -1), chose();
    SetHint(std::string("SHAPE ") + kShapes[g_shape].name);
  }
  if (press(SDL_GAMEPAD_BUTTON_SOUTH)) {   // A: a surprise - a random preset, symmetry and shape
    Surprise(m), chose();
    SetHint(std::string("PRESET ") + kPresets[g_preset].name + "  SYMMETRY " + kSymmetries[g_symmetry].name +
            "  SHAPE " + kShapes[g_shape].name);
  }
  if (press(SDL_GAMEPAD_BUTTON_EAST)) TapKey(m, kStrobe), SetHint("STROBE");
  if (press(SDL_GAMEPAD_BUTTON_WEST)) {
    TapKey(m, kExtraSym), g_extra = !g_extra, chose();
    SetHint(g_extra ? "EXTRA SYMMETRY ON" : "EXTRA SYMMETRY OFF");
  }
  if (press(SDL_GAMEPAD_BUTTON_NORTH)) {
    Step(m, &g_palette, kPalettes, 1), chose();
    SetHint(std::string("PALETTE ") + kPalettes[g_palette].name);
  }
  if (press(SDL_GAMEPAD_BUTTON_START)) CycleMusic();
  if (press(SDL_GAMEPAD_BUTTON_LEFT_STICK)) {
    TapKey(m, kStarfield), g_stars = !g_stars;
    SetHint(g_stars ? "STARFIELD ON" : "STARFIELD OFF");
  }
  if (press(SDL_GAMEPAD_BUTTON_RIGHT_STICK)) g_lock = !g_lock, SetHint(g_lock ? "PAINT LOCKED ON" : "PAINT LOCK OFF");
  static bool lt_was = false;
  const bool lt = axis(SDL_GAMEPAD_AXIS_LEFT_TRIGGER) > 0.5f;
  if (lt && !lt_was) {
    TapKey(m, kBackground), g_back = !g_back;
    SetHint(g_back ? "PICTURE ON" : "PICTURE OFF");
  }
  lt_was = lt;

  // Left stick: the light, relative.
  const float x = axis(SDL_GAMEPAD_AXIS_LEFTX), y = axis(SDL_GAMEPAD_AXIS_LEFTY);
  const float mag = std::sqrt(x * x + y * y);
  if (mag > kDeadzone) {
    const double t = std::min(1.0, (mag - kDeadzone) / (1.0 - kDeadzone));
    const double v = kSpeed * std::pow(t, kCurve);
    g_fx += float(x / mag * v), g_fy += float(y / mag * v);
  }
  const int dx = int(g_fx), dy = int(g_fy);
  g_fx -= float(dx), g_fy -= float(dy);
  uint8_t buttons = mouse_buttons;
  const bool rt = axis(SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) > 0.3f;
  if (rt || g_lock) buttons |= 2;
  // The player's own hand: any move or paint; the music waits 1.5 s after it.
  if (dx || dy || mouse_dx || mouse_dy || mouse_buttons || rt) g_player_quiet = 0;
  else ++g_player_quiet;

  // Right stick: the light's place, from the centre the player left (as Trip-A-Tron's spirograph), steered there.
  const float rx = axis(SDL_GAMEPAD_AXIS_RIGHTX), ry = axis(SDL_GAMEPAD_AXIS_RIGHTY);
  const bool placed = rx * rx + ry * ry > 0.25f * 0.25f;
  int sx = 0, sy = 0;   // steering (the right stick or the music), on top of the left stick and the mouse
  if (placed) Steer(*m, g_ax + rx * 0.45 * (2.0 / 3.0), g_ay + ry * 0.45, &sx, &sy);

  if (g_music_mode && music::Active()) {
    const music::Frame f = music::Analyse(kDt);
    if (!f.silent) g_heard = true;
    if (!f.silent || f.silent_for < 2.0) Music(m, f, g_player_quiet < 75, placed, &sx, &sy, &buttons);
  }
  m->SetMouseThreshold(1, 1);   // (its own Initmous asks for a y threshold of 101: machine.h)
  m->MouseInput(mouse_dx + dx + sx, mouse_dy + dy + sy, buttons);
}

}  // namespace cspace
