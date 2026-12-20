#!/usr/bin/env python3
# let the 360's Lua 5.3.5 load precompiled chunks (.luac) made on a PC: little-endian, 8-byte size_t.
# Before, the mods' .luac files were converted for the 360 (scripts/luac-convert.py), but a PC host then can't load
# them (Dance4Moi: no /d command, no dance action), and a PC-format copy from a host couldn't load on the 360.
# Now lundump.c reads either format: the header says which (size_t 4 or 8; LUAC_INT 0x5678 in either byte order).
# Usage: lua-undump-le.py <lua-5.3.5/src/lundump.c> (scripts/01-fetch.sh runs it). Each edit is skipped if already applied.
import os
import sys
P = sys.argv[1] if len(sys.argv) > 1 else os.path.expanduser('~/x360/lua-5.3.5/src/lundump.c')
s = open(P).read()


def edit(old, new):
    global s
    if new in s:
        return
    assert s.count(old) == 1, old[:60]
    s = s.replace(old, new)


edit("""  const char *name;
} LoadState;""", """  const char *name;
  int le;     /* xsdk: the chunk is little-endian (made on a PC) */
  int sizet;  /* xsdk: the chunk's size_t: 4 or 8 */
} LoadState;""")

# numbers of n bytes in the chunk's byte order
edit("""static lu_byte LoadByte (LoadState *S) {""", """static unsigned long long LoadUnsigned (LoadState *S, int n) {
  unsigned char b[8];
  unsigned long long v = 0;
  int i;
  LoadBlock(S, b, n);
  for (i = 0; i < n; i++)
    v |= (unsigned long long)b[i] << (8 * (S->le ? i : n - 1 - i));
  return v;
}

static void SwapVector (LoadState *S, void *v, int n, int size) {
  unsigned char *p = (unsigned char *)v;
  int i, j;
  if (!S->le) return;  /* big-endian like the 360: as is */
  for (i = 0; i < n; i++, p += size)
    for (j = 0; j < size / 2; j++) {
      unsigned char t = p[j]; p[j] = p[size - 1 - j]; p[size - 1 - j] = t;
    }
}


static lu_byte LoadByte (LoadState *S) {""")

edit("""static int LoadInt (LoadState *S) {
  int x;
  LoadVar(S, x);
  return x;
}""", """static int LoadInt (LoadState *S) {
  return (int)(unsigned int)LoadUnsigned(S, 4);
}""")
edit("""static lua_Number LoadNumber (LoadState *S) {
  lua_Number x;
  LoadVar(S, x);
  return x;
}""", """static lua_Number LoadNumber (LoadState *S) {
  unsigned long long u = LoadUnsigned(S, 8);
  lua_Number x;
  memcpy(&x, &u, sizeof(x));
  return x;
}""")
edit("""static lua_Integer LoadInteger (LoadState *S) {
  lua_Integer x;
  LoadVar(S, x);
  return x;
}""", """static lua_Integer LoadInteger (LoadState *S) {
  return (lua_Integer)LoadUnsigned(S, 8);
}""")
edit("""  if (size == 0xFF)
    LoadVar(S, size);""", """  if (size == 0xFF)
    size = (size_t)LoadUnsigned(S, S->sizet);""")
edit("""  LoadVector(S, f->code, n);""", """  LoadVector(S, f->code, n);
  SwapVector(S, f->code, n, sizeof(Instruction));""")
edit("""  LoadVector(S, f->lineinfo, n);""", """  LoadVector(S, f->lineinfo, n);
  SwapVector(S, f->lineinfo, n, sizeof(int));""")

edit("""  checksize(S, int);
  checksize(S, size_t);
  checksize(S, Instruction);
  checksize(S, lua_Integer);
  checksize(S, lua_Number);
  if (LoadInteger(S) != LUAC_INT)
    error(S, "endianness mismatch in");""", """  checksize(S, int);
  S->sizet = LoadByte(S);  /* xsdk: 4 (360) or 8 (64-bit PC) */
  if (S->sizet != 4 && S->sizet != 8)
    error(S, "size_t size mismatch in");
  checksize(S, Instruction);
  checksize(S, lua_Integer);
  checksize(S, lua_Number);
  S->le = 0;
  {
    unsigned long long v = LoadUnsigned(S, 8);
    if (v != LUAC_INT) {
      unsigned long long w = 0;
      int i;
      for (i = 0; i < 8; i++) w |= ((v >> (8 * i)) & 0xFF) << (8 * (7 - i));
      if (w != LUAC_INT)
        error(S, "endianness mismatch in");
      S->le = 1;  /* the rest of the chunk is read little-endian */
    }
  }""")
edit("""  S.L = L;
  S.Z = Z;
  checkHeader(&S);""", """  S.L = L;
  S.Z = Z;
  S.le = 0;
  S.sizet = sizeof(size_t);
  checkHeader(&S);""")
if '#include <string.h>' not in s:
    s = s.replace('#include "lprefix.h"\n', '#include "lprefix.h"\n\n#include <string.h>\n', 1)
open(P, 'w').write(s)
print('lundump.c: reads PC (little-endian, size_t 8) and 360 chunks')
