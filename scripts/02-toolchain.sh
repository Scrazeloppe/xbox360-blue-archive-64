#!/bin/bash
# Builds xsdk's cross toolchain (binutils, GCC, newlib for the Xbox 360) into $XSDK_GCC, using xsdk's own script
# (it downloads and checks the GNU sources). Takes a while: 30-90 minutes. Skipped when $XSDK_GCC already works.
set -e
. "$(dirname "$0")/config.sh"

if [ -x "${TC}gcc" ]; then
  say "Toolchain already in $XSDK_GCC: $(${TC}gcc --version | head -1)"
  exit 0
fi
say "Building the toolchain into $XSDK_GCC (log: $WORK/toolchain.log)"
cd "$XSDK"
PREFIX="$XSDK_GCC" WORK="$WORK/toolchain-work" JOBS="$JOBS" bash tools/toolchain/build.sh > "$WORK/toolchain.log" 2>&1 \
  || { tail -30 "$WORK/toolchain.log"; die "toolchain build failed"; }
"${TC}gcc" --version | head -1
