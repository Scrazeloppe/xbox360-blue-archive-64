/* xsdk_stubs.c - things the PC build has that the Xbox 360 build leaves out. */
#ifdef TARGET_XSDK
#include <stdbool.h>
#include <stdio.h>
#include "pc/network/network.h"
#include "pc/configfile.h"

/* Direct-connect networking: x63, src/xsdk_net_socket.c (IPv4). */

/* ---- C library gaps in xsdk's newlib ---- */
#include <pthread.h>
#include <sys/times.h>
#include <time.h>
#include "xsdk_platform.h"

/* clock() goes through times(): report the time since start in CLOCKS_PER_SEC units (ms) */
clock_t times(struct tms *buf) {
    clock_t t = (clock_t)((unsigned long long)xsdk_ms() * CLOCKS_PER_SEC / 1000);
    if (buf) { buf->tms_utime = t; buf->tms_stime = 0; buf->tms_cutime = 0; buf->tms_cstime = 0; }
    return t;
}

/* xsdk threads allocate their own stacks: keep the size, ignore the caller's memory */
int pthread_attr_setstack(pthread_attr_t *attr, void *stackaddr, size_t stacksize) {
    (void)stackaddr;
    return pthread_attr_setstacksize(attr, stacksize);
}

/* Mumble positional audio (src/pc/mumble, PC only) */
void mumble_init(void) { }
void mumble_update(void) { }
void mumble_update_menu(void) { }
bool should_update_context(void) { return false; }

#endif /* TARGET_XSDK */
