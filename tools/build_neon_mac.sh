#!/bin/sh
# Neon on macOS (the port, Apple silicon): neon_lite, as the Windows package ships it (neon/NATIVE.md) - the
# recompiled code Neon reaches, on our own runtime (src/lite_runtime.cpp), drawn by nrender on SDL's GPU API (Metal).
# No SDK libraries in the result: the ReXGlue SDK is needed only to build it (its codegen and headers).
#   1. the SDK at the commit the Windows build uses (bd833a2a) + the Galaga Legions DX port's patches 0001-0010 (at a
#      fixed commit of that repo) + neon/patches/rexglue-sdk/0011, built with its mac-arm64 preset and installed to
#      neon/third_party/rexglue-sdk/mac-arm64 (once; it takes a while)
#   2. codegen from Private/Neon/dash.xex (which you supply) -> neon/generated/default, then Tools/trim.py and
#      Tools/lite.py -> generated/trimmed, generated/lite
#   3. neon_lite -> neon/out/build/mac-lite/neon_lite (the collection's SDL: run tools/build_mac.sh first)
#   tools/build_neon_mac.sh          what is missing, then neon_lite
#   tools/build_neon_mac.sh sdk      rebuild the SDK
#   tools/build_neon_mac.sh codegen  run codegen, trim and lite again (after an SDK or trace change)
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NEON="$ROOT/neon"
TP="$NEON/third_party"
SDK_SRC="$TP/rexglue-sdk-src"
SDK="$TP/rexglue-sdk/mac-arm64"
SDK_COMMIT=bd833a2ab69d305f99ddf57418fc38ffec8af93d
GALAGA_COMMIT=c1522259bfac9d66e46e8b376397d7c8c3f555ad   # jedeyesniv-art/Galaga-Legions-DX-PC-Recomp: its SDK patches
JOBS="$(sysctl -n hw.ncpu)"
mkdir -p "$TP"

fetch() {   # folder, git URL, tag or commit (pinned; an existing folder is left as it is)
  [ -d "$1" ] && return
  mkdir -p "$1"
  git -C "$1" init -q
  git -C "$1" fetch -q --depth 1 "$2" "$3"
  git -C "$1" -c advice.detachedHead=false checkout -q FETCH_HEAD
}

[ -f "$ROOT/Private/Neon/dash.xex" ] || { echo "Private/Neon/dash.xex is missing (see README: the Internet Archive)"; exit 1; }
[ -f "$ROOT/build/third_party/SDL/libSDL3.a" ] || { echo "run tools/build_mac.sh first (neon_lite links the collection's SDL)"; exit 1; }
fetch "$TP/miniaudio" https://github.com/mackron/miniaudio.git 0.11.21
fetch "$TP/stb" https://github.com/nothings/stb.git 6b5799bae8a1fe3792691ef4b72ae26434c3e799

# ---- 1. the SDK ----
if [ "$1" = sdk ] || [ ! -f "$SDK/lib/cmake/rexglue/rexglueConfig.cmake" ]; then
  if [ ! -d "$SDK_SRC" ]; then
    git clone -q https://github.com/rexglue/rexglue-sdk.git "$SDK_SRC"
    git -C "$SDK_SRC" -c advice.detachedHead=false checkout -q "$SDK_COMMIT"
    git -C "$SDK_SRC" submodule update --init --recursive -q
    mkdir -p "$TP/patches"
    for p in 0001-Shared-memory-streaming-blocks-shared_memory_streami 0002-Command-processor-precise-WAIT_REG_MEM-poll-step-gpu \
             0003-Input-re-enumerate-devices-at-most-every-input_devic 0004-Memory-free-page-search-hints-in-BaseHeap-AllocRange \
             0005-SDL-input-cache-each-pad-s-joystick-instance-id 0006-Shared-memory-allow-streaming-blocks-with-the-scaled \
             0007-Filesystem-optional-read-filter-for-host-files-SetFi 0008-Graphics-optional-app-draw-filter-SetDrawRegisterFil \
             0009-Runtime-game-data-can-be-a-package-file-STFS 0010-Filesystem-the-read-filter-also-sees-package-STFS-fi; do
      curl -sfL -o "$TP/patches/$p.patch" \
        "https://raw.githubusercontent.com/jedeyesniv-art/Galaga-Legions-DX-PC-Recomp/$GALAGA_COMMIT/patches/rexglue-sdk/$p.patch"
    done
    cp "$NEON"/patches/rexglue-sdk/0011-*.patch "$TP/patches/"
    git -C "$SDK_SRC" -c user.name=port -c user.email=port@localhost am -q "$TP"/patches/*.patch
  fi
  (cd "$SDK_SRC" && cmake --preset mac-arm64 -DREXGLUE_ENABLE_TRACY=OFF >/dev/null &&
   cmake --build out/build/mac-arm64 --config Release -j"$JOBS" &&
   cmake --install out/build/mac-arm64 --config Release --prefix "$SDK" >/dev/null)
  [ "$1" = sdk ] && exit 0
fi

# ---- 2. codegen, trim, lite ----
cd "$NEON"
if [ "$1" = codegen ] || [ ! -f generated/default/sources.cmake ]; then
  # (codegen rewrites the SDK version into neon_manifest.toml and generated/rexglue.cmake: put back after)
  cp neon_manifest.toml "$TP/neon_manifest.toml.keep" && cp generated/rexglue.cmake "$TP/rexglue.cmake.keep"
  "$SDK/bin/rexglue" codegen neon_manifest.toml
  mv "$TP/neon_manifest.toml.keep" neon_manifest.toml && mv "$TP/rexglue.cmake.keep" generated/rexglue.cmake
fi
if [ "$1" = codegen ] || [ ! -f generated/lite/sources.cmake ]; then
  python3 -I Tools/trim.py "$ROOT/Private/Neon/dash.xex" Tools/trim_traces/*.txt
  python3 -I Tools/lite.py
fi

# ---- 3. neon_lite ----
OUT=out/build/mac-lite
[ -f "$OUT/build.ninja" ] || cmake -S . -B "$OUT" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang \
  -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_OSX_ARCHITECTURES=arm64 -DCMAKE_PREFIX_PATH="$SDK" -DNEON_TRIMMED=ON \
  -DNEON_LITE_ONLY=ON >/dev/null
ninja -C "$OUT" neon_lite
echo "built: neon/$OUT/neon_lite (the package's Neon/neon)"
