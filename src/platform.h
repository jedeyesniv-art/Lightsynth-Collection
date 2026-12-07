// platform.h - names that differ between Windows and macOS (the macOS port).
#pragma once

#ifdef _WIN32
#define LS_CORE_EXT ".dll"
#define LS_EXE_EXT ".exe"
#else
#define LS_CORE_EXT ".dylib"
#define LS_EXE_EXT ""
#endif
