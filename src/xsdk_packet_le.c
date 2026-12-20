/* Network byte order for the 360: see xsdk_packet_le.h. The wire is little-endian. */
#ifdef TARGET_XSDK

#define XSDK_PACKET_RW_IMPL
#include <string.h>
#include "pc/network/packets/packet.h"
#include "xsdk_platform.h"
#include "game/save_file.h"
#include <stddef.h>

int xsdk_packet_type_unknown(void) { return 0; }
int xsdk_packet_len_mismatch(void) { return -1; }

/* little-endian bytes <-> host (big-endian) for `length` bytes of elements of `elem` bytes.
   length < elem: the value's low `length` bytes, as memcpy on a little-endian PC would send them. */
static bool xsdk_le_copy(u8 *dst, const u8 *src, u16 length, int elem, bool toWire) {
    if (elem <= 1) return false;
    if (length < elem) {
        for (u16 i = 0; i < length; i++) {
            if (toWire) dst[i] = src[elem - 1 - i];
            else dst[elem - 1 - i] = src[i];
        }
        return true;
    }
    if (length % elem) return false;
    for (u16 o = 0; o < length; o += elem)
        for (int i = 0; i < elem; i++) dst[o + i] = src[o + elem - 1 - i];
    return true;
}

static void xsdk_packet_odd(const char *what, u16 length, int elem) {
    static int logged;
    if (logged++ < 20) xsdk_checkpoint("packet: %s of %u bytes with element size %d sent as it is", what, length, elem);
}

void xsdk_packet_write(struct Packet *packet, void *data, u16 length, int elem) {
    if (data == NULL || elem <= 1 || length > PACKET_LENGTH) { packet_write(packet, data, length); return; }
    u8 tmp[PACKET_LENGTH];
    if (!xsdk_le_copy(tmp, data, length, elem, true)) {
        xsdk_packet_odd("write", length, elem);
        packet_write(packet, data, length);
        return;
    }
    packet_write(packet, tmp, length);
}

void xsdk_packet_read(struct Packet *packet, void *data, u16 length, int elem) {
    if (data == NULL || elem <= 1 || length > PACKET_LENGTH) { packet_read(packet, data, length); return; }
    u8 tmp[PACKET_LENGTH];
    if (length < elem) memset(tmp, 0, sizeof(tmp));
    const bool err = packet->error;
    packet_read(packet, tmp, length);
    if (packet->error && !err) return; /* nothing read: leave the value alone, as upstream does */
    if (length < elem) {
        /* upstream fills only the low `length` bytes and keeps the others */
        for (u16 i = 0; i < length; i++) ((u8 *)data)[elem - 1 - i] = tmp[i];
        return;
    }
    if (!xsdk_le_copy(data, tmp, length, elem, false)) {
        xsdk_packet_odd("read", length, elem);
        memcpy(data, tmp, length);
    }
}

void xsdk_le_swap_fields(void *base, const struct XsdkLeField *fields, int count, unsigned structSize, const char *name) {
    static const char *checked[8];
    int known = 0;
    for (int k = 0; k < 8 && checked[k]; k++) if (checked[k] == name) known = 1;
    if (!known) {
        unsigned at = 0; int ok = 1;
        for (int i = 0; i < count; i++) {
            if (fields[i].offset != at || fields[i].size % fields[i].elem) ok = 0;
            at = fields[i].offset + fields[i].size;
        }
        if (at != structSize) ok = 0;
        xsdk_checkpoint("packet: %s byte-order table %s (%d fields, %u of %u bytes)", name,
                        ok ? "ok" : "WRONG", count, at, structSize);
        for (int k = 0; k < 8; k++) if (!checked[k]) { checked[k] = name; break; }
    }
    u8 *b = base;
    for (int i = 0; i < count; i++) {
        const int e = fields[i].elem;
        if (e <= 1) continue;
        for (unsigned o = fields[i].offset; o + e <= (unsigned)fields[i].offset + fields[i].size; o += e)
            for (int j = 0; j < e / 2; j++) { u8 t = b[o + j]; b[o + j] = b[o + e - 1 - j]; b[o + e - 1 - j] = t; }
    }
}

/* the 512-byte save (struct SaveBuffer): the wire carries a little-endian PC's layout */
_Static_assert(sizeof(struct SaveBuffer) == 512, "save buffer is not 512 bytes");
void xsdk_eeprom_le(unsigned char *eeprom512) {
    struct XsdkLeField f[NUM_SAVE_FILES * 2 * 3 + 2 * 3];
    int n = 0;
    for (int i = 0; i < NUM_SAVE_FILES; i++) {
        for (int j = 0; j < 2; j++) {
            const unsigned o = offsetof(struct SaveBuffer, files) + (i * 2 + j) * sizeof(struct SaveFile);
            f[n++] = (struct XsdkLeField){ o + offsetof(struct SaveFile, capPos), sizeof(Vec3s), 2 };
            f[n++] = (struct XsdkLeField){ o + offsetof(struct SaveFile, flags), 4, 4 };
            f[n++] = (struct XsdkLeField){ o + offsetof(struct SaveFile, signature), 4, 2 };
        }
    }
    for (int j = 0; j < 2; j++) {
        const unsigned o = offsetof(struct SaveBuffer, menuData) + j * sizeof(struct MainMenuSaveData);
        f[n++] = (struct XsdkLeField){ o + offsetof(struct MainMenuSaveData, coinScoreAges), 4 * NUM_SAVE_FILES, 4 };
        f[n++] = (struct XsdkLeField){ o + offsetof(struct MainMenuSaveData, soundMode), 2, 2 };
        f[n++] = (struct XsdkLeField){ o + offsetof(struct MainMenuSaveData, signature), 4, 2 };
    }
    /* not a full cover of the struct (bytes stay as they are), so swap directly */
    for (int i = 0; i < n; i++)
        for (unsigned o = f[i].offset; o < (unsigned)f[i].offset + f[i].size; o += f[i].elem)
            for (int j = 0; j < f[i].elem / 2; j++) {
                u8 t = eeprom512[o + j]; eeprom512[o + j] = eeprom512[o + f[i].elem - 1 - j]; eeprom512[o + f[i].elem - 1 - j] = t;
            }
}

#endif
