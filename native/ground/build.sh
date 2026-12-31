#!/bin/sh
# Builds the A380XGround plugin (ground vehicles, chocks and cones around the parked aircraft, the jet bridge to the upper deck) and runs its tests.
# Usage: XPLM_SDK=/path/to/XPSDK ./build.sh      (needs clang on macOS and x86_64-w64-mingw32-gcc for Windows)
# Install: out/mac.xpl -> <aircraft>/plugins/A380XGround/mac_x64/A380XGround.xpl,
#          out/win.xpl -> <aircraft>/plugins/A380XGround/win_x64/A380XGround.xpl; objects and textures: tools/ground/make_ground_equipment.py,
#          tools/ground/make_upper_bridge.py
set -e
cd "$(dirname "$0")"
: "${XPLM_SDK:?set XPLM_SDK to the X-Plane SDK folder (with CHeaders/ and Libraries/)}"
OUT="${OUT:-out}"
DEFS="-DXPLM200=1 -DXPLM210=1 -DXPLM300=1 -DXPLM301=1 -DXPLM400=1 $(python3 ../../tools/aircraft_version.py --flag || :)"
mkdir -p "$OUT"
DEFS="$DEFS -include ../avionics/a380x_portable.h"      # numbers with a point, files with any name: docs/PORTABLE_FILES_AND_NUMBERS.md
clang -O2 -Wall -Wextra -Werror -std=c11 test_ground_model.c -o "$OUT/test_model" && "$OUT/test_model"
clang -O2 -Wall -Wextra -Werror -std=c11 test_upper_bridge.c -o "$OUT/test_upper" && "$OUT/test_upper"
clang -O2 -Wall -Wextra -Werror -std=c11 test_ground_synth.c -o "$OUT/test_synth" && "$OUT/test_synth"
clang -O2 -Wall -Wextra -Werror -std=c11 -DAPL=1 -DIBM=0 -DLIN=0 $DEFS -I "$XPLM_SDK/CHeaders/XPLM" test_ground_plugin.c -o "$OUT/test_plugin" && "$OUT/test_plugin" "$OUT/test_files"
clang -O2 -Wall -Wextra -Werror -std=c11 -DAPL=1 -DIBM=0 -DLIN=0 $DEFS -I "$XPLM_SDK/CHeaders/XPLM" test_ground_sound.c -o "$OUT/test_sound" && "$OUT/test_sound" "$OUT/sound_files"
clang -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -Wall -Wextra -Werror -std=c11 -DAPL=1 -DIBM=0 -DLIN=0 $DEFS -I "$XPLM_SDK/CHeaders/XPLM" \
    test_ground_sound.c -o "$OUT/test_sound_checked" && "$OUT/test_sound_checked" "$OUT/sound_files" --episodes 200
clang -arch x86_64 -arch arm64 -mmacosx-version-min=10.15 -O2 -Wall -Wextra -Werror -std=c11 -fvisibility=hidden -dynamiclib \
    -DAPL=1 -DIBM=0 -DLIN=0 $DEFS -I "$XPLM_SDK/CHeaders/XPLM" -F "$XPLM_SDK/Libraries/Mac" -framework XPLM \
    -install_name A380XGround.xpl A380XGround.c -o "$OUT/mac.xpl"      # or the file holds the build folder's path
# for the warnings only: clang says "this field is too small" of the library's own snprintf and sscanf alone, not with the header
clang -fsyntax-only -O2 -Wall -Wextra -Werror -std=c11 -DAPL=1 -DIBM=0 -DLIN=0 ${DEFS%-include*} -I "$XPLM_SDK/CHeaders/XPLM" A380XGround.c
codesign -s - -f "$OUT/mac.xpl"
if command -v x86_64-w64-mingw32-gcc >/dev/null 2>&1; then
    # first for the warnings only: gcc says "this text may not fit" of the library's own snprintf alone, not with the header
    x86_64-w64-mingw32-gcc -O2 -Wall -Wextra -Werror -std=c11 -c -DIBM=1 -DAPL=0 -DLIN=0 ${DEFS%-include*} -I "$XPLM_SDK/CHeaders/XPLM" A380XGround.c -o /dev/null
    x86_64-w64-mingw32-gcc -O2 -Wall -Wextra -Werror -std=c11 -shared -DIBM=1 -DAPL=0 -DLIN=0 $DEFS \
        -I "$XPLM_SDK/CHeaders/XPLM" A380XGround.c -L "$XPLM_SDK/Libraries/Win" -lXPLM_64 -static-libgcc -o "$OUT/win.xpl"
fi
ls -la "$OUT"
