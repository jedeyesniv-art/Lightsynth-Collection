// VLM-2 native: the controller (see vlm2_control.h). Integer arithmetic as the PE's: 32-bit wrapping products,
// arithmetic shifts, divisions truncated toward zero with x / 0 = 0.
#include "vlm2_control.h"

#include <algorithm>

#include "vlm2_firmware.h"

namespace vlm2 {
namespace {

int32_t Mul(int32_t a, int32_t b) { return int32_t(uint32_t(a) * uint32_t(b)); }
int32_t Div(int32_t a, int32_t b) {
  if (b == 0) return 0;
  if (a == INT32_MIN && b == -1) return a;
  return a / b;
}
int32_t Abs(int32_t a) { return a < 0 ? int32_t(0u - uint32_t(a)) : a; }

int32_t Audio(const Control& c, int i) { return i >= 0 && i < 512 ? c.audio[i] : 0; }

int32_t Band(const Control& c, int i) {  // word i of the current preset
  const size_t o = size_t(c.preset * 26 + i) * 4;
  return o + 4 <= c.bands.size() ? int32_t(Be32(&c.bands[o])) : 0;
}

// One beat channel: post = parameter 3 as passed in, mask / id = this channel (1 A, 2 B).
int32_t Beat(Control& c, BeatChannel& s, uint32_t post, int32_t rate, uint32_t mask, uint32_t id, uint32_t clock) {
  int32_t* w = s.w;
  const int32_t t = int32_t(clock & 0x7FFFFFFF);
  const uint32_t changed = (uint32_t(w[8]) ^ post) & mask;
  w[8] = int32_t(post);
  uint32_t f = uint32_t(w[7]);
  if (changed) {
    if (f & 1) {
      f = (f | 2) & ~1u;
      w[0] = t - w[0];
    } else {
      f |= 0xFFFFFFF9u;
      w[0] = t;
      const int32_t k = 1 + w[6];
      if (k >= 0 && k < 11) w[k] = t;
    }
  }
  if (f & 2) {
    if (w[6] == 0 && (f & 4)) {
      f &= ~0xCu;
      w[6] = -1;
    }
    if (uint32_t(w[6] - 1) <= 2) w[w[6]] = t - w[w[6]] - w[0];
    f &= ~2u;
    if (id == c.beat_mode) {
      w[6] = 0;
      f &= ~7u;
    } else {
      ++w[6];
    }
    if (w[6] == 4) {
      f |= 4;
      w[6] = 0;
      w[5] = w[1] + w[2] + w[3];
      w[5] = Div(w[5], 3);
      w[9] = t - w[5];
    }
  }
  if ((f & 4) && t - w[9] >= w[5]) {
    w[9] = t;
    f |= 0x18;
    w[10] = 0;
  }
  if (f & 8) {
    if (f & 0x10) {
      w[10] += rate;
      if (w[10] > 0x3FFF) {
        w[10] = 0x3FFF;
        f &= ~0x10u;
      }
    } else {
      w[10] -= rate;
      if (w[10] < 0) {
        w[10] = 0;
        f &= ~8u;
      }
    }
  }
  w[7] = int32_t(f);
  return int32_t((f & 0xC) << 14 | uint32_t(w[10]));
}

// A descriptor word: dest = mode << 16 | index; mode bit 0 = a 16-bit half, bit 1 = the high half.
uint32_t Get(const uint8_t* d, size_t n, uint32_t i) { return (i + 1) * 4 <= n ? Be32(d + i * 4) : 0; }
void Put(uint8_t* d, size_t n, uint32_t i, uint32_t v) {
  if ((i + 1) * 4 > n) return;
  d[i * 4] = uint8_t(v >> 24); d[i * 4 + 1] = uint8_t(v >> 16); d[i * 4 + 2] = uint8_t(v >> 8); d[i * 4 + 3] = uint8_t(v);
}
void Store(uint8_t* d, size_t n, uint32_t dest, int32_t v) {
  const uint32_t i = dest & 0xFFFF, u = uint32_t(v);
  if (!(dest & 0x10000)) Put(d, n, i, u);
  else if (dest & 0x20000) Put(d, n, i, (Get(d, n, i) & 0xFFFF) | u << 16);
  else Put(d, n, i, (Get(d, n, i) & 0xFFFF0000) | (u & 0xFFFF));
}
void AddStore(uint8_t* d, size_t n, uint32_t dest, int32_t v) {
  const uint32_t i = dest & 0xFFFF, o = Get(d, n, i), u = uint32_t(v);
  if (!(dest & 0x10000)) Put(d, n, i, o + u);
  else if (dest & 0x20000) Put(d, n, i, (o & 0xFFFF) | ((o >> 16) + u) << 16);
  else Put(d, n, i, (o & 0xFFFF0000) | ((o & 0xFFFF) + u) & 0xFFFF);
}
void AddWord(uint8_t* d, size_t n, uint32_t dest, int32_t v) {  // the whole word, whatever the mode
  const uint32_t i = dest & 0xFFFF;
  Put(d, n, i, Get(d, n, i) + uint32_t(v));
}

}  // namespace

void Analyse(Control& c, const uint32_t clock[2]) {
  int32_t* a = c.audio;
  // The slew-limited copy follows the scaled part by at most slew_rate a frame.
  for (int i = 0; i < 128; ++i) {
    const int32_t x = a[kAudScaled + i], s = a[kAudSlew + i];
    if (Abs(x - s) < c.slew_rate) a[kAudSlew + i] = x;
    else a[kAudSlew + i] = s >= x ? s - c.slew_rate : s + c.slew_rate;
  }
  // 7 bands: bins [lo, hi) weighted by the bin number, the mean, a gain; the envelope rises / falls by at most the
  // preset's attack / decay; the level is a quarter of it.
  for (int b = 0; b < 7; ++b) {
    const int32_t ad = Band(c, 17 + b), lo = Band(c, b), hi = Band(c, b + 1);
    const int32_t decay = ad & 0xFFFF, attack = ad >> 16;
    int32_t sum = 0;
    for (int32_t k = lo; k < hi; ++k) sum += Mul(k, Audio(c, kAudScaled + k)) >> 3;
    int32_t v = Div(sum, hi - lo + 1);
    v = Mul(v >> 9, Band(c, 9 + b));
    int32_t& env = a[kAudEnv + b];
    const int32_t d = env - v;
    if (d < 0) env += attack;
    else if (Abs(d) < decay) env = v;
    else env -= decay;
    if (env < 0) env = 0;
    if (env > 0x3FFF) env = 0x3FFF;
    v >>= 2;
    a[kAudLevel + b] = v > 0x3FFF ? 0x3FFF : v;
  }
  // The overall envelope: the plain mean of bins [lo, hi), up by the rate, down by four times it.
  {
    const int32_t w = Band(c, 25), lo = w >> 24, hi = (w >> 16) & 0xFF, rate = w & 0xFFFF;
    int32_t sum = 0;
    for (int32_t k = lo; k < hi; ++k) sum += Audio(c, kAudScaled + k);
    const int32_t v = Div(sum, hi - lo + 1);
    int32_t& env = a[kAudOverall];
    const int32_t d = env - v;
    if (d < 0) env += rate;
    else if (Abs(d) < rate) env = v;
    else env -= rate * 4;
    if (env < 0) env = 0;
    if (env > 0x1FFF) env = 0x3FFF;
  }
  a[kAudBeatA] = Beat(c, c.chan[0], c.beat_post, int32_t(c.beat_cfg & 0xFFFF), 1, 1, clock[0]);
  a[kAudBeatB] = Beat(c, c.chan[1], c.beat_post, int32_t(c.beat_cfg >> 16 & 0xFFFF), 2, 2, clock[1]);
}

void VlmBeat(Control& c, BeatState& b, int32_t level_a, int32_t level_b, int32_t total, uint32_t (*clock)(void*),
             void* clock_ctx, int32_t (*pick)(void*, int32_t), void* pick_ctx) {
  auto now = [&] { return int32_t(clock(clock_ctx)); };
  b.fast = Div(Mul(b.fast, 7) + Mul(total, 3), 10);
  b.slow = Div(Mul(b.slow, 99) + total, 100);
  if (Abs((b.slow >> 5) - b.slow_step) > 1) {  // the level moved: mode 1 changes the effect
    b.slow_step = b.slow >> 5;
    b.change = 1;
  }
  const int32_t level[2] = {level_a, level_b};
  for (int k = 0; k < 2; ++k) {
    int32_t* s = b.ch[k];
    const int32_t l = level[k];
    s[4] = Div(Mul(s[4], 999) + l, 1000);
    if (l <= s[0]) {  // no beat: the peak decays toward the average
      s[0] = Div(Mul(s[0], 998), 1000);
      if (s[0] < s[4]) s[0] = s[4];
    } else if (now() - s[3] > 0) {  // a beat
      if (b.quiet_on && b.mode && b.quiet != (b.slow <= 10)) {  // the RCA's: to the quiet effects, or back to them all
        b.quiet = !b.quiet;
        b.change_to = pick(pick_ctx, b.fast);
        b.last_change = now();
      }
      if (Div(l, s[0]) > 3) b.change = 1;
      s[0] = l;
      s[1] = now() - s[2];
      s[2] = now();
      s[6] = Div(5400000, s[1]);  // beats a minute at 90 kHz
      s[5] = Div(Mul(s[5], 9) + s[6], 10);
      s[3] = now() + 27000;  // 0.3 s
      if (b.lock >> k & 1) {
        if (++s[7] > 3) {
          c.beat_flag = 1;
          if (b.strong++ > 10) {
            b.change = 1;
            b.strong = 0;
          }
        }
      }
    }
    // Locked while the tempo is within 20% of the smoothed one and the peak above the average.
    if (Abs(s[6] - s[5]) < Div(s[5], 5) && s[0] > s[4]) {
      b.lock |= 1u << k;
    } else {
      s[7] = 0;
      b.lock &= ~(1u << k);
    }
  }
  if (b.auto_gain && now() - b.agc_next > 0) {
    if (!b.slow) b.agc_target = 0x2000;
    else b.agc_target = (std::min)(Div(0x4000, b.fast), int32_t(0x2000));
    b.gain = b.gain > b.agc_target ? b.gain / 2 : Mul(b.gain, 3) / 2;
    b.agc_next = now() + 90000;  // 1 s
  }
  if (b.mode == 1 && b.change) {
    b.change_to = pick(pick_ctx, b.fast);
    b.change = 0;
    b.last_change = now();
  }
  if (b.mode && now() - 2700000 - b.last_change > 0) {  // 30 s
    b.change_to = pick(pick_ctx, b.fast);
    b.last_change = now();
  }
  if (c.beat_mode && b.lock && c.beat_flag) c.beat_post |= c.beat_mode;
}

void RunProgram(Control& c, const std::vector<Op>& program, uint8_t* d, size_t n, int stick_x, int stick_y) {
  for (const Op& op : program) {
    const uint32_t w0 = op.w[0], dest = op.w[3];
    const int32_t w1 = int32_t(op.w[1]), w2 = int32_t(op.w[2]);
    const int a = int(w0 >> 8 & 0xFF), cnt = int(w0 >> 16 & 0xFF);
    auto mean = [&](int base) {
      int32_t sum = 0;
      for (int k = a; k < a + cnt; ++k) sum += Audio(c, base + k);
      return Div(sum, cnt);
    };
    auto scale16 = [](int32_t v, int32_t base, int32_t gain) { return base + (Mul(v, gain) >> 16); };
    auto scale14 = [](int32_t v, int32_t base, int32_t gain) { return base + (Mul(v, gain) >> 14); };
    const int32_t env = Audio(c, kAudEnv + a);
    switch (w0 & 0xFF) {
      case 0: Store(d, n, dest, scale16(mean(kAudScaled) >> 7, w1, w2)); break;
      case 1: AddWord(d, n, dest, scale16(mean(kAudSlew) >> 7, w1, w2)); break;
      case 2:
        c.slew_rate = w1;
        c.preset = w2;
        c.beat_cfg = dest;
        break;
      case 3: Store(d, n, dest, scale16(mean(kAudSlew) >> 7, w1, w2)); break;
      case 4: {  // the slew spectrum's mean scaled by its peak
        int32_t sum = 0, peak = 0;
        for (int k = a; k < a + cnt; ++k) {
          const int32_t v = Audio(c, kAudSlew + k);
          sum += v;
          if (v > peak) peak = v;
        }
        const int32_t mean_v = Div(sum, cnt), top = peak >> 16;
        int32_t f = Div(0x7FFFFF, top + 1);
        if (top <= 7) f = Mul(peak >> 19, f);
        Store(d, n, dest, scale16(Mul(f, mean_v) >> 23, w1, w2));
        break;
      }
      case 5: AddWord(d, n, dest, w1); break;
      case 6: AddWord(d, n, dest, scale14(env, w1, w2)); break;
      case 7: Store(d, n, dest, scale14(env, w1, w2)); break;
      case 8: Store(d, n, dest, scale14(Audio(c, kAudLevel + a), w1, w2)); break;
      case 9: AddStore(d, n, dest, w1); break;
      case 10: {  // the stick: bit 16 Y (else X), 18 abs, 19 negate; bit 17 set = w2 + v, else added
        int32_t s = (w0 & 0x10000) ? stick_y : stick_x;
        if (w0 & 0x40000) s = Abs(s);
        if (w0 & 0x80000) s = -s;
        const int32_t v = Mul(w1, s) >> 6;
        if (w0 & 0x20000) Store(d, n, dest, w2 + v);
        else AddStore(d, n, dest, v);
        break;
      }
      case 11:  // on a beat channel's pulse
        if (env & 0x30000) Store(d, n, dest, scale14(env & 0xFFFF, w1, w2));
        break;
      case 12: Store(d, n, dest, (env & 0x30000) ? scale14(env & 0xFFFF, w1, w2) : w1); break;
      default: break;
    }
  }
}

void ControllerTick(Control& c, const std::vector<Op>& program, uint8_t* desc, size_t desc_bytes, int stick_x,
                    int stick_y, const uint32_t clock[2]) {
  if (Abs(stick_x) <= 0x13) stick_x = 0;
  if (Abs(stick_y) <= 0x13) stick_y = 0;
  Analyse(c, clock);
  c.beat_post = 0;
  c.beat_flag = 0;
  RunProgram(c, program, desc, desc_bytes, stick_x, stick_y);
}

}  // namespace vlm2
