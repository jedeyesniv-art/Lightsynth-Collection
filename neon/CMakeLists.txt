# neon - ReXGlue recompilation of the Xbox 360 Blades dashboard, driving only its Neon light synth.
#
# SDK boilerplate lives in generated/rexglue.cmake.

cmake_minimum_required(VERSION 3.25)
project(neon VERSION 0.1.0 LANGUAGES C CXX)
if(WIN32)
  enable_language(RC)
elseif(APPLE)
  enable_language(OBJCXX)   # (the collection's src/mac_audio.mm: the system audio tap)
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include(generated/rexglue.cmake)

# The trimmed build (Tools/trim.py): only the recompiled functions Neon needs, from generated/trimmed.
option(NEON_TRIMMED "Build from generated/trimmed (Tools/trim.py) instead of the whole dashboard" OFF)
if(NEON_TRIMMED)
    if(NOT EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated/trimmed/sources.cmake")
        message(FATAL_ERROR "NEON_TRIMMED: run Tools/trim.py first")
    endif()
    include(generated/trimmed/sources.cmake)
    set(REXGLUE_ENTRYPOINT_GENERATED_SOURCES ${GENERATED_SOURCES})
    set(REXGLUE_ENTRYPOINT_INCLUDE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/generated/trimmed")
    set_source_files_properties(${REXGLUE_ENTRYPOINT_GENERATED_SOURCES}
        PROPERTIES COMPILE_OPTIONS "${REXGLUE_RECOMP_OPTIONS}")
endif()

# The macOS port builds only neon_lite (what the package ships as neon): tools/build_neon_mac.sh sets this.
option(NEON_LITE_ONLY "Only neon_lite (needs NEON_TRIMMED and generated/lite): no emulated or SDK-runtime build" OFF)
set(NEON_CPU_LEVEL "x86-64-v3" CACHE STRING "-march level for the recompiled dashboard code")

if(NOT NEON_LITE_ONLY)
set(NEON_SOURCES
    src/main.cpp
    src/neon_driver.cpp
    src/audio.cpp
    src/miniaudio_impl.cpp
    src/profiler.cpp
    src/readout.cpp
    src/music_picker.cpp
    src/neon_menu.cpp
    src/lsmenu.cpp
    src/neon_pixfont.cpp
    src/neon_settings.cpp
    src/show_pad.cpp
    src/trim_trace.cpp
    src/neon_core.cpp
)
if(WIN32)
    list(APPEND NEON_SOURCES res/neon.rc)
elseif(APPLE)   # the macOS port: the collection's Core Audio system audio tap
    list(APPEND NEON_SOURCES ${CMAKE_CURRENT_SOURCE_DIR}/../src/mac_audio.mm ${CMAKE_CURRENT_SOURCE_DIR}/../src/show_frames.cpp)   # (+ the Lightshow's frames)
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/../src/mac_audio.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
endif()

if(WIN32)
    add_executable(neon WIN32 ${NEON_SOURCES})
else()
    add_executable(neon ${NEON_SOURCES})
endif()

rexglue_setup_target(neon GPU_PLUGINS xenos)
if(NEON_TRIMMED)
    target_compile_definitions(neon PRIVATE NEON_TRIMMED=1)  # src/trim_trace.cpp: the left-out functions' stop
endif()
target_compile_definitions(neon PRIVATE NEON_VERSION="${PROJECT_VERSION}")
if(WIN32)
    target_link_libraries(neon PRIVATE bcrypt ole32 dwmapi)  # SHA-256 check of dash.xex (main.cpp); COM for the file picker; the Lightshow's cloak
elseif(APPLE)
    target_include_directories(neon PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src)   # mac_audio.h
    target_link_libraries(neon PRIVATE "-framework CoreAudio" "-framework Foundation" "-framework CoreGraphics")
endif()

# miniaudio 0.11.21 (public domain / MIT-0) + its bundled stb_vorbis: music file playback and loopback capture.
target_include_directories(neon PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio)
# stb_image 2.29 (public domain / MIT): decodes yak1.jpg (src/neon_driver.cpp).
target_include_directories(neon PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
set_source_files_properties(src/miniaudio_impl.cpp PROPERTIES COMPILE_OPTIONS "-w")

# Same CPU level and FP settings as the Pac-Man / Galaga ports: x86-64-v3 for MOVBE/BMI2/FMA, and no
# compiler-fused multiply-adds so floating-point results match the Xbox.
set(NEON_CPU_LEVEL "x86-64-v3" CACHE STRING "-march level for the recompiled dashboard code")
if(APPLE)
    # the recompiled code is built into neon itself here: no fused multiply-adds there either (ARM's clang fuses
    # by default), so float results stay the Xbox's
    target_compile_options(neon PRIVATE -ffp-contract=off)
endif()
if(TARGET neon_recomp)
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64" OR CMAKE_OSX_ARCHITECTURES MATCHES "arm64")
        target_compile_options(neon_recomp PRIVATE -ffp-contract=off)   # (ARM: the -march level is x86's)
    else()
        target_compile_options(neon_recomp PRIVATE -march=${NEON_CPU_LEVEL} -ffp-contract=off)
    endif()
endif()

endif()   # (NOT NEON_LITE_ONLY)

# The native Neon (NATIVE.md, step 1): the same recompiled code, without the SDK's GPU plugin, window or UI - an SDL
# program whose D3D is src/nd3d.cpp and whose drawing is src/nrender.cpp (SDL's GPU API). neon_native.exe while it
# grows; it becomes neon.exe once it does all the emulated build does.
if(TARGET neon_recomp AND NOT NEON_LITE_ONLY)
    add_executable(neon_native WIN32
        src/neon_native.cpp
        src/native_driver.cpp
        src/nd3d.cpp
        src/nrender.cpp
        src/audio.cpp
        src/miniaudio_impl.cpp
        src/show_pad.cpp
        src/neon_core.cpp
        src/native_ui.cpp
        src/music_picker.cpp
        src/trim_trace.cpp   # --neon_trace_calls; in the trimmed build the safety net for left-out functions
        # the collection's settings menu, the same files as the other programs' (..\src)
        ../src/menu.cpp
        ../src/pixfont.cpp
        ../src/controls.cpp
        ../src/settings.cpp
        res/neon.rc
    )
    target_include_directories(neon_native PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
        ${REXGLUE_ENTRYPOINT_INCLUDE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
    # The SDK's runtime without its SDL (built without SDL's 2D renderer, which the picture and the menu use): the
    # collection's own SDL 3.4.16 instead, as built by ..\build.bat (static).
    add_library(neon_rex_runtime INTERFACE)
    target_include_directories(neon_rex_runtime INTERFACE $<TARGET_PROPERTY:rex::runtime,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(neon_rex_runtime INTERFACE $<TARGET_PROPERTY:rex::runtime,INTERFACE_COMPILE_DEFINITIONS>)
    target_link_libraries(neon_rex_runtime INTERFACE $<TARGET_LINKER_FILE:rex::runtime> rex::simde fmt::fmt
                          spdlog::spdlog rex::tomlplusplus dxgi dxguid)
    set(NEON_SDL_LIB "${CMAKE_CURRENT_SOURCE_DIR}/../build/third_party/SDL/SDL3-static.lib")
    if(NOT EXISTS "${NEON_SDL_LIB}")
        message(WARNING "neon_native needs the collection's SDL: run ..\\build.bat first (${NEON_SDL_LIB})")
    endif()
    target_include_directories(neon_native BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/SDL/include)
    target_link_libraries(neon_native PRIVATE neon_recomp neon_rex_runtime "${NEON_SDL_LIB}" bcrypt ole32 dwmapi
                          setupapi winmm imm32 version oleaut32 uuid cfgmgr32 advapi32 shell32 user32 gdi32)
    target_compile_definitions(neon_native PRIVATE NEON_VERSION="${PROJECT_VERSION}")
    if(NEON_TRIMMED)
        target_compile_definitions(neon_native PRIVATE NEON_TRIMMED=1)
    endif()
    rexglue_apply_target_settings(neon_native)
endif()

# neon_lite (NATIVE.md, step 2): native Neon on our own runtime (src/lite_runtime.cpp) - no rexruntime.dll. The
# recompiled functions it reaches from its own main (generated/lite, Tools/lite.py), compiled as neon_recomp is; the
# SDK's headers only for PPCContext and the PPC intrinsics (header-only); src/lite/rex/ shadows the SDK's cvar /
# logging / hook headers. Built with the trimmed build (it loads neon_core.xex).
if(NEON_TRIMMED AND (TARGET neon_native OR NEON_LITE_ONLY) AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/generated/lite/sources.cmake")
    include(generated/lite/sources.cmake)
    add_library(neon_lite_sdk INTERFACE)
    target_include_directories(neon_lite_sdk INTERFACE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/lite   # (first: our rex/cvar.h, rex/logging.h, rex/hook.h)
        $<TARGET_PROPERTY:rex::runtime,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(neon_lite_sdk INTERFACE $<TARGET_PROPERTY:rex::runtime,INTERFACE_COMPILE_DEFINITIONS>)
    target_link_libraries(neon_lite_sdk INTERFACE rex::simde fmt::fmt)

    add_library(neon_lite_recomp OBJECT ${LITE_SOURCES})
    target_include_directories(neon_lite_recomp BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lite)
    target_include_directories(neon_lite_recomp PRIVATE ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/src
                               ${CMAKE_CURRENT_SOURCE_DIR}/generated/lite)
    target_link_libraries(neon_lite_recomp PRIVATE neon_lite_sdk)
    rexglue_apply_target_settings(neon_lite_recomp)
    rexglue_apply_recomp_settings(neon_lite_recomp "${CMAKE_CURRENT_SOURCE_DIR}/generated/lite/neon_pch.h")
    if(CMAKE_SYSTEM_PROCESSOR MATCHES "arm64|aarch64" OR CMAKE_OSX_ARCHITECTURES MATCHES "arm64")
        target_compile_options(neon_lite_recomp PRIVATE -ffp-contract=off)   # (ARM: the -march level is x86's)
    else()
        target_compile_options(neon_lite_recomp PRIVATE -march=${NEON_CPU_LEVEL} -ffp-contract=off)
    endif()

    add_executable(neon_lite WIN32
        src/neon_native.cpp
        src/native_driver.cpp
        src/nd3d.cpp
        src/nrender.cpp
        src/audio.cpp
        src/miniaudio_impl.cpp
        src/show_pad.cpp
        src/neon_core.cpp
        src/native_ui.cpp
        src/music_picker.cpp
        src/lite_runtime.cpp
        ../src/menu.cpp
        ../src/pixfont.cpp
        ../src/controls.cpp
        ../src/settings.cpp
        $<$<PLATFORM_ID:Windows>:res/neon.rc>
    )
    target_include_directories(neon_lite BEFORE PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src/lite
                               ${CMAKE_CURRENT_SOURCE_DIR}/../third_party/SDL/include)
    target_include_directories(neon_lite PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/../src
        ${CMAKE_CURRENT_SOURCE_DIR}/generated/lite
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/miniaudio
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/stb)
    if(WIN32)
        target_link_libraries(neon_lite PRIVATE neon_lite_recomp neon_lite_sdk "${NEON_SDL_LIB}" bcrypt ole32 dwmapi
                              setupapi winmm imm32 version oleaut32 uuid cfgmgr32 advapi32 shell32 user32 gdi32)
    elseif(APPLE)
        # the macOS port: the collection's static SDL (tools/build_mac.sh first), the Core Audio system audio tap
        # and the Lightshow's frames (show_frames) from the collection's src/
        set(NEON_SDL_LIB "${CMAKE_CURRENT_SOURCE_DIR}/../build/third_party/SDL/libSDL3.a")
        if(NOT EXISTS "${NEON_SDL_LIB}")
            message(WARNING "neon_lite needs the collection's SDL: run ../tools/build_mac.sh first (${NEON_SDL_LIB})")
        endif()
        enable_language(OBJCXX)
        target_sources(neon_lite PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../src/mac_audio.mm
                       ${CMAKE_CURRENT_SOURCE_DIR}/../src/show_frames.cpp)
        set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/../src/mac_audio.mm PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        target_link_libraries(neon_lite PRIVATE neon_lite_recomp neon_lite_sdk "${NEON_SDL_LIB}"
            "-framework AVFoundation" "-framework AudioToolbox" "-framework Carbon" "-framework Cocoa"
            "-framework CoreAudio" "-framework CoreMedia" "-framework CoreVideo" "-framework ForceFeedback"
            "-framework Foundation" "-framework GameController" "-framework IOKit" "-framework Metal"
            "-framework QuartzCore" "-weak_framework CoreHaptics" "-weak_framework UniformTypeIdentifiers")
    endif()
    target_compile_definitions(neon_lite PRIVATE NEON_VERSION="${PROJECT_VERSION}" NEON_TRIMMED=1 NEON_LITE=1)
    rexglue_apply_target_settings(neon_lite)
endif()
