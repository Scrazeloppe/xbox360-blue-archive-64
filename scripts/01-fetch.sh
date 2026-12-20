#!/bin/bash
# Clones sm64coopdx (v1.4), xsdk, glslang-xenon and zlib at the pinned versions into $WORK, downloads Lua 5.3.5,
# applies this port's patches and copies its new files into the game. Safe to re-run: it starts each tree fresh.
set -e
. "$(dirname "$0")/config.sh"

say "Checking tools"
missing=""
for t in git gcc g++ make bison flex makeinfo curl xz patch python3 cmake sha256sum; do
  command -v $t >/dev/null || missing="$missing $t"
done
[ -z "$missing" ] || die "missing tools:$missing (see BUILDING.md for the apt-get line)"

mkdir -p "$WORK"
fetch() {  # fetch <dir> <url> <commit or tag>
  local dir=$1 url=$2 rev=$3
  if [ -d "$dir/.git" ]; then git -C "$dir" fetch -q --tags origin; else git clone -q "$url" "$dir"; fi
  git -C "$dir" reset -q --hard
  git -C "$dir" clean -q -fdx
  git -C "$dir" checkout -q "$rev"
  echo "$(basename "$dir") at $(git -C "$dir" log --oneline -1)"
}

say "Fetching sources into $WORK"
fetch "$SM64" "$SM64_URL" "$SM64_COMMIT"
fetch "$XSDK" "$XSDK_URL" "$XSDK_COMMIT"
fetch "$GLSL" "$GLSL_URL" "$GLSL_COMMIT"
fetch "$WORK/zlib" "$ZLIB_URL" "$ZLIB_TAG"
mkdir -p "$WORK/dl"
[ -f "$WORK/dl/lua-5.3.5.tar.gz" ] || curl -fsSL -o "$WORK/dl/lua-5.3.5.tar.gz" "$LUA_URL"
echo "$LUA_SHA256  $WORK/dl/lua-5.3.5.tar.gz" | sha256sum -c --quiet || die "lua-5.3.5.tar.gz checksum mismatch"
rm -rf "$WORK/lua-5.3.5" && tar -xzf "$WORK/dl/lua-5.3.5.tar.gz" -C "$WORK"
echo "lua-5.3.5 unpacked (checksum ok)"

say "Applying patches"
git -C "$SM64" apply --whitespace=nowarn "$REPO/patches/sm64coopdx-v1.4.patch" && echo "sm64coopdx-v1.4.patch applied"
git -C "$XSDK" apply --whitespace=nowarn "$REPO/patches/xsdk.patch"            && echo "xsdk.patch applied"
python3 "$REPO/patches/lua-undump-le.py" "$WORK/lua-5.3.5/src/lundump.c"
mkdir -p "$SM64/src/pc/xsdk"
cp "$REPO"/src/* "$SM64/src/pc/xsdk/"
echo "port sources copied into $SM64/src/pc/xsdk"
