/* Xbox 360 (xsdk) audio backend for sm64coopdx.

   The game mixes 32 kHz 16-bit stereo and pushes it with play(); the 360 plays fixed 48 kHz frames of
   256 samples (6 channels of floats, xsdk/audio.h). A thread of our own waits for each free xsdk frame,
   resamples the game's audio into it (linear, 32 -> 48 kHz) and adds the mod audio from miniaudio
   (Lua mods' music and voices), which is set up without a device and read here at 48 kHz.

   The game thread never waits for the audio thread: game audio goes through a single-producer /
   single-consumer ring without locks. Only the mod mixer pointer is guarded by a mutex (held while
   mod audio is read, so it can be switched off safely before the engine is freed).
   Every 10 s the audio thread logs frames played, underruns and peak levels; xsdk_audio_report()
   (called from the game's frame report) says where the audio thread is if it stopped.

   Watchdog (Xenia): in Xenia the audio thread can get stuck for good inside miniaudio's read loop
   (ma_engine_node_process_pcm_frames__sound) when a mod sound ends; the console never does (TESTING.md
   x09-x24, x64). The game thread checks on every play(): if a mod audio read has not returned for
   2 s, mod audio is given up for this run and a new audio thread takes over the game's sound. The stuck
   thread keeps the mixer lock, so the new one never takes it; if the old one ever returns, it sees it was
   replaced and quits without touching the frame queue. */
#ifdef TARGET_XSDK

#include <math.h>
#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/audio.h"
#include "xsdk/thread.h"

#include "pc/audio/audio_api.h"
#include "xsdk_audio.h"
#include "xsdk_platform.h"

#define GAME_RATE 32000
#define RING_FRAMES 16384              /* stereo frames of game audio, ~0.5 s; power of two */
#define STEP_FIX ((uint32_t)(((uint64_t)GAME_RATE << 16) / XSDK_AUDIO_RATE_HZ))

/* game audio ring: the game thread only writes sWrite, the audio thread only writes sRead */
static int16_t sRing[RING_FRAMES * 2];
static volatile uint32_t sWrite, sRead;   /* running frame counters, wrap at 2^32 */

static pthread_mutex_t sMixLock = PTHREAD_MUTEX_INITIALIZER;
static void (*sModMixer)(float *out, unsigned frames);

static volatile bool sRunning;
static HANDLE sThread;

/* watchdog: when the current mod audio read started (0 = not reading), which thread is current,
   and whether mod audio was given up */
static volatile unsigned sModReadSince;
static volatile unsigned sGeneration;
static volatile bool sModStuck;
#define MOD_STUCK_MS 2000
/* test switch: with game:/xsdk-test-audiostuck.txt the first audio thread fakes a stuck mod audio read
   after 10 s (it spins inside the read, holding the lock, until it is replaced, then returns) */
static bool sTestStuck;

/* resampler state: the two game frames around the read position, position in 16.16 */
static int16_t sPrev[2], sNext[2];
static uint32_t sFrac;

/* stats for the log */
static volatile unsigned sFramesPlayed, sStage;
static unsigned sUnderruns;
static float sPeakGame, sPeakMod;
static volatile bool sGameStarted;
static const char *const sStageNames[] = {
    "not started", "waiting for an xsdk frame", "resampling game audio", "waiting for the mod mixer lock",
    "reading mod audio (miniaudio)", "mixing", "queueing the frame",
};

void xsdk_audio_set_mod_mixer(void (*mixer)(float *out, unsigned frames)) {
    if (sModStuck) { sModMixer = NULL; return; } /* the stuck thread holds the lock and never reads again */
    pthread_mutex_lock(&sMixLock);
    sModMixer = mixer;
    pthread_mutex_unlock(&sMixLock);
}

void xsdk_audio_report(void) {
    static unsigned lastFrames = ~0u;
    if (!sRunning) return;
    if (sFramesPlayed == lastFrames) {
        xsdk_checkpoint("audio: STOPPED after %u frames, thread is %s", sFramesPlayed,
                        sStage < sizeof(sStageNames) / sizeof(sStageNames[0]) ? sStageNames[sStage] : "?");
    }
    lastFrames = sFramesPlayed;
}

