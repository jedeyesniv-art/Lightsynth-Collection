#!/bin/sh
# The macOS port's package: dist/mac/Lightsynth Collection.app (Apple silicon, macOS 14.2+), built from build/,
# tripatron/build/ and neon/out/build/mac-lite/ (neon_lite) (tools/build_mac.sh, tools/build_neon_mac.sh).
#
# Inside, Contents/Resources/package/ is the collection laid out as the Windows package (tools/package_collection.ps1):
#   lightsynth, art/, manuals/, licenses/, README.txt
#   Psychedelia/  Colourspace/  Virtual Light Machine/  VLM-2/  Trip-A-Tron/  Neon/   (each: program, game/, licenses/)
# The programs write next to themselves (userdata/, Trip-A-Tron's install, a dropped dash.xex / nuon.zip), which a
# signed app bundle must not have done to it - so Contents/MacOS/lightsynth-start copies the package to
# ~/Library/Application Support/Lightsynth Collection/ when the app is new or changed (ditto: merged, so userdata/ and
# anything dropped there stay) and runs the launcher from there. The app is the process macOS asks for "System Audio
# Recording" (Info.plist NSAudioCaptureUsageDescription), and everything the launcher starts is covered by it.
#
#   tools/package_mac.sh            the local package: Neon/game/dash.xex and VLM-2/game/nuon.zip from Private/ if there
#   tools/package_mac.sh --public   neither (as the Windows release: the user supplies them)
# Ad-hoc signed: it runs on this Mac. Another Mac blocks an unsigned download; that needs a Developer ID and
# notarisation.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PUBLIC=0
[ "$1" = "--public" ] && PUBLIC=1
APP="$ROOT/dist/mac/Lightsynth Collection.app"
PKG="$APP/Contents/Resources/package"
NEON_BUILD="$ROOT/neon/out/build/mac-lite"

need() { [ -e "$1" ] || { echo "missing: $1" >&2; exit 1; }; echo "$1"; }
licences() {   # folder: ours + the collection's notices + SDL + miniaudio
  mkdir -p "$1/licenses"
  cp "$(need "$ROOT/LICENSE")" "$1/licenses/LICENSE.txt"
  cp "$(need "$ROOT/licenses/THIRD-PARTY-NOTICES.txt")" "$1/licenses/"
  cp "$(need "$ROOT/third_party/SDL/LICENSE.txt")" "$1/licenses/SDL-zlib.txt"
  cp "$(need "$ROOT/third_party/miniaudio/LICENSE")" "$1/licenses/miniaudio.txt"
}

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$PKG"

