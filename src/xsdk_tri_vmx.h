/* x47: writing a triangle's corners with the vector unit (VMX). Included at the end of xsdk_tri_emit.h.
 *
 * x46 measured the drawing worker on the console: ~1,200 cycles a triangle in xsdk_tri_emit, ~40 single float
 * stores (Xenon's L1 is write-through, so every store goes to L2), plus per-triangle setup written to the stack and
 * read straight back (load-hit-store stalls). Here:
 *   - the setup (which inputs, constant colours, texture and fog constants) is worked out once per drawing state
 *     (struct XeVPlan, rebuilt when gfx_sp_tri1 saves a new state or prim/env colour changes), not per triangle;
 *   - each corner is built in vector registers and written as aligned 16-byte stores (corners padded to 4 floats);
 *   - the vertices are read as two 16-byte vectors each (struct GfxVertex is 32 bytes).
 * Not handled here (the scalar xsdk_tri_emit runs): light maps, the LOD input, more than XSDK_EMIT_MAX_INPUTS inputs,
 * corners over 28 floats, vertices not 16-byte aligned.
 *
 * Check: the first XE_VCHECKS triangles that come here are also written by xsdk_tri_emit and compared: positions,
 * fog colour and constants bit for bit; texture coordinates and vertex colours (c * (1/255) instead of a table of
 * c / 255) within 2 units in the last place. Logged once ("tri vmx check"); any larger difference turns this off. */
#pragma once
#include <altivec.h>
#include "xsdk_vsplat.h"   // x60: vec_splat without the stack trip

typedef __vector float tvf;
typedef __vector unsigned int tvui;
typedef __vector unsigned char tvuc;

#define XE_VCHECKS 20000
#define XE_VMAX_PIECES (3 + XSDK_EMIT_MAX_INPUTS)

enum { XP_POS = 0, XP_UV, XP_FOG, XP_CONST, XP_SHADE, XP_SHADEA };

struct XeVPlan {
    tvf cst[XSDK_EMIT_MAX_INPUTS];   /* XP_CONST pieces' values */
    tvf tex_off, tex_lin, tex_inv;   /* (u, v) lanes 0-1 */
    tvf fog_rgb;                     /* lanes 0-2, lane 3 0 */
    uint8_t kind[XE_VMAX_PIECES], lanes[XE_VMAX_PIECES], idx[XE_VMAX_PIECES];
    int npieces;
    bool ok, z01, shade_alpha_one, shadea_alpha_one;
    uint32_t prim, env;              /* the colours it was built with */
} __attribute__((aligned(16)));

static struct XeVPlan sXeVPlan;
static bool sXeVPlanValid;
static uint32_t sXeVChecks, sXeVBad, sXeVOff;
static unsigned sXeVMaxUlp;

static inline uint32_t xe_rgba32(const struct RGBA *c) {
    return ((uint32_t)c->r << 24) | ((uint32_t)c->g << 16) | ((uint32_t)c->b << 8) | c->a;
}

static inline tvf xe_set(float a, float b, float c, float d) {
    union { float f[4]; tvf v; } u __attribute__((aligned(16)));
    u.f[0] = a; u.f[1] = b; u.f[2] = c; u.f[3] = d;
    return u.v;
}

static void xe_vplan_build(const struct ColorCombiner *comb, const struct CombineMode *cm, int num_inputs,
                           bool use_texture, bool z01, float tex_off_u, float tex_off_v, float tex_lin,
                           float tex_inv_w, float tex_inv_h, const float fog_rgb[3]) {
    struct XeVPlan *p = &sXeVPlan;
    p->ok = false;
    p->prim = xe_rgba32(&rdp.prim_color);
    p->env = xe_rgba32(&rdp.env_color);
    sXeVPlanValid = true;
    if (sXeVOff || cm->light_map || num_inputs > XSDK_EMIT_MAX_INPUTS) { return; }
    const bool use_alpha = cm->use_alpha, use_fog = cm->use_fog;
    const bool alpha_one_other = use_fog && cm->light_map;   /* false here: light maps go the scalar way */
    const int in_lanes = use_alpha ? 4 : 3;
    int floats = 4 + (use_texture ? 2 : 0) + (use_fog ? 4 : 0) + num_inputs * in_lanes;
    if (((floats + 3) & ~3) > 28) { return; }
    int n = 0;
    p->kind[n] = XP_POS; p->lanes[n] = 4; n++;
    if (use_texture) { p->kind[n] = XP_UV; p->lanes[n] = 2; n++; }
    if (use_fog) { p->kind[n] = XP_FOG; p->lanes[n] = 4; n++; }
    for (int j = 0; j < num_inputs; j++) {
        const struct RGBA *c = NULL;
        int splat = -1;
        p->lanes[n] = in_lanes;
        p->idx[n] = j;
        switch (comb->shader_input_mapping[j]) {
            case CC_SHADE:  p->kind[n++] = XP_SHADE;  continue;
            case CC_SHADEA: p->kind[n++] = XP_SHADEA; continue;
            case CC_PRIM:   c = &rdp.prim_color; break;
            case CC_ENV:    c = &rdp.env_color;  break;
            case CC_PRIMA:  splat = rdp.prim_color.a; break;
            case CC_ENVA:   splat = rdp.env_color.a;  break;
            case CC_LOD:    return;                       /* per triangle: scalar */
            default:        splat = 0; break;
        }
        p->kind[n++] = XP_CONST;
        if (c) {
            p->cst[j] = xe_set(sU8ToUnit[c->r], sU8ToUnit[c->g], sU8ToUnit[c->b],
                               alpha_one_other ? 1.0f : sU8ToUnit[c->a]);
        } else {
            const float f = sU8ToUnit[splat];
            p->cst[j] = xe_set(f, f, f, alpha_one_other ? 1.0f : f);
        }
    }
    p->npieces = n;
    p->z01 = z01;
    p->shade_alpha_one = use_fog;
    p->shadea_alpha_one = alpha_one_other;
    p->tex_off = xe_set(tex_off_u, tex_off_v, 0.0f, 0.0f);
    p->tex_lin = xe_set(tex_lin, tex_lin, 0.0f, 0.0f);
    p->tex_inv = xe_set(tex_inv_w, tex_inv_h, 0.0f, 0.0f);
    p->fog_rgb = xe_set(fog_rgb[0], fog_rgb[1], fog_rgb[2], 0.0f);
    p->ok = true;
}

