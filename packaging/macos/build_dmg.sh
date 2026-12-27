#!/usr/bin/env bash
set -euo pipefail

VERSION="${1:-1.0.0}"
BUILD_DIR="${2:-build-macos}"
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DIST="$ROOT/dist"
APP="$DIST/AnimatedCursor.app"
BIN="$ROOT/$BUILD_DIR/AnimatedCursor"

if [[ ! -x "$BIN" ]]; then
  echo "Binary not found: $BIN" >&2
  exit 1
fi

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
mkdir -p "$APP/Contents/Resources/themes"

cp "$BIN" "$APP/Contents/MacOS/AnimatedCursor"
chmod 755 "$APP/Contents/MacOS/AnimatedCursor"
cp "$ROOT/packaging/macos/Info.plist" "$APP/Contents/Info.plist"
/usr/libexec/PlistBuddy -c "Set :CFBundleShortVersionString $VERSION" "$APP/Contents/Info.plist" || true
/usr/libexec/PlistBuddy -c "Set :CFBundleVersion $VERSION" "$APP/Contents/Info.plist" || true
cp -r "$ROOT/themes/"* "$APP/Contents/Resources/themes/"

if [[ -f "$ROOT/$BUILD_DIR/test_icon_128.png" ]] && command -v sips >/dev/null && command -v iconutil >/dev/null; then
  ICONSET="$DIST/AppIcon.iconset"
  rm -rf "$ICONSET"
  mkdir -p "$ICONSET"
  SRC_ICON="$ROOT/$BUILD_DIR/test_icon_128.png"
  for sz in 16 32 128 256 512; do
    sips -z "$sz" "$sz" "$SRC_ICON" --out "$ICONSET/icon_${sz}x${sz}.png" >/dev/null
    sz2=$((sz * 2))
    sips -z "$sz2" "$sz2" "$SRC_ICON" --out "$ICONSET/icon_${sz}x${sz}@2x.png" >/dev/null
  done
  iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/AppIcon.icns" || true
  rm -rf "$ICONSET"
fi

# Ad-hoc signature so macOS runs locally compiled universal binary cleanly.
codesign --force --deep --sign - "$APP"

DMG_STAGE="$DIST/dmg-stage"
rm -rf "$DMG_STAGE"
mkdir -p "$DMG_STAGE"
cp -R "$APP" "$DMG_STAGE/"
ln -s /Applications "$DMG_STAGE/Applications"

DMG_OUT="$DIST/AnimatedCursor-macOS-universal.dmg"
ZIP_OUT="$DIST/AnimatedCursor-macOS-universal.zip"
rm -f "$DMG_OUT" "$ZIP_OUT"
hdiutil create -volname "AnimatedCursor" -srcfolder "$DMG_STAGE" -ov -format UDZO "$DMG_OUT"
(cd "$DIST" && ditto -c -k --keepParent "AnimatedCursor.app" "AnimatedCursor-macOS-universal.zip")

echo "Built: $DMG_OUT"
echo "Built: $ZIP_OUT"
