// vlm2test: checks for the native VLM-2 (src/vlm2_*).
//   vlm2test --firmware=<nuon.zip | NUON.CD | flash dump> --list
//     the firmware's version and the bank as vlmdump.py prints its effect / record headers (to diff against it)
//   vlm2test --pairs=<dir of vlm2rec --state files>
//     renderer tests: each consecutive pair (state N -> the frame finished in state N+1). Checks the chain (N's
//     target = N+1's finished buffer; the other buffers untouched) and scores a renderer against the real frames
//     over the 176x120 view: exact pixels, mean |difference| per channel. Renderer for now: "previous frame" (the
//     baseline the real routines improve on).
//   vlm2test --records=<dir> [--routine=N] [--firmware=]: each record of our routines against the dumps (see Records)
//   vlm2test --chain=<dir> [--out=<dir>]: whole frames by our renderer alone, against the N501's (see Chain)
//   vlm2test --mpe3=<dir> --firmware=: the controller against vlm2rec --mpe3 dumps (see Mpe3)
//   vlm2test --vbeat=<vbeat.bin>: VLMBeat against vlm2rec --vbeat (see Vbeat)
//   vlm2test --feed=<vbeat dir> --music=<file>: the field feed against the runner's (see FeedTest)
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>

#include "vlm2_bank.h"
#include "vlm2_control.h"
#include "vlm2_engine.h"
#include "vlm2_feed.h"
#include "vlm2_kernel.h"
#include "miniaudio.h"
#include "vlm2_firmware.h"
#include "vlm2_render.h"
#include "vlm2_state.h"

namespace fs = std::filesystem;

static int Pairs(const fs::path& dir) {
  std::vector<fs::path> files;
  for (auto& e : fs::directory_iterator(dir))
    if (e.path().extension() == ".vst") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  std::vector<vlm2::State> st(files.size());
  for (size_t i = 0; i < files.size(); ++i)
    if (!vlm2::LoadState(files[i], st[i])) {
      fprintf(stderr, "can't read %s\n", files[i].filename().string().c_str());
      return 1;
    }
  int pairs = 0, chain_bad = 0;
  double exact_sum = 0, diff_sum = 0;
  auto next = [](const vlm2::State& x, const vlm2::State& y) {
    return y.pe_frame == ((x.pe_frame + 1) & 0x7FFF) && x.effect == y.effect;
  };
  // The renderer starts a job as soon as VLMTick sends it, so a state's own copy of its target buffer may already be
  // part drawn: the target's contents before the job are the frame finished three frames earlier (three buffers in
  // turn), i.e. state N-2's finished frame. Pairs need N-2, N-1 (unused), N and N+1.
  for (size_t i = 2; i + 1 < st.size(); ++i) {
    const vlm2::State &c = st[i - 2], &a = st[i], &b = st[i + 1];
    if (!next(st[i - 2], st[i - 1]) || !next(st[i - 1], a) || !next(a, b)) continue;  // not consecutive
    const int target = a.IndexOf(a.packet[0]), source = a.IndexOf(a.fb_finished);
    const bool ok = target == b.IndexOf(b.fb_finished) && a.fbs[size_t(source)] == b.fbs[size_t(source)] &&
                    c.IndexOf(c.fb_finished) == target;
    if (!ok) { ++chain_bad; continue; }
    const std::vector<uint8_t>& before = c.Finished();  // the target's contents when the job starts
    (void)before;
    // the renderer under test: previous frame (source) as the new frame
    const std::vector<uint8_t>& want = b.Finished();
    const std::vector<uint8_t>& got = a.fbs[size_t(source)];
    long exact = 0;
    double diff = 0;
    for (int y = 0; y < vlm2::kViewH; ++y)
      for (int x = 0; x < vlm2::kViewW; ++x) {
        const uint8_t* p = &want[(y * vlm2::kFbW + x) * 4];
        const uint8_t* q = &got[(y * vlm2::kFbW + x) * 4];
        if (p[0] == q[0] && p[1] == q[1] && p[2] == q[2]) ++exact;
        diff += abs(p[0] - q[0]) + abs(p[1] - q[1]) + abs(p[2] - q[2]);
      }
    const double n = double(vlm2::kViewW) * vlm2::kViewH;
    exact_sum += exact / n;
    diff_sum += diff / (n * 3);
    ++pairs;
  }
  printf("%d pairs (%d broke the chain): exact pixels %.1f%%, mean |diff| %.2f\n", pairs, chain_bad,
         pairs ? 100 * exact_sum / pairs : 0.0, pairs ? diff_sum / pairs : 0.0);
  return chain_bad ? 1 : 0;
}

// --records: vlm2rec --records dumps (r<frame>_<k>.rec: the target after k records of that frame's job, MPE2's local
// memory with it). Each record of the routines we have is run on dump k-1 (+ the previous frame's last dump as the
// source) and compared with dump k over the 176x120 view.
struct Rec {
  uint32_t frame = 0, k = 0, tag = 0, target = 0;
  std::vector<uint8_t> px;  // 360 x 120 x 4
  vlm2::Local local;
  std::vector<uint8_t> bank;  // version 2: the bank as it was (empty: take the firmware's)
};

static bool LoadRec(const fs::path& p, Rec& r) {
  FILE* f = _wfopen(p.c_str(), L"rb");
  if (!f) return false;
  uint32_t h[6];
  r.px.resize(360 * 120 * 4);
  const bool ok = fread(h, 4, 6, f) == 6 && h[0] == 0x43523256 && fread(r.px.data(), 1, r.px.size(), f) == r.px.size() &&
                  fread(r.local.b, 1, sizeof r.local.b, f) == sizeof r.local.b;
  uint32_t n = 0;
  if (ok && h[1] >= 2 && fread(&n, 4, 1, f) == 1 && n <= (1u << 20)) {
    r.bank.resize(n);
    if (fread(r.bank.data(), 1, n, f) != n) r.bank.clear();
  }
  fclose(f);
  r.frame = h[2]; r.k = h[3]; r.tag = h[4]; r.target = h[5];
  return ok;
}

// Local memory from here on is the palette (routine 9 writes it, others read it); below: the bank header's copy.
constexpr size_t kPalette = 0x48;

// The record as it came (some routines change their local copy, e.g. 8.4's phases, 1.3's bars): from the descriptor
// in the bank before it ran ($20100198 = its offset; record k-1 at + 64 (k-1)), when the tag there matches.
static void AsItCame(vlm2::Ctx& ctx, const Rec& before, uint32_t k) {
  const size_t at = size_t(ctx.m.U32(0x20100198)) + 64 * size_t(k - 1);
  if (at + 64 <= before.bank.size() && memcmp(&before.bank[at + 0x3C], &ctx.m.b[0xBC], 4) == 0)
    memcpy(&ctx.m.b[0x80], &before.bank[at], 64);
}

// One record by our renderer; false = not ours yet. (Routine 9 needs its header area seeded: the callers do it.)
static bool Run(vlm2::Ctx& ctx, int routine, int variant, const vlm2::Frame& s, const vlm2::Frame& d) {
  if (routine == 5) vlm2::Feedback(ctx, s, d);
  else if (routine == 1 && variant >= 1 && variant <= 3) vlm2::Layer(ctx, s, d);
  else if (routine == 6) vlm2::Object(ctx, d);
  else if (routine == 7) vlm2::Rays(ctx);
  else if (routine == 8) vlm2::Figure(ctx);
  else if (routine == 10) vlm2::FigureDots(ctx, d);
  else if (routine == 2 && (variant == 2 || variant == 3)) vlm2::Shade(ctx, d);
  else if (routine == 9) vlm2::Oscillators(ctx);
  else if (routine == 3) vlm2::Warp(ctx, s, d);
  else if (routine == 4) vlm2::Discs(ctx, d);
  else if (routine == 0) {}  // the marker: no code
  else return false;
  return true;
}

