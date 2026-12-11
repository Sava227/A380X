#!/bin/sh
# Builds the A380X WASM plugin and drop tool for every platform into <out>:
#   <out>/plugins/mac_x64/A380XWasm.xpl   universal (Apple Silicon + Intel), ad-hoc signed
#   <out>/plugins/win_x64/A380XWasm.xpl   Windows x64 (MinGW; needs XPLM_64.dll from X-Plane only)
#   <out>/a380x-wasm-tool                 macOS universal drop tool
#   <out>/a380x-wasm-tool.exe             Windows drop tool
# One target at a time; each target's build folder is removed afterwards (KEEP_CACHE=1 keeps them), because
# three full wasmtime builds do not fit next to X-Plane on this Mac's disk.
#   sh native/wasm/build.sh <out>
set -eu
here=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
out=${1:?usage: build.sh <out>}
mkdir -p "$out/plugins/mac_x64" "$out/plugins/win_x64" "$out/.parts"
out=$(CDPATH= cd -- "$out" && pwd)
export PATH="/opt/homebrew/opt/rustup/bin:/opt/homebrew/bin:$PATH"
export CARGO_TARGET_DIR="${CARGO_TARGET_DIR:-$HOME/Library/Caches/A380X-wasm-target}"
export MACOSX_DEPLOYMENT_TARGET=11.0
export XPLANE_SDK="${XPLANE_SDK:-$HOME/Library/Application Support/Steam/steamapps/common/X-Plane 12/Aircraft/A220 FMS Dev/source/A220_FMS/SDK}"
export CARGO_TARGET_X86_64_PC_WINDOWS_GNU_LINKER=x86_64-w64-mingw32-gcc
export CC_x86_64_pc_windows_gnu=x86_64-w64-mingw32-gcc
export AR_x86_64_pc_windows_gnu=x86_64-w64-mingw32-ar

for t in aarch64-apple-darwin x86_64-apple-darwin x86_64-pc-windows-gnu; do
    echo "== $t"
    (cd "$here" && cargo build --release --offline --target "$t" -p a380x-wasm -p a380x-wasm-tool)
    d="$CARGO_TARGET_DIR/$t/release"
    case "$t" in
        *windows*)
            cp "$d/a380x_wasm.dll" "$out/plugins/win_x64/A380XWasm.xpl"
            cp "$d/a380x-wasm-tool.exe" "$out/a380x-wasm-tool.exe"
            x86_64-w64-mingw32-strip "$out/plugins/win_x64/A380XWasm.xpl" "$out/a380x-wasm-tool.exe"
            ;;
        *)
            cp "$d/liba380x_wasm.dylib" "$out/.parts/A380XWasm-$t.xpl"
            cp "$d/a380x-wasm-tool" "$out/.parts/a380x-wasm-tool-$t"
            ;;
    esac
    [ "${KEEP_CACHE:-0}" = 1 ] || rm -rf "$CARGO_TARGET_DIR/$t"
done
lipo -create "$out/.parts/A380XWasm-aarch64-apple-darwin.xpl" "$out/.parts/A380XWasm-x86_64-apple-darwin.xpl" -output "$out/plugins/mac_x64/A380XWasm.xpl"
lipo -create "$out/.parts/a380x-wasm-tool-aarch64-apple-darwin" "$out/.parts/a380x-wasm-tool-x86_64-apple-darwin" -output "$out/a380x-wasm-tool"
codesign --force -s - "$out/plugins/mac_x64/A380XWasm.xpl" "$out/a380x-wasm-tool"
rm -rf "$out/.parts"
ls -la "$out" "$out/plugins/mac_x64" "$out/plugins/win_x64"
