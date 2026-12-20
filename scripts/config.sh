# Shared settings for the build scripts. Source it; don't run it.
# Everything is built under $WORK (default ~/sm64coopdx-360). Override any of these in the environment.

REPO="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
WORK="${WORK:-$HOME/sm64coopdx-360}"

# Upstream sources, pinned to what this port was made and tested with
SM64_URL="${SM64_URL:-https://github.com/coop-deluxe/sm64coopdx.git}"
SM64_COMMIT=983932214adc178a66c9d9970cb0afbcd8429985      # tag v1.4
XSDK_URL="${XSDK_URL:-https://github.com/xenosworks/xsdk.git}"
XSDK_COMMIT=9e6de98f6b5d737bce0fecd2864edae94bdd2637
GLSL_URL="${GLSL_URL:-https://github.com/xenosworks/glslang-xenon.git}"
GLSL_COMMIT=d2f00185cf5feaa449f6e15c1894fb232b2b6bcd
ZLIB_URL="${ZLIB_URL:-https://github.com/madler/zlib.git}"
ZLIB_TAG=v1.2.13
LUA_URL=https://www.lua.org/ftp/lua-5.3.5.tar.gz
LUA_SHA256=0c2eed3f960446e1a3e4b9a1ca2f3ff893b6ce41942cf54d5dd59ab4b3b058ac

SM64="$WORK/sm64coopdx"            # game source (patched)
XSDK="$WORK/xsdk"                  # xsdk source (patched)
GLSL="$WORK/glslang-xenon"         # shader compiler source
XSDK_GCC="${XSDK_GCC:-$WORK/xsdk-gcc}"   # cross toolchain (set XSDK_GCC to reuse one you built before)
LIBS="$WORK/libs"                  # cross-built zlib, Lua, glslang (lib/, include/)
OUT="$WORK/out"                    # finished game folder and zip

TC="$XSDK_GCC/bin/powerpc-xsdk-elf-"
JOBS="${JOBS:-$(nproc)}"

say() { printf '\n== %s\n' "$*"; }
die() { printf 'ERROR: %s\n' "$*" >&2; exit 1; }
