#!/bin/bash
# Builds the game and makes default.xex (title ID 0x534D4344) -> $OUT/default.xex.
# Before making the .xex, the builder's home folder path (kept by the C library in assert messages and by the game's
# own file names) is replaced with a neutral one of the same length. symbols-sm64coopdx.elf keeps the paths: it is
# for reading crash addresses, don't publish it.
set -e
. "$(dirname "$0")/config.sh"
[ -f "$LIBS/lib/liblua53.a" ] || die "build the libraries first (04-libs.sh)"

say "Building sm64coopdx for the 360 (log: $WORK/game.log; takes a few minutes)"
cd "$SM64"
make TARGET_XSDK=1 BUILD_DIR_BASE=build-xsdk RENDER_API=XSDK WINDOW_API=XSDK AUDIO_API=DUMMY CONTROLLER_API= \
     DISCORD_SDK=0 COOPNET=0 DEBUG_INFO_LEVEL=2 \
     XSDK="$XSDK" XSDK_TC="$TC" XSDK_PORTS="$LIBS" XSDK_XLIBS="$LIBS" \
     GLSLANG_SRC="$GLSL" GLSLANG_INC="$WORK/build-glslang/out/include" \
     -j"$JOBS" > "$WORK/game.log" 2>&1 \
  || { grep -E 'error|undefined reference' "$WORK/game.log" | head -30; die "game build failed (see $WORK/game.log)"; }

mkdir -p "$OUT"
cp build-xsdk/us_pc/sm64coopdx.elf "$OUT/symbols-sm64coopdx.elf"
python3 - "$OUT/symbols-sm64coopdx.elf" "$OUT/neutral.elf" "$HOME" <<'PY'
import sys
src, dst, home = sys.argv[1], sys.argv[2], sys.argv[3].rstrip('/').encode()
d = bytearray(open(src, 'rb').read())
neutral = (b'/home/' + b'build' * 64)[:len(home)]
n = d.count(home + b'/'); d = d.replace(home + b'/', neutral + b'/')
open(dst, 'wb').write(bytes(d)); print('replaced', n, 'home folder paths')
PY
python3 "$XSDK/tools/elf2xex.py" --title-id 0x534D4344 --title-name "sm64coopdx" "$OUT/neutral.elf" "$OUT/default.xex"
rm -f "$OUT/neutral.elf"
ls -la "$OUT/default.xex"
