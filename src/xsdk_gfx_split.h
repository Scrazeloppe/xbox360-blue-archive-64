/* Drawing on two cores (x42, scripts/patch-gfx-split.py). Included into gfx_pc.c.
 *
 * The game's thread (core 0) walks the display list as before: matrices, lights, vertex maths, clipping and the
 * back-face test. What is left of each triangle, and every RDP command (textures, colours, combiner, other mode,
 * rectangles, viewport), goes into a ring as a record; a worker on hardware thread 2 (core 1) plays the records in
 * order: triangle state, shaders, textures, writing the vertex buffer and the draws. So the worker owns rdp,
 * rendering_state, the buffers and every renderer call while a frame is drawn; the game's thread owns rsp. The
 * one field both need, the geometry mode, reaches the worker as a record (its copy is sXsdkGeoWorker).
 *
 * gfx_run hands the frame to the worker and waits for it at the end, so nothing outside gfx_run_dl ever runs
 * beside the worker. Leave a file named xsdk-nosplit.txt beside the .xex to draw on one core as before. */
#pragma once
#include <semaphore.h>
#include "xsdk/thread.h"
#include "xsdk/log.h"
#include "pc/xsdk/xsdk_tri_emit.h"

_Static_assert(sizeof(Gfx) == 8, "two Gfx words to a unit");

#define XSDK_SPLIT_UNITS 65536u               /* 16-byte units: 1 MB */
#define XSDK_SPLIT_MASK (XSDK_SPLIT_UNITS - 1)
#define XSDK_SPLIT_HW_THREAD 2

#if defined(GBI_NO_MULTI_COMMANDS)
#define XSDK_TEXRECT_WORDS 1
#define XSDK_FILLRECT_WORDS 1
#elif defined(F3DEX_GBI_2E)
#define XSDK_TEXRECT_WORDS 3
#define XSDK_FILLRECT_WORDS 2
#else
#define XSDK_TEXRECT_WORDS 3
#define XSDK_FILLRECT_WORDS 1
#endif

enum { XS_WRAP = 1, XS_CMD, XS_TRI, XS_GEO, XS_VIEWPORT, XS_COLOR, XS_END };

struct XsRec {                                 /* one 16-byte unit; a record is one or more units */
    uint32_t type, a, b, c;
};

static struct XsRec sXsRing[XSDK_SPLIT_UNITS] __attribute__((aligned(128)));
static volatile uint32_t sXsWrite __attribute__((aligned(128)));  /* published by the game's thread */
static volatile uint32_t sXsRead __attribute__((aligned(128)));   /* published by the worker */
static volatile uint32_t sXsDone __attribute__((aligned(128)));
static uint32_t sXsW;                          /* game's thread: next unit to write */
static uint32_t sXsWPub;                       /* game's thread: last published write index */
static uint32_t sXsReadSeen;                   /* game's thread: last read index seen (x45: not loaded per record) */
static uint32_t sXsGen, sXsdkTriGen;           /* worker: state changes so far / at the saved triangle state (x45) */
static sem_t sXsGo;
static bool sXsdkSplit;                        /* true while a frame is drawn on two cores */
static int sXsState;                           /* 0 not started, 1 on, -1 off */
static uint32_t sXsdkGeoWorker;
static uint32_t *sXsdkGeoMode = &rsp.geometry_mode;   /* the geometry mode the triangle stage reads */
#define XSDK_GEOMODE (*sXsdkGeoMode)

static void OPTIMIZE_O3 xsdk_tri_body(struct GfxVertex *v1, struct GfxVertex *v2, struct GfxVertex *v3, bool culled_already);
static void xsdk_b_cmd(Gfx *cmd);
static void gfx_calc_and_set_viewport(const Vp_t *viewport);
static void gfx_sp_geometry_mode(uint32_t clear, uint32_t set);

/* ---- game's thread ---- */

static inline void xs_publish(void) {
    sXsWPub = sXsW;
    __atomic_store_n(&sXsWrite, sXsW, __ATOMIC_RELEASE);
}

/* x45: the read index is loaded only when the last one seen leaves too little room (the worker's stores to it
   no longer pull its cache line back and forth on every record) */
static inline void xs_wait_space(uint32_t units) {
    if (XSDK_SPLIT_UNITS - (sXsW - sXsReadSeen) >= units) { return; }
    sXsReadSeen = __atomic_load_n(&sXsRead, __ATOMIC_ACQUIRE);
    if (XSDK_SPLIT_UNITS - (sXsW - sXsReadSeen) >= units) { return; }
    xs_publish();
    XP_B(XP_GFX_WAIT);
    while (XSDK_SPLIT_UNITS - (sXsW - (sXsReadSeen = __atomic_load_n(&sXsRead, __ATOMIC_ACQUIRE))) < units) { }
    XP_E(XP_GFX_WAIT);
}

