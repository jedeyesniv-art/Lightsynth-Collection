// platform.h - see the collection's src/platform.h (this is the part Trip-A-Tron needs).
#pragma once

// The Lightshow's off-screen synth windows: macOS keeps a titled window's title bar on a screen (it moved one placed
// at x 20000 back to 232,33), a borderless one stays where it is put.
#ifdef __APPLE__
#define LS_SHOWCASE_WINDOW_EXTRA SDL_WINDOW_BORDERLESS
#else
#define LS_SHOWCASE_WINDOW_EXTRA 0
#endif
