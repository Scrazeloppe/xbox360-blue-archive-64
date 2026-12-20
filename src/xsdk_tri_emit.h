/* Writing a triangle's corners into the vertex buffer (x45, scripts/patch-tri-emit.py). Included into gfx_pc.c
 * through xsdk_gfx_split.h. Same numbers as gfx_sp_tri1's loop (same expressions, same tables), but each
 * colour-combiner input is looked at once a triangle instead of once a corner: the inputs that don't come from
 * the vertex (prim, env, their alphas, LOD, zero) are converted once, the vertex ones per corner without the switch.
 *
 * Check: the first XSDK_EMIT_CHECKS triangles run the original loop, then this, and compare the floats bit for bit;
 * the result is logged once ("tri emit check").
 *
 * x47: every corner is padded with zeros to a multiple of 4 floats (16 bytes), here, in the original loop and in
 * the renderer's vertex stride (gfx_xsdk.cpp), so the vector version (xsdk_tri_vmx.h) writes whole aligned vectors. */
#pragma once

#define XSDK_EMIT_MAX_INPUTS 8
#define XSDK_EMIT_CHECKS 20000

enum { XE_CONST = 0, XE_SHADE, XE_SHADEA };

static size_t OPTIMIZE_O3 xsdk_tri_emit(float *buf, size_t len, struct GfxVertex *const v_arr[3],
                                        const struct ColorCombiner *comb, const struct CombineMode *cm,
                                        int num_inputs, bool use_texture, bool z01,
                                        float tex_off_u, float tex_off_v, float tex_lin, float tex_inv_w,
                                        float tex_inv_h, const float fog_rgb[3]) {
    const bool use_alpha = cm->use_alpha, use_fog = cm->use_fog, light_map = cm->light_map;
    /* gfx_sp_tri1: alpha is 1 for fog when the colour is the vertex's own (CC_SHADE) or with a light map */
    const bool alpha_one_other = use_fog && light_map;
    const bool alpha_one_shade = use_fog;
    uint8_t kind[XSDK_EMIT_MAX_INPUTS];
    float cst[XSDK_EMIT_MAX_INPUTS][4];

    for (int j = 0; j < num_inputs; j++) {
        const struct RGBA *c = NULL;
        int splat = -1;
        kind[j] = XE_CONST;
        switch (comb->shader_input_mapping[j]) {
            case CC_SHADE:  kind[j] = XE_SHADE;  continue;
            case CC_SHADEA: kind[j] = XE_SHADEA; continue;
            case CC_PRIM:   c = &rdp.prim_color; break;
            case CC_ENV:    c = &rdp.env_color;  break;
            case CC_PRIMA:  splat = rdp.prim_color.a; break;
            case CC_ENVA:   splat = rdp.env_color.a;  break;
            case CC_LOD: {
                float distance_frac = (v_arr[0]->w - 3000.0f) / 3000.0f;
                if (distance_frac < 0.0f) distance_frac = 0.0f;
                if (distance_frac > 1.0f) distance_frac = 1.0f;
                splat = (uint8_t)(distance_frac * 255.0f);
                break;
            }
            default:        splat = 0; break;
        }
        if (c) {
            cst[j][0] = sU8ToUnit[c->r];
            cst[j][1] = sU8ToUnit[c->g];
            cst[j][2] = sU8ToUnit[c->b];
            cst[j][3] = alpha_one_other ? 1.0f : sU8ToUnit[c->a];
        } else {
            const float f = sU8ToUnit[splat];
            cst[j][0] = cst[j][1] = cst[j][2] = f;
            cst[j][3] = alpha_one_other ? 1.0f : f;
        }
    }

    for (int i = 0; i < 3; i++) {
        const struct GfxVertex *v = v_arr[i];
        float z = v->z, w = v->w;
        if (z01) {
            z = (z + w) / 2.0f;
        }
        buf[len++] = v->x;
        buf[len++] = v->y;
        buf[len++] = z;
        buf[len++] = w;
        if (use_texture) {
            buf[len++] = ((v->u - tex_off_u) * (1.0f / 32.0f) + tex_lin) * tex_inv_w;
            buf[len++] = ((v->v - tex_off_v) * (1.0f / 32.0f) + tex_lin) * tex_inv_h;
        }
        if (use_fog) {
            buf[len++] = fog_rgb[0];
            buf[len++] = fog_rgb[1];
            buf[len++] = fog_rgb[2];
            buf[len++] = sU8ToUnit[v->fog_z];
        }
        if (light_map) {
            const struct RGBA *col = &v->color;
            buf[len++] = ( (((uint16_t)col->g) << 8) | ((uint16_t)col->r) ) / 65535.0f;
            buf[len++] = 1.0f - (( (((uint16_t)col->a) << 8) | ((uint16_t)col->b) ) / 65535.0f);
        }
        for (int j = 0; j < num_inputs; j++) {
            switch (kind[j]) {
                case XE_CONST:
                    buf[len++] = cst[j][0];
                    buf[len++] = cst[j][1];
                    buf[len++] = cst[j][2];
                    if (use_alpha) buf[len++] = cst[j][3];
                    break;
                case XE_SHADE:
                    buf[len++] = sU8ToUnit[v->color.r];
                    buf[len++] = sU8ToUnit[v->color.g];
                    buf[len++] = sU8ToUnit[v->color.b];
                    if (use_alpha) buf[len++] = alpha_one_shade ? 1.0f : sU8ToUnit[v->color.a];
                    break;
                default: { /* XE_SHADEA */
                    const float f = sU8ToUnit[v->color.a];
                    buf[len++] = f;
                    buf[len++] = f;
                    buf[len++] = f;
                    if (use_alpha) buf[len++] = alpha_one_other ? 1.0f : f;
                    break;
                }
            }
        }
        while (len & 3) { buf[len++] = 0.0f; }   /* x47: corner padded to 16 bytes */
    }
    return len;
}

