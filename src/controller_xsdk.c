/* Xbox 360 (xsdk) controller backend for sm64coopdx: the pad is read directly with XamInputGetState.
   Buttons are numbered as SDL2's game controller API numbers them, and the backend uses the same
   virtual-key base (VK_BASE_SDL_GAMEPAD), so the PC's default gamepad bindings and any
   sm64config.txt made with a pad on PC work unchanged:
     0 A, 1 B, 2 X, 3 Y, 4 Back, 5 Guide, 6 Start, 7 left stick click, 8 right stick click,
     9 LB, 10 RB, 11-14 d-pad up/down/left/right; triggers are VK_LTRIGGER / VK_RTRIGGER.
   The first button changes are written to the log, to check input without a picture. */
#ifdef TARGET_XSDK

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <ultra64.h>

#include "xsdk/kernel.h"

#include "pc/controller/controller_api.h"
#include "pc/controller/controller_sdl.h"
#include "pc/configfile.h"
#include "pc/djui/djui.h"
#include "pc/djui/djui_panel_pause.h"
#include "xsdk_audio.h"
#include "xsdk_platform.h"

#define MAX_JOYBINDS 32
#define MAX_JOYBUTTONS 32 /* includes the trigger keys 0x1A and 0x1B */
#define TRIGGER_THRESHOLD 30

static bool init_ok;
static u32 num_joy_binds;
static u32 joy_binds[MAX_JOYBINDS][2];
static bool joy_buttons[MAX_JOYBUTTONS];
static u32 last_joybutton = VK_INVALID;
static unsigned sRumbleEnd;  /* xsdk_ms() when rumble stops, 0 = off */
static unsigned sLogged;
static u16 sLastButtons;
static bool sWasConnected = true;
/* x52: the controller slot being read. It starts at configGamepadNumber; when that slot stops answering, the first
   slot that does is used instead, so a wired pad that resets and comes back as another player keeps working
   (user report, x51-npclite: controller 1 lost three times for 11-39 s, with a third-party wired pad). */
static u32 sPad;
#define PAD_SLOTS 4

static const u16 sButtonBits[15] = {
    INPUT_GAMEPAD_A, INPUT_GAMEPAD_B, INPUT_GAMEPAD_X, INPUT_GAMEPAD_Y,
    INPUT_GAMEPAD_BACK, INPUT_GAMEPAD_GUIDE, INPUT_GAMEPAD_START,
    INPUT_GAMEPAD_LEFT_THUMB, INPUT_GAMEPAD_RIGHT_THUMB,
    INPUT_GAMEPAD_LEFT_SHOULDER, INPUT_GAMEPAD_RIGHT_SHOULDER,
    INPUT_GAMEPAD_DPAD_UP, INPUT_GAMEPAD_DPAD_DOWN, INPUT_GAMEPAD_DPAD_LEFT, INPUT_GAMEPAD_DPAD_RIGHT,
};

static s16 invert_s16(s16 val) {
    if (val == -0x8000) return 0x7FFF;
    return (s16)-val;
}

static void controller_add_binds(const u32 mask, const u32 *btns) {
    for (u32 i = 0; i < MAX_BINDS; ++i) {
        if (btns[i] >= VK_BASE_SDL_GAMEPAD && btns[i] < VK_BASE_SDL_GAMEPAD + MAX_JOYBUTTONS && num_joy_binds < MAX_JOYBINDS) {
            joy_binds[num_joy_binds][0] = btns[i] - VK_BASE_SDL_GAMEPAD;
            joy_binds[num_joy_binds][1] = mask;
            ++num_joy_binds;
        }
    }
}

static void controller_xsdk_bind(void) {
    memset(joy_binds, 0, sizeof(joy_binds));
    num_joy_binds = 0;
    controller_add_binds(A_BUTTON,     configKeyA);
    controller_add_binds(B_BUTTON,     configKeyB);
    controller_add_binds(X_BUTTON,     configKeyX);
    controller_add_binds(Y_BUTTON,     configKeyY);
    controller_add_binds(Z_TRIG,       configKeyZ);
    controller_add_binds(STICK_UP,     configKeyStickUp);
    controller_add_binds(STICK_LEFT,   configKeyStickLeft);
    controller_add_binds(STICK_DOWN,   configKeyStickDown);
    controller_add_binds(STICK_RIGHT,  configKeyStickRight);
    controller_add_binds(U_CBUTTONS,   configKeyCUp);
    controller_add_binds(L_CBUTTONS,   configKeyCLeft);
    controller_add_binds(D_CBUTTONS,   configKeyCDown);
    controller_add_binds(R_CBUTTONS,   configKeyCRight);
    controller_add_binds(L_TRIG,       configKeyL);
    controller_add_binds(R_TRIG,       configKeyR);
    controller_add_binds(START_BUTTON, configKeyStart);
    controller_add_binds(U_JPAD,       configKeyDUp);
    controller_add_binds(D_JPAD,       configKeyDDown);
    controller_add_binds(L_JPAD,       configKeyDLeft);
    controller_add_binds(R_JPAD,       configKeyDRight);
}