/* byte permutes: lane k of the accumulator onward taken from the piece; the piece rotated left by s lanes */
static const tvuc sXeShift[4] = {
    {16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27, 28, 29, 30, 31},
    {0, 1, 2, 3, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27},
    {0, 1, 2, 3, 4, 5, 6, 7, 16, 17, 18, 19, 20, 21, 22, 23},
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 16, 17, 18, 19},
};
static const tvuc sXeRot[4] = {
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
    {4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19},
    {8, 9, 10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23},
    {12, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27},
};
/* the colour bytes (r, g, b, a: bytes 8-11 of the vertex's second vector) and fog_z (byte 12) as 32-bit lanes */
static const tvuc sXeRGBA = {16, 16, 16, 8, 16, 16, 16, 9, 16, 16, 16, 10, 16, 16, 16, 11};
static const tvuc sXeFogZ = {16, 16, 16, 12, 16, 16, 16, 12, 16, 16, 16, 12, 16, 16, 16, 12};
static const tvuc sXeSplatA = {12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15};
static const tvuc sXeSplatW = {12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15, 12, 13, 14, 15};
static const tvui sXeLane2 = {0, 0, 0xFFFFFFFFu, 0};
static const tvui sXeLane3 = {0, 0, 0, 0xFFFFFFFFu};

/* writes the triangle; returns the new length, or (size_t)-1 when the plan can't (caller uses xsdk_tri_emit) */
static size_t OPTIMIZE_O3 xsdk_tri_emit_vmx(float *buf, size_t len, struct GfxVertex *const v_arr[3]) {
    const struct XeVPlan *p = &sXeVPlan;
    if (!p->ok || ((uintptr_t)v_arr[0] & 15) || ((uintptr_t)v_arr[1] & 15) || ((uintptr_t)v_arr[2] & 15)) {
        return (size_t)-1;
    }
    const tvf zero = (tvf){0.0f, 0.0f, 0.0f, 0.0f};
    const tvf neg0 = (tvf){-0.0f, -0.0f, -0.0f, -0.0f};
    const tvf half = (tvf){0.5f, 0.5f, 0.5f, 0.5f};
    const tvf k32 = (tvf){1.0f / 32.0f, 1.0f / 32.0f, 1.0f / 32.0f, 1.0f / 32.0f};
    const tvf k255 = (tvf){1.0f / 255.0f, 1.0f / 255.0f, 1.0f / 255.0f, 1.0f / 255.0f};
    const tvf one = (tvf){1.0f, 1.0f, 1.0f, 1.0f};
    const tvuc zb = vec_splat_u8(0);
    float *out = buf + len;
    const int npieces = p->npieces;
    for (int i = 0; i < 3; i++) {
        const float *vp = (const float *)v_arr[i];
        const tvf a = vec_ld(0, vp);    /* x y z w */
        const tvf b = vec_ld(16, vp);   /* u v rgba fog_z/clip */
        tvf col = zero;
        bool have_col = false;
        tvf acc = zero;
        int k = 0;
        for (int q = 0; q < npieces; q++) {
            tvf piece;
            switch (p->kind[q]) {
                case XP_POS:
                    if (p->z01) {
                        /* z = (z + w) / 2 */
                        const tvf zw = vec_madd(vec_add(a, vec_perm(a, a, sXeSplatW)), half, neg0);
                        piece = vec_sel(a, zw, (__vector __bool int)sXeLane2);
                    } else {
                        piece = a;
                    }
                    break;
                case XP_UV:
                    piece = vec_madd(vec_madd(vec_sub(b, p->tex_off), k32, p->tex_lin), p->tex_inv, neg0);
                    break;
                case XP_FOG: {
                    const tvf fz = vec_madd(vec_ctf((tvui)vec_perm((tvuc)b, zb, sXeFogZ), 0), k255, neg0);
                    piece = vec_sel(p->fog_rgb, fz, (__vector __bool int)sXeLane3);
                    break;
                }
                case XP_CONST:
                    piece = p->cst[p->idx[q]];
                    break;
                default:
                    if (!have_col) {
                        col = vec_madd(vec_ctf((tvui)vec_perm((tvuc)b, zb, sXeRGBA), 0), k255, neg0);
                        have_col = true;
                    }
                    if (p->kind[q] == XP_SHADE) {
                        piece = p->shade_alpha_one ? vec_sel(col, one, (__vector __bool int)sXeLane3) : col;
                    } else {
                        piece = vec_perm(col, col, sXeSplatA);
                        if (p->shadea_alpha_one) { piece = vec_sel(piece, one, (__vector __bool int)sXeLane3); }
                    }
                    break;
            }
            const int m = p->lanes[q];
            const tvf merged = vec_perm(acc, piece, sXeShift[k]);
            if (k + m >= 4) {
                vec_st(merged, 0, out);
                out += 4;
                acc = vec_perm(piece, piece, sXeRot[(4 - k) & 3]);
                k = k + m - 4;
            } else {
                acc = merged;
                k += m;
            }
        }
        if (k > 0) {
            vec_st(vec_perm(acc, zero, sXeShift[k]), 0, out);   /* rest of the corner, zeros after */
            out += 4;
        }
    }
    return (size_t)(out - buf);
}

