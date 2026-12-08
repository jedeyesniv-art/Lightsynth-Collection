#!/bin/sh
# The macOS port's build (Apple silicon or Intel; Xcode's clang, CMake, Ninja): fetches what third_party needs if it
# isn't there, builds the two libretro cores as .dylib, then build/ (launcher, Psychedelia, Colourspace, the VLM,
# VLM-2) and tripatron/build/tripatron. Disks: Private/ as on Windows (CLAUDE.md "Layout").
#   tools/build_mac.sh            everything
#   tools/build_mac.sh cores      just the cores
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
JOBS="$(sysctl -n hw.ncpu)"

fetch() {   # folder, git URL, [tag]
  [ -d "$1" ] && return
  if [ -n "$3" ]; then git clone -q --depth 1 -b "$3" "$2" "$1"; else git clone -q --depth 1 "$2" "$1"; fi
}
fetch third_party/SDL https://github.com/libsdl-org/SDL.git release-3.4.16
fetch third_party/miniaudio https://github.com/mackron/miniaudio.git 0.11.21
fetch third_party/sse2neon https://github.com/DLTcollab/sse2neon.git
fetch third_party/vice-libretro https://github.com/libretro/vice-libretro.git
fetch third_party/libretro-atari800 https://github.com/libretro/libretro-atari800.git
fetch tripatron/third_party/musashi https://github.com/kstenerud/Musashi.git
[ -d tripatron/third_party/miniaudio ] || cp -R third_party/miniaudio tripatron/third_party/miniaudio

# The cores' old zlib copies define fdopen away for any TARGET_OS_MAC, which the current SDK's stdio.h breaks on.
for f in third_party/vice-libretro/deps/libz/zutil.h third_party/libretro-atari800/deps/zlib/zutil.h \
         third_party/libretro-atari800/libretro/libretro-common/include/compat/zlib/zutil.h; do
  [ -f "$f" ] && sed -i '' 's/defined(MACOS) || defined(TARGET_OS_MAC)/defined(MACOS)/' "$f"
done
(cd third_party/vice-libretro && make platform=osx EMUTYPE=x64 -j"$JOBS" >/dev/null)
(cd third_party/libretro-atari800 && make platform=osx -j"$JOBS" >/dev/null)
[ "$1" = cores ] && exit 0

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
ninja -C build
cmake -S tripatron -B tripatron/build -G Ninja -DCMAKE_BUILD_TYPE=Release >/dev/null
ninja -C tripatron/build
echo "built: build/lightsynth (start here), build/psychedelia colourspace vlm vlm2, tripatron/build/tripatron"