static void controller_xsdk_init(void) {
    sPad = configGamepadNumber < PAD_SLOTS ? configGamepadNumber : 0;
    controller_xsdk_bind();
    init_ok = true;
    xsdk_checkpoint("pad: xsdk controller ready, %u bindings", num_joy_binds);
}

static void update_button(const int i, const bool down) {
    const bool pressed = !joy_buttons[i] && down;
    const bool released = joy_buttons[i] && !down;
    joy_buttons[i] = down;
    if (pressed) {
        last_joybutton = i;
        djui_panel_pause_disconnect_key_update(VK_BASE_SDL_GAMEPAD + i);
        djui_interactable_on_key_down(VK_BASE_SDL_GAMEPAD + i);
    }
    if (released) {
        djui_interactable_on_key_up(VK_BASE_SDL_GAMEPAD + i);
    }
}

static void stop_rumble(void) {
    INPUT_VIBRATION v = { 0, 0 };
    XamInputSetState(sPad, 0, &v);
    sRumbleEnd = 0;
}

/* Test switch (x83): xsdk-test-pad.txt beside the .xex presses buttons at set times, to try menus in Xenia.
   Each line: <ms since start> <button bits in hex, as INPUT_GAMEPAD_*> [ms held, 120]. Without the file: nothing. */
static struct { unsigned at, hold; u16 bits; } sTestPad[64];
static int sTestPadCount = -1;

static void test_pad_apply(INPUT_STATE *in) {
    if (sTestPadCount == -1) {
        sTestPadCount = 0;
        FILE *f = fopen("game:/xsdk-test-pad.txt", "rb");
        if (!f) return;
        char line[64];
        while (sTestPadCount < 64 && fgets(line, sizeof(line), f)) {
            unsigned at, bits, hold = 120;
            if (sscanf(line, "%u %x %u", &at, &bits, &hold) < 2) continue;
            sTestPad[sTestPadCount].at = at;
            sTestPad[sTestPadCount].bits = (u16)bits;
            sTestPad[sTestPadCount++].hold = hold;
        }
        fclose(f);
        xsdk_checkpoint("pad: test switch on, %d presses", sTestPadCount);
    }
    const unsigned now = xsdk_ms();
    for (int i = 0; i < sTestPadCount; i++) {
        if (now >= sTestPad[i].at && now - sTestPad[i].at < sTestPad[i].hold) in->gamepad.buttons |= sTestPad[i].bits;
    }
}

