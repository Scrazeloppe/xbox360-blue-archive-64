// x60: vec_splat for float and byte vectors, as the one VMX instruction it should be.
// GCC 15 (-mcpu=cell, AltiVec without VSX) turns vec_splat on __vector float / unsigned char into a trip through the
// stack: stvx, lwz/lbz, stw/stb, lvewx/lvebx, then the splat of lane 0. On the 360 the two loads read what was just
// stored, so each splat costs two load-hit-store stalls (~40 cycles each) instead of 1-2 cycles. Integer word and
// halfword splats compile correctly, and casts don't help (GCC sees through them), so those two types get inline
// assembly here. The asm is not volatile: the compiler can still schedule or drop it. C only (_Generic).
// Include right after <altivec.h>.
#ifndef XSDK_VSPLAT_H
#define XSDK_VSPLAT_H
#ifndef __cplusplus

#define XSDK_SPLAT_ASM_(op, v, n) ({ __typeof_unqual__(v) xsdk_r_; __asm__(op " %0,%1,%2" : "=v"(xsdk_r_) : "v"(v), "i"(n)); xsdk_r_; })

#undef vec_splat
#define vec_splat(v, n) _Generic((v), \
    __vector float: XSDK_SPLAT_ASM_("vspltw", (v), (n)), \
    __vector unsigned char: XSDK_SPLAT_ASM_("vspltb", (v), (n)), \
    __vector signed char: XSDK_SPLAT_ASM_("vspltb", (v), (n)), \
    default: __builtin_vec_splat((v), (n)))

#endif
#endif
