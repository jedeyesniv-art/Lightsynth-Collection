#!/bin/sh
# Neon on macOS (the port, Apple silicon): the ReXGlue SDK at the commit the Windows build uses (bd833a2a) + the
# Galaga Legions DX port's patches 0001-0010 + neon/patches/rexglue-sdk/0011, built with its mac-arm64 preset
# (Vulkan through MoltenVK) and installed to neon/third_party/rexglue-sdk/mac-arm64; then Neon itself - the whole
# dashboard recompiled (codegen from Private/Neon/dash.xex, which you supply) ->
# neon/out/build/mac-arm64-release/neon, where the launcher finds it. The SDK build takes a while (once).
#   tools/build_neon_mac.sh          SDK if not installed yet, then Neon
#   tools/build_neon_mac.sh sdk      rebuild the SDK
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
NEON="$ROOT/neon"
TP="$NEON/third_party"
SDK_SRC="$TP/rexglue-sdk-src"
SDK="$TP/rexglue-sdk/mac-arm64"
JOBS="$(sysctl -n hw.ncpu)"
mkdir -p "$TP"

[ -f "$ROOT/Private/Neon/dash.xex" ] || { echo "Private/Neon/dash.xex is missing (see README: the Internet Archive)"; exit 1; }
[ -d "$TP/miniaudio" ] || git clone -q --depth 1 -b 0.11.21 https://github.com/mackron/miniaudio.git "$TP/miniaudio"
[ -d "$TP/stb" ] || git clone -q --depth 1 https://github.com/nothings/stb.git "$TP/stb"

if [ "$1" = sdk ] || [ ! -f "$SDK/lib/cmake/rexglue/rexglueConfig.cmake" ]; then
  if [ ! -d "$SDK_SRC" ]; then
    git clone -q https://github.com/rexglue/rexglue-sdk.git "$SDK_SRC"
    git -C "$SDK_SRC" checkout -q bd833a2ab69d305f99ddf57418fc38ffec8af93d
    git -C "$SDK_SRC" submodule update --init --recursive -q
    mkdir -p "$TP/patches"
    for p in 0001-Shared-memory-streaming-blocks-shared_memory_streami 0002-Command-processor-precise-WAIT_REG_MEM-poll-step-gpu \
             0003-Input-re-enumerate-devices-at-most-every-input_devic 0004-Memory-free-page-search-hints-in-BaseHeap-AllocRange \
             0005-SDL-input-cache-each-pad-s-joystick-instance-id 0006-Shared-memory-allow-streaming-blocks-with-the-scaled \
             0007-Filesystem-optional-read-filter-for-host-files-SetFi 0008-Graphics-optional-app-draw-filter-SetDrawRegisterFil \
             0009-Runtime-game-data-can-be-a-package-file-STFS 0010-Filesystem-the-read-filter-also-sees-package-STFS-fi; do
      curl -sfL -o "$TP/patches/$p.patch" \
        "https://raw.githubusercontent.com/jedeyesniv-art/Galaga-Legions-DX-PC-Recomp/HEAD/patches/rexglue-sdk/$p.patch"
    done
    cp "$NEON"/patches/rexglue-sdk/0011-*.patch "$TP/patches/"
    git -C "$SDK_SRC" -c user.name=port -c user.email=port@localhost am -q "$TP"/patches/*.patch
  fi
  (cd "$SDK_SRC" && cmake --preset mac-arm64 -DREXGLUE_ENABLE_TRACY=OFF >/dev/null &&
   cmake --build out/build/mac-arm64 --config Release -j"$JOBS" &&
   cmake --install out/build/mac-arm64 --config Release --prefix "$SDK" >/dev/null)
  [ "$1" = sdk ] && exit 0
fi

cd "$NEON"
[ -f out/build/mac-arm64-release/build.ninja ] || cmake --preset mac-arm64-release -DCMAKE_PREFIX_PATH="$SDK" >/dev/null
cmake --build --preset mac-arm64-release -j"$JOBS"
echo "built: neon/out/build/mac-arm64-release/neon"
