// show_pad.cpp - see show_pad.h (the synths' side; the launcher writes the block in ls_show.cpp).
#include "show_pad.h"

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else   // the macOS port: a POSIX shared memory block (the launcher's ls_show.cpp makes it)
#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>
#endif

#include <cstdio>
#include <cstring>

namespace show_pad {
namespace {
#ifdef _WIN32
HANDLE g_map = nullptr;
#endif
const Block* g_view = nullptr;
}  // namespace

bool Open(const std::string& name) {
  if (g_view) return true;
  if (name.empty()) return false;
#ifdef _WIN32
  g_map = OpenFileMappingA(FILE_MAP_READ, FALSE, name.c_str());
  if (g_map) g_view = static_cast<const Block*>(MapViewOfFile(g_map, FILE_MAP_READ, 0, 0, sizeof(Block)));
#else
  if (const int fd = shm_open(name.c_str(), O_RDONLY, 0); fd >= 0) {
    void* m = mmap(nullptr, sizeof(Block), PROT_READ, MAP_SHARED, fd, 0);
    close(fd);
    if (m != MAP_FAILED) g_view = static_cast<const Block*>(m);
  }
#endif
  std::fprintf(stderr, "show pad: %s %s\n", name.c_str(), g_view ? "open" : "can't be opened");
  return g_view != nullptr;
}

bool Read(Block* b) {
  std::memset(b, 0, sizeof *b);
  if (!g_view) return false;
  std::memcpy(b, g_view, sizeof *b);
  if (b->magic == kMagic && b->on_air) return true;
  std::memset(b, 0, sizeof *b);
  return false;
}

}  // namespace show_pad