static inline struct XsRec *xs_reserve(uint32_t units) {
    uint32_t pos = sXsW & XSDK_SPLIT_MASK;
    if (pos + units > XSDK_SPLIT_UNITS) {
        uint32_t rest = XSDK_SPLIT_UNITS - pos;
        xs_wait_space(rest);
        sXsRing[pos].type = XS_WRAP;
        sXsW += rest;
        xs_publish();
    }
    xs_wait_space(units);
    return &sXsRing[sXsW & XSDK_SPLIT_MASK];
}

/* x45: published every 32 units (about 4 triangles) rather than every record */
static inline void xs_commit(uint32_t units) {
    sXsW += units;
    if (sXsW - sXsWPub >= 32) { xs_publish(); }
}

static inline void xs_push(uint32_t type, uint32_t a, uint32_t b) {
    struct XsRec *r = xs_reserve(1);
    r->type = type;
    r->a = a;
    r->b = b;
    xs_commit(1);
}

/* n Gfx words (1-3), copied into the units after the header, two to a unit */
static inline void xs_push_cmd(const Gfx *cmd, uint32_t n) {
    uint32_t units = 1 + (n + 1) / 2;
    struct XsRec *r = xs_reserve(units);
    r->type = XS_CMD;
    r->a = n;
    memcpy(&r[1], cmd, n * sizeof(Gfx));
    xs_commit(units);
}

/* the game's thread's part of gfx_sp_tri1: off-screen and back-face tests, then the triangle goes to the worker */
static void OPTIMIZE_O3 xsdk_split_tri(uint8_t vtx1_idx, uint8_t vtx2_idx, uint8_t vtx3_idx) {
    struct GfxVertex *v1 = &rsp.loaded_vertices[vtx1_idx];
    struct GfxVertex *v2 = &rsp.loaded_vertices[vtx2_idx];
    struct GfxVertex *v3 = &rsp.loaded_vertices[vtx3_idx];

    gXsdkProfTriangles++;
    if (v1->clip_rej & v2->clip_rej & v3->clip_rej) {
        gXsdkProfCulled++;
        return;
    }
    const uint32_t gm = rsp.geometry_mode;
    if ((gm & G_CULL_BOTH) != 0) {
        /* as in xsdk_tri_body (XSDK-TRI-SPEED): sign of the screen-space cross product without divides */
        float cross = (v1->x * v2->w - v2->x * v1->w) * (v3->y * v2->w - v2->y * v3->w)
                    - (v1->y * v2->w - v2->y * v1->w) * (v3->x * v2->w - v2->x * v3->w);
        if (v2->w < 0) { cross = -cross; }
        if (gm & G_CULL_INVERT_EXT) { cross = -cross; }
        switch (gm & G_CULL_BOTH) {
            case G_CULL_FRONT: if (cross <= 0) { gXsdkProfCulled++; return; } break;
            case G_CULL_BACK:  if (cross >= 0) { gXsdkProfCulled++; return; } break;
        }
    }
    _Static_assert(sizeof(struct GfxVertex) == 32, "GfxVertex is two units");
    struct XsRec *r = xs_reserve(7);
    r->type = XS_TRI;
    struct GfxVertex *dst = (struct GfxVertex *)&r[1];
    dst[0] = *v1;
    dst[1] = *v2;
    dst[2] = *v3;
    xs_commit(7);
}

