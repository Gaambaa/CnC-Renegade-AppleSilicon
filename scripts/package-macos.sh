#!/bin/sh
# Builds Renegade.app and a zip for a release from a "macos-arm64-release" build.
#
#   scripts/package-macos.sh <version>
#
# Environment (defaults in brackets):
#   BUILD_DIR     release build directory [build-macos-release]
#   OUT_DIR       where the app and the zip go [dist]
#   SDL3_PREFIX   SDL3 installed for macOS 14+ (lib/libSDL3.0.dylib, share/licenses/SDL3)
#   MOLTENVK_DIR  MoltenVK (lib/libMoltenVK.dylib, LICENSE) [/opt/homebrew/opt/molten-vk]
#
# The package contains no game data.
set -eu

VERSION=${1:?usage: $0 <version>}
cd "$(dirname "$0")/.."
BUILD_DIR=${BUILD_DIR:-build-macos-release}
OUT_DIR=${OUT_DIR:-dist}
SDL3_PREFIX=${SDL3_PREFIX:?set SDL3_PREFIX to an SDL3 install built for macOS 14+}
MOLTENVK_DIR=${MOLTENVK_DIR:-/opt/homebrew/opt/molten-vk}
DXVK_SOURCE_DIR=$(sed -n 's/^REBEL_DXVK_SOURCE_DIR:PATH=//p' "$BUILD_DIR/CMakeCache.txt")

NAME="Renegade-macOS-arm64-v$VERSION"
PLIST_VERSION=${VERSION%%-*} # Info.plist wants numbers only (0.1.0-alpha -> 0.1.0)
STAGE="$OUT_DIR/$NAME"
APP="$STAGE/Renegade.app"
rm -rf "$STAGE" "$OUT_DIR/$NAME.zip"
mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Frameworks" "$APP/Contents/Resources" "$STAGE/licenses"

# Executable and libraries
cp "$BUILD_DIR/bin/Renegade" "$APP/Contents/MacOS/Renegade"
cp "$BUILD_DIR/bin/libScripts.dylib" "$BUILD_DIR/bin/libdxvk_d3d9.dylib" "$APP/Contents/Frameworks/"
cp "$SDL3_PREFIX/lib/libSDL3.0.dylib" "$MOLTENVK_DIR/lib/libMoltenVK.dylib" "$APP/Contents/Frameworks/"
chmod u+w "$APP/Contents/Frameworks/"*.dylib

EXE="$APP/Contents/MacOS/Renegade"
SDL_REF=$(otool -L "$EXE" | awk '/libSDL3/ {print $1; exit}')
[ "$SDL_REF" = "@rpath/libSDL3.0.dylib" ] || install_name_tool -change "$SDL_REF" @rpath/libSDL3.0.dylib "$EXE"
# Search only the bundle: drop the build machine's library folders.
for rpath in $(otool -l "$EXE" | awk '/LC_RPATH/ {getline; getline; print $2}'); do
  case "$rpath" in @*) ;; *) install_name_tool -delete_rpath "$rpath" "$EXE" ;; esac
done
install_name_tool -add_rpath @executable_path/../Frameworks "$EXE" 2>/dev/null || true
install_name_tool -id @rpath/libMoltenVK.dylib "$APP/Contents/Frameworks/libMoltenVK.dylib"

# The package must not reveal the build machine's folders.
if strings -a "$EXE" "$APP/Contents/Frameworks/"*.dylib | grep -q '/Users/'; then
  echo "error: the binaries contain paths from the build machine" >&2
  exit 1
fi

# Nothing may still point outside the bundle or the system.
if otool -L "$EXE" "$APP/Contents/Frameworks/"*.dylib | grep -E '^\s+/(opt|usr/local|Users)/'; then
  echo "error: the bundle still links to libraries outside it" >&2
  exit 1
fi

cat > "$APP/Contents/Info.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleDevelopmentRegion</key><string>en</string>
  <key>CFBundleDisplayName</key><string>Renegade</string>
  <key>CFBundleExecutable</key><string>Renegade</string>
  <key>CFBundleIdentifier</key><string>io.github.gaambaa.renegade-applesilicon</string>
  <key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
  <key>CFBundleName</key><string>Renegade</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$PLIST_VERSION</string>
  <key>CFBundleVersion</key><string>$PLIST_VERSION</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.action-games</string>
  <key>LSMinimumSystemVersion</key><string>14.0</string>
  <key>NSHighResolutionCapable</key><false/>
</dict>
</plist>
EOF

# Licences of everything in the package
cp LICENSE.md "$STAGE/licenses/Renegade-GPLv3-and-EA-terms.md"
cp "$DXVK_SOURCE_DIR/LICENSE" "$STAGE/licenses/DXVK-zlib.txt"
cp "$SDL3_PREFIX/share/licenses/SDL3/LICENSE.txt" "$STAGE/licenses/SDL3-zlib.txt"
cp "$MOLTENVK_DIR/LICENSE" "$STAGE/licenses/MoltenVK-Apache-2.0.txt"
cp -R "$STAGE/licenses" "$APP/Contents/Resources/licenses"

cat > "$STAGE/README.txt" <<EOF
Command & Conquer: Renegade for Apple Silicon Macs, v$VERSION (alpha)
====================================================================

Unofficial native port, built from the source code that Electronic Arts released under the
GPL v3. It is a modified version of the game, not the original program, and is not affiliated
with or endorsed by Electronic Arts. No game files are included: you need your own copy of the
PC game, updated to patch 1.037.

Requirements: a Mac with Apple Silicon (M1 or later), macOS 14 Sonoma or later.

Installing
----------
1. Copy the "Data" folder from your own installation of the game to a folder of your choice,
   renamed to "data". The recommended place is ~/Games/Renegade, so that the game finds
   ~/Games/Renegade/data/always.dat by itself.
2. Move Renegade.app to Applications (or anywhere you like).
3. Open Renegade.app. The app is not signed by an identified developer, so macOS blocks it the
   first time: open System Settings > Privacy & Security, scroll down and click "Open Anyway".
4. If the data folder is not in ~/Games/Renegade, the game asks for its location once and
   remembers it.

Cmd+Enter switches between fullscreen and a window. Saved games go to data/SAVE.
Bink movies are not played yet.

Source code, status and help: https://github.com/Gaambaa/CnC-Renegade-AppleSilicon
(the exact source of this build is tagged v$VERSION there).

Licences of the included software are in the "licenses" folder.
EOF

codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"
(cd "$OUT_DIR" && ditto -c -k --sequesterRsrc --keepParent "$NAME" "$NAME.zip")
echo "$OUT_DIR/$NAME.zip"