static uint32_t audio_thread(void *arg) {
    const unsigned gen = (unsigned)(uintptr_t)arg;
    xsdk_checkpoint("audio: thread %u running on hardware thread %u", gen, xsdk_thread_hardware_thread());
    static float mod[XSDK_AUDIO_FRAME_SAMPLES * 2];
    unsigned lastReport = xsdk_ms(), timeouts = 0;

    while (sRunning && gen == sGeneration) {
        float *frame = NULL;
        sStage = 1;
        if (xsdk_audio_next_frame(1000, &frame) < 0 || !frame) {
            if (timeouts++ < 5) xsdk_checkpoint("audio: no free xsdk frame");
            continue;
        }
        sStage = 2;
        memset(frame, 0, XSDK_AUDIO_FRAME_FLOATS * sizeof(float));
        float *left = frame + XSDK_AUDIO_FRONT_LEFT * XSDK_AUDIO_FRAME_SAMPLES;
        float *right = frame + XSDK_AUDIO_FRONT_RIGHT * XSDK_AUDIO_FRAME_SAMPLES;
        const float k = 1.0f / 32768.0f;

        uint32_t rd = sRead;
        const uint32_t wr = sWrite;
        __sync_synchronize(); /* see the samples written before sWrite */
        bool starved = false;
        for (int i = 0; i < XSDK_AUDIO_FRAME_SAMPLES; i++) {
            const float t = (float)sFrac * (1.0f / 65536.0f);
            left[i] = (sPrev[0] + (sNext[0] - sPrev[0]) * t) * k;
            right[i] = (sPrev[1] + (sNext[1] - sPrev[1]) * t) * k;
            sFrac += STEP_FIX;
            while (sFrac >= 0x10000) {
                sFrac -= 0x10000;
                sPrev[0] = sNext[0];
                sPrev[1] = sNext[1];
                if (rd != wr) {
                    const uint32_t r = rd % RING_FRAMES;
                    sNext[0] = sRing[r * 2];
                    sNext[1] = sRing[r * 2 + 1];
                    rd++;
                } else {
                    sNext[0] = sNext[1] = 0;
                    starved = true;
                }
            }
        }
        __sync_synchronize();
        sRead = rd;
        if (starved && sGameStarted) sUnderruns++;

        void (*mixer)(float *, unsigned) = NULL;
        if (!sModStuck) {
            sStage = 3;
            pthread_mutex_lock(&sMixLock);
            mixer = sModMixer;
            if (mixer) {
                /* read under the lock, so xsdk_audio_set_mod_mixer(NULL) waits for us before the engine goes */
                sStage = 4;
                const unsigned t = xsdk_ms();
                sModReadSince = t ? t : 1;
                if (sTestStuck && gen == 1 && sFramesPlayed == 1875) {
                    xsdk_checkpoint("audio test: thread 1 fakes a stuck mod audio read");
                    while (gen == sGeneration) { }
                }
                mixer(mod, XSDK_AUDIO_FRAME_SAMPLES);
                sModReadSince = 0;
            }
            pthread_mutex_unlock(&sMixLock);
            if (gen != sGeneration) {
                xsdk_checkpoint("audio: thread %u came back from miniaudio after it was replaced; it quits", gen);
                return 0;
            }
        }

        sStage = 5;
        for (int i = 0; i < XSDK_AUDIO_FRAME_SAMPLES; i++) {
            const float g = fabsf(left[i]) > fabsf(right[i]) ? fabsf(left[i]) : fabsf(right[i]);
            if (g > sPeakGame) sPeakGame = g;
            if (mixer) {
                const float m = fabsf(mod[2 * i]) > fabsf(mod[2 * i + 1]) ? fabsf(mod[2 * i]) : fabsf(mod[2 * i + 1]);
                if (m > sPeakMod) sPeakMod = m;
                left[i] += mod[2 * i];
                right[i] += mod[2 * i + 1];
            }
            if (left[i] > 1.0f) left[i] = 1.0f; else if (left[i] < -1.0f) left[i] = -1.0f;
            if (right[i] > 1.0f) right[i] = 1.0f; else if (right[i] < -1.0f) right[i] = -1.0f;
        }
        sStage = 6;
        xsdk_audio_queue_frame();
        sFramesPlayed++;

        if (xsdk_ms() - lastReport >= 10000) {
            lastReport = xsdk_ms();
            xsdk_checkpoint("audio: %u frames played (%u s), %u underruns, peak game %.2f, mods %.2f%s",
                            sFramesPlayed, sFramesPlayed * XSDK_AUDIO_FRAME_SAMPLES / XSDK_AUDIO_RATE_HZ,
                            sUnderruns, sPeakGame, sPeakMod, mixer ? "" : " (mod audio off)");
            sPeakGame = sPeakMod = 0;
        }
    }
    return 0;
}

