// show_frames.h - the Lightshow's pictures on macOS (the port): each synth, started by the launcher with
// --show-frames=<name>, reads back the frame it is about to present and writes it into a POSIX shared memory block
// the launcher made; the launcher's director (ls_show.cpp) puts the newest one in an SDL texture. On Windows the
// launcher captures the synths' windows instead (mix_capture.cpp); macOS would need Screen Recording permission for
// that. Two slots, written in turn: the writer fills the one the reader isn't on, then publishes it (seq).
#pragma once
#ifndef _WIN32

#include <SDL3/SDL.h>

#include <cstdint>
#include <string>

namespace show_frames {

// ---- a synth's side ----
// Opens the block named on its command line (once; empty name = none).
bool Open(const std::string& name);
bool Active();
// This frame, read back from the renderer's target (the window) - call right before SDL_RenderPresent.
void Publish(SDL_Renderer* ren);
// A picture already in memory (Neon: its presenter's capture): RGBX8 rows (made opaque).
void PublishRgba(const void* pixels, int width, int height, int pitch);

// ---- the launcher's side ----
class Reader {
 public:
  ~Reader();
  bool Create(const std::string& name);   // before the synth starts: it opens it by name
  bool Update(SDL_Renderer* ren);         // true when a new picture went into the texture
  SDL_Texture* Texture() const { return texture_; }
  int Width() const { return w_; }
  int Height() const { return h_; }
  uint64_t Frames() const { return frames_; }
  void Stop();

 private:
  std::string name_;
  void* map_ = nullptr;
  SDL_Texture* texture_ = nullptr;
  int w_ = 0, h_ = 0;
  uint32_t format_ = 0, seen_ = 0;
  uint64_t frames_ = 0;
};

// Each synth's block name: short (macOS: shared memory names up to 31 characters).
std::string NameFor(int launcher_pid, int n);

}  // namespace show_frames

#endif
