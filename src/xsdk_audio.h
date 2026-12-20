#ifndef XSDK_AUDIO_BACKEND_H
#define XSDK_AUDIO_BACKEND_H
/* Xbox 360 (xsdk) audio and controller backends: see audio_xsdk.c and controller_xsdk.c */
#ifdef TARGET_XSDK

#ifdef __cplusplus
extern "C" {
#endif

struct AudioAPI;
struct ControllerAPI;
extern struct AudioAPI audio_xsdk;
extern struct ControllerAPI controller_xsdk;

/* mod audio (miniaudio, no device): mixer(out, frames) writes `frames` stereo float frames at 48 kHz.
   Called from the audio thread. Pass NULL before the engine is shut down. */
void xsdk_audio_set_mod_mixer(void (*mixer)(float *out, unsigned frames));
/* from the game thread every 10 s: logs where the audio thread is if it has stopped */
void xsdk_audio_report(void);

#ifdef __cplusplus
}
#endif

#endif
#endif
