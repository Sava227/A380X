#!/bin/sh
# Makes "A380X WASM Import.app" (macOS droplet) and the Windows drop folder from a build.sh output:
#   sh native/wasm/package_droplet.sh <dist>
#   <dist>/A380X WASM Import.app      drop the FlyByWire A380X package folder on it (macOS)
#   <dist>/windows/                   drop the package folder on a380x-wasm-tool.exe (Windows)
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
dist=$(CDPATH= cd -- "${1:?usage: package_droplet.sh <dist>}" && pwd)
app="$dist/A380X WASM Import.app"
rm -rf "$app" "$dist/windows"
osacompile -o "$app" "$here/xplane/droplet.applescript"
res="$app/Contents/Resources"
cp "$dist/a380x-wasm-tool" "$res/a380x-wasm-tool"
mkdir -p "$res/plugins/mac_x64" "$res/plugins/win_x64"
cp "$dist/plugins/mac_x64/A380XWasm.xpl" "$res/plugins/mac_x64/"
cp "$dist/plugins/win_x64/A380XWasm.xpl" "$res/plugins/win_x64/"
codesign --force --deep -s - "$app"
mkdir -p "$dist/windows/plugins/mac_x64" "$dist/windows/plugins/win_x64"
cp "$dist/a380x-wasm-tool.exe" "$dist/windows/"
cp "$dist/plugins/mac_x64/A380XWasm.xpl" "$dist/windows/plugins/mac_x64/"
cp "$dist/plugins/win_x64/A380XWasm.xpl" "$dist/windows/plugins/win_x64/"
printf '%s\r\n' "Drop the FlyByWire A380X package folder (flybywire-aircraft-a380-842) onto a380x-wasm-tool.exe." \
    "If X-Plane is not in a standard place: a380x-wasm-tool.exe import <package> --aircraft <X-Plane A380X folder>" \
    "Undo: a380x-wasm-tool.exe uninstall" > "$dist/windows/README.txt"
echo "made $app and $dist/windows"
