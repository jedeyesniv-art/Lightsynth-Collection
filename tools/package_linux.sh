#!/bin/sh
# The Linux port's package: dist/linux/lightsynth-collection/, laid out as the Windows package
# (tools/package_collection.ps1), from build/ and tripatron/build/ (tools/build_linux.sh) and, when it was built, Neon
# (tools/build_neon_linux.sh). It runs from there as it is; linux/build_rpm.sh makes the RPM from it.
# Neon comes without its data: dash.xex is the player's to drop on the launcher.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PKG="$ROOT/dist/linux/lightsynth-collection"
NEON="$ROOT/neon/out/build/linux-lite/neon_lite"
need() { [ -e "$1" ] || { echo "missing: $1" >&2; exit 1; }; echo "$1"; }
licences() {   # folder: ours + the collection's notices + SDL + miniaudio
  mkdir -p "$1/licenses"
  cp "$ROOT/LICENSE" "$1/licenses/LICENSE.txt"
  cp "$ROOT/licenses/THIRD-PARTY-NOTICES.txt" "$1/licenses/"
  cp "$(need "$ROOT/third_party/SDL/LICENSE.txt")" "$1/licenses/SDL-zlib.txt"
  cp "$(need "$ROOT/third_party/miniaudio/LICENSE")" "$1/licenses/miniaudio.txt"
}
program() {   # folder, program
  mkdir -p "$PKG/$1/game"
  install -s -m 755 "$(need "$2")" "$PKG/$1/"
  licences "$PKG/$1"
}

rm -rf "$PKG"
mkdir -p "$PKG/art" "$PKG/manuals"
install -s -m 755 "$(need "$ROOT/build/lightsynth")" "$PKG/"
cp "$ROOT"/Art/panels/*.png "$PKG/art/"
for f in "$ROOT"/Private/manuals/*.txt "$ROOT"/Private/manuals/*.pdf; do [ ! -e "$f" ] || cp "$f" "$PKG/manuals/"; done
cp "$ROOT/linux/README.txt" "$PKG/"
licences "$PKG"

program Psychedelia "$ROOT/build/psychedelia"
install -s -m 755 "$(need "$ROOT/build/vice_x64_libretro.so")" "$PKG/Psychedelia/"
cp "$(need "$ROOT/Private/Psychedelia (1984)(Llamasoft).d64")" "$PKG/Psychedelia/game/"
cp "$ROOT/third_party/vice-libretro/COPYING" "$PKG/Psychedelia/licenses/VICE-GPL-2.txt"
program Colourspace "$ROOT/build/colourspace"
install -s -m 755 "$(need "$ROOT/build/atari800_libretro.so")" "$PKG/Colourspace/"
cp "$(need "$ROOT/Private/Antic Colourspace/Colourspace A.atr")" "$PKG/Colourspace/game/"
cp "$ROOT/third_party/vice-libretro/COPYING" "$PKG/Colourspace/licenses/ATARI800-GPL-2.txt"   # (the same GPL-2 text)
program "Virtual Light Machine" "$ROOT/build/vlm"
cp "$(need "$ROOT/VirtualLightMachine.jag")" "$PKG/Virtual Light Machine/game/"
program VLM-2 "$ROOT/build/vlm2"
cp "$(need "$ROOT/Private/VLM2/vlm2.dat")" "$PKG/VLM-2/game/"
cp "$ROOT/licenses/VLM2-Nuon-MIT.txt" "$ROOT/licenses/miniz-LICENSE.txt" "$PKG/VLM-2/licenses/"
program Trip-A-Tron "$ROOT/tripatron/build/tripatron"
mkdir -p "$PKG/Trip-A-Tron/game/Trip-A-Tron" "$PKG/Trip-A-Tron/game/Colourspace ST"
for f in MANUAL.TXT RUN_ME.PRG TRIP1.BWE TRIP1.TOS; do cp "$(need "$ROOT/Private/Trip-A-Tron/$f")" "$PKG/Trip-A-Tron/game/Trip-A-Tron/"; done
cp "$(need "$ROOT/Private/colour_space_llamasoft.msa")" "$PKG/Trip-A-Tron/game/Colourspace ST/"
cp "$ROOT"/tripatron/licenses/* "$PKG/Trip-A-Tron/licenses/"
if [ -x "$NEON" ]; then
  program Neon "$NEON"
  mv "$PKG/Neon/neon_lite" "$PKG/Neon/neon"
  cp "$ROOT"/neon/licenses/* "$PKG/Neon/licenses/"
else
  echo "(no Neon build: packaged without it)"
fi
# nothing of the player's own may slip in
if find "$PKG" -iname '*.xex' -o -iname 'nuon.*' -o -iname '*.bin' -o -name userdata | grep .; then echo "remove these" >&2; exit 1; fi
chmod -R u=rwX,go=rX "$PKG"
echo "made $PKG ($(du -sh "$PKG" | cut -f1))"
