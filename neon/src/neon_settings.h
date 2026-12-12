// neon_settings.h - Neon's own settings (the settings menu): userdata\neon_settings.txt next to neon.exe, "key = value"
// lines with '#' comments, as the Lightsynth Collection's programs keep theirs. Written with the defaults when
// missing; a change is saved at once (comments and unknown keys kept).
#pragma once

#include <filesystem>
#include <string>

namespace neon_settings {

// The graphics API Neon uses unless the player chose one: D3D12 on Windows; on macOS (the port) the SDK has only
// Vulkan (through MoltenVK, on Metal).
#ifdef __APPLE__
inline constexpr const char* kDefaultGpu = "vulkan";
#else
inline constexpr const char* kDefaultGpu = "d3d12";
#endif

void Load(const std::filesystem::path& path);
std::string Str(const std::string& key, const std::string& def);
double Num(const std::string& key, double def);
void Save(const std::string& key, const std::string& value);

}  // namespace neon_settings
