#!/bin/sh
# A development app bundle for the macOS port: build/Lightsynth Collection.app, a wrapper that starts build/lightsynth.
# It exists so macOS can ask for "System Audio Recording" (the synths hear what the Mac plays: src/mac_audio.mm): that
# permission goes to an app whose Info.plist says why (NSAudioCaptureUsageDescription); a bare binary started from a
# shell just gets silence. The programs the launcher starts are covered by the same permission.
# Proper packaging (everything inside the bundle, icons, signing) comes later.
set -e
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
APP="$ROOT/build/Lightsynth Collection.app"
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
cat > "$APP/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>Lightsynth Collection</string>
  <key>CFBundleDisplayName</key><string>Lightsynth Collection</string>
  <key>CFBundleIdentifier</key><string>io.github.lightsynth-collection.dev</string>
  <key>CFBundleExecutable</key><string>lightsynth-launch</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleVersion</key><string>1.1</string>
  <key>CFBundleShortVersionString</key><string>1.1</string>
  <key>LSMinimumSystemVersion</key><string>14.2</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSCameraUsageDescription</key>
  <string>During the Lightshow, Lightsynth Camera shows you in front of it in video calls.</string>
  <key>NSAudioCaptureUsageDescription</key>
  <string>The light synths play along to whatever music your Mac is playing.</string>
</dict>
</plist>
EOF
cat > "$APP/Contents/MacOS/lightsynth-launch" <<'EOF'
#!/bin/sh
# (the bundle sits in build/: the launcher is three folders up)
exec "$(cd "$(dirname "$0")/../../.." && pwd)/lightsynth" "$@"
EOF
chmod +x "$APP/Contents/MacOS/lightsynth-launch"
codesign --force --sign - "$APP" >/dev/null 2>&1 || true
echo "made $APP"