// --chain=<records dir> [--out=<dir>]: whole frames on our own: three frame buffers in turn (a job's target holds the
// frame finished three jobs before) and our own bank, carried from frame to frame; from the recording only each
// record's inputs (MPE2's local memory: the record as MPE3 animated it, the audio blocks). The first frames start
// from the recording's buffers. Each frame is compared with the N501's; --out writes both views (176 x 120 YCrCb,
// 4 bytes a pixel) as <frame>_ours.ycc / <frame>_n501.ycc.
static int Chain(const fs::path& dir, const fs::path& out) {
  std::map<uint32_t, std::map<uint32_t, fs::path>> files;
  for (auto& e : fs::directory_iterator(dir)) {
    unsigned f = 0, k = 0;
    if (e.path().extension() == ".rec" && sscanf(e.path().filename().string().c_str(), "r%u_%u.rec", &f, &k) == 2)
      files[f][k] = e.path();
  }
  if (!out.empty()) fs::create_directories(out);
  std::map<uint32_t, std::vector<uint8_t>> ours;  // finished frames
  std::vector<uint8_t> bank;
  int frames = 0, exact_frames = 0;
  long wrong_px = 0;
  // carried from record to record: the palette area (the colour oscillators' output) and the pixel mode
  uint8_t carry_palette[0x80 - kPalette] = {};
  bool have_carry = false, chnorm = true;
  for (auto& [f, ks] : files) {
    if (!ks.count(0) || ks.size() < 2) continue;
    Rec r0;
    if (!LoadRec(ks.at(0), r0)) return 1;
    std::vector<uint8_t> src;
    if (auto p = ours.find((f - 1) & 0x7FFF); p != ours.end()) src = p->second;
    else if (auto q = files.find((f - 1) & 0x7FFF); q != files.end() && !q->second.empty()) {
      Rec last;
      if (!LoadRec(q->second.rbegin()->second, last)) return 1;
      src = last.px;
    } else continue;
    std::vector<uint8_t> px = r0.px;
    if (auto p = ours.find((f - 3) & 0x7FFF); p != ours.end()) px = p->second;
    if (bank.empty()) bank = r0.bank;
    if (bank.empty()) { fprintf(stderr, "chain: needs version 2 dumps (with the bank)\n"); return 1; }
    if (!have_carry) memcpy(carry_palette, &r0.local.b[kPalette], sizeof carry_palette);  // the first frame's
    have_carry = true;
    Rec want, before = r0;
    bool ok = true;
    for (auto& [k, path] : ks) {
      if (k == 0) continue;
      Rec r;
      if (!LoadRec(path, r)) return 1;
      const int routine = int(r.tag & 0xFF), variant = int(r.tag >> 8 & 0xFF);
      vlm2::Ctx ctx;
      ctx.m = r.local;
      AsItCame(ctx, before, k);
      memcpy(&ctx.m.b[kPalette], carry_palette, sizeof carry_palette);
      ctx.chnorm = chnorm;
      ctx.bank = bank.data();
      ctx.bank_size = bank.size();
      const vlm2::Frame s{src.data(), 360}, d{px.data(), 360};
      if (!Run(ctx, routine, variant, s, d)) {
        printf("frame %u: record %u is %d.%d - not ours yet\n", f, k - 1, routine, variant);
        ok = false;
      }
      memcpy(carry_palette, &ctx.m.b[kPalette], sizeof carry_palette);
      chnorm = ctx.chnorm;
      if (k == ks.rbegin()->first) want = std::move(r);
      else before = std::move(r);
    }
    if (!ok) return 1;
    long wrong = 0;
    for (int y = 0; y < vlm2::kViewH; ++y)
      for (int x = 0; x < vlm2::kViewW; ++x)
        if (memcmp(&px[(y * 360 + x) * 4], &want.px[(y * 360 + x) * 4], 3)) ++wrong;
    ++frames;
    exact_frames += wrong == 0;
    wrong_px += wrong;
    if (!out.empty()) {
      auto save = [&](const std::vector<uint8_t>& p, const char* who) {
        char name[64];
        snprintf(name, sizeof name, "%05u_%s.ycc", f, who);
        if (FILE* fp = _wfopen((out / name).c_str(), L"wb")) {
          for (int y = 0; y < vlm2::kViewH; ++y) fwrite(&p[y * 360 * 4], 4, vlm2::kViewW, fp);
          fclose(fp);
        }
      };
      save(px, "ours");
      save(want.px, "n501");
    }
    ours[f] = std::move(px);
    ours.erase((f - 4) & 0x7FFF);
  }
  printf("chain: %d frames drawn by our renderer alone, %d identical to the N501's, %ld wrong pixels in all\n", frames,
         exact_frames, wrong_px);
  return frames && exact_frames == frames ? 0 : 1;
}

