#!/usr/bin/env bash
set -euo pipefail

VERSION="${1:-1.0.0}"
BUILD_DIR="${2:-build-linux}"
ARCH="${3:-amd64}"

ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
DIST="$ROOT/dist"
PKG_ROOT="$(mktemp -d /tmp/animated-cursor-deb.XXXXXX)"
trap 'rm -rf "$PKG_ROOT"' EXIT
BIN="$ROOT/$BUILD_DIR/AnimatedCursor"

if [[ ! -x "$BIN" ]]; then
  echo "Binary not found: $BIN" >&2
  exit 1
fi

rm -rf "$PKG_ROOT"
mkdir -p "$PKG_ROOT/DEBIAN"
chmod 755 "$PKG_ROOT/DEBIAN"
mkdir -p "$PKG_ROOT/usr/bin"
mkdir -p "$PKG_ROOT/usr/share/animated-cursor/themes"
mkdir -p "$PKG_ROOT/usr/share/applications"
mkdir -p "$PKG_ROOT/usr/share/icons/hicolor/128x128/apps"
mkdir -p "$PKG_ROOT/usr/share/doc/animated-cursor"

cp "$BIN" "$PKG_ROOT/usr/bin/animated-cursor"
chmod 755 "$PKG_ROOT/usr/bin/animated-cursor"
cp -r "$ROOT/themes/"* "$PKG_ROOT/usr/share/animated-cursor/themes/"
cp "$ROOT/packaging/linux/animated-cursor.desktop" "$PKG_ROOT/usr/share/applications/animated-cursor.desktop"
cp "$ROOT/LICENSE" "$ROOT/README.md" "$PKG_ROOT/usr/share/doc/animated-cursor/"

if [[ -f "$ROOT/$BUILD_DIR/test_icon_128.png" ]]; then
  cp "$ROOT/$BUILD_DIR/test_icon_128.png" "$PKG_ROOT/usr/share/icons/hicolor/128x128/apps/animated-cursor.png"
fi

cat > "$PKG_ROOT/DEBIAN/control" <<EOF
Package: animated-cursor
Version: ${VERSION}
Section: utils
Priority: optional
Architecture: ${ARCH}
Depends: libc6, libx11-6, libxfixes3
Maintainer: AnimatedCursor Contributors
Description: Lightweight cross-platform C++20 animated cursor engine
 Supports custom .ani anime cursor packs (e.g. Anya), CatCursor-style cat,
 and soft-body slime themes with a unified portable Canvas2D renderer.
EOF

mkdir -p "$DIST"
DEB_OUT="$DIST/AnimatedCursor-Linux-x64.deb"
TAR_OUT="$DIST/AnimatedCursor-Linux-x64.tar.gz"
dpkg-deb --root-owner-group --build "$PKG_ROOT" "$DEB_OUT"

STAGE_TAR="$DIST/AnimatedCursor-Linux-x64"
rm -rf "$STAGE_TAR"
mkdir -p "$STAGE_TAR/themes"
cp "$BIN" "$STAGE_TAR/animated-cursor"
chmod 755 "$STAGE_TAR/animated-cursor"
cp -r "$ROOT/themes/"* "$STAGE_TAR/themes/"
cp "$ROOT/LICENSE" "$ROOT/README.md" "$STAGE_TAR/"
tar -czf "$TAR_OUT" -C "$DIST" "AnimatedCursor-Linux-x64"

echo "Built: $DEB_OUT"
echo "Built: $TAR_OUT"
