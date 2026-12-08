// show_pad.cpp - see show_pad.h.
#include "show_pad.h"

#include <rex/logging.h>

#ifdef _WIN32
#include <windows.h>
#else   // the macOS port: a POSIX shared memory block (the launcher's ls_show.cpp makes it)
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>

namespace show_pad {
namespace {

#ifdef _WIN32
HANDLE g_map = nullptr;
#endif
const Block* g_view = nullptr;
bool g_moved = false;

void Put16(uint8_t* p, int16_t v) {
  p[0] = uint8_t(uint16_t(v) >> 8);
  p[1] = uint8_t(v);
}
void PutFloat(uint8_t* p, float f) {
  uint32_t u;
  std::memcpy(&u, &f, 4);
  p[0] = uint8_t(u >> 24), p[1] = uint8_t(u >> 16), p[2] = uint8_t(u >> 8), p[3] = uint8_t(u);
}

// Neon's own conversion (sub_9243B098): a dead zone of 7864, then 1 / 24903 per step (constant at 0x9207DF98).
float NeonAxis(int16_t v) {
  if (v > 7864) return float(v - 7864) * (1.f / 24903.f);
  if (v < -7864) return float(v + 7864) * (1.f / 24903.f);
  return 0.f;
}

}  // namespace

bool Open(const std::string& name) {
  if (g_view) return true;
  if (name.empty()) return false;
#ifdef _WIN32
  const std::wstring w(name.begin(), name.end());
  g_map = OpenFileMappingW(FILE_MAP_READ, FALSE, w.c_str());
  if (g_map) g_view = static_cast<const Block*>(MapViewOfFile(g_map, FILE_MAP_READ, 0, 0, sizeof(Block)));
  REXLOG_INFO("show pad: {} {} ({})", name, g_view ? "open: the viewer's sticks are Neon's" : "can't be opened",
              g_view ? 0 : GetLastError());
#else
  if (const int fd = shm_open(name.c_str(), O_RDONLY, 0); fd >= 0) {
    void* m = mmap(nullptr, sizeof(Block), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m != MAP_FAILED) g_view = static_cast<const Block*>(m);
  }
  REXLOG_INFO("show pad: {} {}", name, g_view ? "open: the viewer's sticks are Neon's" : "can't be opened");
#endif
  return g_view != nullptr;
}

void Apply(uint8_t* record) {
  if (!g_view) return;
  Block b;
  std::memcpy(&b, g_view, sizeof b);
  const bool on = b.magic == kMagic && b.on_air;
  // The viewer's -1..1 past our own dead zone (the launcher's) -> the raw range past Neon's, so a light touch
  // moves it at once.
  auto raw = [&](float v) {
    if (!on || v == 0.f) return int16_t(0);
    const float m = 7865.f + std::min(1.f, std::fabs(v)) * (32767.f - 7865.f);
    return int16_t(std::lround(v < 0 ? -m : m));
  };
  const int16_t s[4] = {raw(b.lx), raw(b.ly), raw(b.rx), raw(b.ry)};
  for (int i = 0; i < 4; ++i) {
    Put16(record + 4 + 2 * i, s[i]);
    PutFloat(record + 12 + 4 * i, NeonAxis(s[i]));
  }
  if (on && !g_moved && (s[0] || s[1] || s[2] || s[3])) {
    g_moved = true;
    REXLOG_INFO("show pad: the viewer moves the sticks ({:.2f} {:.2f} / {:.2f} {:.2f})", b.lx, b.ly, b.rx, b.ry);
  }
}

}  // namespace show_pad
