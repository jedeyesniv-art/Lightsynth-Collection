// user_data.h - where a program of the collection keeps its settings, saves and logs.
#pragma once

#include <filesystem>
#ifdef __linux__
#include <unistd.h>

#include <cstdlib>
#endif

// userdata next to the program (the portable folder) - and on Linux, when the program is installed where the player
// can't write (/usr), $XDG_DATA_HOME/lightsynth-collection (~/.local/share/lightsynth-collection).
inline std::filesystem::path UserDataDir(const std::filesystem::path& base) {
#ifdef __linux__
  if (access(base.c_str(), W_OK) != 0) {
    const char* xdg = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    if (xdg && *xdg == '/') return std::filesystem::path(xdg) / "lightsynth-collection";
    if (home && *home) return std::filesystem::path(home) / ".local" / "share" / "lightsynth-collection";
  }
#endif
  return base / "userdata";
}
