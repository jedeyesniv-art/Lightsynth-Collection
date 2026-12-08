// show_frames.cpp - see show_frames.h.
#ifndef _WIN32
#include "show_frames.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <atomic>
#include <cstdio>
#include <cstring>
#include <new>

namespace show_frames {
namespace {

constexpr uint32_t kMagic = 0x3146534C;   // "LSF1"
constexpr int kMaxW = 2560, kMaxH = 1600; // a Retina window of 1280 x 800 points
constexpr size_t kSlotBytes = size_t(kMaxW) * kMaxH * 4;

struct Slot {
  uint32_t w, h, pitch, format;   // SDL_PixelFormat
};
struct Header {
  uint32_t magic;
  std::atomic<uint32_t> seq;      // the last slot written is seq & 1; 0 = none yet
  Slot slot[2];
};
constexpr size_t kHeaderBytes = 256;
constexpr size_t kBytes = kHeaderBytes + 2 * kSlotBytes;
static_assert(sizeof(Header) <= kHeaderBytes);

uint8_t* SlotData(void* map, int i) { return static_cast<uint8_t*>(map) + kHeaderBytes + size_t(i) * kSlotBytes; }

void* g_writer = nullptr;

void Write(const void* pixels, int w, int h, int pitch, uint32_t format, bool force_opaque = false) {
  if (!g_writer || w <= 0 || h <= 0 || w > kMaxW || h > kMaxH) return;
  auto* hd = static_cast<Header*>(g_writer);
  const uint32_t next = hd->seq.load(std::memory_order_relaxed) + 1;
  const int i = int(next & 1);
  uint8_t* dst = SlotData(g_writer, i);
  const int row = w * 4;
  for (int y = 0; y < h; ++y) {
    uint8_t* d = dst + size_t(y) * row;
    std::memcpy(d, static_cast<const uint8_t*>(pixels) + size_t(y) * pitch, row);
    if (force_opaque)   // (RGBX: the fourth byte isn't alpha)
      for (int x = 3; x < row; x += 4) d[x] = 0xFF;
  }
  hd->slot[i] = Slot{uint32_t(w), uint32_t(h), uint32_t(row), format};
  hd->seq.store(next, std::memory_order_release);
}

}  // namespace

std::string NameFor(int launcher_pid, int n) {
  return "/lsf." + std::to_string(launcher_pid) + "." + std::to_string(n);
}

bool Open(const std::string& name) {
  if (g_writer) return true;
  if (name.empty()) return false;
  const int fd = shm_open(name.c_str(), O_RDWR, 0600);
  if (fd >= 0) {
    void* m = mmap(nullptr, kBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m != MAP_FAILED && static_cast<Header*>(m)->magic == kMagic) g_writer = m;
  }
  std::fprintf(stderr, "show frames: %s %s\n", name.c_str(), g_writer ? "open" : "can't be opened");
  return g_writer != nullptr;
}

bool Active() { return g_writer != nullptr; }

void Publish(SDL_Renderer* ren) {
  if (!g_writer) return;
  // the whole window: with a logical presentation on (Trip-A-Tron), only the picture's rectangle would be read
  int lw = 0, lh = 0;
  SDL_RendererLogicalPresentation mode = SDL_LOGICAL_PRESENTATION_DISABLED;
  SDL_GetRenderLogicalPresentation(ren, &lw, &lh, &mode);
  if (mode != SDL_LOGICAL_PRESENTATION_DISABLED) SDL_SetRenderLogicalPresentation(ren, 0, 0, SDL_LOGICAL_PRESENTATION_DISABLED);
  SDL_Surface* s = SDL_RenderReadPixels(ren, nullptr);
  if (mode != SDL_LOGICAL_PRESENTATION_DISABLED) SDL_SetRenderLogicalPresentation(ren, lw, lh, mode);
  if (!s) {
    static bool said = false;
    if (!said) said = true, std::fprintf(stderr, "show frames: can't read the picture back (%s)\n", SDL_GetError());
    return;
  }
  if (s->format != SDL_PIXELFORMAT_ARGB8888 && s->format != SDL_PIXELFORMAT_ABGR8888) {
    SDL_Surface* c = SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888);
    SDL_DestroySurface(s);
    if (!(s = c)) return;
  }
  Write(s->pixels, s->w, s->h, s->pitch, s->format);
  SDL_DestroySurface(s);
}

void PublishRgba(const void* pixels, int width, int height, int pitch) {
  Write(pixels, width, height, pitch, SDL_PIXELFORMAT_ABGR8888, true);   // (bytes R G B X = ABGR8888, little-endian)
}

// ---- the launcher's side ----

Reader::~Reader() { Stop(); }

bool Reader::Create(const std::string& name) {
  name_ = name;
  shm_unlink(name.c_str());   // (a block left by a launcher that crashed)
  const int fd = shm_open(name.c_str(), O_RDWR | O_CREAT | O_EXCL, 0600);
  if (fd < 0) return false;
  if (ftruncate(fd, off_t(kBytes)) != 0) {
    close(fd);
    shm_unlink(name.c_str());
    return false;
  }
  void* m = mmap(nullptr, kBytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
  close(fd);
  if (m == MAP_FAILED) {
    shm_unlink(name.c_str());
    return false;
  }
  auto* hd = new (m) Header{};
  hd->seq.store(0);
  hd->magic = kMagic;
  map_ = m;
  return true;
}

bool Reader::Update(SDL_Renderer* ren) {
  if (!map_) return false;
  auto* hd = static_cast<Header*>(map_);
  const uint32_t seq = hd->seq.load(std::memory_order_acquire);
  if (seq == 0 || seq == seen_) return false;
  const int i = int(seq & 1);
  const Slot s = hd->slot[i];
  if (!texture_ || int(s.w) != w_ || int(s.h) != h_ || s.format != format_) {
    if (texture_) SDL_DestroyTexture(texture_);
    texture_ = SDL_CreateTexture(ren, SDL_PixelFormat(s.format), SDL_TEXTUREACCESS_STREAMING, int(s.w), int(s.h));
    if (!texture_) return false;
    w_ = int(s.w), h_ = int(s.h), format_ = s.format;
  }
  SDL_UpdateTexture(texture_, nullptr, SlotData(map_, i), int(s.pitch));
  seen_ = seq;
  ++frames_;
  return true;
}

void Reader::Stop() {
  if (texture_) SDL_DestroyTexture(texture_);
  texture_ = nullptr;
  if (map_) munmap(map_, kBytes);
  map_ = nullptr;
  if (!name_.empty()) shm_unlink(name_.c_str());
  name_.clear();
}

}  // namespace show_frames
#endif
