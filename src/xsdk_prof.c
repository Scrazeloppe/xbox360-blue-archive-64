// Frame time breakdown (see xsdk_prof.h). The time base runs at 49.875 MHz on the console, 50 MHz in Xenia;
// only the low 32 bits are read, fine for parts shorter than 80 s.
#include <stdint.h>
#include <stdio.h>
#include "xsdk_prof.h"
#include "xsdk/log.h"

static const char *const sNames[XP_MAX] = {
    [1] = "total", [2] = "network", [3] = "interp", [4] = "game loop", [5] = "lua update", [6] = "audio",
    [7] = "render", [8] = "level script", [9] = "lua hooks", [10] = "lighting",
    [XP_GEO] = "geo", [XP_HUD] = "hud", [XP_GFX_DL] = "gfx dl", [XP_VERTEX] = "vertex", [XP_TRI] = "tri",
    [XP_DRAW] = "draw", [XP_END_FRAME] = "end frame", [XP_PRESENT] = "present", [XP_DELAY] = "delay",
    [XP_MIX_ADPCM] = "mix adpcm", [XP_MIX_RESAMPLE] = "mix resample", [XP_MIX_ENV] = "mix env", [XP_MIX_MIX] = "mix",
    [XP_AUDIO_PLAY] = "audio out", [XP_GFX_WAIT] = "draw wait", [XP_GFX_WORKER] = "worker",
    [XP_GFX_WORKER_IDLE] = "worker idle", [XP_VERTEX_WAIT] = "vertex wait",
};

static uint32_t sDepth[XP_MAX];
static uint32_t sStart[XP_MAX];
static uint64_t sTicks[XP_MAX];
static uint32_t sCalls[XP_MAX];
static uint32_t sReportStart;
unsigned int gXsdkProfVertices, gXsdkProfTriangles, gXsdkProfCulled, gXsdkProfVtxFast, gXsdkProfTriReused, gXsdkProfVtxHelper;
unsigned int gXsdkProfCommands, gXsdkProfMatrices, gXsdkProfLightDirs;
unsigned long long gXsdkGtTicks[XG_MAX];
unsigned int gXsdkGtCount[XG_MAX];
unsigned int gXsdkVtxSizes[4];
static const char *const sGtNames[XG_MAX] = { "vertex setup", "vertex own loop", "vertex helper wait", "triangles",
                                                     "sampled first run", "sampled second run" };
unsigned long long gXsdkWkTicks[XW_MAX];
unsigned int gXsdkWkCount[XW_MAX];
int gXsdkWkOn;
static const char *const sWkNames[XW_MAX] = {
    "tri same", "tri new", "writing", "tex import", "dynos", "tex decode", "texload cmds", "tile cmds",
    "combine cmds", "mode cmds", "colour cmds", "rects", "other",
};

static inline uint32_t Ticks(void) {
    uint32_t t;
    __asm__ volatile("mftb %0" : "=r"(t));
    return t;
}

void xsdk_prof_begin(int id) {
    if ((unsigned)id >= XP_MAX) { return; }
    if (sDepth[id]++ == 0) { sStart[id] = Ticks(); }
}

void xsdk_prof_end(int id) {
    if ((unsigned)id >= XP_MAX || sDepth[id] == 0) { return; }
    if (--sDepth[id] == 0) {
        sTicks[id] += (uint32_t)(Ticks() - sStart[id]);
        sCalls[id]++;
    }
}

