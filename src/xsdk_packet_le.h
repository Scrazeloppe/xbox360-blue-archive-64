/* Network byte order for the 360 (multiplayer step 2).

   sm64coopdx writes packet values with memcpy, so the wire carries the sender's byte order. PCs are
   little-endian and the 360 is big-endian; the wire stays little-endian (what PC players send) and the 360
   swaps. packet_write()/packet_read() become macros that find each value's element size from its pointer
   type (_Generic), so single values and arrays of one type swap by themselves:
     u8/s8/char/bool: 1, u16/s16: 2, u32/s32/f32 (and enums): 4, u64/s64/f64: 8.
   Any other pointer type (structs, pointers to arrays, void *) gives a compile warning
   "packet: type not handled" at the call: those are converted by hand (packet_write_raw / own code).
   A length that is not a whole number of elements warns too ("packet: length does not match the type").
   C only: C++ files never call these. */
#ifndef XSDK_PACKET_LE_H
#define XSDK_PACKET_LE_H
#if defined(TARGET_XSDK) && !defined(__cplusplus) && !defined(XSDK_PACKET_RW_IMPL)

#include <stdbool.h>
#include "types.h"

struct Packet;
int xsdk_packet_type_unknown(void) __attribute__((warning("packet: type not handled")));
int xsdk_packet_len_mismatch(void) __attribute__((warning("packet: length does not match the type")));
void xsdk_packet_write(struct Packet *packet, void *data, u16 length, int elem);
void xsdk_packet_read(struct Packet *packet, void *data, u16 length, int elem);

#define XSDK_PKT_SIZE(d) _Generic((d), \
    u8 *: 1, const u8 *: 1, s8 *: 1, const s8 *: 1, char *: 1, const char *: 1, bool *: 1, const bool *: 1, \
    u16 *: 2, const u16 *: 2, s16 *: 2, const s16 *: 2, \
    u32 *: 4, const u32 *: 4, s32 *: 4, const s32 *: 4, f32 *: 4, const f32 *: 4, \
    u64 *: 8, const u64 *: 8, s64 *: 8, const s64 *: 8, f64 *: 8, const f64 *: 8, \
    Vec3f *: 4, Vec3s *: 2, Vec3i *: 4, Vec4f *: 4, Vec4s *: 2, Vec4i *: 4, \
    default: 0)
#define XSDK_PKT_ELEM(d, len) \
    (XSDK_PKT_SIZE(d) == 0 ? xsdk_packet_type_unknown() \
     : (__builtin_constant_p(len) && ((len) % (XSDK_PKT_SIZE(d) ? XSDK_PKT_SIZE(d) : 1)) != 0) ? (xsdk_packet_len_mismatch(), XSDK_PKT_SIZE(d)) \
     : XSDK_PKT_SIZE(d))

#define packet_write(p, d, len) xsdk_packet_write((p), (d), (len), XSDK_PKT_ELEM(d, len))
#define packet_read(p, d, len)  xsdk_packet_read((p), (d), (len), XSDK_PKT_ELEM(d, len))

#endif

#if defined(TARGET_XSDK)
#include "types.h"
/* hand conversions (packet_player.c, packet_join.c): a table of a packed struct's fields; swapping is its
   own inverse, so the same call converts to the wire and back. The first call checks that the table covers
   the struct without gaps (logged). */
struct XsdkLeField { unsigned short offset, size, elem; };
void xsdk_le_swap_fields(void *base, const struct XsdkLeField *fields, int count, unsigned structSize, const char *name);
void xsdk_eeprom_le(unsigned char *eeprom512);
static inline unsigned xsdk_le_load32(const unsigned char *b) {
    return (unsigned)b[0] | ((unsigned)b[1] << 8) | ((unsigned)b[2] << 16) | ((unsigned)b[3] << 24);
}
#endif
#endif