static bool audio_xsdk_init(void) {
    NTSTATUS st = xsdk_audio_open(0);
    if (st < 0) {
        xsdk_checkpoint("audio: xsdk_audio_open failed 0x%08X", (unsigned)st);
        return false;
    }
    sRunning = true;
    sGeneration = 1;
    FILE *t = fopen("game:/xsdk-test-audiostuck.txt", "rb");
    if (t) {
        fclose(t);
        sTestStuck = true;
        xsdk_checkpoint("audio: xsdk-test-audiostuck.txt found: faking a stuck mod audio read at 10 s");
    }
    /* hardware thread 4 (third core): the game runs on 0.
       512 KB: mod sounds are decoded here as they play, and the MP3/OGG decoders use a lot of stack */
    st = xsdk_thread_create_on(&sThread, 512 * 1024, audio_thread, (void *)(uintptr_t)1, 4);
    if (st < 0) {
        xsdk_checkpoint("audio: thread start failed 0x%08X", (unsigned)st);
        sRunning = false;
        xsdk_audio_close();
        return false;
    }
    xsdk_thread_set_priority(sThread, 2, NULL);
    xsdk_checkpoint("audio: xsdk output open, game %d Hz -> %d Hz", GAME_RATE, XSDK_AUDIO_RATE_HZ);
    return true;
}

static int audio_xsdk_buffered(void) {
    return (int)(sWrite - sRead);
}

static int audio_xsdk_get_desired_buffered(void) {
    return 1100;
}

/* game thread: replace an audio thread stuck in a mod audio read (see the top of the file) */
static void audio_watchdog(void) {
    const unsigned since = sModReadSince;
    if (!since || sModStuck || xsdk_ms() - since < MOD_STUCK_MS) return;
    sModStuck = true;
    sModReadSince = 0;
    sGeneration++;
    xsdk_checkpoint("audio: mod audio stuck in miniaudio for %u ms after %u frames: mod audio off for this run, "
                    "starting audio thread %u for the game's sound", xsdk_ms() - since, sFramesPlayed, sGeneration);
    HANDLE h;
    NTSTATUS st = xsdk_thread_create_on(&h, 512 * 1024, audio_thread, (void *)(uintptr_t)sGeneration, 4);
    if (st < 0) {
        xsdk_checkpoint("audio: replacement thread start failed 0x%08X", (unsigned)st);
        return;
    }
    xsdk_thread_set_priority(h, 2, NULL);
    sThread = h;
}

static void audio_xsdk_play(const uint8_t *buf, size_t len) {
    audio_watchdog();
    const int16_t *s = (const int16_t *)buf;
    const size_t frames = len / 4;
    uint32_t wr = sWrite;
    const uint32_t rd = sRead;
    sGameStarted = true;
    for (size_t i = 0; i < frames && wr - rd < RING_FRAMES; i++, wr++) {
        const uint32_t w = wr % RING_FRAMES;
        sRing[w * 2] = s[i * 2];
        sRing[w * 2 + 1] = s[i * 2 + 1];
    }
    __sync_synchronize(); /* samples before the new write position */
    sWrite = wr;
}

static void audio_xsdk_shutdown(void) {
    if (!sRunning) return;
    sRunning = false;
    xsdk_audio_close(); /* wakes the thread if it waits for a frame */
}

struct AudioAPI audio_xsdk = {
    audio_xsdk_init,
    audio_xsdk_buffered,
    audio_xsdk_get_desired_buffered,
    audio_xsdk_play,
    audio_xsdk_shutdown
};

#endif // TARGET_XSDK