# ---- the collection ----
cp "$(need "$ROOT/build/lightsynth")" "$PKG/lightsynth"
mkdir -p "$PKG/art" "$PKG/manuals"
cp "$ROOT"/Art/panels/*.png "$PKG/art/"
cp "$(need "$ROOT/Private/manuals/csp.txt")" "$(need "$ROOT/Private/manuals/neon.txt")" "$PKG/manuals/"
cp "$(need "$ROOT/Private/manuals/trip.txt")" "$PKG/manuals/"
[ -f "$ROOT/Private/manuals/cst.txt" ] && cp "$ROOT/Private/manuals/cst.txt" "$PKG/manuals/"   # (Colourspace ST's readme)
licences "$PKG"

synth() {   # folder, program, core, disk
  mkdir -p "$PKG/$1/game" "$PKG/$1/system"
  cp "$(need "$ROOT/build/$2")" "$PKG/$1/"
  cp "$(need "$ROOT/build/$3")" "$PKG/$1/"
  cp "$(need "$4")" "$PKG/$1/game/"
  licences "$PKG/$1"
}
synth Psychedelia psychedelia vice_x64_libretro.dylib "$ROOT/Private/Psychedelia (1984)(Llamasoft).d64"
synth Colourspace colourspace atari800_libretro.dylib "$ROOT/Private/Antic Colourspace/Colourspace A.atr"

mkdir -p "$PKG/Virtual Light Machine/game"
cp "$(need "$ROOT/build/vlm")" "$PKG/Virtual Light Machine/"
cp "$(need "$ROOT/VirtualLightMachine.jag")" "$PKG/Virtual Light Machine/game/"
licences "$PKG/Virtual Light Machine"

mkdir -p "$PKG/VLM-2/game"
cp "$(need "$ROOT/build/vlm2")" "$PKG/VLM-2/"
cp "$(need "$ROOT/Private/VLM2/vlm2.dat")" "$PKG/VLM-2/game/"
[ $PUBLIC = 0 ] && [ -f "$ROOT/Private/VLM2/nuon.zip" ] && cp "$ROOT/Private/VLM2/nuon.zip" "$PKG/VLM-2/game/"
licences "$PKG/VLM-2"
cp "$(need "$ROOT/licenses/VLM2-Nuon-MIT.txt")" "$(need "$ROOT/licenses/miniz-LICENSE.txt")" "$PKG/VLM-2/licenses/"

mkdir -p "$PKG/Trip-A-Tron/game"
cp "$(need "$ROOT/tripatron/build/tripatron")" "$PKG/Trip-A-Tron/"
cp -R "$(need "$ROOT/Private/Trip-A-Tron")" "$PKG/Trip-A-Tron/game/"
# Colourspace ST runs in tripatron too: its shareware disk (public; the Windows package has it in the same place)
if [ -f "$ROOT/Private/colour_space_llamasoft.msa" ]; then
  mkdir -p "$PKG/Trip-A-Tron/game/Colourspace ST"
  cp "$ROOT/Private/colour_space_llamasoft.msa" "$PKG/Trip-A-Tron/game/Colourspace ST/"
else
  echo "(no Private/colour_space_llamasoft.msa: Colourspace ST packaged without its disk)"
fi
licences "$PKG/Trip-A-Tron"
cp "$ROOT"/tripatron/licenses/* "$PKG/Trip-A-Tron/licenses/"

if [ -x "$NEON_BUILD/neon_lite" ]; then
  # neon_lite as neon (as the Windows package): no SDK libraries; game/neon_core.xex made from Private/Neon/dash.xex
  # by Neon itself (--neon_install), never the dashboard file itself
  mkdir -p "$PKG/Neon/game"
  cp "$NEON_BUILD/neon_lite" "$PKG/Neon/neon"
  if [ $PUBLIC = 0 ] && [ -f "$ROOT/Private/Neon/dash.xex" ]; then
    "$PKG/Neon/neon" --neon_install="$ROOT/Private/Neon/dash.xex" --log_file=/dev/null >/dev/null
    rm -rf "$PKG/Neon/logs"
  fi
  licences "$PKG/Neon"
  cp "$ROOT"/neon/licenses/* "$PKG/Neon/licenses/"
  # what neon links (neon/Tools/package_portable.ps1's list): + fmt, simde (the SDK's headers) and stb_image
  SDKSRC="$ROOT/neon/third_party/rexglue-sdk-src/thirdparty"
  cp "$(need "$SDKSRC/fmt/LICENSE")" "$PKG/Neon/licenses/fmt-LICENSE.txt"
  cp "$(need "$SDKSRC/simde/COPYING")" "$PKG/Neon/licenses/simde-LICENSE.txt"
  sed -n '/^This software is available under 2 licenses/,$p' "$(need "$ROOT/neon/third_party/stb/stb_image.h")" \
    > "$PKG/Neon/licenses/stb-LICENSE.txt"
else
  echo "(no Neon build: tools/build_neon_mac.sh - packaged without it)"
fi

cat > "$PKG/README.txt" <<'EOF'
LIGHTSYNTH COLLECTION (macOS)
Jeff Minter's light synthesisers, 1984 - 2005, each one playing along to whatever music the Mac plays.

Open Lightsynth Collection. The first time, macOS asks to let it record system audio: allow it (System Settings >
Privacy & Security > Screen & System Audio Recording) - that is how the light synths hear your music. Without it
they still run, but don't react.

Your settings, logs and any files you drop on the launcher live in
~/Library/Application Support/Lightsynth Collection/ (the app copies itself there when it is new or updated).

Neon needs dash.xex of the Xbox 360 "Blades" dashboard 2.0.1888 (the Internet Archive: archive.org/details/
xbox360dashboardxexformat, "Xbox 360 Dashboard.zip", Dashboards/Blades/dash.xex): drop it on the launcher's window.
VLM-2 comes with its own data; Samsung's version of 2000 is an extra (nuon.zip from
www.nuon-dome.com/n501firmware.html, dropped there too, then chosen in VLM-2's menu).

Video calls: Lightsynth Camera (built separately: tools/build_camera_mac.sh) is a camera for Zoom, FaceTime and
other call apps that shows you in front of the running Lightshow - put it in Applications, open it, Install Camera,
approve it in System Settings, then choose "Lightsynth Camera" in the call (with the app's own background off).

Not on macOS yet: Add to Steam. Controls: as in the Windows README (pads, or the keyboard).
The source: https://github.com/jedeyesniv-art/Lightsynth-Collection
EOF

# what this package is: a new stamp makes the starter copy it again
STAMP="$(date -u +%Y%m%dT%H%M%SZ)-$(git -C "$ROOT" rev-parse --short HEAD 2>/dev/null || echo local)"
echo "$STAMP" > "$PKG/.package-stamp"

# ---- the app ----
cat > "$APP/Contents/MacOS/lightsynth-start" <<'EOF'
#!/bin/sh
# Copies the collection to Application Support when it is new or changed (keeping userdata/ and dropped files),
# then becomes its launcher - the same process, so macOS's permission for this app covers the light synths.
RES="$(cd "$(dirname "$0")/../Resources" && pwd)"
DST="$HOME/Library/Application Support/Lightsynth Collection"
if [ "$(cat "$DST/.package-stamp" 2>/dev/null)" != "$(cat "$RES/package/.package-stamp")" ]; then
  mkdir -p "$DST" && ditto "$RES/package" "$DST" || exit 1
fi
exec "$DST/lightsynth" "$@"
EOF
chmod +x "$APP/Contents/MacOS/lightsynth-start"

# the icon: res/icons/lightsynth.png (256 px) at the sizes macOS asks for
ICONSET="$(mktemp -d)/Lightsynth.iconset"
mkdir -p "$ICONSET"
for s in 16 32 64 128 256; do
  sips -z $s $s "$ROOT/res/icons/lightsynth.png" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
done
for s in 16 32 64 128; do cp "$ICONSET/icon_$((s * 2))x$((s * 2)).png" "$ICONSET/icon_${s}x${s}@2x.png"; done
sips -z 512 512 "$ROOT/res/icons/lightsynth.png" --out "$ICONSET/icon_256x256@2x.png" >/dev/null
rm -f "$ICONSET/icon_64x64.png"
iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/Lightsynth.icns"

VERSION="$(sed -n 's/^project(LightsynthCollection VERSION \([0-9.]*\).*/\1/p' "$ROOT/CMakeLists.txt")"
cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>Lightsynth Collection</string>
  <key>CFBundleDisplayName</key><string>Lightsynth Collection</string>
  <key>CFBundleIdentifier</key><string>io.github.lightsynth-collection</string>
  <key>CFBundleExecutable</key><string>lightsynth-start</string>
  <key>CFBundleIconFile</key><string>Lightsynth</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleVersion</key><string>$STAMP</string>
  <key>CFBundleShortVersionString</key><string>1.1 (macOS port, $VERSION)</string>
  <key>LSMinimumSystemVersion</key><string>14.2</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.entertainment</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSCameraUsageDescription</key>
  <string>During the Lightshow, Lightsynth Camera shows you in front of it in video calls.</string>
  <key>NSAudioCaptureUsageDescription</key>
  <string>The light synths play along to whatever music your Mac is playing.</string>
</dict>
</plist>
EOF
plutil -lint "$APP/Contents/Info.plist" >/dev/null

# ad-hoc signatures: every Mach-O inside, then the app
find "$PKG" -type f \( -perm -u+x -o -name '*.dylib' \) | while read -r f; do
  if file "$f" | grep -q Mach-O; then codesign --force --sign - "$f" >/dev/null 2>&1; fi
done
codesign --force --sign - "$APP" >/dev/null
codesign --verify --strict "$APP" && echo "made $APP ($(du -sh "$APP" | cut -f1), stamp $STAMP)"
