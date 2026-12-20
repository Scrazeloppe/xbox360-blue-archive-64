/* Self-check for the network byte order (xsdk_packet_le.h): writes known values through the real
   packet_write/packet_read macros and compares the bytes with what a little-endian PC sends.
   Logs "net byte order check: ok" or the first differences. Runs once, at network start. */
#ifdef TARGET_XSDK

#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "types.h"
#include "object_fields.h"
#include "game/save_file.h"
#include "pc/network/packets/packet.h"
#include "xsdk_platform.h"

void xsdk_player_data_le_selftest(void); /* packet_player.c: runs the field table's coverage check */

static int sFails;

static void expect(const char *what, const u8 *got, const u8 *want, int n) {
    if (memcmp(got, want, n) == 0) return;
    if (sFails++ < 10) {
        char g[64] = "", w[64] = "";
        for (int i = 0; i < n && i < 16; i++) {
            snprintf(g + strlen(g), sizeof(g) - strlen(g), "%02X ", got[i]);
            snprintf(w + strlen(w), sizeof(w) - strlen(w), "%02X ", want[i]);
        }
        xsdk_checkpoint("net byte order check: %s: got %s, want %s", what, g, w);
    }
}

void xsdk_packet_le_selftest(void) {
    static struct Packet p; /* 3 KB buffer: not on the stack */
    memset(&p, 0, sizeof(p));

    u8 a8 = 0xAB; u16 a16 = 0x1234; s16 s16v = -2; u32 a32 = 0x89ABCDEF; f32 f = 1.0f;
    u64 a64 = 0x0102030405060708ULL; f64 d = -2.0; Vec3f v = { 1.0f, 2.0f, -1.0f }; Vec3s vs = { 1, -1, 0x0203 };
    u32 small = 0x11223344; /* sent with sizeof(u8): its low byte, as on a PC */
    u32 arr[2] = { 1, 0xA0B0C0D0 };
    struct Object o; memset(&o, 0, sizeof(o));
    o.oDialogResponse = 0x5678; /* slot 0x02, half 0 */
    o.oDialogState = 0x1234;    /* slot 0x02, half 1 */

    packet_write(&p, &a8, sizeof(u8));
    packet_write(&p, &a16, sizeof(u16));
    packet_write(&p, &s16v, sizeof(s16));
    packet_write(&p, &a32, sizeof(u32));
    packet_write(&p, &f, sizeof(f32));
    packet_write(&p, &a64, sizeof(u64));
    packet_write(&p, &d, sizeof(f64));
    packet_write(&p, &v, sizeof(f32) * 3);
    packet_write(&p, &vs, sizeof(Vec3s));
    packet_write(&p, &small, sizeof(u8));
    packet_write(&p, arr, sizeof(arr));
    packet_write(&p, &o.rawData.asU32[0x02], sizeof(u32));

    static const u8 want[] = {
        0xAB,
        0x34, 0x12,
        0xFE, 0xFF,
        0xEF, 0xCD, 0xAB, 0x89,
        0x00, 0x00, 0x80, 0x3F,
        0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xC0,
        0x00, 0x00, 0x80, 0x3F, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x80, 0xBF,
        0x01, 0x00, 0xFF, 0xFF, 0x03, 0x02,
        0x44,
        0x01, 0x00, 0x00, 0x00, 0xD0, 0xC0, 0xB0, 0xA0,
        0x78, 0x56, 0x34, 0x12, /* a PC keeps half 0 in the low bytes */
    };
    if (p.dataLength != sizeof(want)) {
        sFails++;
        xsdk_checkpoint("net byte order check: wrote %u bytes, want %u", p.dataLength, (unsigned)sizeof(want));
    } else {
        expect("written bytes", p.buffer, want, sizeof(want));
    }

    /* read everything back */
    p.cursor = 0;
    u8 b8; u16 b16; s16 bs16; u32 b32; f32 bf; u64 b64; f64 bd; Vec3f bv; Vec3s bvs; u32 bsmall = 0x99999999; u32 barr[2];
    struct Object o2; memset(&o2, 0, sizeof(o2));
    packet_read(&p, &b8, sizeof(u8));
    packet_read(&p, &b16, sizeof(u16));
    packet_read(&p, &bs16, sizeof(s16));
    packet_read(&p, &b32, sizeof(u32));
    packet_read(&p, &bf, sizeof(f32));
    packet_read(&p, &b64, sizeof(u64));
    packet_read(&p, &bd, sizeof(f64));
    packet_read(&p, &bv, sizeof(f32) * 3);
    packet_read(&p, &bvs, sizeof(Vec3s));
    packet_read(&p, &bsmall, sizeof(u8));
    packet_read(&p, barr, sizeof(barr));
    packet_read(&p, &o2.rawData.asU32[0x02], sizeof(u32));
    if (b8 != a8 || b16 != a16 || bs16 != s16v || b32 != a32 || bf != f || b64 != a64 || bd != d ||
        bv[0] != v[0] || bv[1] != v[1] || bv[2] != v[2] || bvs[0] != vs[0] || bvs[1] != vs[1] || bvs[2] != vs[2] ||
        bsmall != 0x99999944 || barr[0] != arr[0] || barr[1] != arr[1] ||
        o2.oDialogResponse != 0x5678 || o2.oDialogState != 0x1234) {
        sFails++;
        xsdk_checkpoint("net byte order check: values read back differ (small %08X, halves %04X %04X)",
                        (unsigned)bsmall, (unsigned)(u16)o2.oDialogResponse, (unsigned)(u16)o2.oDialogState);
    }

    /* save data: file A's flags and the menu's sound mode */
    static struct SaveBuffer sb;
    memset(&sb, 0, sizeof(sb));
    sb.files[0][0].flags = 0x01020304;
    sb.files[0][0].signature.magic = 0x4441;
    sb.menuData[0].soundMode = 0x0102;
    xsdk_eeprom_le((u8 *)&sb);
    const u8 *e = (const u8 *)&sb;
    static const u8 wantFlags[] = { 0x04, 0x03, 0x02, 0x01 }, wantMagic[] = { 0x41, 0x44 }, wantSound[] = { 0x02, 0x01 };
    expect("save flags", e + offsetof(struct SaveBuffer, files) + offsetof(struct SaveFile, flags), wantFlags, 4);
    expect("save magic", e + offsetof(struct SaveBuffer, files) + offsetof(struct SaveFile, signature), wantMagic, 2);
    expect("save sound mode", e + offsetof(struct SaveBuffer, menuData) + offsetof(struct MainMenuSaveData, soundMode),
           wantSound, 2);
    xsdk_eeprom_le((u8 *)&sb);
    if (sb.files[0][0].flags != 0x01020304 || sb.menuData[0].soundMode != 0x0102) {
        sFails++;
        xsdk_checkpoint("net byte order check: save data does not convert back");
    }

    /* a real header from packet_init: type byte, little-endian seq id, flags, broadcast destination
       (x68 sent type 0 and a big-endian seq id: the header code was outside the macros) */
    static struct Packet h;
    memset(&h, 0, sizeof(h));
    packet_init(&h, PACKET_MOD_LIST_REQUEST, true, PLMT_NONE);
    const u8 wantHdr[] = { (u8)PACKET_MOD_LIST_REQUEST, (u8)(h.seqId & 0xFF), (u8)(h.seqId >> 8), 0x00, 0xFF };
    if (h.dataLength != sizeof(wantHdr)) {
        sFails++;
        xsdk_checkpoint("net byte order check: header is %u bytes, want %u", h.dataLength, (unsigned)sizeof(wantHdr));
    } else {
        expect("packet header", h.buffer, wantHdr, sizeof(wantHdr));
    }
    if (h.seqId == 0x0100 || h.seqId == 0) {
        sFails++;
        xsdk_checkpoint("net byte order check: header seq id %u", (unsigned)h.seqId);
    }
    h.cursor = 3; /* packet_initial_read starts after type and seq id */
    packet_initial_read(&h);
    if (h.destGlobalId != PACKET_DESTINATION_BROADCAST || h.levelAreaMustMatch || h.orderedGroupId) {
        sFails++;
        xsdk_checkpoint("net byte order check: header read back wrong (destination %u)", (unsigned)h.destGlobalId);
    }

    xsdk_player_data_le_selftest();
    xsdk_checkpoint("net byte order check: %s", sFails ? "FAILED" : "ok");
}

#endif