// --native=<records dir (vlm2rec --records: .rec dumps + .vst states, version 2)>: whole frames by the kernel model
// (src/vlm2_kernel) on our own local memory and bank, carried from frame to frame; from the recording only the
// first frame's local memory / bank / buffers (a start), each frame's audio buffer + window (.vst) and the descriptor
// as MPE3 left it (in the frame's first dump's bank). Compared with the N501's frames; at the first frame that
// differs, our local memory against the dump's.
static int Native(const fs::path& dir) {
  std::map<uint32_t, std::map<uint32_t, fs::path>> files;
  std::map<uint32_t, vlm2::State> states;  // by the frame number the job carried
  for (auto& e : fs::directory_iterator(dir)) {
    unsigned f = 0, k = 0;
    if (e.path().extension() == ".rec" && sscanf(e.path().filename().string().c_str(), "r%u_%u.rec", &f, &k) == 2)
      files[f][k] = e.path();
    if (e.path().extension() == ".vst") {
      vlm2::State s;
      if (vlm2::LoadState(e.path(), s) && !s.window.empty()) states[s.packet[3] >> 16] = std::move(s);
    }
  }
  if (states.empty()) { fprintf(stderr, "native: needs version 2 .vst states (vlm2rec --records)\n"); return 1; }
  vlm2::Ctx ctx;
  std::vector<uint8_t> bank;
  std::map<uint32_t, std::vector<uint8_t>> ours;
  int frames = 0, exact = 0, shown = 0;
  bool started = false;
  for (auto& [f, ks] : files) {
    if (!ks.count(0) || ks.size() < 2) continue;
    auto st = states.find(f);
    if (st == states.end()) continue;
    Rec r0, last;
    if (!LoadRec(ks.at(0), r0) || !LoadRec(ks.rbegin()->second, last)) return 1;
    if (r0.bank.empty()) { fprintf(stderr, "native: needs version 2 dumps (with the bank)\n"); return 1; }
    std::vector<uint8_t> src;
    if (auto p = ours.find((f - 1) & 0x7FFF); p != ours.end()) src = p->second;
    else if (auto q = files.find((f - 1) & 0x7FFF); q != files.end() && !q->second.empty()) {
      Rec prev;
      if (!LoadRec(q->second.rbegin()->second, prev)) return 1;
      src = prev.px;
    } else continue;
    std::vector<uint8_t> px = r0.px;
    if (auto p = ours.find((f - 3) & 0x7FFF); p != ours.end()) px = p->second;
    if (!started) {
      ctx.m = r0.local;
      bank = r0.bank;
      started = true;
    }
    // the descriptor as MPE3 animated it this frame
    const uint32_t effect = r0.local.U32(0x20100188) & 0xFFFF;
    const uint32_t et = vlm2::Be32(&bank[0x14]), desc = vlm2::Be32(&bank[et + effect * 16]);
    for (uint32_t o = desc; o + 64 <= r0.bank.size(); o += 64) {
      memcpy(&bank[o], &r0.bank[o], 64);
      if (vlm2::Be32(&r0.bank[o + 60]) == 0x800000FF) break;
    }
    ctx.bank = bank.data();
    ctx.bank_size = bank.size();
    vlm2::KernelJob job;
    job.effect = effect;
    job.frame = f;
    job.audio = st->second.audio.data();
    job.window_hi = st->second.window.data() + 0x200;
    job.src = vlm2::Frame{src.data(), 360};
    job.dst = vlm2::Frame{px.data(), 360};
    // a frame the recording cut off (fewer dumps than records + 1) can't be compared
    uint32_t nrec = 0;
    for (uint32_t o = desc; o + 64 <= bank.size() && vlm2::Be32(&bank[o + 60]) != 0x800000FF; o += 64) ++nrec;
    if (ks.size() < nrec + 1) continue;
    struct Probe {
      const std::map<uint32_t, fs::path>* ks;
      vlm2::Ctx* ctx;
      const std::vector<uint8_t>* px;
      int first_bad = -1;
    } probe{&ks, &ctx, &px};
    job.user = &probe;
    job.after = [](void* u, int k, uint32_t tag) {
      auto* p = static_cast<Probe*>(u);
      if (p->first_bad >= 0 || !p->ks->count(uint32_t(k + 1))) return;
      Rec r;
      if (!LoadRec(p->ks->at(uint32_t(k + 1)), r)) return;
      long wrong = 0;
      for (int y = 0; y < vlm2::kViewH; ++y)
        for (int x = 0; x < vlm2::kViewW; ++x)
          if (memcmp(&(*p->px)[(y * 360 + x) * 4], &r.px[(y * 360 + x) * 4], 3)) ++wrong;
      long bank_bad = 0, first = -1;
      for (size_t i = 0; i + 4 <= r.bank.size() && i + 4 <= p->ctx->bank_size; i += 4)
        if (memcmp(&r.bank[i], p->ctx->bank + i, 4)) {
          if (first < 0) first = long(i);
          ++bank_bad;
        }
      if (bank_bad)
        printf("  after record %d (%04x.%04x): %ld bank words differ, the first at +%05lx (ours %08x, N501 %08x)\n", k,
               tag >> 16, tag & 0xFFFF, bank_bad, first, vlm2::Be32(p->ctx->bank + first), vlm2::Be32(&r.bank[first]));
      if (!wrong && !bank_bad) return;
      int n = 0;
      printf("  local memory after it (ours/N501):");
      const uint32_t from = getenv("VLM2_DIFF_FROM") ? uint32_t(strtoul(getenv("VLM2_DIFF_FROM"), nullptr, 16)) : 0x100;
      for (uint32_t a = from; a < 0x1000 && n < 30; a += 4)
        if (p->ctx->m.U32(0x20100000 + a) != r.local.U32(0x20100000 + a)) {
          printf("%s %03x:%08x/%08x", n % 6 ? "" : "\n   ", a, p->ctx->m.U32(0x20100000 + a), r.local.U32(0x20100000 + a));
          ++n;
        }
      printf("\n");
      p->first_bad = k;
      printf("  record %d (%04x.%04x) is the first to differ: %ld pixels\n", k, tag >> 16, tag & 0xFFFF, wrong);
    };
    if (!vlm2::RunJob(ctx, job)) { printf("frame %u: a routine we don't have\n", f); return 1; }
    long wrong = 0;
    for (int y = 0; y < vlm2::kViewH; ++y)
      for (int x = 0; x < vlm2::kViewW; ++x)
        if (memcmp(&px[(y * 360 + x) * 4], &last.px[(y * 360 + x) * 4], 3)) ++wrong;
    ++frames;
    exact += wrong == 0;
    if (wrong && shown++ < 4) {
      printf("frame %u (effect %u): %ld wrong pixels; local memory words that differ from the dump:", f, effect, wrong);
      int n = 0;
      for (uint32_t a = 0; a < 0x1000 && n < 24; a += 4)
        if (ctx.m.U32(0x20100000 + a) != last.local.U32(0x20100000 + a)) {
          printf("%s %03x:%08x/%08x", n % 6 ? "" : "\n ", a, ctx.m.U32(0x20100000 + a), last.local.U32(0x20100000 + a));
          ++n;
        }
      printf("\n");
    }
    ours[f] = std::move(px);
    ours.erase((f - 4) & 0x7FFF);
  }
  printf("native: %d frames by the kernel model + our routines, %d identical to the N501's\n", frames, exact);
  return frames && exact == frames ? 0 : 1;
}

static int Records(const fs::path& dir, int only, const vlm2::Bank* bank) {
  std::map<uint32_t, std::map<uint32_t, Rec>> fr;
  for (auto& e : fs::directory_iterator(dir)) {
    if (e.path().extension() != ".rec") continue;
    Rec r;
    if (!LoadRec(e.path(), r)) { fprintf(stderr, "can't read %s\n", e.path().filename().string().c_str()); return 1; }
    const uint32_t f = r.frame, k = r.k;
    fr[f][k] = std::move(r);
  }
  struct Score { int n = 0; double exact = 0, diff = 0; int maxd = 0; long changed = 0, wrong = 0; };
  std::map<int, Score> score;
  bool first_bad = true;
  // The pixel mode (chroma offset) before record k of frame f: the last earlier record that sets it (this frame,
  // then the one before); the colour oscillators clear it in their RGB mode, most others set it.
  auto chnorm_before = [&](uint32_t f, uint32_t k) {
    for (int pass = 0; pass < 2; ++pass) {
      auto it = fr.find(pass ? ((f - 1) & 0x7FFF) : f);
      if (it == fr.end()) break;
      for (auto r = it->second.rbegin(); r != it->second.rend(); ++r) {
        if (r->first == 0 || (pass == 0 && r->first >= k)) continue;
        const int ro = int(r->second.tag & 0xFF);
        if (ro == 9) {
          if (!(r->second.local.U32(0x201000B8) >> 8 & 1)) return false;
        } else if (ro == 2 && (r->second.tag >> 8 & 0xFF) == 2) return false;  // 2.2: linpixctl $00400000
        else if (ro >= 1 && ro <= 6) return true;
        else if (ro == 10) return true;
      }
    }
    return true;
  };
  for (auto& [f, ks] : fr) {
    auto prev = fr.find((f - 1) & 0x7FFF);
    if (prev == fr.end() || prev->second.empty() || !ks.count(0)) continue;
    const Rec& last = prev->second.rbegin()->second;
    if ((last.tag >> 8 & 0xFF) == 0xFF) continue;
    for (auto& [k, after] : ks) {
      if (k == 0 || !ks.count(k - 1)) continue;
      const int routine = int(after.tag & 0xFF), variant = int(after.tag >> 8 & 0xFF);
      const Rec& before = ks.at(k - 1);
      std::vector<uint8_t> out = before.px, src = last.px;
      vlm2::Ctx ctx;
      ctx.m = after.local;
      std::vector<uint8_t> live = before.bank;  // the routines may write it (7's shape stream, 2.3's textures)
      if (live.empty() && bank) live = bank->bytes;
      if (!live.empty()) { ctx.bank = live.data(); ctx.bank_size = live.size(); }
      ctx.chnorm = chnorm_before(f, k);
      AsItCame(ctx, before, k);
      const vlm2::Frame s{src.data(), 360}, d{out.data(), 360};
      if (routine == 9) memcpy(ctx.m.b, before.local.b, 0x80);  // the header area (palette) as it was before the record
      const bool have = Run(ctx, routine, variant, s, d) && routine != 0;
      const int id = routine * 100 + (routine == 1 || routine == 2 || routine == 4 || routine >= 7 ? variant : 0);
      if (!have || (only >= 0 && routine != only)) continue;
      if (routine == 9) {  // no pixels: the header area / palette (in words) against the dump's local memory
        long changed = 0, wrong = 0;
        for (uint32_t i = 0; i < 0x80; i += 4) {
          if (memcmp(&before.local.b[i], &after.local.b[i], 4)) ++changed;
          if (memcmp(&ctx.m.b[i], &after.local.b[i], 4)) {
            if (first_bad) {
              first_bad = false;
              printf("frame %u record %u (%d): first local difference at $%08X: want %08X, got %08X\n", f, k - 1, id,
                     0x20100000u + i, after.local.U32(0x20100000u + i), ctx.m.U32(0x20100000u + i));
            }
            ++wrong;
          }
        }
        Score& sc = score[id];
        sc.exact += wrong ? 0 : 1;
        sc.changed += changed;
        sc.wrong += wrong;
        ++sc.n;
        continue;
      }
      if (routine == 7 || routine == 8 || routine == 2) {  // no pixels: the bank it wrote (in words) against the dump's
        if (after.bank.size() != live.size() || before.bank.size() != live.size()) continue;
        long changed = 0, wrong = 0;
        for (size_t i = 0; i + 4 <= live.size(); i += 4) {
          if (memcmp(&before.bank[i], &after.bank[i], 4)) ++changed;
          if (memcmp(&live[i], &after.bank[i], 4)) {
            if (first_bad) {
              first_bad = false;
              printf("frame %u record %u (%d): first bank difference at +%05zx: want %02x%02x%02x%02x, got %02x%02x%02x%02x\n",
                     f, k - 1, id, i, after.bank[i], after.bank[i + 1], after.bank[i + 2], after.bank[i + 3], live[i],
                     live[i + 1], live[i + 2], live[i + 3]);
            }
            ++wrong;
          }
        }
        Score& sc = score[id];
        sc.exact += wrong ? 0 : 1;
        sc.changed += changed;
        sc.wrong += wrong;
        ++sc.n;
        continue;
      }
      if (const char* dump = getenv("VLM2_DUMP")) {  // "frame:k" -> logs\vlm2_dump.bin (our 360 x 120 result)
        unsigned df = 0, dk = 0;
        if (sscanf(dump, "%u:%u", &df, &dk) == 2 && df == f && dk == k)
          if (FILE* fp = fopen("logs/vlm2_dump.bin", "wb")) { fwrite(out.data(), 1, out.size(), fp); fclose(fp); }
      }
      long exact = 0, changed = 0, wrong = 0;
      double diff = 0;
      int maxd = 0;
      for (int y = 0; y < vlm2::kViewH; ++y)
        for (int x = 0; x < vlm2::kViewW; ++x) {
          const uint8_t* p = &after.px[(y * 360 + x) * 4];
          const uint8_t* q = &out[(y * 360 + x) * 4];
          const int dd = abs(p[0] - q[0]) + abs(p[1] - q[1]) + abs(p[2] - q[2]);
          const uint8_t* b = &before.px[(y * 360 + x) * 4];
          if (p[0] != b[0] || p[1] != b[1] || p[2] != b[2]) ++changed;
          if (dd) ++wrong;
          if (!dd) ++exact;
          else if (first_bad) {
            first_bad = false;
            printf("frame %u record %u (%d): first difference at %d,%d: want %02x %02x %02x, got %02x %02x %02x\n",
                   f, k - 1, id, x, y, p[0], p[1], p[2], q[0], q[1], q[2]);
          }
          diff += dd;
          maxd = (std::max)(maxd, dd);
        }
      Score& sc = score[id];
      const double n = double(vlm2::kViewW) * vlm2::kViewH;
      sc.exact += exact / n;
      sc.diff += diff / (n * 3);
      sc.maxd = (std::max)(sc.maxd, maxd);
      sc.changed += changed;
      sc.wrong += wrong;
      ++sc.n;
    }
  }
  for (auto& [r, sc] : score)
    printf("routine %d.%d: %d records, exact pixels %.2f%%, mean |diff| %.4f, max %d; wrong %ld of the %ld it changed\n",
           r / 100, r % 100, sc.n, sc.n ? 100 * sc.exact / sc.n : 0.0, sc.n ? sc.diff / sc.n : 0.0, sc.maxd, sc.wrong,
           sc.changed);
  if (score.empty()) printf("no records of the routines we have\n");
  return 0;
}