/* the first XE_VCHECKS triangles: compare with xsdk_tri_emit's floats */
static bool xe_vcheck(const float *vbuf, size_t vlen, const float *sbuf, size_t slen) {
    unsigned worst = 0;
    bool bad = vlen != slen;
    for (size_t k = 0; !bad && k < vlen; k++) {
        union { float f; int32_t i; } x = { vbuf[k] }, y = { sbuf[k] };
        if (x.i == y.i) { continue; }
        const int32_t d = x.i - y.i;
        const unsigned ulp = (unsigned)(d < 0 ? -d : d);
        if ((x.i ^ y.i) < 0 || ulp > 2) { bad = true; break; }
        if (ulp > worst) { worst = ulp; }
    }
    if (worst > sXeVMaxUlp) { sXeVMaxUlp = worst; }
    sXeVChecks++;
    if (bad) {
        if (sXeVBad++ < 4) {
            size_t k = 0;
            while (k < vlen && k < slen && vbuf[k] == sbuf[k]) { k++; }
            xsdk_log_write("tri vmx check: triangle %u differs: %u floats (scalar %u), first at %u: %g vs %g; "
                           "vector writing turned off", (unsigned)sXeVChecks, (unsigned)vlen, (unsigned)slen,
                           (unsigned)k, k < vlen ? vbuf[k] : 0.0f, k < slen ? sbuf[k] : 0.0f);
        }
        sXeVOff = 1;
        sXeVPlanValid = false;
    }
    if (sXeVChecks == XE_VCHECKS) {
        xsdk_log_write("tri vmx check: %u triangles, %u differ, largest difference %u units in the last place: %s",
                       (unsigned)sXeVChecks, (unsigned)sXeVBad, sXeVMaxUlp, sXeVBad ? "CHECK" : "ok");
    }
    return !bad;
}

/* gfx_sp_tri1's writing (XSDK-TRI-VMX): the vector way when it can, otherwise xsdk_tri_emit */
static size_t OPTIMIZE_O3 xsdk_tri_write(float *buf, size_t len, struct GfxVertex *const v_arr[3],
                                         const struct ColorCombiner *comb, const struct CombineMode *cm,
                                         int num_inputs, bool use_texture, bool z01, float tex_off_u, float tex_off_v,
                                         float tex_lin, float tex_inv_w, float tex_inv_h, const float fog_rgb[3]) {
    if (!sXeVPlanValid || sXeVPlan.prim != xe_rgba32(&rdp.prim_color) || sXeVPlan.env != xe_rgba32(&rdp.env_color)) {
        xe_vplan_build(comb, cm, num_inputs, use_texture, z01, tex_off_u, tex_off_v, tex_lin, tex_inv_w, tex_inv_h,
                       fog_rgb);
    }
    const size_t n = xsdk_tri_emit_vmx(buf, len, v_arr);
    if (n != (size_t)-1) {
        if (sXeVChecks < XE_VCHECKS) {
            float tmp[3 * 28] __attribute__((aligned(16)));
            const size_t sn = xsdk_tri_emit(tmp, 0, v_arr, comb, cm, num_inputs, use_texture, z01, tex_off_u,
                                            tex_off_v, tex_lin, tex_inv_w, tex_inv_h, fog_rgb);
            if (!xe_vcheck(buf + len, n - len, tmp, sn)) {
                memcpy(buf + len, tmp, sn * sizeof(float));
                return len + sn;
            }
        }
        return n;
    }
    return xsdk_tri_emit(buf, len, v_arr, comb, cm, num_inputs, use_texture, z01, tex_off_u, tex_off_v, tex_lin,
                         tex_inv_w, tex_inv_h, fog_rgb);
}
