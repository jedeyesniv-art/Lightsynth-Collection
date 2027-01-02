cmake_minimum_required(VERSION 3.24)
project(LightsynthCollection VERSION 0.1.0 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC)
endif()
if(APPLE)
  enable_language(OBJCXX)   # (src/mac_audio.mm)
endif()
# Windows resource files (icon + version): Windows only (the macOS port builds without them).
function(ls_rc out name)
  if(WIN32)
    set(${out} res/${name}.rc PARENT_SCOPE)
  else()
    set(${out} "" PARENT_SCOPE)
  endif()
endfunction()
foreach(n vlm psychedelia colourspace lightsynth vlm2)
  ls_rc(RC_${n} ${n})
endforeach()

# The Lightsynth Collection: Jeff Minter's light synths on PC (PLAN.md). Shared code (menu, CRT looks, settings,
# controls, volume, music) comes from the Tempest Collection and Llamasoft on the ST (music.cpp).
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE Release)
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/SDL EXCLUDE_FROM_ALL)

# The Virtual Jaguar core (branch llamasoft-vlm: + the line-in hook), built by its own CMake module.
set(VJ_LTO_ENABLED OFF)
function(vj_optimise target)
endfunction()
list(APPEND CMAKE_MODULE_PATH "${CMAKE_SOURCE_DIR}/third_party/virtualjaguar/app/cmake")
include(VJCore)
if(CMAKE_C_COMPILER_ID MATCHES "Clang")
  target_compile_options(vj_core PRIVATE -w)
  target_compile_options(vj_libchdr PRIVATE -w)
endif()

# Shared by every program of the collection.
add_library(lscommon STATIC src/settings.cpp src/volume.cpp src/runlog.cpp src/menu.cpp src/pixfont.cpp
            src/controls.cpp src/crt.cpp src/crt_menu.cpp src/music.cpp src/miniaudio_impl.cpp
            src/show_pad.cpp $<$<NOT:$<BOOL:${WIN32}>>:src/show_frames.cpp>)