// --mpe3=<dir> --firmware=: the controller (src/vlm2_control) against vlm2rec --mpe3 dumps (m<frame>.m3: the PE's
// data block, audio buffer, VLM bss and the effect's descriptor at the controller's entry and at its return). Each
// dump on its own (in -> out), then chained: our state carried from the first dump, only what comes from outside the
// controller taken from each (the samples VLMTick copies in, the beat post, the clock, the stick).
struct M3 {
  uint32_t h[11] = {};
  std::vector<uint8_t> in, out;
  static constexpr size_t kD = 0, kA = 0xB0, kB = 0xB0 + 0x800, kDesc = 0xB0 + 0x800 + 0x1A0;
  static uint32_t W(const std::vector<uint8_t>& v, size_t o) { return vlm2::Be32(&v[o]); }
};
static bool LoadM3(const fs::path& p, M3& m) {
  FILE* fp = _wfopen(p.c_str(), L"rb");
  if (!fp) return false;
  bool ok = fread(m.h, 4, 11, fp) == 11 && m.h[0] == 0x334D3256 && m.h[5] <= 32;
  const size_t n = M3::kDesc + m.h[5] * 64;
  m.in.resize(n);
  m.out.resize(n);
  ok = ok && fread(m.in.data(), 1, n, fp) == n && fread(m.out.data(), 1, n, fp) == n;
  fclose(fp);
  return ok;
}
static void FromM3(vlm2::Control& c, const std::vector<uint8_t>& v) {
  for (int i = 0; i < 512; ++i) c.audio[i] = int32_t(M3::W(v, M3::kA + i * 4));
  c.beat_flag = M3::W(v, 0x24);
  for (int k = 0; k < 2; ++k)
    for (int i = 0; i < 11; ++i) c.chan[k].w[i] = int32_t(M3::W(v, 0x48 + k * 0x2C + i * 4));
  c.slew_rate = int32_t(M3::W(v, 0xA0));
  c.preset = int32_t(M3::W(v, 0xA4));
  c.beat_cfg = M3::W(v, 0xA8);
  c.beat_post = M3::W(v, M3::kB + 0x28);
  c.beat_mode = M3::W(v, M3::kB + 0x30);
}
// Differences between our controller (c, desc) and a dump's out; prints the first few. Returns the count.
static int CompareM3(const vlm2::Control& c, const std::vector<uint8_t>& desc, const M3& m, bool print) {
  vlm2::Control r;
  FromM3(r, m.out);
  int bad = 0;
  auto diff = [&](const char* what, int i, uint32_t ours, uint32_t theirs) {
    if (ours == theirs) return;
    if (print && bad < 12) printf("    %s[%d] ours %08x, PE %08x\n", what, i, ours, theirs);
    ++bad;
  };
  for (int i = 0; i < 512; ++i) diff("audio", i, uint32_t(c.audio[i]), uint32_t(r.audio[i]));
  for (int k = 0; k < 2; ++k)
    for (int i = 0; i < 11; ++i) diff(k ? "beatB" : "beatA", i, uint32_t(c.chan[k].w[i]), uint32_t(r.chan[k].w[i]));
  diff("slew_rate", 0, uint32_t(c.slew_rate), uint32_t(r.slew_rate));
  diff("preset", 0, uint32_t(c.preset), uint32_t(r.preset));
  diff("beat_cfg", 0, c.beat_cfg, r.beat_cfg);
  diff("beat_post", 0, c.beat_post, r.beat_post);
  diff("beat_flag", 0, c.beat_flag, r.beat_flag);
  for (size_t i = 0; i < desc.size() / 4; ++i)
    diff("desc", int(i), vlm2::Be32(&desc[i * 4]), M3::W(m.out, M3::kDesc + i * 4));
  return bad;
}
static int Mpe3(const fs::path& dir, const vlm2::Firmware& fw, const vlm2::Bank& bank) {
  std::vector<fs::path> files;
  for (auto& e : fs::directory_iterator(dir))
    if (e.path().extension() == ".m3") files.push_back(e.path());
  std::sort(files.begin(), files.end());
  if (files.empty()) { fprintf(stderr, "vlm2test: no .m3 files in %s\n", dir.u8string().c_str()); return 1; }
  int exact = 0, chain_exact = 0, n = 0;
  vlm2::Control chain;
  std::vector<uint8_t> chain_desc;
  uint32_t chain_effect = 0xFFFFFFFF;
  for (const fs::path& p : files) {
    M3 m;
    if (!LoadM3(p, m)) { fprintf(stderr, "vlm2test: can't read %s\n", p.u8string().c_str()); continue; }
    const uint32_t effect = m.h[3];
    if (effect >= bank.effects.size()) continue;
    const auto& prog = bank.effects[effect].program;
    const uint32_t clocks[2] = {m.h[6], m.h[7]};
    const int sx = int32_t(m.h[9]), sy = int32_t(m.h[10]);
    // on its own
    vlm2::Control c;
    c.bands = fw.bands;
    FromM3(c, m.in);
    std::vector<uint8_t> desc(m.in.begin() + M3::kDesc, m.in.end());
    vlm2::ControllerTick(c, prog, desc.data(), desc.size(), sx, sy, clocks);
    const int bad = CompareM3(c, desc, m, true);
    // chained
    if (effect != chain_effect) {
      chain = vlm2::Control();
      chain.bands = fw.bands;
      FromM3(chain, m.in);
      chain_desc.assign(m.in.begin() + M3::kDesc, m.in.end());
      chain_effect = effect;
    } else {
      vlm2::Control io;
      FromM3(io, m.in);
      for (int i = 0; i < 256; ++i) chain.audio[i] = io.audio[i];
      chain.beat_post = io.beat_post;
      chain.beat_mode = io.beat_mode;
      chain.beat_flag = io.beat_flag;
    }
    vlm2::ControllerTick(chain, prog, chain_desc.data(), chain_desc.size(), sx, sy, clocks);
    const int cbad = CompareM3(chain, chain_desc, m, false);
    printf("%s effect %u: %s, chained %s\n", p.filename().u8string().c_str(), effect,
           bad ? (std::to_string(bad) + " words differ").c_str() : "exact",
           cbad ? (std::to_string(cbad) + " words differ").c_str() : "exact");
    ++n;
    exact += !bad;
    chain_exact += !cbad;
  }
  printf("controller: %d of %d dumps exact, chained %d of %d\n", exact, n, chain_exact, n);
  return exact == n && chain_exact == n ? 0 : 1;
}

