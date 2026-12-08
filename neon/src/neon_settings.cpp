// neon_settings.cpp - see neon_settings.h.
#include "neon_settings.h"

#include <cstdlib>
#include <fstream>
#include <mutex>
#include <sstream>
#include <vector>

namespace neon_settings {
namespace {

const char kDefaults[] =
    "# Neon settings (the settings menu: Back / Esc). key = value; '#' starts a comment.\n"
    "\n"
    "# Render resolution: auto (the largest whole multiple of 1280x720 the screen holds: 1080p -> 720p, 1440p ->\n"
    "# 1440p, 4K -> 4K), or 1 (720p), 2 (1440p), 3 (4K), 4. Lower is lighter on the graphics card. Neon restarts.\n"
    "render_scale = auto\n"
    "\n"
    "# 1 = wait for the display (no tearing); 0 = don't.\n"
    "vsync = 1\n"
    "\n"
    "# 1 = start fullscreen (F11 toggles).\n"
    "fullscreen = 1\n"
    "\n"
    "# Graphics API: d3d12 or vulkan (one may run better on a given graphics card). Neon restarts.\n"
#ifdef __APPLE__
    "gpu = vulkan\n";   // (the macOS port: Vulkan through MoltenVK is all there is)
#else
    "gpu = d3d12\n";
#endif

std::mutex g_mutex;
std::filesystem::path g_path;
std::vector<std::string> g_lines;   // the file as it is, comments included

std::string Trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r"), b = s.find_last_not_of(" \t\r");
  return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

// The line index holding key (-1: none) and its value.
int Find(const std::string& key, std::string* value) {
  for (size_t i = 0; i < g_lines.size(); ++i) {
    const std::string line = Trim(g_lines[i]);
    if (line.empty() || line[0] == '#') continue;
    const size_t eq = line.find('=');
    if (eq == std::string::npos || Trim(line.substr(0, eq)) != key) continue;
    if (value) *value = Trim(line.substr(eq + 1));
    return int(i);
  }
  return -1;
}

void Write() {
  if (g_path.empty()) return;
  std::ofstream f(g_path, std::ios::binary | std::ios::trunc);
  for (const std::string& l : g_lines) f << l << "\n";
}

}  // namespace

void Load(const std::filesystem::path& path) {
  std::lock_guard lock(g_mutex);
  g_path = path;
  g_lines.clear();
  std::ifstream f(path, std::ios::binary);
  std::stringstream text;
  if (f) text << f.rdbuf();
  else text << kDefaults;
  for (std::string line; std::getline(text, line);) {
    if (!line.empty() && line.back() == '\r') line.pop_back();
    g_lines.push_back(line);
  }
  if (!f) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    Write();
  }
}

std::string Str(const std::string& key, const std::string& def) {
  std::lock_guard lock(g_mutex);
  std::string v;
  return Find(key, &v) >= 0 && !v.empty() ? v : def;
}

double Num(const std::string& key, double def) {
  const std::string v = Str(key, "");
  return v.empty() ? def : std::atof(v.c_str());
}

void Save(const std::string& key, const std::string& value) {
  std::lock_guard lock(g_mutex);
  const int i = Find(key, nullptr);
  if (i >= 0) g_lines[size_t(i)] = key + " = " + value;
  else g_lines.push_back(key + " = " + value);
  Write();
}

}  // namespace neon_settings