/* Commands the worker plays. Returns how many Gfx words it took, 0 for the game's thread to run it itself. */
static int OPTIMIZE_O3 xsdk_split_cmd(Gfx *cmd) {
    uint32_t opcode = cmd->words.w0 >> 24;
    switch (opcode) {
        case (uint8_t)G_SETOTHERMODE_L:
        case (uint8_t)G_SETOTHERMODE_H:
        case G_SETTIMG:
        case G_LOADBLOCK:
        case G_LOADTILE:
        case G_SETTILE:
        case G_SETTILESIZE:
        case G_LOADTLUT:
        case G_SETENVCOLOR:
        case G_SETENVRGB:
        case G_SETPRIMCOLOR:
        case G_SETFOGCOLOR:
        case G_SETFILLCOLOR:
        case G_SETCOMBINE:
        case G_SETSCISSOR:
        case G_SETZIMG:
        case G_SETCIMG:
        case G_TEXOVERRIDE_DJUI:
        case G_TEXADDR_DJUI:
            xs_push_cmd(cmd, 1);
            return 1;
        /* as many Gfx words as gfx_run_dl reads for them (x42 assumed 3 and 2: this build packs each in one,
           so the commands after every rectangle were skipped, e.g. the next letter's texture image) */
        case G_TEXRECT:
        case G_TEXRECTFLIP:
            xs_push_cmd(cmd, XSDK_TEXRECT_WORDS);
            return XSDK_TEXRECT_WORDS;
        case G_FILLRECT:
            xs_push_cmd(cmd, XSDK_FILLRECT_WORDS);
            return XSDK_FILLRECT_WORDS;
        case G_EXECUTE_DJUI:
            if (cmd->words.w1 == G_TEXOVERRIDE_DJUI) {   /* texture override: rdp; clipping moves vertices: ours */
                xs_push_cmd(cmd, 1);
                return 1;
            }
            return 0;
        case G_PPARTTOCOLOR: {                           /* reads our lights, sets an rdp colour */
            uint32_t idx = cmd->words.w1;
            uint32_t which = (cmd->words.w0 >> 16) & 0xFF;
            if (idx >= 1 && idx <= MAX_LIGHTS && (which == G_COL_PRIM || which == G_COL_ENV)) {
                const Light_t *l = rsp.current_lights + (idx - 1);
                xs_push(XS_COLOR, which, ((uint32_t)l->col[0] << 16) | ((uint32_t)l->col[1] << 8) | l->col[2]);
            }
            return 1;
        }
        case G_GEOMETRYMODE:
            gfx_sp_geometry_mode(~(cmd->words.w0 & 0xFFFFFF), cmd->words.w1);
            xs_push(XS_GEO, rsp.geometry_mode, 0);
            return 1;
        case G_MOVEMEM:
            if (((cmd->words.w0) & 0xFF) == G_MV_VIEWPORT) {
                xs_push(XS_VIEWPORT, (uint32_t)(uintptr_t)cmd->words.w1, 0);
                return 1;
            }
            return 0;
    }
    return 0;
}

/* ---- worker ---- */

/* x46: which timing part a command's time goes to */
static inline int xs_wk_cmd_part(uint32_t opcode) {
    switch (opcode) {
        case G_SETTIMG: case G_LOADBLOCK: case G_LOADTILE: case G_LOADTLUT:
            return XW_CMD_TEXLOAD;
        case G_SETTILE: case G_SETTILESIZE:
            return XW_CMD_TILE;
        case G_SETCOMBINE:
            return XW_CMD_COMBINE;
        case (uint8_t)G_SETOTHERMODE_L: case (uint8_t)G_SETOTHERMODE_H:
            return XW_CMD_MODE;
        case G_SETENVCOLOR: case G_SETENVRGB: case G_SETPRIMCOLOR: case G_SETFOGCOLOR: case G_SETFILLCOLOR:
            return XW_CMD_COLOR;
        case G_TEXRECT: case G_TEXRECTFLIP: case G_FILLRECT:
            return XW_CMD_RECT;
    }
    return XW_CMD_OTHER;
}

