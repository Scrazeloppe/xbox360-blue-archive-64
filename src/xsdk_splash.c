// Our own startup picture, in place of xsdk's vulkan4xenon logo (x50; from a file since x78).
//
// Based on xsdk's src/splash.c (MIT License, Copyright (c) 2026 Mena): the same functions, so the linker takes
// these and leaves xsdk's splash.o out of the archive, and xsdk_present_open still takes the display over from the
// picture without a black gap.
//
// x78: the picture is no longer built in. It is read from loading.bin beside default.xex (game:), made by
// scripts/gen-splash-image.py from any 1280x720 picture, so one build serves everyone and the picture can be shared
// (or not) on its own. Without the file, or if it isn't valid, xsdk's own logo shows (xsdk_logo_image.h).
//
// loading.bin: "XSPL", then big-endian u32 width (1280), height (720), run count N, then N runs 0xRRGGBBnn
// (a colour and its length - 1), left to right and top to bottom; the runs must cover the picture exactly.
#if defined(TARGET_XSDK)

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

#include "xsdk/display.h"
#include "xsdk/gpu.h"
#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk/splash.h"
#include "xsdk/thread.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xsdk_logo_image.h"

enum { XSPLASH_WIDTH = 1280, XSPLASH_HEIGHT = 720, XSPLASH_MAX_RUNS = XSPLASH_WIDTH * XSPLASH_HEIGHT };

// From xsdk's src/gpu_private.h: the byte offset of a texel in a tiled surface.
uint32_t xsdk_tiled_2d(uint32_t x, uint32_t y, uint32_t pitch_texels, uint32_t bytes_per_texel_log2);
bool xsdk_splash_hand_over(uint32_t *width, uint32_t *height);
void xsdk_splash_free(void);

enum {
    BUFFERS = 2,
    FADE_STEPS = 8,
    // Longer than a 60 Hz frame, so the buffer shown before the last one is off screen by the time it's rewritten.
    FRAME_MS = 20,
    PIXEL_BYTES_LOG2 = 2,
};

typedef struct {
    volatile uint32_t *buffers[BUFFERS];
    bool up;
    bool handed_over;
} Splash;

static Splash splash;

// The picture from loading.bin while the splash fades in (freed afterwards); NULL: xsdk's logo.
static uint32_t *sFileRuns;
static uint32_t sFileRunCount;

// Reads game:/loading.bin. Returns false (and logs why) when it is missing or not a valid picture.
static bool load_picture_file(void) {
    FILE *f = fopen("game:/loading.bin", "rb");
    if (!f) {
        xsdk_log_write("splash: no loading.bin beside the game, showing xsdk's logo");
        return false;
    }
    uint32_t head[4] = { 0 };
    const char *problem = NULL;
    if (fread(head, 4, 4, f) != 4 || memcmp(head, "XSPL", 4) != 0) {
        problem = "not a loading picture file";
    } else if (head[1] != XSPLASH_WIDTH || head[2] != XSPLASH_HEIGHT) {
        problem = "not 1280x720";
    } else if (head[3] == 0 || head[3] > XSPLASH_MAX_RUNS) {
        problem = "bad run count";
    } else if (!(sFileRuns = malloc(head[3] * sizeof(uint32_t)))) {
        problem = "out of memory";
    } else if (fread(sFileRuns, sizeof(uint32_t), head[3], f) != head[3]) {
        problem = "file cut short";
    } else {
        uint64_t pixels = 0;
        for (uint32_t i = 0; i < head[3]; i++) {
            pixels += (sFileRuns[i] & 0xFF) + 1;
        }
        if (pixels != (uint64_t)XSPLASH_WIDTH * XSPLASH_HEIGHT) {
            problem = "runs don't cover the picture";
        }
    }
    fclose(f);
    if (problem) {
        free(sFileRuns);
        sFileRuns = NULL;
        xsdk_log_write("splash: loading.bin ignored (%s), showing xsdk's logo", problem);
        return false;
    }
    sFileRunCount = head[3];
    return true;
}

// A front buffer stores each pixel's bytes B, G, R, A, as resolves write them.
static inline uint32_t as_stored(uint32_t rgb, uint32_t level) {
    const uint32_t red = (rgb >> 16 & 0xFF) * level / 255;
    const uint32_t green = (rgb >> 8 & 0xFF) * level / 255;
    const uint32_t blue = (rgb & 0xFF) * level / 255;
    return __builtin_bswap32(0xFF000000u | red << 16 | green << 8 | blue);
}

static inline void put_pixel(volatile uint32_t *pixels, uint32_t pixel, uint32_t stored) {
    const uint32_t x = pixel % XSPLASH_WIDTH;
    const uint32_t y = pixel / XSPLASH_WIDTH;
    pixels[xsdk_tiled_2d(x, y, XSPLASH_WIDTH, PIXEL_BYTES_LOG2) >> PIXEL_BYTES_LOG2] = stored;
}