target_include_directories(lscommon PUBLIC src third_party/miniaudio)
target_link_libraries(lscommon PUBLIC SDL3::SDL3-static)
if(APPLE)   # the macOS port's ears: a Core Audio system audio tap (src/mac_audio.mm)
  target_sources(lscommon PRIVATE src/mac_audio.mm)
  set_source_files_properties(src/mac_audio.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
  target_link_libraries(lscommon PUBLIC "-framework CoreAudio" "-framework Foundation")
endif()
target_compile_definitions(lscommon PUBLIC _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES)

# Virtual Light Machine (Jaguar CD, 1995), native: our own code for the Jaguar's work (vlm_engine), VLM's core read
# from VirtualLightMachine.jag at start. vlm.exe is ours alone (no emulator).
add_library(vlmnative STATIC src/vlm_cart.cpp src/vlm_beta.cpp src/vlm_params.cpp src/vlm_audio.cpp src/vlm_alpha.cpp
            src/vlm_delta.cpp src/vlm_sigma.cpp src/vlm_epsilon.cpp src/vlm_theta.cpp src/vlm_gamma.cpp src/vlm_fft.cpp
            src/vlm_machine.cpp src/vlm_picture.cpp src/vlm_pad.cpp src/vlm_engine.cpp src/vlm_blit.cpp src/vlm_frame.cpp)
target_include_directories(vlmnative PUBLIC src)
target_compile_definitions(vlmnative PUBLIC _CRT_SECURE_NO_WARNINGS _USE_MATH_DEFINES)
add_executable(vlm WIN32 src/vlm_main.cpp src/vlm_menu.cpp src/vlm_fx.cpp ${RC_vlm})
target_link_libraries(vlm PRIVATE vlmnative lscommon)
if(WIN32)
  target_link_libraries(vlm PRIVATE winmm)
endif()
# vlmcheck.exe (a test tool, never shipped; GPL-3 as a whole): the same program + VLM on the Virtual Jaguar core
# (--engine=emulated) and every check of the native engine against it (VLM_BLITCHECK, VLM_PICCHECK, VLM_PADCHECK ...).
add_executable(vlmcheck WIN32 src/vlm_main.cpp src/vlm_menu.cpp src/vlm_fx.cpp src/vlm_blitcheck.cpp src/host.cpp ${RC_vlm})
target_compile_definitions(vlmcheck PRIVATE VLM_WITH_EMULATOR)
target_link_libraries(vlmcheck PRIVATE vlmnative vj_core lscommon)
if(WIN32)
  target_link_libraries(vlmcheck PRIVATE ws2_32 iphlpapi winmm)
endif()

# The 8-bit light synths (src/synth8_main.cpp): one program, named per title (psychedelia.exe, colourspace.exe: the
# same code, each exe with its own icon); the libretro cores are DLLs built by tools/build_cores.sh (Git Bash +
# MinGW), copied next to the programs.
add_library(synth8 OBJECT src/synth8_main.cpp src/synth8_play.cpp src/flash_guard.cpp src/synth8_hud.cpp src/performer.cpp src/motion.cpp src/lr_host.cpp)
target_link_libraries(synth8 PRIVATE lscommon)
foreach(t psychedelia colourspace)
  add_executable(${t} WIN32 $<TARGET_OBJECTS:synth8> ${RC_${t}})
  target_link_libraries(${t} PRIVATE lscommon)
  if(WIN32)
    target_link_libraries(${t} PRIVATE opengl32 winmm)
  endif()
endforeach()
# The launcher: lightsynth.exe (src/ls_launcher.cpp), the collection's front, starts the programs as processes.
if(WIN32)
  add_executable(lightsynth WIN32 src/ls_launcher.cpp src/ls_view.cpp src/ls_show.cpp src/mix_capture.cpp src/steam_shortcut.cpp res/lightsynth.rc)
  target_link_libraries(lightsynth PRIVATE lscommon d3d11 dxgi dwmapi windowsapp)
else()
  # macOS: the Lightshow's pictures through shared memory (show_frames, in lscommon) instead of window capture
  add_executable(lightsynth src/ls_launcher.cpp src/ls_view.cpp src/ls_show.cpp src/steam_shortcut.cpp)
  target_link_libraries(lightsynth PRIVATE lscommon)
  if(APPLE)   # the Lightshow as a video call's camera (src/mac_camera.mm -> camera/'s extension)
    target_sources(lightsynth PRIVATE src/mac_camera.mm)
    set_source_files_properties(src/mac_camera.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_link_libraries(lightsynth PRIVATE "-framework AVFoundation" "-framework CoreMediaIO" "-framework CoreMedia"
                          "-framework CoreVideo" "-framework CoreImage" "-framework Vision")
  endif()
endif()

# Lightshow experiment (2026-11-22): mixtest.exe captures two synths' windows (Windows.Graphics.Capture) and mixes them.
if(WIN32)
  add_executable(mixtest WIN32 src/mix_test.cpp src/mix_capture.cpp)
  target_link_libraries(mixtest PRIVATE lscommon d3d11 dxgi dwmapi windowsapp)
endif()

# VLM-2 (Nuon) reference recorder: runs the user's VLM-2 runner headless in build_nuance\nuance_libretro.dll
# (tools\build_nuance.bat) and saves the frames VLM-2 finishes (tools/vlm2rec.cpp).
if(WIN32)
  add_executable(vlm2rec tools/vlm2rec.cpp src/miniaudio_impl.cpp)
  target_include_directories(vlm2rec PRIVATE third_party/miniaudio)
endif()

# The native VLM-2 (in progress): the user's N501 firmware -> the effect bank, its programs, its renderer.
# miniz (vendored with Virtual Jaguar's libchdr) with its zip reader for nuon.zip.
add_library(vlm2core STATIC src/vlm2_firmware.cpp src/vlm2_bank.cpp src/vlm2_state.cpp src/vlm2_render.cpp src/vlm2_control.cpp src/vlm2_feed.cpp src/vlm2_kernel.cpp src/vlm2_engine.cpp src/vlm2_hd.cpp src/vlm2_gpu.cpp
            third_party/virtualjaguar/deps/libchdr/deps/miniz-3.1.1/miniz.c)
target_include_directories(vlm2core PUBLIC src third_party/virtualjaguar/deps/libchdr/deps/miniz-3.1.1)
if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64")
  target_include_directories(vlm2core PRIVATE third_party/sse2neon)   # (vlm2_hd.cpp's SSE2 on ARM)
endif()
target_compile_definitions(vlm2core PRIVATE MINIZ_NO_TIME)
target_link_libraries(vlm2core PUBLIC SDL3::SDL3-static)  # vlm2_gpu: the HD replay on SDL's GPU API
if(CMAKE_C_COMPILER_ID MATCHES "Clang")
  set_source_files_properties(third_party/virtualjaguar/deps/libchdr/deps/miniz-3.1.1/miniz.c PROPERTIES COMPILE_OPTIONS -w)
endif()
if(WIN32)   # (a Windows test tool)
  add_executable(vlm2test tools/vlm2test.cpp src/miniaudio_impl.cpp)
  target_include_directories(vlm2test PRIVATE third_party/miniaudio)
  target_link_libraries(vlm2test PRIVATE vlm2core)
endif()
# (a check, not shipped: how much each effect strobes - tools/vlm2_flash.py)
add_executable(vlm2_flash EXCLUDE_FROM_ALL tools/vlm2_flash.cpp)
target_link_libraries(vlm2_flash PRIVATE vlm2core)
# vlm2.exe: VLM-2 native on the PC's music (the player supplies the N501 firmware).
add_executable(vlm2 WIN32 src/vlm2_main.cpp src/vlm2_menu.cpp ${RC_vlm2})
target_link_libraries(vlm2 PRIVATE vlm2core lscommon)

if(WIN32)
  set(LS_CORE_EXT .dll)
elseif(NOT APPLE)
  set(LS_CORE_EXT .so)      # (tools/build_linux.sh: platform=unix)
else()
  set(LS_CORE_EXT .dylib)   # (tools/build_cores.sh: platform=osx)
endif()
add_custom_target(synth8_cores ALL
  COMMAND ${CMAKE_COMMAND} -E copy_if_different "${CMAKE_SOURCE_DIR}/third_party/vice-libretro/vice_x64_libretro${LS_CORE_EXT}"
          "${CMAKE_SOURCE_DIR}/third_party/libretro-atari800/atari800_libretro${LS_CORE_EXT}" "${CMAKE_BINARY_DIR}"
  DEPENDS psychedelia)
