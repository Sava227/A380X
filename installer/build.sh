#!/bin/bash
# Builds the A380X installers on a Mac:
#   <out>/A380X Installer.dmg   (macOS 11+, universal arm64 + x86_64, ad-hoc signed)
#   <out>/A380X Installer.exe   (Windows 10/11 x64, MinGW-w64, no dependencies)
# Usage: installer/build.sh <output folder>      (needs Xcode command line tools, MinGW-w64, Python 3 + Pillow)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="${1:?usage: build.sh <output folder>}"
BUILD="$OUT/build"
APP="$BUILD/dmg/A380X Installer.app"
mkdir -p "$BUILD"
CORE=("$HERE/core/a3i_core.c" "$HERE/core/a3i_sha.c")
WARN=(-std=c11 -O2 -Wall -Wextra -Werror)

echo "== engine tests"
clang "${WARN[@]}" -Wno-unused-result -mmacosx-version-min=11.0 "${CORE[@]}" "$HERE/mac/a3i_mac.c" "$HERE/cli/a3i_cli.c" \
    -lcurl -o "$BUILD/a3i_cli"
"$BUILD/a3i_cli" --selftest

echo "== icon"
python3 "$HERE/make_icon.py" "$BUILD/icon" >/dev/null

echo "== macOS app"
rm -rf "$BUILD/dmg" && mkdir -p "$APP/Contents/MacOS" "$APP/Contents/Resources"
clang -O2 -Wall -Wextra -Werror -fobjc-arc -mmacosx-version-min=11.0 -arch arm64 -arch x86_64 \
    "${CORE[@]}" "$HERE/mac/a3i_mac.c" "$HERE/mac/app.m" -framework Cocoa -framework QuartzCore -lcurl -o "$APP/Contents/MacOS/A380X Installer"
cp "$BUILD/icon/AppIcon.icns" "$APP/Contents/Resources/"
cp "$BUILD/icon/mark.png" "$APP/Contents/Resources/Mark.png"        # FlightCore Simulations mark, window header
cat > "$APP/Contents/Info.plist" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>CFBundleName</key><string>A380X Installer</string>
  <key>CFBundleDisplayName</key><string>A380X Installer</string>
  <key>CFBundleIdentifier</key><string>com.sava227.a380x.installer</string>
  <key>CFBundleExecutable</key><string>A380X Installer</string>
  <key>CFBundleIconFile</key><string>AppIcon</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>2.1</string>
  <key>CFBundleVersion</key><string>1</string>
  <key>LSMinimumSystemVersion</key><string>11.0</string>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSHumanReadableCopyright</key><string>FlightCore Simulations. GPL-3.0-or-later. Downloads the A380X from github.com/Sava227/A380X.</string>
</dict>
</plist>
PLIST
codesign --force --sign - "$APP"
cat > "$BUILD/dmg/Read Me First.txt" <<'TXT'
A380X for X-Plane 12 - installer (FlightCore Simulations)

1. Double-click "A380X Installer".
   macOS may say it cannot check the app for malicious software (it is not notarized by Apple).
   Then: right-click (or Control-click) the app > Open > Open. On macOS 15 and later, if there is no
   Open button: System Settings > Privacy & Security > scroll down > "Open Anyway".
2. Pick your X-Plane 12 folder (found automatically when possible) and press Install.
   About 2.5 GB is downloaded from GitHub into X-Plane 12/Aircraft/A380X-XP12.
3. Start X-Plane and pick the A380X.

Later, open the installer again:
- Update downloads only what changed on GitHub (it also updates an A380X installed by hand, without
  downloading it all again); Repair checks every file and fixes broken ones;
  Reinstall installs everything again; Uninstall removes the A380X (your own liveries stay).
- The Liveries tab chooses which liveries to install and adds your own.
TXT
rm -f "$OUT/A380X Installer.dmg"
# the mounted disk shows the app icon (volume icon) when SetFile is available
if command -v SetFile >/dev/null 2>&1; then
    cp "$BUILD/icon/AppIcon.icns" "$BUILD/dmg/.VolumeIcon.icns"
    hdiutil create -quiet -volname "A380X Installer" -srcfolder "$BUILD/dmg" -fs HFS+ -format UDRW -ov "$BUILD/rw.dmg"
    MOUNT=$(hdiutil attach -nobrowse -readwrite "$BUILD/rw.dmg" | tail -1 | awk -F'\t' '{print $NF}')
    SetFile -a C "$MOUNT"
    hdiutil detach -quiet "$MOUNT"
    hdiutil convert -quiet "$BUILD/rw.dmg" -format UDZO -ov -o "$OUT/A380X Installer.dmg"
    rm -f "$BUILD/rw.dmg"
else
    hdiutil create -quiet -volname "A380X Installer" -srcfolder "$BUILD/dmg" -fs HFS+ -format UDZO -ov "$OUT/A380X Installer.dmg"
fi

echo "== Windows exe"
WIN="$BUILD/win" && mkdir -p "$WIN"
cp "$HERE/win/app.rc" "$HERE/win/app.manifest" "$BUILD/icon/app.ico" "$BUILD/icon/logo.ico" "$WIN/"
(cd "$WIN" && x86_64-w64-mingw32-windres app.rc -O coff -o app.res.o)
x86_64-w64-mingw32-gcc "${WARN[@]}" -Wno-format-truncation -municode -mwindows -D__USE_MINGW_ANSI_STDIO=1 -DUNICODE -D_UNICODE -D_WIN32_WINNT=0x0A00 \
    "${CORE[@]}" "$HERE/win/a3i_win.c" "$HERE/win/app_win.c" "$WIN/app.res.o" \
    -lwinhttp -lcomctl32 -lshell32 -lole32 -luuid -static -s -o "$OUT/A380X Installer.exe"

echo "== done"
ls -la "$OUT/A380X Installer.dmg" "$OUT/A380X Installer.exe"
