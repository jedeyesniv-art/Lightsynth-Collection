// shader_code.h - which compiled form of our shaders this system's SDL GPU device takes: DXIL (Windows, D3D12;
// tools/build_shaders.py -> shaders/<name>.dxil.h) or Metal Shading Language (the macOS port;
// tools/build_shaders_msl.py -> shaders/<name>.msl.h, entry point main0). Include the matching headers with
// LS_SHADER_HEADER, then use LS_SHADER_BYTES(name), LS_SHADER_FORMAT and LS_SHADER_ENTRY.
#pragma once

#include <SDL3/SDL_gpu.h>

#ifdef __APPLE__
#define LS_SHADER_FORMAT SDL_GPU_SHADERFORMAT_MSL
#define LS_SHADER_ENTRY "main0"
#define LS_SHADER_BYTES(name) k_##name##_msl
#define LS_SHADER_PROP SDL_PROP_RENDERER_CREATE_GPU_SHADERS_MSL_BOOLEAN
#elif defined(__linux__)   // the Linux port: Vulkan (tools/build_shaders_spv.py -> shaders/<name>.spv.h)
#define LS_SHADER_FORMAT SDL_GPU_SHADERFORMAT_SPIRV
#define LS_SHADER_ENTRY "main"
#define LS_SHADER_BYTES(name) k_##name##_spv
#define LS_SHADER_PROP SDL_PROP_RENDERER_CREATE_GPU_SHADERS_SPIRV_BOOLEAN
#else
#define LS_SHADER_FORMAT SDL_GPU_SHADERFORMAT_DXIL
#define LS_SHADER_ENTRY "main"
#define LS_SHADER_BYTES(name) k_##name##_dxil
#define LS_SHADER_PROP SDL_PROP_RENDERER_CREATE_GPU_SHADERS_DXIL_BOOLEAN
#endif