// --vbeat=<vlm2rec vbeat.bin>: VLMBeat (src/vlm2_control VlmBeat) call by call against the PE's, each on its own and
// chained (our state carried; only the levels, the clock and what the controller changed in between from the file).
struct VbRec {
  uint32_t h[21] = {};
  std::vector<uint8_t> in, out;  // PE data 0xB0 + bss 0x1A0
};
static void FromVb(vlm2::Control& c, vlm2::BeatState& b, const std::vector<uint8_t>& v) {
  auto w = [&](size_t o) { return int32_t(vlm2::Be32(&v[o])); };
  constexpr size_t B = 0xB0;
  b.mode = w(0x0C);
  c.beat_flag = uint32_t(w(0x24));
  b.change = w(0x28);
  b.agc_next = w(0x2C);
  b.agc_target = w(0x30);
  b.strong = w(0x34);
  b.last_change = w(0x38);
  b.gain = w(B + 0x1C);
  c.beat_post = uint32_t(w(B + 0x28));
  c.beat_mode = uint32_t(w(B + 0x30));
  b.auto_gain = w(B + 0x34);
  b.click = w(B + 0x38);
  for (int k = 0; k < 2; ++k)
    for (int i = 0; i < 8; ++i) b.ch[k][i] = w(B + 0xE4 + k * 0x20 + i * 4);
  b.fast = w(B + 0x124);
  b.slow = w(B + 0x128);
  b.slow_step = w(B + 0x12C);
  b.lock = uint32_t(w(B + 0x130));
}
struct VbClocks {
  const VbRec* r;
  uint32_t i;
};
static uint32_t VbClock(void* p) {
  auto* k = static_cast<VbClocks*>(p);
  const uint32_t n = (std::min)(k->r->h[4], 16u);
  return k->i < n ? k->r->h[5 + k->i++] : 0;
}
static int32_t VbPick(void* p, int32_t) {
  auto* k = static_cast<VbClocks*>(p);
  VbClock(p);
  return int32_t(vlm2::Be32(&k->r->out[0x08]));
}
static int CompareVb(const vlm2::Control& c, const vlm2::BeatState& b, const VbRec& r, bool print) {
  vlm2::Control rc;
  vlm2::BeatState rb;
  FromVb(rc, rb, r.out);
  int bad = 0;
  auto diff = [&](const char* what, int32_t ours, int32_t theirs) {
    if (ours == theirs) return;
    if (print && bad < 12) printf("    %s ours %08x, PE %08x\n", what, uint32_t(ours), uint32_t(theirs));
    ++bad;
  };
  char name[32];
  for (int k = 0; k < 2; ++k)
    for (int i = 0; i < 8; ++i) {
      snprintf(name, sizeof name, "ch%d[%d]", k, i);
      diff(name, b.ch[k][i], rb.ch[k][i]);
    }
  diff("fast", b.fast, rb.fast); diff("slow", b.slow, rb.slow); diff("slow_step", b.slow_step, rb.slow_step);
  diff("lock", int32_t(b.lock), int32_t(rb.lock)); diff("change", b.change, rb.change);
  diff("strong", b.strong, rb.strong); diff("agc_next", b.agc_next, rb.agc_next);
  diff("agc_target", b.agc_target, rb.agc_target); diff("gain", b.gain, rb.gain);
  diff("last_change", b.last_change, rb.last_change); diff("beat_flag", int32_t(c.beat_flag), int32_t(rc.beat_flag));
  diff("beat_post", int32_t(c.beat_post), int32_t(rc.beat_post));
  return bad;
}
static int Vbeat(const fs::path& file) {
  FILE* fp = _wfopen(file.c_str(), L"rb");
  if (!fp) { fprintf(stderr, "vlm2test: can't read %s\n", file.u8string().c_str()); return 1; }
  constexpr size_t kN = 0xB0 + 0x1A0;
  int n = 0, exact = 0, chain_exact = 0, posts = 0, shown = 0;
  vlm2::Control cc;
  vlm2::BeatState cb;
  for (;;) {
    VbRec r;
    r.in.resize(kN);
    r.out.resize(kN);
    if (fread(r.h, 4, 21, fp) != 21 || r.h[0] != 0x42563256 || fread(r.in.data(), 1, kN, fp) != kN ||
        fread(r.out.data(), 1, kN, fp) != kN)
      break;
    const int32_t la = int32_t(r.h[1]), lb = int32_t(r.h[2]), total = int32_t(r.h[3]);
    vlm2::Control c;
    vlm2::BeatState b;
    FromVb(c, b, r.in);
    VbClocks k{&r, 0};
    vlm2::VlmBeat(c, b, la, lb, total, VbClock, &k, VbPick, &k);
    const int bad = CompareVb(c, b, r, shown < 5);
    shown += bad != 0;
    if (n == 0) {
      FromVb(cc, cb, r.in);
    } else {  // what happened between calls (the controller clears the post and the flag) from the file
      vlm2::Control io;
      vlm2::BeatState ib;
      FromVb(io, ib, r.in);
      cc.beat_post = io.beat_post;
      cc.beat_flag = io.beat_flag;
      cc.beat_mode = io.beat_mode;
      cb.mode = ib.mode;
      cb.auto_gain = ib.auto_gain;
    }
    VbClocks kc{&r, 0};
    vlm2::VlmBeat(cc, cb, la, lb, total, VbClock, &kc, VbPick, &kc);
    const int cbad = CompareVb(cc, cb, r, false);
    if (bad || cbad)
      printf("call %d (levels %d %d %d, %u clocks): %d differ, chained %d\n", n, la, lb, total, r.h[4], bad, cbad);
    vlm2::Control rc;
    vlm2::BeatState rb;
    FromVb(rc, rb, r.out);
    posts += rc.beat_post != 0;
    ++n;
    exact += !bad;
    chain_exact += !cbad;
  }
  fclose(fp);
  printf("VLMBeat: %d of %d calls exact, chained %d of %d (%d left a beat post)\n", exact, n, chain_exact, n, posts);
  return n && exact == n && chain_exact == n ? 0 : 1;
}

