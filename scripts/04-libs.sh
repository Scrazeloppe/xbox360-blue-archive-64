#!/bin/bash
# Cross-builds the libraries the game links: zlib, Lua 5.3.5 (reads PC-made .luac too) and glslang (the renderer
# compiles its shaders on the console) -> $LIBS/lib and $LIBS/include.
set -e
. "$(dirname "$0")/config.sh"
[ -f "$XSDK/build/libxsdk.a" ] || die "build libxsdk.a first (03-xsdk.sh)"
mkdir -p "$LIBS/lib" "$LIBS/include"
CF="-mcpu=cell -fno-pic -O2 -g -ffunction-sections -fdata-sections"

say "zlib"
B="$WORK/build-zlib"; rm -rf "$B"; cp -r "$WORK/zlib" "$B"; cd "$B"
CHOST=powerpc-xsdk-elf CC="${TC}gcc" AR="${TC}ar" RANLIB="${TC}ranlib" CFLAGS="$CF" ./configure --static --prefix="$LIBS" > "$WORK/zlib.log" 2>&1
make -j"$JOBS" libz.a >> "$WORK/zlib.log" 2>&1 || { tail -20 "$WORK/zlib.log"; die "zlib failed"; }
cp libz.a "$LIBS/lib/"; cp zlib.h zconf.h "$LIBS/include/"

say "Lua 5.3.5"
cd "$WORK/lua-5.3.5/src"; rm -rf xsdk; mkdir xsdk
for f in *.c; do
  case $f in lua.c|luac.c) continue;; esac
  ${TC}gcc $CF -std=gnu99 -DLUA_COMPAT_5_2 -c $f -o xsdk/${f%.c}.o
done
rm -f "$LIBS/lib/liblua53.a"; ${TC}ar rcs "$LIBS/lib/liblua53.a" xsdk/*.o

say "glslang (log: $WORK/glslang.log)"
B="$WORK/build-glslang"; W="$B/wrap"; rm -rf "$B"; mkdir -p "$W"
cat > "$W/CMakeLists.txt" <<CM
cmake_minimum_required(VERSION 3.22.1)
project(glslang_lib CXX)
set(ENABLE_OPT OFF CACHE BOOL "" FORCE)
set(ENABLE_HLSL OFF CACHE BOOL "" FORCE)
set(ENABLE_GLSLANG_BINARIES OFF CACHE BOOL "" FORCE)
set(GLSLANG_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_EXTERNAL OFF CACHE BOOL "" FORCE)
set(GLSLANG_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory($GLSL glslang)
CM
cmake -S "$W" -B "$B/out" -G "Unix Makefiles" -DCMAKE_TOOLCHAIN_FILE="$XSDK/cmake/xsdk.cmake" -DXSDK_TOOLCHAIN="$XSDK_GCC" \
    -DCMAKE_BUILD_TYPE=Release \
    > "$WORK/glslang.log" 2>&1 || { tail -30 "$WORK/glslang.log"; die "glslang configure failed"; }
cmake --build "$B/out" -j"$JOBS" --target glslang glslang-default-resource-limits >> "$WORK/glslang.log" 2>&1 \
    || { grep -m20 -E "error|Error" "$WORK/glslang.log"; die "glslang build failed"; }
find "$B/out" -name '*.a' -exec cp {} "$LIBS/lib/" \;
ls -la "$LIBS/lib"
