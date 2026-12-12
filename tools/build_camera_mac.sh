#!/bin/sh
# Lightsynth Camera (macOS): camera/project.yml -> dist/mac/Lightsynth Camera.app (the camera extension inside).
#   LIGHTSYNTH_TEAM=<team id> tools/build_camera_mac.sh
# Needs Xcode signed in to an Apple developer team (system extensions can't be ad-hoc signed; the build registers the
# app ids and this Mac with that team) and XcodeGen (brew install xcodegen). Install: copy the app to /Applications, open it, Install Camera, approve it in
# System Settings > General > Login Items & Extensions.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
[ -n "$LIGHTSYNTH_TEAM" ] || { echo "set LIGHTSYNTH_TEAM to your Apple developer team id (Xcode > Settings > Accounts)"; exit 1; }
cd "$ROOT/camera"
# the collection's icon (git-ignored; made from res/icons/lightsynth.png)
ICONSET="$(mktemp -d)/Lightsynth.iconset"
mkdir -p "$ICONSET"
for s in 16 32 128 256; do
  sips -z $s $s "$ROOT/res/icons/lightsynth.png" --out "$ICONSET/icon_${s}x${s}.png" >/dev/null
  sips -z $((s * 2)) $((s * 2)) "$ROOT/res/icons/lightsynth.png" --out "$ICONSET/icon_${s}x${s}@2x.png" >/dev/null
done
iconutil -c icns "$ICONSET" -o App/Lightsynth.icns
xcodegen generate --quiet
OUT="$ROOT/camera/out"
xcodebuild -project LightsynthCamera.xcodeproj -scheme LightsynthCamera -configuration Release \
  -derivedDataPath "$OUT" DEVELOPMENT_TEAM="$LIGHTSYNTH_TEAM" -allowProvisioningUpdates -allowProvisioningDeviceRegistration -quiet build
mkdir -p "$ROOT/dist/mac"
rm -rf "$ROOT/dist/mac/Lightsynth Camera.app"
ditto "$OUT/Build/Products/Release/Lightsynth Camera.app" "$ROOT/dist/mac/Lightsynth Camera.app"
codesign --verify --deep --strict "$ROOT/dist/mac/Lightsynth Camera.app" && echo "made dist/mac/Lightsynth Camera.app"
