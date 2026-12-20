/* xsdk_compat.h - force-included into every sm64coopdx source file for the Xbox 360 (xsdk) build.
 * Fills small gaps between glibc (which the PC code is written against) and xsdk's newlib. */
#ifndef XSDK_COMPAT_H
#define XSDK_COMPAT_H

#include <float.h>    /* glibc's math.h brings FLT_EPSILON etc. in; newlib's doesn't */
#include <limits.h>

/* xsdk's g++ doesn't expose the C99 long long limits; Lua needs them to pick 64-bit lua_Integer
 * (the same type the C side of Lua was built with). */
#ifndef LLONG_MAX
#define LLONG_MAX __LONG_LONG_MAX__
#endif
#ifndef LLONG_MIN
#define LLONG_MIN (-__LONG_LONG_MAX__ - 1LL)
#endif
#ifndef ULLONG_MAX
#define ULLONG_MAX (__LONG_LONG_MAX__ * 2ULL + 1ULL)
#endif

/* miniaudio: no dlopen on the console, and no audio device of its own yet (step 3 adds output) */
#define MA_NO_RUNTIME_LINKING
#define MA_NO_DEVICE_IO

#endif
