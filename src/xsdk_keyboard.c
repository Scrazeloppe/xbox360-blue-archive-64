// USB keyboard (and chatpad) for the 360 (x79): keys reach the game as they do on PC.
//
// The PC version gets keys from SDL: key down/up as PC scancodes (set 1, extended keys + 256) and typed text as
// UTF-8. The game's handlers (controller_keyboard.c: chat on Enter, player list on Tab, the text box keys, the
// keyboard binds) only need those calls, so this reads XAM's keystrokes (XamInputGetKeystrokeEx, XAM 0x198, added to
// ~/xsdk for this) once a frame, turns Windows virtual keys into those scancodes and passes typed characters as text.
//
// Which device flags the console wants for a USB keyboard is unknown (Xenia answers only for gamepads), so two
// queries are made each frame: keyboard (0x02) and any device (0). Controller buttons arrive as keys too
// (virtual keys 0x5800 and up) and are left out: the pad is read separately. The log shows that keys arrive (not which) and each
// query's return codes, so a console run says what works.
//
// Test switch: xsdk-test-keyboard.txt beside the .xex types Enter, "hello from 360", Enter after ~20 s of frames
// (through the same path), for Xenia, which has no keyboard. A file starting with "n" leaves out the last Enter, so the
// chat box stays open with the text for a screenshot.
#ifdef TARGET_XSDK

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "xsdk/kernel.h"
#include "xsdk/log.h"
#include "../controller/controller_keyboard.h"

static bool (*sKeyDown)(int);
static bool (*sKeyUp)(int);
static void (*sText)(char *);

void xsdk_keyboard_set_callbacks(bool (*on_key_down)(int), bool (*on_key_up)(int), void (*on_text_input)(char *)) {
    sKeyDown = on_key_down;
    sKeyUp = on_key_up;
    sText = on_text_input;
}

// Windows virtual key -> PC scancode (set 1; extended keys + 256), as SDL hands them to the game on PC.
static int vk_to_scancode(uint16_t vk) {
    static const uint8_t letters[26] = { 30, 48, 46, 32, 18, 33, 34, 35, 23, 36, 37, 38, 50,
                                         49, 24, 25, 16, 19, 31, 20, 22, 47, 17, 45, 21, 44 };
    static const uint8_t numpad[10] = { 82, 79, 80, 81, 75, 76, 77, 71, 72, 73 };
    if (vk >= 'A' && vk <= 'Z') return letters[vk - 'A'];
    if (vk >= '1' && vk <= '9') return 2 + (vk - '1');
    if (vk == '0') return 11;
    if (vk >= 0x70 && vk <= 0x79) return 59 + (vk - 0x70);   // F1-F10
    if (vk >= 0x60 && vk <= 0x69) return numpad[vk - 0x60];
    switch (vk) {
        case 0x08: return SCANCODE_BACKSPACE;
        case 0x09: return 15;                        // Tab
        case 0x0D: return SCANCODE_ENTER;
        case 0x10: case 0xA0: return SCANCODE_SHIFT_LEFT;
        case 0xA1: return SCANCODE_SHIFT_RIGHT;
        case 0x11: case 0xA2: return SCANCODE_CONTROL_LEFT;
        case 0xA3: return SCANCODE_CONTROL_RIGHT;
        case 0x12: case 0xA4: return SCANCODE_ALT_LEFT;
        case 0xA5: return SCANCODE_ALT_RIGHT;
        case 0x1B: return SCANCODE_ESCAPE;
        case 0x20: return 57;                        // Space
        case 0x21: return 329;                       // Page Up
        case 0x22: return 337;                       // Page Down
        case 0x23: return SCANCODE_END;
        case 0x24: return SCANCODE_HOME;
        case 0x25: return SCANCODE_LEFT;
        case 0x26: return 328;                       // Up
        case 0x27: return SCANCODE_RIGHT;
        case 0x28: return 336;                       // Down
        case 0x2D: return SCANCODE_INSERT;
        case 0x2E: return SCANCODE_DELETE;
        case 0x6A: return 55;                        // numpad *
        case 0x6B: return 78;                        // numpad +
        case 0x6D: return 74;                        // numpad -
        case 0x6E: return 83;                        // numpad .
        case 0x6F: return 309;                       // numpad /
        case 0x7A: return 87;                        // F11
        case 0x7B: return 88;                        // F12
        case 0xBA: return 39;                        // ;
        case 0xBB: return 13;                        // =
        case 0xBC: return 51;                        // ,
        case 0xBD: return 12;                        // -
        case 0xBE: return 52;                        // .
        case 0xBF: return 53;                        // /
        case 0xC0: return 41;                        // `
        case 0xDB: return 26;                        // [
        case 0xDC: return 43;                        // backslash
        case 0xDD: return 27;                        // ]
        case 0xDE: return 40;                        // '
        default: return -1;
    }
}

static bool sCtrl[2], sAlt[2];
static unsigned sKeysLogged;

