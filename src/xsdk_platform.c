/* xsdk_platform.c - Xbox 360 (xsdk, Aurora .xex) platform layer for sm64coopdx.
 *
 * Finds the game folder (the folder of the .xex: mods/, lang/, palettes/, dynos/ and the ROM sit
 * beside default.xex), picks a writable save folder (GOD packages and Xenia's game: are read-only),
 * and prints numbered start-up checkpoints to the log.
 *
 * xsdk mounts usb:, usb1:, usb2:, hdd: (and cache: in Xenia). stdout/stderr go to <title>.log beside
 * the .xex, and to the PC (devserver.py) when net_log.txt is beside it (the network loader writes it).
 */
#ifdef TARGET_XSDK

#include <stdio.h>
#include <stdlib.h>
#include <malloc.h>
#include <stdarg.h>
#include <string.h>
#include <stdbool.h>
#include <time.h>
#include <unistd.h>
#include <sys/stat.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "xsdk_platform.h"

static char sGameDir[256] = "";
static char sSaveDir[256] = "";
static uint64_t sStartTime = 0;

static bool path_exists(const char *path) {
    struct stat st;
    return stat(path, &st) == 0;
}

unsigned int xsdk_ms(void) {
    uint64_t now = 0;
    KeQuerySystemTime(&now);          /* 100 ns units */
    if (sStartTime == 0) { sStartTime = now; }
    return (unsigned int)((now - sStartTime) / 10000);
}

void xsdk_checkpoint(const char *fmt, ...) {
    char msg[512];
    va_list args;
    va_start(args, fmt);
    vsnprintf(msg, sizeof(msg), fmt, args);
    va_end(args);
    printf("XSDK [%7u ms] %s\n", xsdk_ms(), msg);
}

/* the game folder holds lang/ (always shipped with the game) */
static bool is_game_dir(const char *dir) {
    char p[300];
    snprintf(p, sizeof(p), "%s/lang", dir);
    return path_exists(p);
}

/* creates dir if missing and checks that a file can be written there */
static bool writable_dir(const char *dir) {
    if (!path_exists(dir)) { mkdir(dir, 0777); }
    char probe[300];
    snprintf(probe, sizeof(probe), "%s/.write-test", dir);
    FILE *f = fopen(probe, "wb");
    if (!f) { return false; }
    bool ok = fputc('x', f) != EOF;
    ok = (fclose(f) == 0) && ok;
    unlink(probe);
    return ok;
}

void xsdk_platform_init(void) {
    setvbuf(stdout, NULL, _IONBF, 0);
    setvbuf(stderr, NULL, _IONBF, 0);
    xsdk_ms();
    printf("sm64coopdx for Xbox 360 (xsdk .xex), test build " __DATE__ " " __TIME__ "\n");
    printf("log: %s\n", xsdk_log_path() ? xsdk_log_path() : "(none)");

    static const char *gameDirs[] = { "game:", "usb:/sm64coopdx", "usb1:/sm64coopdx", "usb2:/sm64coopdx",
                                      "hdd:/sm64coopdx", NULL };
    for (int i = 0; gameDirs[i] && !sGameDir[0]; i++) {
        if (is_game_dir(gameDirs[i])) { snprintf(sGameDir, sizeof(sGameDir), "%s", gameDirs[i]); }
    }
    if (!sGameDir[0]) {
        xsdk_fatal("Could not find the game files. Put default.xex in the folder with lang/, mods/, "
                   "palettes/, dynos/ and the ROM, or put that folder at usb:/sm64coopdx.");
    }
    printf("Game folder: %s\n", sGameDir);

    static const char *saveDirs[] = { "hdd:/SM64CoopSaves", "usb:/SM64CoopSaves", NULL };
    for (int i = 0; saveDirs[i] && !sSaveDir[0]; i++) {
        if (writable_dir(saveDirs[i])) { snprintf(sSaveDir, sizeof(sSaveDir), "%s", saveDirs[i]); }
    }
    if (!sSaveDir[0] && writable_dir(sGameDir)) { snprintf(sSaveDir, sizeof(sSaveDir), "%s", sGameDir); }
    if (!sSaveDir[0] && writable_dir("cache:")) { snprintf(sSaveDir, sizeof(sSaveDir), "%s", "cache:"); } /* Xenia */
    if (!sSaveDir[0]) { xsdk_fatal("No writable folder for saves and settings (hard drive or USB)."); }
    printf("Save folder: %s\n", sSaveDir);
}

const char *xsdk_game_dir(void) { return sGameDir; }
const char *xsdk_save_dir(void) { return sSaveDir; }

/* x82: the address the Join screen starts with, from "--join-address" then "<ip[:port]>" in xsdk-args.txt
   (Setup.bat writes it). Only fills in the Join screen: it does not connect by itself. */
static char sJoinAddress[64];
const char *xsdk_join_address(void) { return sJoinAddress; }

/* Start options, as typed after sm64coopdx.exe on PC: from xsdk-args.txt in the game folder, one
   option or value per line (so mod names may have spaces), e.g. "--enable-mod" then "arena". */
