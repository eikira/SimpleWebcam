#!/bin/bash
# Builds SimpleWebcam.app (with the camera extension inside) and a .dmg.
#
#   ./build.sh                          unsigned test build: runs, but macOS will not install the camera
#   SIGN_MODE=developer-id TEAM_ID=ABCDE12345 CODESIGN_IDENTITY="Developer ID Application: Name (ABCDE12345)" \
#     APP_PROFILE=app.provisionprofile EXT_PROFILE=ext.provisionprofile ./build.sh
#
# Variables (all optional):
#   VERSION=<default: the file VERSION>  BUILD=1  ARCHS="arm64 x86_64"  OUT=<new folder name>
#   SIGN_MODE=adhoc|developer-id      TEAM_ID  CODESIGN_IDENTITY  APP_PROFILE  EXT_PROFILE
#   NOTARIZE=1 NOTARY_APPLE_ID NOTARY_PASSWORD (app-specific password)  [needs developer-id]
#   VBCABLE_PKG=/path/vb-cable-installer.pkg   (bundled unmodified; the app offers to install it)
set -euo pipefail
cd "$(dirname "$0")"

VERSION="${VERSION:-$(tr -d ' \r\n' < ../VERSION)}"   # default: the file VERSION in the repository root
BUILD="${BUILD:-1}"
ARCHS="${ARCHS:-arm64 x86_64}"
SIGN_MODE="${SIGN_MODE:-adhoc}"
TEAM_ID="${TEAM_ID:-}"
IDENT="${CODESIGN_IDENTITY:--}"
OUT="${OUT:-build-$(date +%Y%m%d-%H%M%S)}"
APP_ID="io.github.eikira.simplewebcam"
EXT_ID="io.github.eikira.simplewebcam.camera"
MINOS="13.0"

if [ -e "$OUT" ]; then echo "error: $OUT already exists; give OUT a new name (this script never deletes folders)"; exit 1; fi
if [ "$SIGN_MODE" = developer-id ]; then
  [ -n "$TEAM_ID" ] || { echo "error: SIGN_MODE=developer-id needs TEAM_ID"; exit 1; }
  [ "$IDENT" != "-" ] || { echo "error: SIGN_MODE=developer-id needs CODESIGN_IDENTITY"; exit 1; }
else
  TEAM_ID="${TEAM_ID:-UNSIGNED}"
fi

mkdir -p "$OUT/obj"
APP="$OUT/SimpleWebcam.app"
EXT="$APP/Contents/Library/SystemExtensions/$EXT_ID.systemextension"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources" "$EXT/Contents/MacOS" "$EXT/Contents/Resources"

fill() { # fill <template> <output>
  sed -e "s|@VERSION@|$VERSION|g" -e "s|@BUILD@|$BUILD|g" -e "s|@APP_ID@|$APP_ID|g" -e "s|@EXT_ID@|$EXT_ID|g" -e "s|@TEAM@|$TEAM_ID|g" "$1" > "$2"
}

