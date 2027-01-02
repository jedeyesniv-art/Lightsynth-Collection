// VLM-2 native: the frame loop (see vlm2_engine.h).
#include "vlm2_engine.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "vlm2_kernel.h"
#include "vlm2_state.h"

namespace vlm2 {

namespace {
void PutBe(uint8_t* p, uint32_t v) {
  p[0] = uint8_t(v >> 24); p[1] = uint8_t(v >> 16); p[2] = uint8_t(v >> 8); p[3] = uint8_t(v);
}
constexpr uint32_t kTicksPerField = 1500;  // the PE clock (90 kHz) at 60 fields a second
}  // namespace

bool Engine::Load(const std::filesystem::path& firmware, std::string& err, bool half) {
  Firmware fw;
  if (!LoadFirmware(firmware, fw, err)) return false;
  if (!ParseBank(fw.bank, bank_, err)) return false;
  // A slip in the 2002 bank: effects 6 and 7 got the wave's record put in, and six of their program's ops (the
  // figure's phases) still point where the figure was: words 4-9 of the record before it. On by one record.
  if (fw.newer)
    for (size_t e = 6; e <= 7 && e < bank_.effects.size(); ++e)
      for (Op& op : bank_.effects[e].program)
        if (op.w[3] >= 0x10044 && op.w[3] <= 0x10049) op.w[3] += 16;

  work_ = fw.bank;
  // The geometry VLMTick ($805D7F40) writes into the bank header at run time (as recorded, every effect): rows per
  // band, the drawn area (175 x 119: the last column and row are left alone), the view's centre, the window's
  // second half (only its being non-zero matters here: the kernel takes window_be_).
  // As its geometry routine works it out from the zoom (16.16): the N501 asks for 2 (176 x 120), the RCA's VLMInit is
  // given 1 ($805DDDC0: 352 x 240) - each with 1 added.
  const uint32_t zoom = fw.newer && !half ? 0x10001 : 0x20001;
  const uint32_t scale = (0x10000000u / zoom << 4) - 1;   // record units (360 x 240) to pixels
  view_w_ = int(352 * 0x10000 / (zoom & ~1u));
  view_h_ = int(240 * 0x10000 / (zoom & ~1u));
  PutBe(&work_[0x20], 0xF0 * scale & 0xFFFF0000);
  PutBe(&work_[0x30], 0x160 * scale & 0xFFFF0000);
  PutBe(&work_[0x34], 0xF0 * scale & 0xFFFF0000);
  PutBe(&work_[0x3C], scale << 16 | scale);
  PutBe(&work_[0x40], (zoom << 8 & 0xFFFF0000) | (zoom >> 8 & 0xFFFF));
  PutBe(&work_[0x44], 0x8001FBA0);
  shape_off_.clear();
  llama_recs_.clear();
  if (fw.newer) AddShapes();
  pristine_ = work_;
  ctl_ = Control{};
  ctl_.bands = fw.bands;
  beat_ = BeatState{};
  ctx_ = Ctx{};
  ctx_.newer = fw.newer;
  ctx_.bank = work_.data();
  ctx_.bank_size = work_.size();
  for (auto& f : fb_) {  // black: Y 0x10, Cr / Cb 0x80
    f.assign(size_t(kFbW) * kFbH * 4, 0);
    for (size_t i = 0; i < f.size(); i += 4) { f[i] = 0x10; f[i + 1] = 0x80; f[i + 2] = 0x80; }
  }
  small_old_ = false;
  field_ = frame_ = since_ = 0;
  newer_ = fw.newer;
  shown_ = 0;
  UseShape(shape_ ? shape_ : 1);
  SetEffect(effect_ < EffectCount() ? effect_ : 0);
  return true;
}

// The bank's other shapes, put after it: the lines alone (the effect's colours, as the llama is drawn), the llama's
// size and centre. A stream: points (x << 16 | y), 0x8000xxxx ops - 1 the end, 2 pen up, the rest colours.
void Engine::AddShapes() {
  const uint32_t count = Be32(&work_[0x0C]), list = Be32(&work_[0x1C]);
  constexpr uint32_t kLlama = 1;
  if (count != 20 || list + count * 4 > work_.size()) return;
  struct Box { int x0 = 999, x1 = -999, y0 = 999, y1 = -999; };
  auto read = [&](uint32_t off, std::vector<uint32_t>& out, Box& box) {
    for (uint32_t o = off; o + 8 <= work_.size() && out.size() < 1000; o += 4) {
      const uint32_t w = Be32(&work_[o]);
      if (w >> 16 != 0x8000) {
        const int x = int16_t(w >> 16), y = int16_t(w);
        box = {(std::min)(box.x0, x), (std::max)(box.x1, x), (std::min)(box.y0, y), (std::max)(box.y1, y)};
        out.push_back(w);
        continue;
      }
      const uint32_t op = w & 15;
      if (op == 0 || op == 3 || op == 5 || op == 6 || op == 9) o += 4;   // (a word of its own)
      else if (op == 4) o += 8;
      else if (op == 2) out.push_back(w);
      else if (op == 1 || op > 9) break;
    }
  };
  Box llama;
  std::vector<uint32_t> ignored;
  const uint32_t llama_off = Be32(&work_[list + kLlama * 4]);
  read(llama_off, ignored, llama);
  auto side = [](const Box& b) { return (std::max)((std::max)(b.x1 - b.x0, b.y1 - b.y0), 1); };
  for (uint32_t i = 0; i < count; ++i) {
    std::vector<uint32_t> s;
    Box b;
    const uint32_t off = Be32(&work_[list + i * 4]);
    if (i <= 2) { shape_off_.push_back(llama_off); continue; }   // (all three the llama)
    read(off, s, b);
    const double k = double(side(llama)) / side(b);
    auto fit = [&](int v, int lo, int hi, int to_lo, int to_hi) {
      return int(std::lround((v - (lo + hi) * 0.5) * k + (to_lo + to_hi) * 0.5));
    };
    shape_off_.push_back(uint32_t(work_.size()));
    s.push_back(0x80000001u);
    s.push_back(0x80000001u);
    for (uint32_t w : s) {
      if (w >> 16 != 0x8000)
        w = uint32_t(fit(int16_t(w >> 16), b.x0, b.x1, llama.x0, llama.x1)) << 16 |
            (uint32_t(fit(int16_t(w), b.y0, b.y1, llama.y0, llama.y1)) & 0xFFFF);
      work_.resize(work_.size() + 4);
      PutBe(&work_[work_.size() - 4], w);
    }
  }
  for (const auto& fx : bank_.effects)
    for (uint32_t o = fx.desc_off; o + 64 <= work_.size() && Be32(&work_[o + 60]) != 0x800000FF; o += 64)
      if ((Be32(&work_[o + 60]) & 0xFF) == 6 && Be32(&work_[o + 28]) == llama_off) llama_recs_.push_back(o + 28);
}

void Engine::UseShape(int shape) {
  if (size_t(shape) >= shape_off_.size()) return;
  for (uint32_t o : llama_recs_) {
    PutBe(&work_[o], shape_off_[size_t(shape)]);
    PutBe(&pristine_[o], shape_off_[size_t(shape)]);
  }
}

void Engine::SetShape(int shape) {
  if (shape == shape_) return;
  shape_ = shape;
  if (shape) UseShape(shape);
  else RandomShape();
}

void Engine::RandomShape() {   // the llama or 4 - 19 (3 is 4 again)
  shape_rng_ = shape_rng_ * 1103515245u + 12345u;
  const int r = int((shape_rng_ >> 16) % 17);
  UseShape(r ? r + 3 : 1);
}

void Engine::SetEffect(int e) {
  if (shape_ == 0 && HasShapes()) RandomShape();
  if (bank_.effects.empty()) return;
  effect_ = std::clamp(e, 0, EffectCount() - 1);
  // a fresh descriptor (the program animates the working copy from the stored one)
  const auto& fx = bank_.effects[size_t(effect_)];
  for (uint32_t o = fx.desc_off; o + 64 <= work_.size(); o += 64) {
    memcpy(&work_[o], &pristine_[o], 64);
    if (Be32(&pristine_[o + 60]) == 0x800000FF) break;
  }
}

bool Engine::Field() {
  const int per_field = std::clamp(rate / 60, 128, 2048);
  feed_.Step(per_field, last_);
  ++field_;
  ++since_;
  const uint32_t now = field_ * kTicksPerField;
  struct Pick { uint32_t* rng; const Engine* e; } pick{&rng_, this};
  VlmBeat(
      ctl_, beat_, last_.level_a, last_.level_b, last_.total, [](void* t) { return *static_cast<uint32_t*>(t); },
      const_cast<uint32_t*>(&now),
      [](void* p, int32_t n) {
        uint32_t& r = *static_cast<Pick*>(p)->rng;
        r ^= r << 13; r ^= r >> 17; r ^= r << 5;
        const Engine& eng = *static_cast<Pick*>(p)->e;
        if (eng.beat_.quiet) {   // (ambient, not fast)
          std::vector<int> list;
          for (int i = 0; i < eng.EffectCount(); ++i)
            if ((eng.bank_.effects[size_t(i)].flags & 5) == 4) list.push_back(i);
          if (!list.empty()) return int32_t(list[r % list.size()]);
        }
        return n > 0 ? int32_t(r % uint32_t(n)) : 0;
      },
      &pick);
  if (beat_.gain < 4) beat_.gain = 4;
  if (beat_.change_to >= 0) {
    SetEffect(beat_.change_to);
    beat_.change_to = -1;
  }
  hd_fresh_ = false;
  const int fields = newer_ ? frame_fields_ : 3;
  if (since_ < uint32_t(fields)) {
    // between frames: the HD previews on the way, then the frame itself
    if (hd_ && hd_steps_ > 1 && !list_.cmds.empty()) {
      for (HdRenderer* r : {hd_, mirror_}) {
        if (!r) continue;
        if (phase_ < fields) r->Preview(prev_list_, list_, double(phase_) / fields);
        else r->Render(list_);
      }
      ++phase_;
      hd_fresh_ = true;
    }
    return false;
  }

  since_ = 0;

  // VLMTick: the controller on the last tick's samples, then the new window in
  const auto& fx = bank_.effects[size_t(effect_)];
  size_t desc_bytes = 0;
  for (uint32_t o = fx.desc_off; o + 64 <= work_.size(); o += 64) {
    desc_bytes += 64;
    if (Be32(&work_[o + 60]) == 0x800000FF) break;
  }
  const uint32_t clocks[2] = {now, now};
  ControllerTick(ctl_, fx.program, &work_[fx.desc_off], desc_bytes, stick_x_, stick_y_, clocks);
  for (int i = 0; i < 128; ++i) {
    const int32_t raw = last_.window[i];
    ctl_.audio[kAudRaw + i] = raw;
    const int64_t s = int64_t(raw) * beat_.gain;
    ctl_.audio[kAudScaled + i] = int32_t(s / 8);  // C division (truncating), as the PE
  }
  for (int i = 0; i < 512; ++i) PutBe(&audio_be_[i * 4], uint32_t(ctl_.audio[i]));
  for (int i = 0; i < 128; ++i) PutBe(&window_be_[i * 4], uint32_t(last_.window[128 + i]));
  if (!ctx_.quiet) memcpy(ctx_.wave, window_be_, sizeof ctx_.wave);   // (the wave comes in over the last of the music)

  frame_ = (frame_ + 1) & 0x7FFF;
  const int dst = (shown_ + 1) % 3;
  KernelJob job;
  job.effect = uint32_t(effect_);
  job.frame = frame_;
  job.audio = audio_be_;
  job.window_hi = window_be_;
  job.src = Frame{fb_[shown_].data(), kFbW, view_h_};
  job.dst = Frame{fb_[dst].data(), kFbW, view_h_};
  std::swap(prev_list_, list_);  // previews go from the last frame's commands to these
  list_.Clear();
  ctx_.hd = hd_ ? &list_ : nullptr;
  ctx_.pixels = small_ || !hd_;
  small_old_ = !ctx_.pixels;
  RunJob(ctx_, job);
  ctx_.hd = nullptr;
  if (hd_) {
    phase_ = 2;
    for (HdRenderer* r : {hd_, mirror_}) {
      if (!r) continue;
      if (hd_steps_ > 1) r->Preview(prev_list_, list_, 1.0 / fields);  // the frame itself a field or two on
      else r->Render(list_);
    }
    hd_fresh_ = true;
  }
  shown_ = dst;
  return true;
}

void Engine::CatchUp() {
  if (small_old_ && hd_) hd_->Small(fb_[shown_].data(), kFbW);
  small_old_ = false;
}

void Engine::PictureRgb(uint8_t* rgb, const Tone& tone) const {
  const uint8_t* p = Picture();
  auto cl = [](double v) { return v < 0 ? 0.0 : v > 1 ? 1.0 : v; };
  for (int y = 0; y < view_h_; ++y)
    for (int x = 0; x < view_w_; ++x) {
      const uint8_t* s = &p[(y * kFbW + x) * 4];
      const double Y = cl((s[0] - 16) / 219.0), cr = cl((s[1] - 16) / 224.0) - 0.5, cb = cl((s[2] - 16) / 224.0) - 0.5;
      const double c[3] = {Y + 1.402 * cr, Y - 0.34413 * cb - 0.714136 * cr, Y + 1.772 * cb};
      float t[3] = {float(cl(c[0])), float(cl(c[1])), float(cl(c[2]))};
      if (!tone.Plain()) tone.Apply(t, float(Y), (x + 0.5f) / view_w_, (y + 0.5f) / view_h_);
      for (int i = 0; i < 3; ++i)
        rgb[(y * view_w_ + x) * 3 + i] = uint8_t(std::lround(cl(tone.Plain() ? c[i] : t[i]) * 255.0));
    }
}

}  // namespace vlm2
