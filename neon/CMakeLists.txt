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
