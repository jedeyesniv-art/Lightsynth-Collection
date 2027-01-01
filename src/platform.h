// platform.h - names that differ between Windows and macOS (the macOS port).
#pragma once

#ifdef _WIN32
#define LS_CORE_EXT ".dll"
#define LS_EXE_EXT ".exe"
#elif defined(__linux__)
#define LS_CORE_EXT ".so"
#define LS_EXE_EXT ""
#else
#define LS_CORE_EXT ".dylib"
#define LS_EXE_EXT ""
#endif

// The Lightshow's off-screen synth windows: macOS keeps a titled window's title bar on a screen (it moved one placed
// at x 20000 back to 232,33), a borderless one stays where it is put.
#ifdef __APPLE__
#define LS_SHOWCASE_WINDOW_EXTRA SDL_WINDOW_BORDERLESS
#else
#define LS_SHOWCASE_WINDOW_EXTRA 0
#endif
