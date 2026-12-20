#ifndef XSDK_PLATFORM_H
#define XSDK_PLATFORM_H
/* Xbox 360 (xsdk) platform layer for sm64coopdx: see xsdk_platform.c */
#ifdef TARGET_XSDK

#ifdef __cplusplus
extern "C" {
#endif

void xsdk_platform_init(void);
const char *xsdk_game_dir(void);   /* e.g. "game:" - no trailing slash */
const char *xsdk_save_dir(void);   /* e.g. "hdd:/SM64CoopSaves" - no trailing slash */
unsigned int xsdk_ms(void);        /* ms since start */
int xsdk_args(char ***argv);       /* "sm64coopdx" + options from <game>/xsdk-args.txt */
const char *xsdk_join_address(void); /* "--join-address" from xsdk-args.txt, "" if none */
void xsdk_checkpoint(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
void xsdk_fatal(const char *msg) __attribute__((noreturn));
void xsdk_mem_report(void);        /* logs heap use and the title's free memory (and its lowest so far) */
struct __xsdk_dir; struct dirent;
/* size of the entry readdir just returned, from the directory listing; false if unknown */
int xsdk_dirent_size(struct __xsdk_dir *dir, const struct dirent *entry, unsigned long long *size);

#ifdef __cplusplus
}
#endif

#define XSDK_CHECKPOINT(...) xsdk_checkpoint(__VA_ARGS__)
#else
#define XSDK_CHECKPOINT(...) do { } while (0)
#endif

#endif
