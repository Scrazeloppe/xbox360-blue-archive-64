#!/bin/bash
# Makes the player download: $OUT/sm64coopdx-360/ (default.xex, the game's lang/palettes/dynos folders, the kit:
# Setup.bat, Online-Play.bat, README, licenses) and $OUT/sm64coopdx-360-blue-archive.zip (the release download).
set -e
. "$(dirname "$0")/config.sh"
[ -f "$OUT/default.xex" ] || die "build the game first (05-game.sh)"

K="$OUT/sm64coopdx-360"
say "Making $K"
rm -rf "$K" && mkdir -p "$K"
cp "$OUT/default.xex" "$K/"
cp -r "$SM64/lang" "$SM64/palettes" "$SM64/dynos" "$K/"
cp -r "$REPO/kit/." "$K/"
mkdir -p "$K/mods" "$K/tools" "$K/licenses"
cp "$REPO/tools/gen-splash-image.py" "$K/tools/"

# licenses of what is in default.xex
L="$K/licenses"
cp "$REPO/LICENSE" "$L/sm64coopdx-360-port-LICENSE.txt"
cp "$XSDK/LICENSE" "$L/xsdk-LICENSE.txt"
cp "$XSDK/THIRD_PARTY_NOTICES.md" "$L/xsdk-THIRD_PARTY_NOTICES.md"
cp "$GLSL/LICENSE.txt" "$L/glslang-LICENSE.txt"
sed -n '/^\* Copyright (C) 1994/,/^\*\*\*\*\*\*/p' "$WORK/lua-5.3.5/src/lua.h" | sed 's/^\* \{0,1\}//' > "$L/lua-5.3.5-LICENSE.txt"
cp "$WORK/zlib/LICENSE" "$L/zlib-LICENSE.txt" 2>/dev/null || sed -n '/Copyright notice:/,$p' "$WORK/zlib/README" > "$L/zlib-LICENSE.txt"
# newlib (the C library): from the toolchain's build folder; set NEWLIB_SRC if the toolchain was built elsewhere
newlib="${NEWLIB_SRC:-$(ls -d "$WORK"/toolchain-work/src/newlib-*/ 2>/dev/null | head -1)}"
if [ -n "$newlib" ] && [ -f "$newlib/COPYING.NEWLIB" ]; then cp "$newlib/COPYING.NEWLIB" "$L/newlib-COPYING.NEWLIB.txt"
else echo "WARNING: newlib's COPYING.NEWLIB not found (set NEWLIB_SRC=<newlib source folder>)"; fi

# Windows files get Windows line endings
find "$K" -maxdepth 1 \( -name '*.txt' -o -name '*.bat' -o -name '*.ps1' \) -exec sed -i 's/\r$//; s/$/\r/' {} \;
Z=sm64coopdx-360-blue-archive.zip
cd "$OUT" && rm -f "$Z" && python3 -m zipfile -c "$Z" sm64coopdx-360
ls -la "$OUT/$Z"