// --feed=<vlm2rec --vbeat dir> --music=<the file it played>: our field feed (src/vlm2_feed) against the runner's:
// each VLMBeat call's levels (vbeat.bin) and the window the runner had just filled (window.bin: its histW, lp1, lp2,
// bassPlay after the field, then the window, 0x400 bytes). History index h = mailbox frame start + h; start (the
// mailbox count the runner saw when it began, a multiple of 800) is searched. The first call seeds the bass filter.
static bool LoadMusic48k(const fs::path& p, std::vector<int16_t>& pcm) {
  ma_decoder_config cfg = ma_decoder_config_init(ma_format_s16, 2, 48000);
  ma_decoder dec;
  if (ma_decoder_init_file_w(p.c_str(), &cfg, &dec) != MA_SUCCESS) return false;
  int16_t buf[4096 * 2];
  for (;;) {
    ma_uint64 got = 0;
    ma_decoder_read_pcm_frames(&dec, buf, 4096, &got);
    if (!got) break;
    pcm.insert(pcm.end(), buf, buf + got * 2);
  }
  ma_decoder_uninit(&dec);
  return !pcm.empty();
}
static int FeedTest(const fs::path& dir, const fs::path& music) {
  std::vector<int16_t> pcm;
  if (!LoadMusic48k(music, pcm)) { fprintf(stderr, "vlm2test: can't decode %s\n", music.u8string().c_str()); return 1; }
  const size_t frames = pcm.size() / 2;
  struct Call {
    uint32_t st[4];  // histW lp1 lp2 bassPlay
    int32_t win[256];
    int32_t la, lb, lt;
  };
  std::vector<Call> calls;
  {
    FILE* fv = _wfopen((dir / "vbeat.bin").c_str(), L"rb");
    FILE* fw = _wfopen((dir / "window.bin").c_str(), L"rb");
    if (!fv || !fw) { fprintf(stderr, "vlm2test: no vbeat.bin / window.bin in %s\n", dir.u8string().c_str()); return 1; }
    std::vector<uint8_t> skip(2 * (0xB0 + 0x1A0)), w(0x400);
    uint32_t h[21];
    for (;;) {
      Call c;
      if (fread(h, 4, 21, fv) != 21 || fread(skip.data(), 1, skip.size(), fv) != skip.size()) break;
      if (fread(c.st, 4, 4, fw) != 4 || fread(w.data(), 1, w.size(), fw) != w.size()) break;
      for (int i = 0; i < 256; ++i) c.win[i] = int32_t(vlm2::Be32(&w[i * 4]));
      c.la = int32_t(h[1]); c.lb = int32_t(h[2]); c.lt = int32_t(h[3]);
      calls.push_back(c);
    }
    fclose(fv);
    fclose(fw);
  }
  if (calls.size() < 2) { fprintf(stderr, "vlm2test: too few calls recorded\n"); return 1; }
  auto frame = [&](uint32_t start, uint32_t h, int ch) { return pcm[((start + h) % frames) * 2 + ch]; };
  // From history start `start`: calls 1..n-1 (call 0 seeds the filter); counts the calls that match.
  auto run = [&](uint32_t start, size_t n, bool print) {
    vlm2::Feed feed;
    std::vector<int16_t> chunk;
    uint32_t pushed = 0;
    auto push_to = [&](uint32_t h) {
      chunk.clear();
      for (; pushed < h; ++pushed) { chunk.push_back(frame(start, pushed, 0)); chunk.push_back(frame(start, pushed, 1)); }
      feed.Push(chunk.data(), chunk.size() / 2);
    };
    push_to(calls[0].st[0]);
    feed.SetBass(int32_t(calls[0].st[1]), int32_t(calls[0].st[2]), int32_t(calls[0].st[3]));
    int good = 0, shown = 0;
    for (size_t i = 1; i < n && i < calls.size(); ++i) {
      const Call& c = calls[i];
      if (c.st[0] < pushed) return -1;
      push_to(c.st[0]);
      vlm2::Feed::Field out;
      feed.Step(800, out);
      int wbad = 0;
      for (int k = 0; k < 256; ++k) wbad += out.window[k] != c.win[k];
      const bool ok = !wbad && out.level_a == c.la && out.level_b == c.lb && out.total == c.lt;
      good += ok;
      if (!ok && print && shown++ < 8)
        printf("  call %zu: window %d words differ (bin 5 ours %d PE %d, wave 0 ours %d PE %d), levels ours %d %d %d "
               "PE %d %d %d\n", i, wbad, out.window[5], c.win[5], out.window[128], c.win[128], out.level_a,
               out.level_b, out.total, c.la, c.lb, c.lt);
    }
    return good;
  };
  uint32_t best = 0;
  int best_good = -1;
  for (uint32_t s = 0; s <= 16 * 800; s += 800) {
    const int g = run(s, 9, false);
    if (g > best_good) { best_good = g; best = s; }
  }
  printf("history starts at mailbox frame %u (%d of calls 1-8 match)\n", best, best_good);
  const int good = run(best, calls.size(), true);
  printf("feed: %d of %zu fields exact (window + levels)\n", good, calls.size() - 1);
  return good == int(calls.size() - 1) ? 0 : 1;
}

static bool Arg(const char* a, const char* name, std::string& v) {
  const size_t n = strlen(name);
  if (strncmp(a, name, n) != 0) return false;
  if (a[n] == '=') { v = a + n + 1; return true; }
  if (a[n] == 0) { v.clear(); return true; }
  return false;
}

static void List(const vlm2::Bank& b) {
  printf("%zu effects, %zu routines\n", b.effects.size(), b.routines.size());
  for (size_t i = 0; i < b.routines.size(); ++i) {
    const auto& r = b.routines[i];
    printf("  ov%-2zu code +%05x %4x -> %08x   data +%05x %4x -> %08x\n", i, r.code_off, r.code_size, r.code_dest,
           r.data_off, r.data_size, r.data_dest);
  }
  for (size_t e = 0; e < b.effects.size(); ++e) {
    const auto& fx = b.effects[e];
    printf("=== effect %zu  flags %02x  descriptor +%05x  program +%05x (%zu ops)\n", e, fx.flags, fx.desc_off,
           fx.prog_off, fx.program.size());
    for (size_t r = 0; r < fx.records.size(); ++r) {
      const auto& rec = fx.records[r];
      printf("  R%zu tag %04x.%02x%02x  overlay %d\n", r, rec.Type(), (rec.Tag() >> 8) & 0xFF, rec.Routine(),
             rec.Routine());
    }
  }
}