static void handle_key(const INPUT_KEYSTROKE *k) {
    const bool down = (k->flags & (INPUT_KEYSTROKE_KEYDOWN | INPUT_KEYSTROKE_REPEAT)) != 0;
    const bool up = (k->flags & INPUT_KEYSTROKE_KEYUP) != 0;
    const int sc = vk_to_scancode(k->virtual_key);
    // x81: only that keys arrive (and from which user), never which keys: the log could otherwise spell out chat.
    if (sKeysLogged < 2) {
        sKeysLogged++;
        xsdk_log_write("kbd: key event received (flags=0x%X user=%u)%s", (unsigned)k->flags, (unsigned)k->user_index,
                       sc < 0 ? " (no scancode)" : "");
    }
    if (sc == SCANCODE_CONTROL_LEFT || sc == SCANCODE_CONTROL_RIGHT) {
        sCtrl[sc == SCANCODE_CONTROL_RIGHT] = down;
    }
    if (sc == SCANCODE_ALT_LEFT || sc == SCANCODE_ALT_RIGHT) {
        sAlt[sc == SCANCODE_ALT_RIGHT] = down;
    }
    if (down) {
        if (sc >= 0 && sKeyDown) {
            sKeyDown(sc);
        }
        // Typed text, as SDL's text input: printable characters without Ctrl or Alt.
        const uint16_t c = k->unicode;
        if (sText && c >= 0x20 && c != 0x7F && !sCtrl[0] && !sCtrl[1] && !sAlt[0] && !sAlt[1]) {
            char utf8[4] = { 0 };
            if (c < 0x80) {
                utf8[0] = (char)c;
            } else if (c < 0x800) {
                utf8[0] = (char)(0xC0 | (c >> 6));
                utf8[1] = (char)(0x80 | (c & 0x3F));
            } else {
                utf8[0] = (char)(0xE0 | (c >> 12));
                utf8[1] = (char)(0x80 | ((c >> 6) & 0x3F));
                utf8[2] = (char)(0x80 | (c & 0x3F));
            }
            sText(utf8);
        }
    } else if (up && sc >= 0 && sKeyUp) {
        sKeyUp(sc);
    }
}

// The test switch's keys: Enter, the text, Enter; one key a frame (down, then up on the next).
static const char *sTestText = "hello from 360";
static int sTestStep = -1;
static bool sTestNoSend;
static unsigned sFrames;

static void test_keys(void) {
    if (sTestStep == -1) {
        FILE *f = fopen("game:/xsdk-test-keyboard.txt", "rb");
        sTestStep = f ? 0 : -2;
        if (f) {
            sTestNoSend = fgetc(f) == 'n';
            fclose(f);
            xsdk_log_write("kbd: test switch on: typing Enter, \"%s\", Enter after 1200 frames", sTestText);
        }
    }
    if (sTestStep < 0 || sFrames < 1200) {
        return;
    }
    const int len = (int)strlen(sTestText);
    const int key = sTestStep / 2;                 // 0: Enter, 1..len: text, len+1: Enter
    if (key > len + 1 || (sTestNoSend && key == len + 1)) {
        sTestStep = -2;
        xsdk_log_write("kbd: test keys done");
        return;
    }
    INPUT_KEYSTROKE k = { 0 };
    if (key == 0 || key == len + 1) {
        k.virtual_key = 0x0D;
        k.unicode = 0x0D;
    } else {
        const char c = sTestText[key - 1];
        k.virtual_key = (c >= 'a' && c <= 'z') ? (uint16_t)(c - 32) : (uint16_t)c;
        k.unicode = (uint16_t)c;
    }
    k.flags = (sTestStep % 2 == 0) ? INPUT_KEYSTROKE_KEYDOWN : INPUT_KEYSTROKE_KEYUP;
    k.user_index = 0xFE;
    handle_key(&k);
    sTestStep++;
}

// Each query's return codes, logged for the first ~30 s of frames, then once on any change.
enum { QUERIES = 2 };
static const uint32_t sQueryFlags[QUERIES] = { 0x02, 0x00 };
static uint32_t sLastCode[QUERIES] = { 0xFFFFFFFF, 0xFFFFFFFF };
static unsigned sCodeLogs;

void xsdk_keyboard_poll(void) {
    sFrames++;
    for (int q = 0; q < QUERIES; q++) {
        for (int n = 0; n < 32; n++) {   // drain what's waiting, up to 32 keys a frame
            INPUT_KEYSTROKE k;
            memset(&k, 0, sizeof(k));
            uint32_t user = 0xFF;
            const uint32_t rc = XamInputGetKeystrokeEx(&user, sQueryFlags[q], &k);
            if (rc != sLastCode[q] && sCodeLogs < 40) {
                sCodeLogs++;
                xsdk_log_write("kbd: query flags 0x%02X returns 0x%X (frame %u)", (unsigned)sQueryFlags[q],
                               (unsigned)rc, sFrames);
            }
            sLastCode[q] = rc;
            if (rc != 0) {
                break;
            }
            if (k.virtual_key >= 0x5800 && k.virtual_key <= 0x58FF) {
                continue;   // a controller button as a key: the pad is read on its own
            }
            handle_key(&k);
        }
    }
    test_keys();
}

#endif