int xsdk_args(char ***argvOut) {
    static char *argv[64];
    static char buf[4096];
    int argc = 0;
    argv[argc++] = "sm64coopdx";
    char path[300];
    snprintf(path, sizeof(path), "%s/xsdk-args.txt", sGameDir);
    FILE *f = fopen(path, "rb");
    if (f) {
        size_t n = fread(buf, 1, sizeof(buf) - 1, f);
        fclose(f);
        buf[n] = '\0';
        bool joinAddressNext = false;
        for (char *line = strtok(buf, "\r\n"); line && argc < 63; line = strtok(NULL, "\r\n")) {
            while (*line == ' ' || *line == '\t') line++;
            char *end = line + strlen(line);
            while (end > line && (end[-1] == ' ' || end[-1] == '\t')) *--end = '\0';
            if (!*line || *line == '#') { continue; }
            if (joinAddressNext) {
                joinAddressNext = false;
                snprintf(sJoinAddress, sizeof(sJoinAddress), "%s", line);
                printf("join address: %s\n", line);
            } else if (!strcmp(line, "--join-address")) {
                joinAddressNext = true; /* the port's own option: not passed to the game's option parser */
            } else {
                argv[argc++] = line;
                printf("start option: %s\n", line);
            }
        }
    }
    argv[argc] = NULL;
    *argvOut = argv;
    return argc;
}

void xsdk_mem_report(void) {
    static unsigned lowestFreeKB = 0xFFFFFFFFu;
    struct mallinfo mi = mallinfo();
    MM_QUERY_STATISTICS_RESULT st;
    memset(&st, 0, sizeof(st));
    st.size = sizeof(st);
    unsigned freeKB = 0;
    if (MmQueryStatistics(&st) >= 0) {
        freeKB = st.title.available_pages * 4;
        if (freeKB < lowestFreeKB) { lowestFreeKB = freeKB; }
    }
    xsdk_checkpoint("memory: heap in use %u MB (arena %u MB); title memory free %u MB, lowest %u MB",
                    (unsigned)mi.uordblks >> 20, (unsigned)mi.arena >> 20, freeKB >> 10,
                    lowestFreeKB == 0xFFFFFFFFu ? 0 : lowestFreeKB >> 10);
}

void xsdk_fatal(const char *msg) {
    printf("FATAL: %s\n", msg);
    printf("Press Back to return to Aurora.\n");
    fflush(stdout);
    for (;;) {
        INPUT_STATE in;
        memset(&in, 0, sizeof(in));
        if (XamInputGetState(0, 0, &in) == ERROR_SUCCESS && (in.gamepad.buttons & INPUT_GAMEPAD_BACK)) { exit(1); }
        const struct timespec t = { 0, 50000000 };
        nanosleep(&t, NULL);
    }
}

/* The size of the entry readdir just returned, from the NtQueryDirectoryFile record xsdk's readdir read it from,
 * so the mod scan needn't open every file for its size (start-up: each open on USB costs about a millisecond).
 * Reads xsdk's private DIR layout (src/dir.c, struct __xsdk_dir: fd, restart, next_offset, entry, buffer): checked
 * by matching the record's name with the entry's; false when it doesn't match, and the caller opens the file. */
#include <dirent.h>
struct xsdk_dir_view {
    int fd;
    bool restart;
    uint32_t next_offset;
    struct dirent entry;
    uint64_t buffer[];
};

int xsdk_dirent_size(DIR *dir, const struct dirent *entry, unsigned long long *size)
{
    const struct xsdk_dir_view *view = (const struct xsdk_dir_view *)dir;
    if (dir == NULL || entry != &view->entry) {
        return false;
    }
    const size_t name_bytes = strlen(entry->d_name);
    const size_t buffer_bytes = sizeof(FILE_DIRECTORY_INFORMATION) + sizeof(entry->d_name);
    uint32_t offset = 0;
    for (int i = 0; i < 64 && offset + sizeof(FILE_DIRECTORY_INFORMATION) <= buffer_bytes; i++) {
        const FILE_DIRECTORY_INFORMATION *info =
            (const FILE_DIRECTORY_INFORMATION *)((const uint8_t *)view->buffer + offset);
        if (info->file_name_length == name_bytes && offset + sizeof(*info) + name_bytes <= buffer_bytes &&
            memcmp(info->file_name, entry->d_name, name_bytes) == 0) {
            *size = info->end_of_file;
            static int sLogged;
            if (!sLogged) {
                sLogged = 1;
                xsdk_log_write("dirent size: \"%s\" is %llu bytes (from the folder listing)", entry->d_name,
                               (unsigned long long)info->end_of_file);
            }
            return true;
        }
        if (info->next_entry_offset == 0) {
            break;
        }
        offset += info->next_entry_offset;
    }
    static int sMissLogged;
    if (!sMissLogged) {
        sMissLogged = 1;
        xsdk_log_write("dirent size: \"%s\" not found in the listing record, file opened instead", entry->d_name);
    }
    return false;
}

#endif /* TARGET_XSDK */
