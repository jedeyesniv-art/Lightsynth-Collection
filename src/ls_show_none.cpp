// ls_show_none.cpp - the Lightshow where it can't run yet (the macOS port: its window capture, mix_capture.cpp, is
// Windows.Graphics.Capture). Available() is false, so the launcher greys the panel with its reason.
#include "ls_show.h"

namespace lsshow {

bool Init(SDL_Renderer*) { return false; }
bool Available() { return false; }
void Begin(const std::vector<Synth>&, const Options&) {}
void End() {}
bool Running() { return false; }
void Play(const Viewer&) {}
void Update(const music::Frame&, double) {}
void Draw(SDL_Renderer*) {}
bool FrontWanted() { return false; }
std::string TakeNotes() { return {}; }

}  // namespace lsshow