void xsdk_prof_report(void) {
    const uint32_t now = Ticks();
    const uint32_t span = now - sReportStart;
    sReportStart = now;
    if (span == 0) { return; }
    char line[768];
    int len = 0;
    for (int id = 1; id < XP_MAX; id++) {
        if (sNames[id] == 0 || sTicks[id] == 0) { continue; }
        // per mille of the time since the last report = ms per second
        const unsigned permille = (unsigned)(sTicks[id] * 1000 / span);
        len += snprintf(line + len, sizeof(line) - len, "%s%s %u", len ? ", " : "", sNames[id], permille);
        if (len >= (int)sizeof(line)) { break; }
    }
    xsdk_log_write("time (ms per second): %s", line);
    // counts per second (the span is in time base ticks, ~50 MHz)
    const double seconds = span / 49875000.0;
    xsdk_log_write("count per second: %u vertices (%u on the vector path, %u by the helper), %u triangles in, %u culled, "
                   "%u with the previous triangle's state",
                   (unsigned)(gXsdkProfVertices / seconds), (unsigned)(gXsdkProfVtxFast / seconds),
                   (unsigned)(gXsdkProfVtxHelper / seconds),
                   (unsigned)(gXsdkProfTriangles / seconds), (unsigned)(gXsdkProfCulled / seconds),
                   (unsigned)(gXsdkProfTriReused / seconds));
    xsdk_log_write("count per second: %u display list commands, %u matrices, %u light directions",
                   (unsigned)(gXsdkProfCommands / seconds), (unsigned)(gXsdkProfMatrices / seconds),
                   (unsigned)(gXsdkProfLightDirs / seconds));
    if (gXsdkWkOn) {
        // x46: the worker's parts, ms per second and how many per second
        char wl[768];
        int wn = 0;
        for (int k = 0; k < XW_MAX; k++) {
            wn += snprintf(wl + wn, sizeof(wl) - wn, "%s%s %u (%u)", wn ? ", " : "", sWkNames[k],
                           (unsigned)(gXsdkWkTicks[k] * 1000 / span), (unsigned)(gXsdkWkCount[k] / seconds));
            if (wn >= (int)sizeof(wl)) { break; }
            gXsdkWkTicks[k] = 0;
            gXsdkWkCount[k] = 0;
        }
        xsdk_log_write("worker parts (ms per second (per second)): %s; draws %u", wl, (unsigned)(sCalls[XP_DRAW] / seconds));
        // x61: what one timer read costs (each timed part pays two)
        static int sTbLogged;
        if (!sTbLogged) {
            sTbLogged = 1;
            const unsigned t0 = xsdk_wk_tb();
            unsigned t = t0;
            for (int k = 0; k < 1000; k++) { t = xsdk_wk_tb(); }
            xsdk_log_write("timer: one read costs about %u ns", (unsigned)((t - t0) * 20050ull / 1000 / 1000));
        }
        // x57: the game thread's drawing parts
        // x59: the sampled batches in ns per vertex (time base ticks are ~20 ns)
        const unsigned cold_ns = gXsdkGtCount[XG_SAMPLE_COLD] ? (unsigned)(gXsdkGtTicks[XG_SAMPLE_COLD] * 20050ull / 1000 / gXsdkGtCount[XG_SAMPLE_COLD]) : 0;
        const unsigned warm_ns = gXsdkGtCount[XG_SAMPLE_WARM] ? (unsigned)(gXsdkGtTicks[XG_SAMPLE_WARM] * 20050ull / 1000 / gXsdkGtCount[XG_SAMPLE_WARM]) : 0;
        xsdk_log_write("vertex loop sample: first run %u ns a vertex, second run (input in the cache) %u ns a vertex", cold_ns, warm_ns);
        wn = 0;
        for (int k = 0; k < XG_MAX; k++) {
            wn += snprintf(wl + wn, sizeof(wl) - wn, "%s%s %u (%u)", wn ? ", " : "", sGtNames[k],
                           (unsigned)(gXsdkGtTicks[k] * 1000 / span), (unsigned)(gXsdkGtCount[k] / seconds));
            if (wn >= (int)sizeof(wl)) { break; }
            gXsdkGtTicks[k] = 0;
            gXsdkGtCount[k] = 0;
        }
        xsdk_log_write("game thread parts (ms per second (per second)): %s; vertex batches by size 1-5 %u, 6-15 %u, "
                       "16-31 %u, 32+ %u", wl, (unsigned)(gXsdkVtxSizes[0] / seconds), (unsigned)(gXsdkVtxSizes[1] / seconds),
                       (unsigned)(gXsdkVtxSizes[2] / seconds), (unsigned)(gXsdkVtxSizes[3] / seconds));
        gXsdkVtxSizes[0] = gXsdkVtxSizes[1] = gXsdkVtxSizes[2] = gXsdkVtxSizes[3] = 0;
    }
    gXsdkProfVertices = gXsdkProfTriangles = gXsdkProfCulled = gXsdkProfVtxFast = gXsdkProfTriReused = gXsdkProfVtxHelper = 0;
    gXsdkProfCommands = gXsdkProfMatrices = gXsdkProfLightDirs = 0;
    for (int id = 0; id < XP_MAX; id++) { sTicks[id] = 0; sCalls[id] = 0; }
}
