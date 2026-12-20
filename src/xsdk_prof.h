/* Frame time breakdown for the 360 port: time spent in parts of the game, by the CPU time base.
 * Ids 0-15 are sm64coopdx's debug contexts (debug_context.h); the rest are ours. Times are inclusive
 * (a part contains the parts called inside it). Reported every 10 s as ms per second. */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

enum {
    XP_CTX_FIRST = 0,       /* 0-15: enum DebugContext */
    XP_GEO = 16,            /* geo_process_root: scene graph -> display list (CPU) */
    XP_HUD,                 /* djui_render */
    XP_GFX_DL,              /* gfx_run_dl: display list -> triangles (includes vertex, tri, draws) */
    XP_VERTEX,              /* gfx_sp_vertex: transform, lighting */
    XP_TRI,                 /* gfx_sp_tri1 */
    XP_DRAW,                /* renderer draw_triangles: state, shaders, copy to the GPU ring */
    XP_END_FRAME,           /* gfx_end_frame_render */
    XP_PRESENT,             /* gfx_display_frame (waits for vsync / the GPU) */
    XP_DELAY,               /* precise_delay_f64 (frame cap) */
    XP_MIX_ADPCM,           /* mixer.c: aADPCMdecImpl (sample decoding) */
    XP_MIX_RESAMPLE,        /* aResampleImpl (pitch) */
    XP_MIX_ENV,             /* aEnvMixerImpl (volume, pan, reverb sends) */
    XP_MIX_MIX,             /* aMixImpl */
    XP_AUDIO_PLAY,          /* audio_api->play: our output (32 -> 48 kHz) */
    XP_GFX_WAIT,            /* game's thread waiting for the drawing worker (ring full, end of frame) */
    XP_GFX_WORKER,          /* drawing worker: from the start of the frame to its end (second core) */
    XP_GFX_WORKER_IDLE,     /* drawing worker waiting for records */
    XP_VERTEX_WAIT,         /* game's thread waiting for the vertex helper's half (third core) */
    XP_MAX
};

/* x46: the drawing worker's time by part (inclusive: "tri new" contains texture import and writing, "rect" the
   rectangle's triangles). Only the worker adds to these. x48: off unless game:/xsdk-wktime.txt is there. */
enum {
    XW_TRI_SAME = 0,        /* triangle record, state of the previous triangle reused */
    XW_TRI_NEW,             /* triangle record, state worked out again */
    XW_EMIT,                /* writing a triangle's corners (inside both of the above) */
    XW_IMPORT,              /* import_texture (inside "tri new") */
    XW_IMPORT_DYNOS,        /* dynos_tex_import inside it */
    XW_TEX_DECODE,          /* texture not in the cache: decoded and uploaded (count; time inside import) */
    XW_CMD_TEXLOAD,         /* SETTIMG, LOADBLOCK, LOADTILE, LOADTLUT */
    XW_CMD_TILE,            /* SETTILE, SETTILESIZE */
    XW_CMD_COMBINE,         /* SETCOMBINE */
    XW_CMD_MODE,            /* SETOTHERMODE_L/H */
    XW_CMD_COLOR,           /* env/prim/fog/fill colour, light colour records */
    XW_CMD_RECT,            /* TEXRECT, FILLRECT */
    XW_CMD_OTHER,           /* the other commands, geometry mode, viewport */
    XW_MAX
};
/* x57: the game thread's drawing parts (also only with xsdk-wktime.txt): vertex batches and the triangle step. */
enum {
    XG_VTX_SETUP = 0,       /* per vertex batch: matrix, lights, fog constants (count = vector-path batches) */
    XG_VTX_OWN,             /* the game thread's own vertex loop (all of a small batch, half of a big one) */
    XG_VTX_WAIT,            /* waiting for the helper's half (count = batches split with the helper) */
    XG_TRI,                 /* xsdk_split_tri: culling test and the triangle's record for the worker */
    XG_SAMPLE_COLD,         /* x59: 1 batch in 64 (16+ vertices) run whole on the game thread: first run (count = vertices) */
    XG_SAMPLE_WARM,         /* the same batch again at once, its data now in the cache (count = vertices) */
    XG_MAX
};
extern unsigned long long gXsdkGtTicks[XG_MAX];
extern unsigned int gXsdkGtCount[XG_MAX];
extern unsigned int gXsdkVtxSizes[4];  /* vertex batches of 1-5, 6-15, 16-31, 32+ vertices */
extern unsigned long long gXsdkWkTicks[XW_MAX];
extern unsigned int gXsdkWkCount[XW_MAX];
extern int gXsdkWkOn;
static inline unsigned int xsdk_wk_tb(void) {
    unsigned int t;
    __asm__ volatile("mftb %0" : "=r"(t));
    return t;
}

void xsdk_prof_begin(int id);
void xsdk_prof_end(int id);
void xsdk_prof_report(void);
/* counts, reported with the times (per second) */
extern unsigned int gXsdkProfVertices, gXsdkProfTriangles, gXsdkProfCulled, gXsdkProfVtxFast, gXsdkProfTriReused, gXsdkProfVtxHelper;
extern unsigned int gXsdkProfCommands, gXsdkProfMatrices, gXsdkProfLightDirs;

#ifdef __cplusplus
}
#endif
