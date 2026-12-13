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

# Every download pinned (a tag, or a commit for projects without releases): the build is the same whenever it runs.
# An existing folder is left as it is - delete it to fetch the pinned one again.
fetch() {   # folder, git URL, tag or commit
  [ -d "$1" ] && return
  mkdir -p "$1"
  git -C "$1" init -q
  git -C "$1" fetch -q --depth 1 "$2" "$3"
  git -C "$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
}
fetch third_party/SDL https://github.com/libsdl-org/SDL.git release-3.4.16
fetch third_party/miniaudio https://github.com/mackron/miniaudio.git 0.11.21
fetch third_party/sse2neon https://github.com/DLTcollab/sse2neon.git 2272251cc3ad9cba8b8c47c4065811cfb396b802
fetch third_party/vice-libretro https://github.com/libretro/vice-libretro.git 9dba3735d988a857a596cabcc0281ad20bcc90e4
fetch third_party/libretro-atari800 https://github.com/libretro/libretro-atari800.git 87ed799f7c7f4366f4253169a1cddc7efb9ab80d
fetch tripatron/third_party/musashi https://github.com/kstenerud/Musashi.git 313ebf1bd9f4d0d93341eb5ce21fd8a119e9dbdd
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