// --engine --firmware=<file> --music=<file> [--effect=E] [--seconds=S] [--every=N] [--out=<dir>]: the whole native
// frame loop (src/vlm2_engine): music in, pixels out, nothing recorded. Writes every Nth frame as a BMP.
static void SaveRgbBmp(const fs::path& path, const uint8_t* rgb, int w, int h) {
  const int stride = (w * 3 + 3) & ~3;
  std::vector<uint8_t> f(54 + size_t(stride) * h, 0);
  auto u32 = [&](int o, uint32_t v) { memcpy(&f[o], &v, 4); };
  f[0] = 'B'; f[1] = 'M'; u32(2, uint32_t(f.size())); u32(10, 54); u32(14, 40); u32(18, w); u32(22, h);
  f[26] = 1; f[28] = 24; u32(34, uint32_t(stride * h));
  for (int y = 0; y < h; ++y)
    for (int x = 0; x < w; ++x) {
      const uint8_t* s = &rgb[(y * w + x) * 3];
      uint8_t* d = &f[54 + size_t(h - 1 - y) * stride + x * 3];
      d[0] = s[2]; d[1] = s[1]; d[2] = s[0];
    }
  if (FILE* fp = _wfopen(path.c_str(), L"wb")) { fwrite(f.data(), 1, f.size(), fp); fclose(fp); }
}
// --gpu (with --hd): the HD pictures drawn by the GPU too (src/vlm2_gpu), each compared with the CPU's - mean and
// largest difference in pixel-register units (64 = one step of 8 bits) and the share of pixels a step or more apart
// (VLM2_GPU_LOG=1: every picture). VLM2_GPU_TIME=1: the GPU alone, timed (each field waits for the GPU).
static int EngineTest(const fs::path& firmware, const fs::path& music, int effect, double seconds, int every,
                      const fs::path& out, int hd_w, int hd_h, double hd_aspect, bool use_gpu) {
  std::vector<int16_t> pcm;
  if (!LoadMusic48k(music, pcm)) { fprintf(stderr, "vlm2test: can't decode %s\n", music.u8string().c_str()); return 1; }
  vlm2::Engine eng;
  std::string err;
  if (!eng.Load(firmware, err)) { fprintf(stderr, "engine: %s\n", err.c_str()); return 1; }
  eng.SetEffect(effect);
  if (const char* st = getenv("VLM2_STICK")) {  // VLM2_STICK=x,y: VLM-2's stick held (-128..127, up +)
    int x = 0, y = 0;
    sscanf(st, "%d,%d", &x, &y);
    eng.SetStick(x, y);
  }
  vlm2::HdRenderer hd;
  std::vector<uint8_t> hd_rgba, hd_rgb;
  double hd_ms = 0;
  size_t hd_cmds = 0;
  vlm2::HdRenderer gpu;
  const bool gpu_time = use_gpu && getenv("VLM2_GPU_TIME");
  if (use_gpu && hd_w > 0) {
    if (gpu_time ? !hd.UseGpu(nullptr) : !gpu.UseGpu(nullptr)) return 1;
  }
  double cmp_mean = 0, cmp_max = 0, cmp_off = 0;
  int cmp_n = 0, cmp_worst_field = -1;
  std::vector<vlm2::HdPx> fa, fb;
  if (hd_w > 0) {
    hd.Configure(hd_w, hd_h, hd_aspect);
    if (getenv("VLM2_SHARP")) hd.SetDiffuse(false);
    if (getenv("VLM2_NEAREST")) hd.SetNearest(true), eng.SetNearest(true);   // (the feedback filter off)
    const char* steps = getenv("VLM2_HD_STEPS");
    eng.SetHd(&hd, steps ? atoi(steps) : 1);
    if (use_gpu && !gpu_time) {
      gpu.Configure(hd_w, hd_h, hd_aspect);
      if (getenv("VLM2_SHARP")) gpu.SetDiffuse(false);
      if (getenv("VLM2_NEAREST")) gpu.SetNearest(true);
      eng.SetHdMirror(&gpu);
    }
    hd_rgba.resize(size_t(hd.Width()) * hd.Height() * 4);
    hd_rgb.resize(size_t(hd.Width()) * hd.Height() * 3);
  }
  if (!out.empty()) fs::create_directories(out);
  const size_t frames = pcm.size() / 2, per = 800;
  const int fields = int(seconds * 60);
  std::vector<uint8_t> rgb(size_t(eng.ViewW()) * eng.ViewH() * 3);
  int made = 0;
  double lum = 0;
  const DWORD t0 = GetTickCount();
  for (int f = 0; f < fields; ++f) {
    const size_t at = (size_t(f) * per) % frames;
    eng.Push(&pcm[at * 2], (std::min)(per, frames - at));
    LARGE_INTEGER q0, q1, qf;
    QueryPerformanceCounter(&q0);
    const bool job = eng.Field();
    if (gpu_time && eng.HdFresh()) hd.Finish();
    QueryPerformanceCounter(&q1);
    if (use_gpu && !gpu_time && eng.HdFresh()) {
      hd.Floats(fa);
      gpu.Floats(fb);
      double sum = 0, mx = 0;
      size_t off = 0;
      for (size_t i = 0; i < fa.size() && i < fb.size(); ++i) {
        double pm = 0;
        for (int k = 0; k < 3; ++k) {
          const double d = std::abs(double(fa[i].c[k]) - double(fb[i].c[k]));
          sum += d;
          pm = (std::max)(pm, d);
        }
        mx = (std::max)(mx, pm);
        if (pm >= 64) ++off;
      }
      const double mean = sum / (3.0 * double(fa.size()));
      cmp_mean += mean;
      if (mx > cmp_max) { cmp_max = mx; cmp_worst_field = f; }
      cmp_off += double(off) / double(fa.size());
      ++cmp_n;
      // VLM2_GPU_DIFF=F:<bmp>: where field F's pictures differ (white = 4 steps or more)
      if (const char* dm = getenv("VLM2_GPU_DIFF"); dm && atoi(dm) == f && strchr(dm, ':')) {
        const int w = hd.Width(), h = hd.Height();
        std::vector<uint8_t> img(size_t(w) * h * 3);
        for (size_t i = 0; i < size_t(w) * h; ++i) {
          double pm = 0;
          for (int k = 0; k < 3; ++k) pm = (std::max)(pm, double(std::abs(fa[i].c[k] - fb[i].c[k])));
          img[i * 3] = img[i * 3 + 1] = img[i * 3 + 2] = uint8_t((std::min)(255.0, pm * 255.0 / 256.0));
        }
        SaveRgbBmp(fs::u8path(strchr(dm, ':') + 1), img.data(), w, h);
      }
      if (getenv("VLM2_GPU_LOG"))
        printf("gpu field %d: mean %.3f max %.0f off %.4f%%\n", f, mean, mx, 100.0 * double(off) / double(fa.size()));
    }
    QueryPerformanceFrequency(&qf);
    hd_ms += double(q1.QuadPart - q0.QuadPart) * 1000.0 / double(qf.QuadPart);
    // VLM2_CLIP=a:b - every HD frame of fields a .. b-1 (clip_<field>.bmp)
    if (const char* clip = getenv("VLM2_CLIP"); clip && hd_w > 0 && eng.HdFresh() && !out.empty()) {
      int a = 0, b = 0;
      sscanf(clip, "%d:%d", &a, &b);
      if (f >= a && f < b) {
        hd.Rgba(hd_rgba.data(), hd.Width() * 4);
        for (size_t i = 0, n = size_t(hd.Width()) * hd.Height(); i < n; ++i)
          for (int k = 0; k < 3; ++k) hd_rgb[i * 3 + k] = hd_rgba[i * 4 + k];
        char name[64];
        snprintf(name, sizeof name, "clip_%05d.bmp", f);
        SaveRgbBmp(out / name, hd_rgb.data(), hd.Width(), hd.Height());
      }
    }
    if (!job) continue;
    hd_cmds += eng.Commands().cmds.size();
    ++made;
    if (getenv("VLM2_AUDIO") && made % 20 == 0) {
      const int32_t* a = eng.Audio();
      auto peak = [&](int from, int n) {
        int32_t m = 0;
        for (int i = from; i < from + n; ++i) m = (std::max)(m, a[i] < 0 ? -a[i] : a[i]);
        return m;
      };
      printf("f%d gain %d scaled %d raw %d slew %d lvl %x %x %x env %x %x %x overall %x beat %x %x\n", made,
             eng.Gain(), peak(0, 128), peak(128, 128), peak(256, 128), a[384], a[385], a[386], a[392], a[393],
             a[394], a[400], a[401], a[402]);
    }
    eng.PictureRgb(rgb.data());
    double sum = 0;
    for (uint8_t b : rgb) sum += b;
    lum = sum / double(rgb.size());
    if (!out.empty() && made % every == 0) {
      char name[64];
      snprintf(name, sizeof name, "e%03d_%05d.bmp", eng.Effect(), made);
      SaveRgbBmp(out / name, rgb.data(), eng.ViewW(), eng.ViewH());
      if (hd_w > 0) {
        hd.Rgba(hd_rgba.data(), hd.Width() * 4);
        for (size_t i = 0, n = size_t(hd.Width()) * hd.Height(); i < n; ++i)
          for (int k = 0; k < 3; ++k) hd_rgb[i * 3 + k] = hd_rgba[i * 4 + k];
        snprintf(name, sizeof name, "e%03d_%05d_hd.bmp", eng.Effect(), made);
        SaveRgbBmp(out / name, hd_rgb.data(), hd.Width(), hd.Height());
      }
    }
  }
  if (getenv("VLM2_HDLIST")) {  // the last frame's HD commands
    static const char* kinds[] = {"feedback", "warp", "copy", "texture", "fill", "line", "disc"};
    for (const vlm2::HdCmd& c : eng.Commands().cmds) {
      printf("%-8s", kinds[c.index()]);
      std::visit([](const auto& k) {
        if constexpr (requires { k.area; })
          printf(" area %.1f,%.1f - %.1f,%.1f edges %x", k.area.x0, k.area.y0, k.area.x1, k.area.y1, k.area.edges);
        if constexpr (requires { k.pen; })
          printf(" %.1f,%.1f - %.1f,%.1f pen %.1f k %.3g a %.0f %.0f %.0f %.0f b %.0f %.0f %.0f %.0f", k.ax, k.ay, k.bx,
                 k.by, k.pen, k.k, k.ca.c[0], k.ca.c[1], k.ca.c[2], k.ca.c[3], k.cb.c[0], k.cb.c[1], k.cb.c[2],
                 k.cb.c[3]);
        if constexpr (requires { k.rr; }) printf(" %.1f,%.1f r %.1f centre keep %.3f colour %.0f %.0f %.0f", k.cx, k.cy, std::sqrt(k.rr), 1 - k.kk * k.rr, k.colour.c[0], k.colour.c[1], k.colour.c[2]);
        if constexpr (requires { k.tex; })  // (texels: / 65536)
          printf(" o %.1f,%.1f uv0 %.3f,%.3f a %.4f b %.4f da %.5f db %.5f ra %.4f rb %.4f rda %.5f rdb %.5f",
                 k.ox, k.oy, k.u0 / 65536, k.v0 / 65536, k.a / 65536, k.b / 65536, k.da / 65536, k.db / 65536,
                 k.ra / 65536, k.rb / 65536, k.rda / 65536, k.rdb / 65536);
        if constexpr (requires { k.dux; })
          printf(" o %.0f,%.0f src %.2f,%.2f d %.4f %.4f %.4f %.4f sh %.2f,%.2f decay %.3f", k.ox, k.oy, k.u0, k.v0,
                 k.dux, k.duy, k.dvx, k.dvy, k.shx, k.shy, k.decay);
      }, c);
      printf("\n");
    }
  }
  if (cmp_n)
    printf("gpu: %d pictures, mean |diff| %.3f, max %.0f (field %d), pixels a step or more apart %.4f%%\n", cmp_n,
           cmp_mean / cmp_n, cmp_max, cmp_worst_field, 100.0 * cmp_off / cmp_n);
  if (made) printf("engine: %.2f ms a frame (job%s), %.1f HD commands a frame\n", hd_ms / made,
                   hd_w > 0 ? " + HD" : "", double(hd_cmds) / made);
  printf("engine: %d frames of effect %d in %lu ms, last frame mean level %.1f\n", made, eng.Effect(),
         GetTickCount() - t0, lum);
  return made ? 0 : 1;
}