static void controller_xsdk_read(OSContPad *pad) {
    if (!init_ok) return;
    if (sRumbleEnd && (int)(xsdk_ms() - sRumbleEnd) >= 0) stop_rumble();
    if (configDisableGamepads) return;

    INPUT_STATE in;
    memset(&in, 0, sizeof(in));
    u32 result = XamInputGetState(sPad, 0, &in);
    bool connected = result == ERROR_SUCCESS;
    if (!connected) {
        /* The slot we read is gone: take the first slot that answers, if any. */
        const u32 lost = sPad, lost_result = result;
        for (u32 slot = 0; slot < PAD_SLOTS && !connected; slot++) {
            if (slot == lost) continue;
            memset(&in, 0, sizeof(in));
            if (XamInputGetState(slot, 0, &in) == ERROR_SUCCESS) {
                sPad = slot;
                connected = true;
                xsdk_checkpoint("pad: controller %u not answering (0x%X); now reading controller %u",
                                lost + 1, (unsigned)lost_result, slot + 1);
            }
        }
        if (!connected) {
            memset(&in, 0, sizeof(in));
            if (sWasConnected) {
                xsdk_checkpoint("pad: controller %u not connected (0x%X), and no other controller answers",
                                lost + 1, (unsigned)lost_result);
            }
        }
    }
    if (connected != sWasConnected) {
        sWasConnected = connected;
        if (connected) xsdk_checkpoint("pad: controller %u connected", sPad + 1);
    }
    test_pad_apply(&in);
    const INPUT_GAMEPAD *p = &in.gamepad;

    if (p->buttons != sLastButtons && sLogged < 40) {
        sLogged++;
        xsdk_checkpoint("pad: buttons %04X, left stick %d,%d, triggers %u,%u",
                        p->buttons, p->thumb_lx, p->thumb_ly, p->left_trigger, p->right_trigger);
    }
    sLastButtons = p->buttons;

    for (int i = 0; i < 15; i++) update_button(i, (p->buttons & sButtonBits[i]) != 0);
    update_button(VK_LTRIGGER - VK_BASE_SDL_GAMEPAD, p->left_trigger > TRIGGER_THRESHOLD);
    update_button(VK_RTRIGGER - VK_BASE_SDL_GAMEPAD, p->right_trigger > TRIGGER_THRESHOLD);

    /* XInput sticks have y up = positive; SDL's (which the code below expects, as on PC) y down */
    s16 leftx = p->thumb_lx, lefty = invert_s16(p->thumb_ly);
    s16 rightx = p->thumb_rx, righty = invert_s16(p->thumb_ry);

    if (configStick.rotateLeft) { s16 t = leftx; leftx = invert_s16(lefty); lefty = t; }
    if (configStick.rotateRight) { s16 t = rightx; rightx = invert_s16(righty); righty = t; }
    if (configStick.invertLeftX) leftx = invert_s16(leftx);
    if (configStick.invertLeftY) lefty = invert_s16(lefty);
    if (configStick.invertRightX) rightx = invert_s16(rightx);
    if (configStick.invertRightY) righty = invert_s16(righty);

    u32 buttons_down = 0;
    for (u32 i = 0; i < num_joy_binds; ++i)
        if (joy_buttons[joy_binds[i][0]])
            buttons_down |= joy_binds[i][1];
    pad->button |= buttons_down;

    const u32 xstick = buttons_down & STICK_XMASK;
    const u32 ystick = buttons_down & STICK_YMASK;
    if (xstick == STICK_LEFT) pad->stick_x = -128;
    else if (xstick == STICK_RIGHT) pad->stick_x = 127;
    if (ystick == STICK_DOWN) pad->stick_y = -128;
    else if (ystick == STICK_UP) pad->stick_y = 127;

    if (rightx < -0x4000) pad->button |= L_CBUTTONS;
    if (rightx > 0x4000) pad->button |= R_CBUTTONS;
    if (righty < -0x4000) pad->button |= U_CBUTTONS;
    if (righty > 0x4000) pad->button |= D_CBUTTONS;

    uint32_t dz = configStickDeadzone * DEADZONE_STEP;
    uint32_t magnitude_sq = (uint32_t)(leftx * leftx) + (uint32_t)(lefty * lefty);
    if (magnitude_sq > dz * dz) {
        pad->stick_x = leftx / 0x100;
        int stick_y = -lefty / 0x100;
        pad->stick_y = stick_y == 128 ? 127 : stick_y;
    }
    magnitude_sq = (uint32_t)(rightx * rightx) + (uint32_t)(righty * righty);
    if (magnitude_sq > dz * dz) {
        pad->ext_stick_x = rightx / 0x100;
        int stick_y = -righty / 0x100;
        pad->ext_stick_y = stick_y == 128 ? 127 : stick_y;
    }
}

static void controller_xsdk_rumble_play(f32 strength, f32 length) {
    if (strength < 0) strength = 0;
    if (strength > 1) strength = 1;
    INPUT_VIBRATION v;
    v.left_motor_speed = v.right_motor_speed = (u16)(strength * 65535.0f);
    XamInputSetState(sPad, 0, &v);
    sRumbleEnd = xsdk_ms() + (unsigned)(length * 1000.0f);
    if (!sRumbleEnd) sRumbleEnd = 1;
}

static void controller_xsdk_rumble_stop(void) {
    stop_rumble();
}

static u32 controller_xsdk_rawkey(void) {
    const u32 ret = last_joybutton;
    last_joybutton = VK_INVALID;
    return ret;
}

static void controller_xsdk_shutdown(void) {
    if (init_ok) stop_rumble();
    init_ok = false;
}

struct ControllerAPI controller_xsdk = {
    VK_BASE_SDL_GAMEPAD,
    controller_xsdk_init,
    controller_xsdk_read,
    controller_xsdk_rawkey,
    controller_xsdk_rumble_play,
    controller_xsdk_rumble_stop,
    controller_xsdk_bind,
    controller_xsdk_shutdown
};

#endif // TARGET_XSDK
