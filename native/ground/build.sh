#!/bin/sh
# Builds the A380XGround plugin (ground vehicles, chocks and cones around the parked aircraft) and runs its tests.
# Usage: XPLM_SDK=/path/to/XPSDK ./build.sh      (needs clang on macOS and x86_64-w64-mingw32-gcc for Windows)
# Install: out/mac.xpl -> <aircraft>/plugins/A380XGround/mac_x64/A380XGround.xpl,
#          out/win.xpl -> <aircraft>/plugins/A380XGround/win_x64/A380XGround.xpl; objects and textures: tools/ground/make_ground_equipment.py
set -e
cd "$(dirname "$0")"
: "${XPLM_SDK:?set XPLM_SDK to the X-Plane SDK folder (with CHeaders/ and Libraries/)}"
OUT="${OUT:-out}"
DEFS="-DXPLM200=1 -DXPLM210=1 -DXPLM300=1 -DXPLM301=1 -DXPLM400=1"
mkdir -p "$OUT"
clang -O2 -Wall -Wextra -Werror -std=c11 test_ground_model.c -o "$OUT/test_model" && "$OUT/test_model"
clang -O2 -Wall -Wextra -Werror -std=c11 -DAPL=1 -DIBM=0 -DLIN=0 $DEFS -I "$XPLM_SDK/CHeaders/XPLM" test_ground_plugin.c -o "$OUT/test_plugin" && "$OUT/test_plugin"
clang -arch x86_64 -arch arm64 -mmacosx-version-min=10.15 -O2 -Wall -Wextra -Werror -std=c11 -fvisibility=hidden -dynamiclib \
    -DAPL=1 -DIBM=0 -DLIN=0 $DEFS -I "$XPLM_SDK/CHeaders/XPLM" -F "$XPLM_SDK/Libraries/Mac" -framework XPLM \
    A380XGround.c -o "$OUT/mac.xpl"
codesign -s - -f "$OUT/mac.xpl"
if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    x86_64-w64-mingw32-gcc -O2 -Wall -Wextra -Werror -std=c11 -shared -DIBM=1 -DAPL=0 -DLIN=0 $DEFS \
        -I "$XPLM_SDK/CHeaders/XPLM" A380XGround.c -L "$XPLM_SDK/Libraries/Win" -lXPLM_64 -static-libgcc -o "$OUT/win.xpl"
fi
ls -la "$OUT"
