#!/bin/sh
# The Linux port's build (gcc or clang, CMake, Ninja, make; linux/Containerfile lists the packages): fetches what
# third_party needs if it isn't there, builds the two libretro cores as .so, then build/ (launcher, Psychedelia,
# Colourspace, the VLM, VLM-2) and tripatron/build/tripatron. Disks: Private/ as on Windows (CLAUDE.md "Layout").
#   tools/build_linux.sh [cores]        (JOBS=<n> threads, default 12)
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"
JOBS="${JOBS:-12}"

# Every download pinned, as tools/build_mac.sh. An existing folder is left as it is.
fetch() {   # folder, git URL, tag or commit
  [ -d "$1" ] && return
  mkdir -p "$1"
  git -C "$1" init -q
  git -C "$1" fetch -q --depth 1 "$2" "$3"
  git -C "$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
}
fetch third_party/SDL https://github.com/libsdl-org/SDL.git release-3.4.16
fetch third_party/miniaudio https://github.com/mackron/miniaudio.git 0.11.21
fetch third_party/vice-libretro https://github.com/libretro/vice-libretro.git 9dba3735d988a857a596cabcc0281ad20bcc90e4
fetch third_party/libretro-atari800 https://github.com/libretro/libretro-atari800.git 87ed799f7c7f4366f4253169a1cddc7efb9ab80d
fetch tripatron/third_party/musashi https://github.com/kstenerud/Musashi.git 313ebf1bd9f4d0d93341eb5ce21fd8a119e9dbdd
[ -d tripatron/third_party/miniaudio ] || cp -R third_party/miniaudio tripatron/third_party/miniaudio

mkdir -p logs
make -C third_party/vice-libretro platform=unix EMUTYPE=x64 -j"$JOBS" >logs/vice.log 2>&1 || { tail -20 logs/vice.log; exit 1; }
make -C third_party/libretro-atari800 platform=unix -j"$JOBS" >logs/atari800.log 2>&1 || { tail -20 logs/atari800.log; exit 1; }
[ "$1" = cores ] && exit 0

cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release >logs/cmake.log
ninja -C build -j"$JOBS" ${NINJA_ARGS}
cmake -S tripatron -B tripatron/build -G Ninja -DCMAKE_BUILD_TYPE=Release >logs/cmake-trip.log
ninja -C tripatron/build -j"$JOBS" ${NINJA_ARGS}
echo "built: build/lightsynth (start here), build/psychedelia colourspace vlm vlm2, tripatron/build/tripatron"