echo "== compile ($ARCHS)"
APP_BINS=(); EXT_BINS=()
for a in $ARCHS; do
  swiftc -O -swift-version 5 -target "$a-apple-macos$MINOS" -module-name SimpleWebcam \
    -o "$OUT/obj/app-$a" Shared/*.swift App/*.swift
  swiftc -O -swift-version 5 -target "$a-apple-macos$MINOS" -module-name SimpleWebcamCamera \
    -o "$OUT/obj/ext-$a" Shared/*.swift Extension/*.swift
  APP_BINS+=("$OUT/obj/app-$a"); EXT_BINS+=("$OUT/obj/ext-$a")
done
lipo -create -output "$APP/Contents/MacOS/SimpleWebcam" "${APP_BINS[@]}"
lipo -create -output "$EXT/Contents/MacOS/SimpleWebcamCamera" "${EXT_BINS[@]}"

echo "== bundle"
fill packaging/App-Info.plist.in "$APP/Contents/Info.plist"
fill packaging/Ext-Info.plist.in "$EXT/Contents/Info.plist"
printf 'APPL????' > "$APP/Contents/PkgInfo"

# icon from the shared 256 px picture
ICONSET="$OUT/obj/AppIcon.iconset"; mkdir -p "$ICONSET"
SRC="../linux/res/simplewebcam.png"
for pair in "16 icon_16x16" "32 icon_16x16@2x" "32 icon_32x32" "64 icon_32x32@2x" "128 icon_128x128" "256 icon_128x128@2x" "256 icon_256x256"; do
  set -- $pair
  sips -z "$1" "$1" "$SRC" --out "$ICONSET/$2.png" >/dev/null
done
iconutil -c icns "$ICONSET" -o "$APP/Contents/Resources/AppIcon.icns"

if [ -n "${VBCABLE_PKG:-}" ]; then
  [ -f "$VBCABLE_PKG" ] || { echo "error: VBCABLE_PKG not found: $VBCABLE_PKG"; exit 1; }
  mkdir -p "$APP/Contents/Resources/VBCable"
  cp "$VBCABLE_PKG" "$APP/Contents/Resources/VBCable/vb-cable-installer.pkg"
  echo "   VB-CABLE package bundled (unmodified): $(shasum -a 256 "$VBCABLE_PKG" | cut -d' ' -f1)"
fi
cp ../LICENSE "$APP/Contents/Resources/LICENSE.txt"
cp ../docs/THIRD-PARTY-NOTICES.md "$APP/Contents/Resources/THIRD-PARTY-NOTICES.md"

echo "== sign ($SIGN_MODE)"
if [ "$SIGN_MODE" = developer-id ]; then
  fill packaging/App-DeveloperID.entitlements.in "$OUT/obj/app.entitlements"
  fill packaging/Ext.entitlements.in "$OUT/obj/ext.entitlements"
  [ -z "${APP_PROFILE:-}" ] || cp "$APP_PROFILE" "$APP/Contents/embedded.provisionprofile"
  [ -z "${EXT_PROFILE:-}" ] || cp "$EXT_PROFILE" "$EXT/Contents/embedded.provisionprofile"
  FLAGS=(--force --options runtime --timestamp --sign "$IDENT")
else
  cp packaging/App-AdHoc.entitlements "$OUT/obj/app.entitlements"
  cp packaging/App-AdHoc.entitlements "$OUT/obj/ext.entitlements"
  FLAGS=(--force --timestamp=none --sign -)
fi
codesign "${FLAGS[@]}" --entitlements "$OUT/obj/ext.entitlements" "$EXT"
codesign "${FLAGS[@]}" --entitlements "$OUT/obj/app.entitlements" "$APP"
codesign --verify --deep --strict --verbose=2 "$APP"

echo "== dmg"
STAGE="$OUT/obj/dmg"; mkdir -p "$STAGE"
cp -R "$APP" "$STAGE/"
ln -s /Applications "$STAGE/Applications"
cat > "$STAGE/READ ME FIRST.txt" <<TXT
SimpleWebcam $VERSION

1. Drag SimpleWebcam to Applications and start it from there (the camera can only be installed from /Applications).
2. Click "Install camera..." and approve it in System Settings > Privacy & Security.
3. Click "Install VB-CABLE..." for the virtual microphone, if it is not installed yet.
4. In your video app choose the camera "SimpleWebcam" and the microphone "VB-Cable".
TXT
DMG="$OUT/SimpleWebcam-$VERSION-macOS.dmg"
hdiutil create -volname "SimpleWebcam" -srcfolder "$STAGE" -ov -format UDZO "$DMG" >/dev/null
[ "$SIGN_MODE" = developer-id ] && codesign --force --timestamp --sign "$IDENT" "$DMG"

if [ "${NOTARIZE:-0}" = 1 ]; then
  [ "$SIGN_MODE" = developer-id ] || { echo "error: NOTARIZE needs SIGN_MODE=developer-id"; exit 1; }
  echo "== notarize (this takes a few minutes)"
  xcrun notarytool submit "$DMG" --apple-id "$NOTARY_APPLE_ID" --password "$NOTARY_PASSWORD" --team-id "$TEAM_ID" --wait
  xcrun stapler staple "$DMG"
fi

( cd "$OUT" && shasum -a 256 "$(basename "$DMG")" > SHA256SUMS.txt )
echo "done -> $DMG"