static uint32_t sXsEmitChecks, sXsEmitBad, sXsEmitLogged;

/* after the original loop wrote buf[start..end): write the same triangle with xsdk_tri_emit and compare */
static void xsdk_tri_emit_check(const float *buf, size_t start, size_t end, struct GfxVertex *const v_arr[3],
                                const struct ColorCombiner *comb, const struct CombineMode *cm, int num_inputs,
                                bool use_texture, bool z01, float tex_off_u, float tex_off_v, float tex_lin,
                                float tex_inv_w, float tex_inv_h, const float fog_rgb[3]) {
    float tmp[3 * 26 + 8];
    const size_t n = xsdk_tri_emit(tmp, 0, v_arr, comb, cm, num_inputs, use_texture, z01, tex_off_u, tex_off_v,
                                   tex_lin, tex_inv_w, tex_inv_h, fog_rgb);
    sXsEmitChecks++;
    if (n != end - start || memcmp(tmp, buf + start, n * sizeof(float)) != 0) {
        sXsEmitBad++;
        if (sXsEmitLogged < 4) {
            sXsEmitLogged++;
            size_t k = 0;
            while (k < n && k < end - start && memcmp(&tmp[k], &buf[start + k], sizeof(float)) == 0) { k++; }
            xsdk_log_write("tri emit check: triangle %u differs: %u floats (original %u), first at %u: %g vs %g "
                           "(inputs %d, alpha %d, fog %d, light map %d, texture %d)",
                           (unsigned)sXsEmitChecks, (unsigned)n, (unsigned)(end - start), (unsigned)k,
                           k < n ? tmp[k] : 0.0f, k < end - start ? buf[start + k] : 0.0f, num_inputs,
                           cm->use_alpha, cm->use_fog, cm->light_map, use_texture);
        }
    }
    if (sXsEmitChecks == XSDK_EMIT_CHECKS) {
        xsdk_log_write("tri emit check: %u triangles, %u differ: %s", (unsigned)sXsEmitChecks, (unsigned)sXsEmitBad,
                       sXsEmitBad ? "CHECK" : "ok");
    }
}

#include "pc/xsdk/xsdk_tri_vmx.h"