// xsdk's logo (palette runs: colour index << 16 | count), as xsdk's splash.c draws it, but black pixels written
// too (the buffers are not cleared first).
static void draw_logo(volatile uint32_t *pixels, uint32_t level) {
    uint32_t pixel = 0;
    for (uint32_t i = 0; i < SPLASH_RUNS; i++) {
        const uint32_t stored = as_stored(splash_palette[splash_runs[i] >> 16], level);
        const uint32_t end = pixel + (splash_runs[i] & 0xFFFF);
        for (; pixel < end && pixel < XSPLASH_MAX_RUNS; pixel++) {
            put_pixel(pixels, pixel, stored);
        }
    }
    const uint32_t black = as_stored(0, 0);
    for (; pixel < XSPLASH_MAX_RUNS; pixel++) {
        put_pixel(pixels, pixel, black);
    }
    __asm__ volatile("sync" ::: "memory");
}

// The picture at a brightness from 0 to 255.
static void draw_picture(volatile uint32_t *pixels, uint32_t level) {
    if (!sFileRuns) {
        draw_logo(pixels, level);
        return;
    }
    uint32_t pixel = 0;
    for (uint32_t i = 0; i < sFileRunCount; i++) {
        const uint32_t stored = as_stored(sFileRuns[i] >> 8, level);
        const uint32_t end = pixel + (sFileRuns[i] & 0xFF) + 1;
        for (; pixel < end; pixel++) {
            put_pixel(pixels, pixel, stored);
        }
    }
    __asm__ volatile("sync" ::: "memory");
}

static NTSTATUS fade_in(void) {
    for (uint32_t step = 1; step <= FADE_STEPS; step++) {
        volatile uint32_t *const buffer = splash.buffers[step % BUFFERS];
        draw_picture(buffer, step * 255 / FADE_STEPS);
        const NTSTATUS status = xsdk_display_show(xsdk_gpu_address(buffer), XSPLASH_WIDTH);
        if (!NT_SUCCESS(status) || step == FADE_STEPS) {
            return status;
        }
        (void)xsdk_thread_sleep(FRAME_MS);
    }
    return STATUS_SUCCESS;
}

static void free_buffers(void) {
    for (uint32_t i = 0; i < BUFFERS; i++) {
        if (splash.buffers[i]) {
            xsdk_gpu_free(splash.buffers[i]);
        }
    }
    splash = (Splash){ .up = false };
}

NTSTATUS xsdk_splash_begin(void) {
    assert(!splash.up);
    // Read first, so the log says what was found even when the display can't open (Xenia).
    const bool fromFile = load_picture_file();
    if (fromFile) {
        xsdk_log_write("splash: loading.bin read (%u runs)", (unsigned)sFileRunCount);
    }
    uint32_t width = 0;
    uint32_t height = 0;
    NTSTATUS status = xsdk_display_open(XSDK_DISPLAY_720P, &width, &height);
    if (NT_SUCCESS(status) && (width != XSPLASH_WIDTH || height != XSPLASH_HEIGHT)) {
        xsdk_display_close();
        status = STATUS_NOT_SUPPORTED;
    }
    if (!NT_SUCCESS(status)) {
        free(sFileRuns);
        sFileRuns = NULL;
        xsdk_log_write("splash: display not opened: 0x%08X", (unsigned)status);
        return status;
    }
    const uint32_t bytes = xsdk_gpu_resolve_bytes(XSPLASH_WIDTH, XSPLASH_HEIGHT);
    splash = (Splash){ .buffers = { xsdk_gpu_alloc(bytes), xsdk_gpu_alloc(bytes) }, .up = true };
    status = splash.buffers[0] && splash.buffers[1] ? STATUS_SUCCESS : STATUS_NO_MEMORY;
    if (NT_SUCCESS(status)) {
        status = fade_in();
    }
    free(sFileRuns);
    sFileRuns = NULL;
    if (!NT_SUCCESS(status)) {
        xsdk_display_close();
        free_buffers();
        xsdk_log_write("splash: failed: 0x%08X", (unsigned)status);
    } else {
        if (fromFile) {
            xsdk_log_write("splash: loading picture up (loading.bin, %u runs)", (unsigned)sFileRunCount);
        } else {
            xsdk_log_write("splash: xsdk logo up");
        }
    }
    return status;
}

void xsdk_splash_end(void) {
    if (!splash.up || splash.handed_over) {
        return;
    }
    xsdk_display_close();
    free_buffers();
}

bool xsdk_splash_hand_over(uint32_t *width, uint32_t *height) {
    if (!splash.up || splash.handed_over) {
        return false;
    }
    splash.handed_over = true;
    *width = XSPLASH_WIDTH;
    *height = XSPLASH_HEIGHT;
    return true;
}

void xsdk_splash_free(void) {
    assert(splash.handed_over);
    free_buffers();
}

NTSTATUS xsdk_splash_show(uint32_t duration_ms) {
    NTSTATUS status = xsdk_gpu_open();
    if (!NT_SUCCESS(status)) {
        return status;
    }
    status = xsdk_splash_begin();
    if (NT_SUCCESS(status)) {
        for (uint32_t shown_ms = 0; shown_ms < duration_ms; shown_ms += FRAME_MS) {
            (void)xsdk_thread_sleep(FRAME_MS);
        }
        xsdk_splash_end();
    }
    const NTSTATUS closed = xsdk_gpu_close();
    return NT_SUCCESS(status) ? closed : status;
}

#endif