static uint32_t xsdk_gfx_worker(void *arg) {
    (void)arg;
    xsdk_log_write("gfx: drawing worker running on hardware thread %u", xsdk_thread_hardware_thread());
    uint32_t r = 0;
    for (;;) {
        sem_wait(&sXsGo);
        XP_B(XP_GFX_WORKER);
        bool end = false;
        while (!end) {
            uint32_t w = __atomic_load_n(&sXsWrite, __ATOMIC_ACQUIRE);
            if (w == r) {
                XP_B(XP_GFX_WORKER_IDLE);
                while ((w = __atomic_load_n(&sXsWrite, __ATOMIC_ACQUIRE)) == r) { }
                XP_E(XP_GFX_WORKER_IDLE);
            }
            const int wk_on = gXsdkWkOn;
            while (r != w && !end) {
                struct XsRec *rec = &sXsRing[r & XSDK_SPLIT_MASK];
                __builtin_prefetch(&sXsRing[(r + 16) & XSDK_SPLIT_MASK]);   /* x45: two triangles ahead */
                uint32_t units = 1;
                int wk = XW_CMD_OTHER;                                      /* x46: part the record's time goes to */
                const uint32_t wk_t0 = wk_on ? xsdk_wk_tb() : 0;
                switch (rec->type) {
                    case XS_WRAP:
                        units = XSDK_SPLIT_UNITS - (r & XSDK_SPLIT_MASK);
                        break;
                    case XS_CMD: {
                        Gfx cmd[4];
                        memcpy(cmd, &rec[1], rec->a * sizeof(Gfx));
                        units = 1 + (rec->a + 1) / 2;
                        wk = xs_wk_cmd_part(cmd[0].words.w0 >> 24);
                        xsdk_b_cmd(cmd);
                        sXsGen++;   /* after: rectangles change and restore state inside */
                        break;
                    }
                    case XS_TRI: {
                        struct GfxVertex *v = (struct GfxVertex *)&rec[1];
                        const unsigned reused = gXsdkProfTriReused;
                        xsdk_tri_body(&v[0], &v[1], &v[2], true);
                        wk = (gXsdkProfTriReused != reused) ? XW_TRI_SAME : XW_TRI_NEW;
                        units = 7;
                        break;
                    }
                    case XS_GEO:
                        sXsdkGeoWorker = rec->a;
                        sXsGen++;
                        break;
                    case XS_VIEWPORT:
                        gfx_calc_and_set_viewport((const Vp_t *)(uintptr_t)rec->a);
                        sXsGen++;
                        break;
                    case XS_COLOR: {
                        sXsGen++;
                        wk = XW_CMD_COLOR;
                        struct RGBA *c = (rec->a == G_COL_PRIM) ? &rdp.prim_color : &rdp.env_color;
                        c->r = (uint8_t)(rec->b >> 16);
                        c->g = (uint8_t)(rec->b >> 8);
                        c->b = (uint8_t)rec->b;
                        break;
                    }
                    case XS_END:
                        end = true;
                        break;
                }
                if (wk_on) {
                    gXsdkWkTicks[wk] += (uint32_t)(xsdk_wk_tb() - wk_t0);
                    gXsdkWkCount[wk]++;
                }
                r += units;
                if (((r ^ (r - units)) & ~255u) != 0) {   /* x45: every 256 units (4 KB) rather than every record */
                    __atomic_store_n(&sXsRead, r, __ATOMIC_RELEASE);
                }
            }
            __atomic_store_n(&sXsRead, r, __ATOMIC_RELEASE);
        }
        XP_E(XP_GFX_WORKER);
        __asm__ volatile("sync" ::: "memory");   /* buffers written for the GPU are out before the game's thread goes on */
        __atomic_store_n(&sXsDone, 1, __ATOMIC_RELEASE);
    }
    return 0;
}

/* gfx_run: start drawing a frame on two cores (false: draw on one) */
static bool xsdk_split_begin(void) {
    if (sXsState == 0) {
        sXsState = -1;
        FILE *f = fopen("game:/xsdk-nosplit.txt", "rb");
        if (f) {
            fclose(f);
            xsdk_log_write("gfx: xsdk-nosplit.txt found: drawing on one core");
        } else if (sem_init(&sXsGo, 0, 0) == 0) {
            HANDLE h;
            NTSTATUS st = xsdk_thread_create_on(&h, 1024 * 1024, xsdk_gfx_worker, NULL, XSDK_SPLIT_HW_THREAD);
            if (st >= 0) {
                sXsState = 1;
                /* x46: timing of the worker's parts; x48: only with xsdk-wktime.txt beside the .xex */
                FILE *t = fopen("game:/xsdk-wktime.txt", "rb");
                if (t) {
                    fclose(t);
                    gXsdkWkOn = 1;
                    xsdk_log_write("gfx: xsdk-wktime.txt found: timing the worker's parts");
                }
            } else {
                xsdk_log_write("gfx: drawing worker failed to start (0x%08X): drawing on one core", (unsigned)st);
            }
        }
    }
    if (sXsState != 1) { return false; }
    sXsdkGeoWorker = rsp.geometry_mode;
    sXsdkGeoMode = &sXsdkGeoWorker;
    sXsDone = 0;
    sXsdkSplit = true;
    sem_post(&sXsGo);
    xv_helper_frame_begin();   // x44: half of each vertex batch on the third core
    return true;
}

/* gfx_run: the display list is done; wait for the worker to finish the frame */
static void xsdk_split_end(void) {
    xv_helper_frame_end();
    xs_push(XS_END, 0, 0);
    xs_publish();
    sXsdkSplit = false;
    XP_B(XP_GFX_WAIT);
    while (__atomic_load_n(&sXsDone, __ATOMIC_ACQUIRE) == 0) { }
    XP_E(XP_GFX_WAIT);
    sXsdkGeoMode = &rsp.geometry_mode;
}
