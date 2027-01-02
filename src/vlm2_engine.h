// VLM-2 native: the whole frame loop - music in, pixels out. Ties the field feed (vlm2_feed), VLMBeat and the
// controller (vlm2_control) and the renderer's kernel (vlm2_kernel) together the way the PE's VLMTick does:
//  - every video field (60 Hz): the feed's window + levels, VlmBeat (the AGC's gain floored at 4, as the runner);
//  - every 3rd field (a 20 Hz frame, as the N501): ControllerTick on the working bank's descriptor (it analyses the
//    samples the last tick copied), then the copy ($805D80B6: +0x200 = window[0..127] raw, +0x000 = raw * gain / 8),
//    the frame number, three framebuffers in turn, and the job.
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "vlm2_bank.h"
#include "vlm2_control.h"
#include "vlm2_feed.h"
#include "vlm2_firmware.h"
#include "vlm2_hd.h"
#include "vlm2_render.h"

namespace vlm2 {

class Engine {
 public:
  // `half`: the RCA's firmware too at the N501's 176 x 120 (it runs at 352 x 240).
  bool Load(const std::filesystem::path& firmware, std::string& err, bool half = false);
  // What it draws: 176 x 120 (the N501), 352 x 240 (the RCA).
  int ViewW() const { return view_w_; }
  int ViewH() const { return view_h_; }
  int EffectCount() const { return int(bank_.effects.size()); }
  int Effect() const { return effect_; }
  void SetEffect(int e);
  void SetAutoChange(int mode) {
    if (mode && !beat_.mode) {   // (let go of: not at once for what was wanted meanwhile)
      beat_.change = 0;
      beat_.last_change = int32_t(field_ * 1500);
    }
    beat_.mode = mode;
  }
  // The auto change, as the RCA's: while the music is quiet, only effects marked ambient and not fast.
  void SetQuietPicks(bool on) {
    beat_.quiet_on = on;
    if (!on) beat_.quiet = false;
  }
  bool Quiet() const { return beat_.quiet; }
  int SlowLevel() const { return beat_.slow; }
  // The shape the ten llama effects draw (67, 94 - 99, 147, 148, 151): a number in the RCA's list of 20, 1 = the
  // llama, 0 = one at random with each effect. The RCA has the others but never draws them; the N501 has none.
  bool HasShapes() const { return !shape_off_.empty(); }
  void SetShape(int shape);
  void SeedShapes(uint32_t seed) { shape_rng_ = seed; }
  void SetStick(int x, int y) { stick_x_ = x; stick_y_ = y; }  // -128..127
  // Beat detection (parameter 5, the player's RAQ): 0 off, 1 RAQ 1 (channel A), 2 RAQ 2 (B, VLMInit's default)
  void SetBeatMode(int m) { ctl_.beat_mode = uint32_t(m & 3); }
  // Nothing playing: the 2002 firmware's effects 0-9 show the wave they make themselves.
  void SetNearest(bool on) { ctx_.nearest = on; }   // (the HD renderer has its own)
  void SetSilent(bool on) { ctx_.quiet = on; }
  // The RCA's: 2 or 3 fields a frame, 30 or 20 a second (its parameter 10; it starts at 3). The N501: always 3.
  void SetFrameFields(int n) { frame_fields_ = n == 2 ? 2 : 3; }
  bool Newer() const { return newer_; }
  int BeatMode() const { return int(ctl_.beat_mode); }

  // Music as it arrives: 16-bit stereo interleaved at `rate` (the feed takes rate / 60 frames a field).
  void Push(const int16_t* lr, size_t frames) { feed_.Push(lr, frames); }
  // One video field; returns true when it finished a frame (Picture() is new).
  bool Field();
  // An HD renderer to draw each frame too (null: none). `steps` 1: one HD picture per N501 frame (20 a second);
  // 3: one every field (60 a second) - previews a third and two thirds of the way to each frame
  // (HdRenderer::Preview), then the frame itself, two fields after the N501 would show it. HdFresh(): Field() made a
  // new HD picture.
  void SetHd(HdRenderer* r, int steps = 1) {
    if (r != hd_) CatchUp();
    hd_ = r;
    if (r) r->SetView(view_w_, view_h_);
    hd_steps_ = steps == 3 ? 3 : 1;
  }
  // Tests: a second HD renderer given the same calls (vlm2test --gpu: the GPU's against the CPU's).
  void SetHdMirror(HdRenderer* r) {
    mirror_ = r;
    if (r) r->SetView(view_w_, view_h_);
  }
  bool HdFresh() const { return hd_fresh_; }
  // The player's own picture beside the HD one, pixel by pixel: on unless told otherwise. The HD commands are the same
  // without it, so off, frames with an HD renderer set leave it out and Picture() stays as it was; on again (or the HD
  // renderer taken away) it goes on from the newest HD frame.
  void SetSmallPicture(bool on) {
    if (on) CatchUp();
    small_ = on;
  }
  int HdSteps() const { return hd_steps_; }
  const HdList& Commands() const { return list_; }  // the last frame's, when an HD renderer is set

  // The newest finished frame: ViewW() x ViewH(), 32bpp YCrCb words (bytes Y Cr Cb -), kFbW pixels a row.
  const uint8_t* Picture() const { return fb_[shown_].data(); }
  // ... as RGB, top-down, 3 bytes a pixel.
  void PictureRgb(uint8_t* rgb, const Tone& tone = {}) const;

  int rate = 48000;
  // Tests: the PE's audio buffer as the last job got it, and the gain.
  const int32_t* Audio() const { return ctl_.audio; }
  int32_t Gain() const { return beat_.gain; }

 private:
  Bank bank_;
  std::vector<uint8_t> pristine_;  // the bank as loaded (descriptors before any program ran)
  std::vector<uint8_t> work_;      // the working bank (descriptors, textures, shape streams: state)
  Control ctl_;
  BeatState beat_;
  Feed feed_;
  Feed::Field last_{};
  Ctx ctx_;
  HdRenderer* hd_ = nullptr;
  HdRenderer* mirror_ = nullptr;
  HdList list_, prev_list_;
  int hd_steps_ = 1, phase_ = 0;
  bool hd_fresh_ = false;
  bool small_ = true, small_old_ = false;   // (old: the last frame was drawn without it)
  void CatchUp();
  std::vector<uint8_t> fb_[3];
  int view_w_ = 176, view_h_ = 120;
  void AddShapes();
  void UseShape(int shape);
  void RandomShape();
  std::vector<uint32_t> shape_off_;    // each shape's stream in the bank, made the llama's size
  std::vector<uint32_t> llama_recs_;   // the records that draw the llama
  int shape_ = 1;
  uint32_t shape_rng_ = 1;
  int shown_ = 0, effect_ = 0, stick_x_ = 0, stick_y_ = 0;
  int frame_fields_ = 3;
  bool newer_ = false;
  uint32_t since_ = 0;   // fields since the last frame
  uint32_t field_ = 0, frame_ = 0, rng_ = 0x2545F491;
  uint8_t audio_be_[0x800] = {}, window_be_[0x200] = {};
};

}  // namespace vlm2