// --diff=<.vst> --firmware=: the recorded bank header and descriptor against the bank as stored.
static int DiffState(const fs::path& vst, const vlm2::Firmware& fw, const vlm2::Bank& bank) {
  vlm2::State s;
  if (!vlm2::LoadState(vst, s)) return 1;
  printf("effect %u: header words that differ (recorded / stored):\n", s.effect);
  for (int i = 0; i < 0x80; i += 4)
    if (vlm2::Be32(&s.header[i]) != vlm2::Be32(&fw.bank[i]))
      printf("  +%02x %08x / %08x\n", i, vlm2::Be32(&s.header[i]), vlm2::Be32(&fw.bank[i]));
  const uint32_t d = bank.effects[s.effect].desc_off;
  printf("descriptor words that differ:\n");
  for (size_t i = 0; i < s.descriptor.size(); i += 4)
    if (vlm2::Be32(&s.descriptor[i]) != vlm2::Be32(&fw.bank[d + i]))
      printf("  R%zu w%zu %08x / %08x\n", i / 64, (i % 64) / 4, vlm2::Be32(&s.descriptor[i]),
             vlm2::Be32(&fw.bank[d + i]));
  return 0;
}

int main(int argc, char** argv) {
  std::string diff, firmware, pairs, records, chain, out, mpe3, vbeat, feed, music, native, v;
  bool list = false, engine = false, use_gpu = false;
  int effect = 0, every = 20, hd_w = 0, hd_h = 0;
  double hd_aspect = 4.0 / 3.0;
  double seconds = 10;
  int routine = -1;
  for (int i = 1; i < argc; ++i) {
    if (Arg(argv[i], "--firmware", v)) firmware = v;
    else if (Arg(argv[i], "--records", v)) records = v;
    else if (Arg(argv[i], "--routine", v)) routine = atoi(v.c_str());
    else if (Arg(argv[i], "--list", v)) list = true;
    else if (Arg(argv[i], "--pairs", v)) pairs = v;
    else if (Arg(argv[i], "--chain", v)) chain = v;
    else if (Arg(argv[i], "--out", v)) out = v;
    else if (Arg(argv[i], "--mpe3", v)) mpe3 = v;
    else if (Arg(argv[i], "--vbeat", v)) vbeat = v;
    else if (Arg(argv[i], "--feed", v)) feed = v;
    else if (Arg(argv[i], "--native", v)) native = v;
    else if (Arg(argv[i], "--music", v)) music = v;
    else if (Arg(argv[i], "--engine", v)) engine = true;
    else if (Arg(argv[i], "--gpu", v)) use_gpu = true;
    else if (Arg(argv[i], "--hd", v)) {  // --hd=WxH[:aspect]
      sscanf(v.c_str(), "%dx%d", &hd_w, &hd_h);
      if (const size_t c = v.find(':'); c != std::string::npos) hd_aspect = atof(v.c_str() + c + 1);
    }
    else if (Arg(argv[i], "--diff", v)) diff = v;
    else if (Arg(argv[i], "--effect", v)) effect = atoi(v.c_str());
    else if (Arg(argv[i], "--seconds", v)) seconds = atof(v.c_str());
    else if (Arg(argv[i], "--every", v)) every = (std::max)(1, atoi(v.c_str()));
    else { fprintf(stderr, "vlm2test: unknown option %s\n", argv[i]); return 2; }
  }
  if (engine) return EngineTest(fs::u8path(firmware), fs::u8path(music), effect, seconds, every,
                                out.empty() ? fs::path() : fs::u8path(out), hd_w, hd_h, hd_aspect, use_gpu);
  if (!pairs.empty()) return Pairs(fs::u8path(pairs));
  if (!vbeat.empty()) return Vbeat(fs::u8path(vbeat));
  if (!native.empty()) return Native(fs::u8path(native));
  if (!feed.empty()) return FeedTest(fs::u8path(feed), fs::u8path(music));
  if (!chain.empty()) return Chain(fs::u8path(chain), out.empty() ? fs::path() : fs::u8path(out));
  if (!records.empty() && firmware.empty()) return Records(fs::u8path(records), routine, nullptr);
  if (firmware.empty()) { fprintf(stderr, "usage: vlm2test --firmware=<file> --list\n"); return 2; }
  vlm2::Firmware fw;
  std::string err;
  if (!vlm2::LoadFirmware(fs::u8path(firmware), fw, err)) { fprintf(stderr, "firmware: %s\n", err.c_str()); return 1; }
  printf("PE %s, %zu sections, bank at %08X (%zu bytes)\n", fw.version.c_str(), fw.sections.size(), fw.bank_addr,
         fw.bank.size());
  vlm2::Bank bank;
  if (!vlm2::ParseBank(fw.bank, bank, err)) { fprintf(stderr, "bank: %s\n", err.c_str()); return 1; }
  if (list) List(bank);
  if (!diff.empty()) return DiffState(fs::u8path(diff), fw, bank);
  if (!mpe3.empty()) return Mpe3(fs::u8path(mpe3), fw, bank);
  if (!records.empty()) return Records(fs::u8path(records), routine, &bank);
  return 0;
}
