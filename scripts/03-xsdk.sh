#!/bin/bash
# Builds libxsdk.a (the SDK library every title links), with this port's xsdk.patch applied.
set -e
. "$(dirname "$0")/config.sh"

say "Building libxsdk.a"
cd "$XSDK"
make TOOLCHAIN="$TC" build/libxsdk.a -j"$JOBS" > "$WORK/xsdk-lib.log" 2>&1 \
  || { tail -30 "$WORK/xsdk-lib.log"; die "libxsdk.a build failed (see $WORK/xsdk-lib.log)"; }
ls -la build/libxsdk.a
