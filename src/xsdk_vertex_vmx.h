// gfx_sp_vertex on the 360's vector unit (VMX), included into src/pc/gfx/gfx_pc.c (needs its rsp and helpers).
// Drawing step 1: the per-vertex maths (transform, clip flags, texture coordinates, lighting, fog) as VMX float
// code, each vertex read when its turn comes (x37's lesson: never read a batch's vertices ahead). The plain code
// still runs for anything unusual: fresnel, texture generation, packed normals, light maps, the lighting engine.
//
// Each vertex is written as two aligned 16-byte stores: struct GfxVertex is 32 bytes and loaded_vertices is
// 16-byte aligned (both checked). With fog off, the vertex's old fog byte is kept, as the plain code does.
//
// Check: the first XV_CHECK_CALLS calls run the plain code too and compare; differences are logged once.
//
// x44: while a frame is drawn on two cores (xsdk_gfx_split.h), a helper on hardware thread 5 (third core, beside
// the audio thread) does the second half of each batch of XV_HELPER_MIN or more vertices; the game's thread does
// the first half and waits for it. Same code, same setup (struct XvCtx), separate slots. xsdk-novhelper.txt beside
// the .xex turns the helper off.
#include <altivec.h>
#include "xsdk_vsplat.h"   // x60: vec_splat without the stack trip
#include <semaphore.h>
#include "xsdk/log.h"
#include "xsdk/thread.h"

typedef __vector float xvf;
typedef __vector signed int xvsi;
typedef __vector unsigned int xvui;
typedef __vector signed short xvss;
typedef __vector unsigned char xvuc;
typedef __vector __bool int xvbi;

_Static_assert(sizeof(struct GfxVertex) == 32, "GfxVertex must be 32 bytes for the vector stores");

#define XV_CHECK_CALLS 6000
#define XV_NEG0 ((xvf){-0.0f, -0.0f, -0.0f, -0.0f})

static inline xvuc xvv_loadu(const uint8_t *p) {
    return vec_perm(vec_ld(0, p), vec_ld(15, p), vec_lvsl(0, p));
}

static inline xvf xvv_set(float a, float b, float c, float d) {
    union { float f[4]; xvf v; } u __attribute__((aligned(16)));
    u.f[0] = a; u.f[1] = b; u.f[2] = c; u.f[3] = d;
    return u.v;
}

static inline xvf xvv_splat(float a) {
    return vec_splat(xvv_set(a, 0, 0, 0), 0);
}

struct XvCtx {
    xvf m0, m1, m2, m3, xadj, uvscale, cn_scale, amb;
    xvf lcol[MAX_LIGHTS], lx[MAX_LIGHTS], ly[MAX_LIGHTS], lz[MAX_LIGHTS];
    xvf fz_sub, fz_mult, fz_add, f_mul, f_off;
    int n_lights;
    bool lit, fog, scale_cn;
};

// the per-vertex part, for n vertices from v into d (x58: the reference for the paired loops below)
static void xv_loop_ref(const struct XvCtx *c, const Vtx *vertices, struct GfxVertex *d, size_t n_vertices) {
    const xvf m0 = c->m0, m1 = c->m1, m2 = c->m2, m3 = c->m3, xadj = c->xadj, uvscale = c->uvscale;
    const xvf cn_scale = c->cn_scale, amb = c->amb;
    const xvf fz_sub = c->fz_sub, fz_mult = c->fz_mult, fz_add = c->fz_add, f_mul = c->f_mul, f_off = c->f_off;
    const int n_lights = c->n_lights;
    const bool lit = c->lit, fog = c->fog, scale_cn = c->scale_cn;
    const xvf *lcol = c->lcol, *lx = c->lx, *ly = c->ly, *lz = c->lz;
    const xvf zero = (xvf){0.0f, 0.0f, 0.0f, 0.0f};
    const xvf k255 = (xvf){255.0f, 255.0f, 255.0f, 255.0f};
    const xvui clip_lt = {1, 4, 16, 0};
    const xvui clip_gt = {2, 8, 32, 0};
    const xvui by16 = {16, 16, 16, 16};
    const xvui by24 = {24, 24, 24, 24};
    const xvuc perm_tc = {0, 0, 0, 0, 6, 7, 0, 0, 8, 9, 0, 0, 0, 0, 0, 0};
    const xvuc perm_cn = {16, 16, 16, 10, 16, 16, 16, 11, 16, 16, 16, 12, 16, 16, 16, 13};
    const xvuc perm_n = {10, 0, 0, 0, 11, 0, 0, 0, 12, 0, 0, 0, 0, 0, 0, 0};
    const xvuc perm_half_cn = {4, 5, 6, 7, 8, 9, 10, 11, 26, 27, 28, 29, 0, 0, 0, 0};
    const xvuc perm_half_packed = {4, 5, 6, 7, 8, 9, 10, 11, 16, 17, 18, 19, 0, 0, 0, 0};
    const xvuc perm_fogclip_new = {3, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const xvuc perm_fogclip_old = {12, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const xvuc perm_final = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 16, 17, 14, 15};
    const xvbi lane3 = (xvbi)(xvui){0, 0, 0, 0xffffffffu};
    const xvf k0001 = (xvf){0.001f, 0.001f, 0.001f, 0.001f};
    const xvf k32767 = (xvf){32767.0f, 32767.0f, 32767.0f, 32767.0f};
    const xvf one = (xvf){1.0f, 1.0f, 1.0f, 1.0f};
    const xvuc zero_b = vec_splat_u8(0);
    for (size_t i = 0; i < n_vertices; i++, d++) {
        const uint8_t *vp = (const uint8_t *)&vertices[i];
        const xvf ob = (xvf)xvv_loadu(vp);         // ob[0..2], (flag, tc[0])
        const xvuc rest = xvv_loadu(vp + 8);       // bytes 8-23: ob[2], flag, tc, cn / n + a

        // position
        xvf pos = vec_madd(vec_splat(ob, 0), m0, m3);
        pos = vec_madd(vec_splat(ob, 1), m1, pos);
        pos = vec_madd(vec_splat(ob, 2), m2, pos);
        pos = vec_madd(pos, xadj, XV_NEG0);

        // trivial clip rejection flags, ORed into every lane
        const xvf wv = vec_splat(pos, 3);
        const xvf nw = vec_sub(zero, wv);
        xvui bits = vec_or(vec_and((xvui)vec_cmplt(pos, nw), clip_lt), vec_and((xvui)vec_cmpgt(pos, wv), clip_gt));
        bits = vec_or(bits, vec_sld(bits, bits, 8));
        bits = vec_or(bits, vec_sld(bits, bits, 4));

        // texture coordinates: (tc * scale) >> 16
        const xvsi tc = vec_sra((xvsi)vec_perm(rest, rest, perm_tc), by16);
        const xvf uv = vec_floor(vec_madd(vec_ctf(tc, 0), uvscale, XV_NEG0));

        // colour
        xvuc half;
        if (lit) {
            const xvf nf = vec_ctf(vec_sra((xvsi)vec_perm(rest, rest, perm_n), by24), 0);
            const xvf nx = vec_splat(nf, 0), ny = vec_splat(nf, 1), nz = vec_splat(nf, 2);
            xvf col = amb;
            for (int l = 0; l < n_lights; l++) {
                xvf in = vec_madd(nx, lx[l], XV_NEG0);
                in = vec_madd(ny, ly[l], in);
                in = vec_madd(nz, lz[l], in);
                col = vec_madd(vec_max(in, zero), lcol[l], col);
            }
            xvsi ci = vec_cts(vec_min(col, k255), 0);
            ci = vec_sel(ci, (xvsi)vec_perm(rest, zero_b, perm_cn), lane3);   // alpha from the vertex
            const xvuc packed = vec_packsu(vec_packs(ci, ci), vec_packs(ci, ci));
            half = vec_perm((xvuc)uv, packed, perm_half_packed);
        } else if (scale_cn) {
            const xvf cf = vec_ctf((xvsi)vec_perm(rest, zero_b, perm_cn), 0);
            const xvsi ci = vec_cts(vec_madd(cf, cn_scale, XV_NEG0), 0);
            const xvuc packed = vec_packsu(vec_packs(ci, ci), vec_packs(ci, ci));
            half = vec_perm((xvuc)uv, packed, perm_half_packed);
        } else {
            half = vec_perm((xvuc)uv, rest, perm_half_cn);
        }

        // fog byte (or the old one) and the clip flags
        xvuc fogclip;
        if (fog) {
            const xvf aw = vec_abs(wv);
            const xvf w2 = vec_sel(wv, k0001, vec_cmplt(aw, k0001));
            xvf r = vec_re(w2);
            r = vec_madd(r, vec_nmsub(w2, r, one), r);
            r = vec_sel(r, k32767, vec_cmplt(r, zero));
            const xvf z = vec_madd(vec_sub(vec_splat(pos, 2), fz_sub), fz_mult, fz_add);
            xvf f = vec_madd(vec_madd(z, r, XV_NEG0), f_mul, f_off);
            f = vec_min(vec_max(f, zero), k255);
            fogclip = vec_perm((xvuc)vec_cts(f, 0), (xvuc)bits, perm_fogclip_new);
        } else {
            fogclip = vec_perm(vec_ld(16, (const uint8_t *)d), (xvuc)bits, perm_fogclip_old);
        }

        vec_st(pos, 0, (float *)d);
        vec_st(vec_perm(half, fogclip, perm_final), 16, (uint8_t *)d);
    }
}

/* ---- x58: two vertices at a time ----
 * The 360's cores run instructions in order and each vector instruction waits for the one before it, so a single
 * vertex is one long chain of waits (~800 cycles a vertex on the console in x57). Here two vertices are loaded,
 * worked out side by side (independent chains the compiler interleaves) and stored, and the mode (lighting, fog,
 * vertex colour scaling, 1 or 2 lights) is fixed per loop, so no branches sit inside a vertex. Same operations in
 * the same order per vertex as xv_loop_ref: the results are identical (checked bit for bit, xv2 check). */
struct XvK {
    xvf m0, m1, m2, m3, xadj, uvscale, cn_scale, amb;
    xvf fz_sub, fz_mult, fz_add, f_mul, f_off;
    xvf zero, k255, k0001, k32767, one;
    xvui clip_lt, clip_gt, by16, by24;
    xvuc perm_tc, perm_cn, perm_n, perm_half_cn, perm_half_packed, perm_fogclip_new, perm_fogclip_old, perm_final;
    xvbi lane3;
    xvuc zero_b;
};

static inline __attribute__((always_inline)) void xv2_vertex(const struct XvK *k, const struct XvCtx *c,
        const xvf ob, const xvuc rest, const xvuc old16, const int LIT, const int FOG, const int SCALE, const int NL,
        xvf *out_pos, xvuc *out_hi) {
    // position
    xvf pos = vec_madd(vec_splat(ob, 0), k->m0, k->m3);
    pos = vec_madd(vec_splat(ob, 1), k->m1, pos);
    pos = vec_madd(vec_splat(ob, 2), k->m2, pos);
    pos = vec_madd(pos, k->xadj, XV_NEG0);

    // trivial clip rejection flags, ORed into every lane
    const xvf wv = vec_splat(pos, 3);
    const xvf nw = vec_sub(k->zero, wv);
    xvui bits = vec_or(vec_and((xvui)vec_cmplt(pos, nw), k->clip_lt), vec_and((xvui)vec_cmpgt(pos, wv), k->clip_gt));
    bits = vec_or(bits, vec_sld(bits, bits, 8));
    bits = vec_or(bits, vec_sld(bits, bits, 4));

    // texture coordinates: (tc * scale) >> 16
    const xvsi tc = vec_sra((xvsi)vec_perm(rest, rest, k->perm_tc), k->by16);
    const xvf uv = vec_floor(vec_madd(vec_ctf(tc, 0), k->uvscale, XV_NEG0));

    // colour
    xvuc half;
    if (LIT) {
        const xvf nf = vec_ctf(vec_sra((xvsi)vec_perm(rest, rest, k->perm_n), k->by24), 0);
        const xvf nx = vec_splat(nf, 0), ny = vec_splat(nf, 1), nz = vec_splat(nf, 2);
        xvf col = k->amb;
        const int nl = NL > 0 ? NL : c->n_lights;
        for (int l = 0; l < nl; l++) {
            xvf in = vec_madd(nx, c->lx[l], XV_NEG0);
            in = vec_madd(ny, c->ly[l], in);
            in = vec_madd(nz, c->lz[l], in);
            col = vec_madd(vec_max(in, k->zero), c->lcol[l], col);
        }
        xvsi ci = vec_cts(vec_min(col, k->k255), 0);
        ci = vec_sel(ci, (xvsi)vec_perm(rest, k->zero_b, k->perm_cn), k->lane3);   // alpha from the vertex
        const xvuc packed = vec_packsu(vec_packs(ci, ci), vec_packs(ci, ci));
        half = vec_perm((xvuc)uv, packed, k->perm_half_packed);
    } else if (SCALE) {
        const xvf cf = vec_ctf((xvsi)vec_perm(rest, k->zero_b, k->perm_cn), 0);
        const xvsi ci = vec_cts(vec_madd(cf, k->cn_scale, XV_NEG0), 0);
        const xvuc packed = vec_packsu(vec_packs(ci, ci), vec_packs(ci, ci));
        half = vec_perm((xvuc)uv, packed, k->perm_half_packed);
    } else {
        half = vec_perm((xvuc)uv, rest, k->perm_half_cn);
    }

    // fog byte (or the old one) and the clip flags
    xvuc fogclip;
    if (FOG) {
        const xvf aw = vec_abs(wv);
        const xvf w2 = vec_sel(wv, k->k0001, vec_cmplt(aw, k->k0001));
        xvf r = vec_re(w2);
        r = vec_madd(r, vec_nmsub(w2, r, k->one), r);
        r = vec_sel(r, k->k32767, vec_cmplt(r, k->zero));
        const xvf z = vec_madd(vec_sub(vec_splat(pos, 2), k->fz_sub), k->fz_mult, k->fz_add);
        xvf f = vec_madd(vec_madd(z, r, XV_NEG0), k->f_mul, k->f_off);
        f = vec_min(vec_max(f, k->zero), k->k255);
        fogclip = vec_perm((xvuc)vec_cts(f, 0), (xvuc)bits, k->perm_fogclip_new);
    } else {
        fogclip = vec_perm(old16, (xvuc)bits, k->perm_fogclip_old);
    }
    *out_pos = pos;
    *out_hi = vec_perm(half, fogclip, k->perm_final);
}

static inline __attribute__((always_inline)) void xv2_loop(const struct XvCtx *c, const Vtx *vertices,
        struct GfxVertex *d, size_t n, const int LIT, const int FOG, const int SCALE, const int NL) {
    struct XvK k;
    k.m0 = c->m0; k.m1 = c->m1; k.m2 = c->m2; k.m3 = c->m3; k.xadj = c->xadj; k.uvscale = c->uvscale;
    k.cn_scale = c->cn_scale; k.amb = c->amb;
    k.fz_sub = c->fz_sub; k.fz_mult = c->fz_mult; k.fz_add = c->fz_add; k.f_mul = c->f_mul; k.f_off = c->f_off;
    k.zero = (xvf){0.0f, 0.0f, 0.0f, 0.0f};
    k.k255 = (xvf){255.0f, 255.0f, 255.0f, 255.0f};
    k.k0001 = (xvf){0.001f, 0.001f, 0.001f, 0.001f};
    k.k32767 = (xvf){32767.0f, 32767.0f, 32767.0f, 32767.0f};
    k.one = (xvf){1.0f, 1.0f, 1.0f, 1.0f};
    k.clip_lt = (xvui){1, 4, 16, 0};
    k.clip_gt = (xvui){2, 8, 32, 0};
    k.by16 = (xvui){16, 16, 16, 16};
    k.by24 = (xvui){24, 24, 24, 24};
    k.perm_tc = (xvuc){0, 0, 0, 0, 6, 7, 0, 0, 8, 9, 0, 0, 0, 0, 0, 0};
    k.perm_cn = (xvuc){16, 16, 16, 10, 16, 16, 16, 11, 16, 16, 16, 12, 16, 16, 16, 13};
    k.perm_n = (xvuc){10, 0, 0, 0, 11, 0, 0, 0, 12, 0, 0, 0, 0, 0, 0, 0};
    k.perm_half_cn = (xvuc){4, 5, 6, 7, 8, 9, 10, 11, 26, 27, 28, 29, 0, 0, 0, 0};
    k.perm_half_packed = (xvuc){4, 5, 6, 7, 8, 9, 10, 11, 16, 17, 18, 19, 0, 0, 0, 0};
    k.perm_fogclip_new = (xvuc){3, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    k.perm_fogclip_old = (xvuc){12, 19, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    k.perm_final = (xvuc){0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 16, 17, 14, 15};
    k.lane3 = (xvbi)(xvui){0, 0, 0, 0xffffffffu};
    k.zero_b = vec_splat_u8(0);

    size_t i = 0;
    for (; i + 2 <= n; i += 2) {
        // both vertices' loads first, then both computations (no stores in between), then the stores
        const uint8_t *va = (const uint8_t *)&vertices[i], *vb = (const uint8_t *)&vertices[i + 1];
        const xvf oba = (xvf)xvv_loadu(va), obb = (xvf)xvv_loadu(vb);
        const xvuc resta = xvv_loadu(va + 8), restb = xvv_loadu(vb + 8);
        xvuc olda = k.zero_b, oldb = k.zero_b;
        if (!FOG) { olda = vec_ld(16, (const uint8_t *)&d[i]); oldb = vec_ld(16, (const uint8_t *)&d[i + 1]); }
        xvf pa, pb;
        xvuc ha, hb;
        xv2_vertex(&k, c, oba, resta, olda, LIT, FOG, SCALE, NL, &pa, &ha);
        xv2_vertex(&k, c, obb, restb, oldb, LIT, FOG, SCALE, NL, &pb, &hb);
        vec_st(pa, 0, (float *)&d[i]);
        vec_st(ha, 16, (uint8_t *)&d[i]);
        vec_st(pb, 0, (float *)&d[i + 1]);
        vec_st(hb, 16, (uint8_t *)&d[i + 1]);
    }
    if (i < n) {
        const uint8_t *va = (const uint8_t *)&vertices[i];
        const xvf oba = (xvf)xvv_loadu(va);
        const xvuc resta = xvv_loadu(va + 8);
        const xvuc olda = FOG ? k.zero_b : vec_ld(16, (const uint8_t *)&d[i]);
        xvf pa;
        xvuc ha;
        xv2_vertex(&k, c, oba, resta, olda, LIT, FOG, SCALE, NL, &pa, &ha);
        vec_st(pa, 0, (float *)&d[i]);
        vec_st(ha, 16, (uint8_t *)&d[i]);
    }
}

#define XV2_FN(name, LIT, FOG, SCALE, NL) \
    static void name(const struct XvCtx *c, const Vtx *v, struct GfxVertex *d, size_t n) { \
        xv2_loop(c, v, d, n, LIT, FOG, SCALE, NL); \
    }
XV2_FN(xv2_lit1, 1, 0, 0, 1)
XV2_FN(xv2_lit1_fog, 1, 1, 0, 1)
XV2_FN(xv2_lit2, 1, 0, 0, 2)
XV2_FN(xv2_lit2_fog, 1, 1, 0, 2)
XV2_FN(xv2_litn, 1, 0, 0, -1)
XV2_FN(xv2_litn_fog, 1, 1, 0, -1)
XV2_FN(xv2_plain, 0, 0, 0, 0)
XV2_FN(xv2_plain_fog, 0, 1, 0, 0)
XV2_FN(xv2_scale, 0, 0, 1, 0)
XV2_FN(xv2_scale_fog, 0, 1, 1, 0)

static int sXv2Off;   // xsdk-noxv2.txt beside the .xex, or a failed check: the reference loop only

static void xv_loop(const struct XvCtx *c, const Vtx *vertices, struct GfxVertex *d, size_t n_vertices) {
    if (sXv2Off) { xv_loop_ref(c, vertices, d, n_vertices); return; }
    if (c->lit) {
        if (c->n_lights == 1) { (c->fog ? xv2_lit1_fog : xv2_lit1)(c, vertices, d, n_vertices); }
        else if (c->n_lights == 2) { (c->fog ? xv2_lit2_fog : xv2_lit2)(c, vertices, d, n_vertices); }
        else { (c->fog ? xv2_litn_fog : xv2_litn)(c, vertices, d, n_vertices); }
    } else if (c->scale_cn) {
        (c->fog ? xv2_scale_fog : xv2_scale)(c, vertices, d, n_vertices);
    } else {
        (c->fog ? xv2_plain_fog : xv2_plain)(c, vertices, d, n_vertices);
    }
}

// check: the first XV2_CHECK_BATCHES batches run both loops (on the game's thread) and compare all 32 bytes
#define XV2_CHECK_BATCHES 20000
static uint32_t sXv2Checked, sXv2Verts, sXv2Bad, sXv2Logged;
static int sXv2State;   // 0 not looked at the switch file yet, 1 on

static bool xv2_check(const struct XvCtx *c, const Vtx *vertices, struct GfxVertex *d, size_t n) {
    if (sXv2State == 0) {
        sXv2State = 1;
        FILE *f = fopen("game:/xsdk-noxv2.txt", "rb");
        if (f) {
            fclose(f);
            sXv2Off = 1;
            xsdk_log_write("gfx: xsdk-noxv2.txt found: vertices one at a time (x57 loop)");
        }
    }
    if (sXv2Off || sXv2Checked >= XV2_CHECK_BATCHES) { return false; }
    static struct GfxVertex ref[MAX_VERTICES + 4] __attribute__((aligned(16)));
    memcpy(ref, d, n * sizeof(struct GfxVertex));       // same old bytes for the fog-off path
    xv_loop_ref(c, vertices, ref, n);
    xv_loop(c, vertices, d, n);
    sXv2Checked++;
    sXv2Verts += n;
    for (size_t i = 0; i < n; i++) {
        if (memcmp(&ref[i], &d[i], sizeof(struct GfxVertex)) != 0) {
            sXv2Bad++;
            if (sXv2Logged < 4) {
                sXv2Logged++;
                const uint32_t *a = (const uint32_t *)&ref[i], *b = (const uint32_t *)&d[i];
                xsdk_log_write("xv2 check: vertex %u of %u (lit %d fog %d scale %d lights %d) differs: "
                               "%08X %08X %08X %08X %08X %08X %08X %08X vs %08X %08X %08X %08X %08X %08X %08X %08X",
                               (unsigned)i, (unsigned)n, c->lit, c->fog, c->scale_cn, c->n_lights,
                               a[0], a[1], a[2], a[3], a[4], a[5], a[6], a[7], b[0], b[1], b[2], b[3], b[4], b[5], b[6], b[7]);
            }
            memcpy(&d[i], &ref[i], sizeof(struct GfxVertex));
        }
    }
    if (sXv2Bad) {
        sXv2Off = 1;
        xsdk_log_write("xv2 check: %u of %u vertices differ: CHECK (back to one vertex at a time)", (unsigned)sXv2Bad, (unsigned)sXv2Verts);
    } else if (sXv2Checked == XV2_CHECK_BATCHES) {
        xsdk_log_write("xv2 check: %u batches, %u vertices, 0 differ: ok", (unsigned)sXv2Checked, (unsigned)sXv2Verts);
    }
    return true;
}

/* ---- helper on the third core ---- */
#define XV_HELPER_MIN 6
#define XV_HELPER_HW_THREAD 5
static volatile uint32_t sXvJobSeq __attribute__((aligned(128)));
static volatile uint32_t sXvDoneSeq __attribute__((aligned(128)));
static volatile uint32_t sXvStop __attribute__((aligned(128)));
static struct {
    const struct XvCtx *c;
    const Vtx *v;
    struct GfxVertex *d;
    size_t n;
} sXvJob __attribute__((aligned(128)));
static sem_t sXvGo;
static int sXvHelperState;     // 0 not started, 1 running, -1 off
static bool sXvHelperActive;   // true while a frame is drawn on two cores

static uint32_t xv_helper(void *arg) {
    (void)arg;
    xsdk_log_write("gfx: vertex helper running on hardware thread %u", xsdk_thread_hardware_thread());
    uint32_t seen = 0;
    for (;;) {
        sem_wait(&sXvGo);
        for (;;) {
            uint32_t seq;
            __asm__ volatile("or 1,1,1");   // low priority while waiting: the audio thread shares this core
            while ((seq = __atomic_load_n(&sXvJobSeq, __ATOMIC_ACQUIRE)) == seen
                   && !__atomic_load_n(&sXvStop, __ATOMIC_ACQUIRE)) { }
            __asm__ volatile("or 2,2,2");
            if (seq == seen) { break; }     // the frame is over
            seen = seq;
            xv_loop(sXvJob.c, sXvJob.v, sXvJob.d, sXvJob.n);
            __atomic_store_n(&sXvDoneSeq, seen, __ATOMIC_RELEASE);
        }
    }
    return 0;
}

// xsdk_split_begin / xsdk_split_end
static void xv_helper_frame_begin(void) {
    if (sXvHelperState == 0) {
        sXvHelperState = -1;
        FILE *f = fopen("game:/xsdk-novhelper.txt", "rb");
        if (f) {
            fclose(f);
            xsdk_log_write("gfx: xsdk-novhelper.txt found: vertices on the game's thread only");
        } else if (sem_init(&sXvGo, 0, 0) == 0) {
            HANDLE h;
            NTSTATUS st = xsdk_thread_create_on(&h, 256 * 1024, xv_helper, NULL, XV_HELPER_HW_THREAD);
            if (st >= 0) {
                sXvHelperState = 1;
            } else {
                xsdk_log_write("gfx: vertex helper failed to start (0x%08X)", (unsigned)st);
            }
        }
    }
    if (sXvHelperState != 1) { return; }
    __atomic_store_n(&sXvStop, 0, __ATOMIC_RELEASE);
    sXvHelperActive = true;
    sem_post(&sXvGo);
}

static void xv_helper_frame_end(void) {
    if (!sXvHelperActive) { return; }
    sXvHelperActive = false;
    __atomic_store_n(&sXvStop, 1, __ATOMIC_RELEASE);
}

static bool xsdk_vmx_vertices_run(size_t n_vertices, size_t dest_index, const Vtx *vertices, bool luaVertexColor) {
    const int gt_on = gXsdkWkOn;                     // x57: game thread part timers (xsdk-wktime.txt)
    const unsigned gt0 = gt_on ? xsdk_wk_tb() : 0;
    const uint32_t gm = rsp.geometry_mode;
    const bool lit = (gm & G_LIGHTING) != 0;
    const bool fog = (gm & G_FOG) != 0;

    if (!vertices || (gm & (G_FRESNEL_COLOR_EXT | G_FRESNEL_ALPHA_EXT | G_TEXTURE_GEN)) || le_is_enabled()) {
        return false;
    }
    if (lit && (gm & (G_PACKED_NORMALS_EXT | G_LIGHT_MAP_EXT))) {
        return false;
    }
    if (dest_index + n_vertices > MAX_VERTICES + 4 || ((uintptr_t)rsp.loaded_vertices & 15)) {
        return false;
    }

    const xvf m0 = vec_ld(0, rsp.MP_matrix[0]);
    const xvf m1 = vec_ld(0, rsp.MP_matrix[1]);
    const xvf m2 = vec_ld(0, rsp.MP_matrix[2]);
    const xvf m3 = vec_ld(0, rsp.MP_matrix[3]);
    const xvf xadj = xvv_set(gfx_current_dimensions.x_adjust_ratio, 1.0f, 1.0f, 1.0f);
    const xvf uvscale = xvv_set(0.0f, rsp.texture_scaling_factor.s * (1.0f / 65536.0f),
                                rsp.texture_scaling_factor.t * (1.0f / 65536.0f), 0.0f);
    const xvf zero = (xvf){0.0f, 0.0f, 0.0f, 0.0f};

    // colour without lighting: copied, or times the Lua vertex colour
    const bool scale_cn = !lit && !(gm & G_LIGHT_MAP_EXT) && luaVertexColor;
    xvf cn_scale = zero;
    if (scale_cn) {
        cn_scale = xvv_set(sU8ToUnit[gVertexColor[0]], sU8ToUnit[gVertexColor[1]], sU8ToUnit[gVertexColor[2]], 1.0f);
    }

    // lighting: ambient, then per light the direction (/127 folded in) and colour
    xvf amb = zero, lcol[MAX_LIGHTS], lx[MAX_LIGHTS], ly[MAX_LIGHTS], lz[MAX_LIGHTS];
    int n_lights = 0;
    if (lit) {
        if (rsp.lights_changed) {
            bool applyLightingDir = !(rsp.geometry_mode & G_TEXTURE_GEN);
            for (int32_t i = 0; i < rsp.current_num_lights - 1; i++) {
                calculate_normal_dir(&rsp.current_lights[i], rsp.current_lights_coeffs[i], applyLightingDir);
            }
            static const Light_t lookat_x = {{0, 0, 0}, 0, {0, 0, 0}, 0, {0, 127, 0}, 0};
            static const Light_t lookat_y = {{0, 0, 0}, 0, {0, 0, 0}, 0, {127, 0, 0}, 0};
            calculate_normal_dir(&lookat_x, rsp.current_lookat_coeffs[0], applyLightingDir);
            calculate_normal_dir(&lookat_y, rsp.current_lookat_coeffs[1], applyLightingDir);
            rsp.lights_changed = false;
        }
        const float g0r = sU8ToUnit[gLightingColor[0][0]], g0g = sU8ToUnit[gLightingColor[0][1]], g0b = sU8ToUnit[gLightingColor[0][2]];
        const Light_t *a = &rsp.current_lights[rsp.current_num_lights - 1];
        amb = xvv_set(sU8ToFloat[a->col[0]] * sU8ToUnit[gLightingColor[1][0]],
                      sU8ToFloat[a->col[1]] * sU8ToUnit[gLightingColor[1][1]],
                      sU8ToFloat[a->col[2]] * sU8ToUnit[gLightingColor[1][2]], 0.0f);
        n_lights = rsp.current_num_lights - 1;
        if (n_lights < 0) n_lights = 0;
        if (n_lights > MAX_LIGHTS) n_lights = MAX_LIGHTS;
        for (int i = 0; i < n_lights; i++) {
            const Light_t *l = &rsp.current_lights[i];
            lcol[i] = xvv_set(sU8ToFloat[l->col[0]] * g0r, sU8ToFloat[l->col[1]] * g0g, sU8ToFloat[l->col[2]] * g0b, 0.0f);
            lx[i] = xvv_splat(rsp.current_lights_coeffs[i][0] * (1.0f / 127.0f));
            ly[i] = xvv_splat(rsp.current_lights_coeffs[i][1] * (1.0f / 127.0f));
            lz[i] = xvv_splat(rsp.current_lights_coeffs[i][2] * (1.0f / 127.0f));
        }
    }

    // fog: z' = (z - sub) * mult + add; fog = z' / w * fog_mul * intensity + offset
    xvf fz_sub = zero, fz_mult = zero, fz_add = zero, f_mul = zero, f_off = zero;
    if (fog) {
        fz_sub = xvv_splat(sDepthZSub);
        fz_mult = xvv_splat(sDepthZMult);
        fz_add = xvv_splat(sDepthZAdd);
        f_mul = xvv_splat((float)rsp.fog_mul * gFogIntensity);
        f_off = xvv_splat((float)rsp.fog_offset);
    }

    struct XvCtx ctx;
    ctx.m0 = m0; ctx.m1 = m1; ctx.m2 = m2; ctx.m3 = m3; ctx.xadj = xadj; ctx.uvscale = uvscale;
    ctx.cn_scale = cn_scale; ctx.amb = amb;
    for (int i = 0; i < n_lights; i++) {
        ctx.lcol[i] = lcol[i]; ctx.lx[i] = lx[i]; ctx.ly[i] = ly[i]; ctx.lz[i] = lz[i];
    }
    ctx.fz_sub = fz_sub; ctx.fz_mult = fz_mult; ctx.fz_add = fz_add; ctx.f_mul = f_mul; ctx.f_off = f_off;
    ctx.n_lights = n_lights; ctx.lit = lit; ctx.fog = fog; ctx.scale_cn = scale_cn;

    struct GfxVertex *d = &rsp.loaded_vertices[dest_index];
    unsigned gt1 = 0;
    if (gt_on) {
        gt1 = xsdk_wk_tb();
        gXsdkGtTicks[XG_VTX_SETUP] += gt1 - gt0;
        gXsdkGtCount[XG_VTX_SETUP]++;
        gXsdkVtxSizes[n_vertices < 6 ? 0 : n_vertices < 16 ? 1 : n_vertices < 32 ? 2 : 3]++;
    }
    static unsigned sSampleSeq;
    if (xv2_check(&ctx, vertices, d, n_vertices)) {
        // x58: checking the paired loops against the reference (first batches only, all on this thread)
        if (gt_on) { gXsdkGtTicks[XG_VTX_OWN] += xsdk_wk_tb() - gt1; }
    } else if (gt_on && n_vertices >= 16 && (++sSampleSeq & 63) == 0) {
        // x59: is the loop waiting for memory? Run the batch twice: the second run finds its input in the cache.
        // (Running it twice gives the same result: the fog-off path keeps the fog byte the first run kept.)
        const unsigned s0 = xsdk_wk_tb();
        xv_loop(&ctx, vertices, d, n_vertices);
        const unsigned s1 = xsdk_wk_tb();
        xv_loop(&ctx, vertices, d, n_vertices);
        const unsigned s2 = xsdk_wk_tb();
        gXsdkGtTicks[XG_SAMPLE_COLD] += s1 - s0; gXsdkGtCount[XG_SAMPLE_COLD] += n_vertices;
        gXsdkGtTicks[XG_SAMPLE_WARM] += s2 - s1; gXsdkGtCount[XG_SAMPLE_WARM] += n_vertices;
        gXsdkGtTicks[XG_VTX_OWN] += s2 - gt1;
    } else if (sXvHelperActive && n_vertices >= XV_HELPER_MIN) {
        // second half to the helper, first half here, then wait for the helper
        const size_t h = (n_vertices + 1) / 2;
        sXvJob.c = &ctx;
        sXvJob.v = vertices + h;
        sXvJob.d = d + h;
        sXvJob.n = n_vertices - h;
        const uint32_t seq = sXvJobSeq + 1;
        __atomic_store_n(&sXvJobSeq, seq, __ATOMIC_RELEASE);
        xv_loop(&ctx, vertices, d, h);
        unsigned gt2 = 0;
        if (gt_on) { gt2 = xsdk_wk_tb(); gXsdkGtTicks[XG_VTX_OWN] += gt2 - gt1; }
        if (__atomic_load_n(&sXvDoneSeq, __ATOMIC_ACQUIRE) != seq) {
            XP_B(XP_VERTEX_WAIT);
            while (__atomic_load_n(&sXvDoneSeq, __ATOMIC_ACQUIRE) != seq) { }
            XP_E(XP_VERTEX_WAIT);
        }
        if (gt_on) { gXsdkGtTicks[XG_VTX_WAIT] += xsdk_wk_tb() - gt2; gXsdkGtCount[XG_VTX_WAIT]++; }
        gXsdkProfVtxHelper += n_vertices - h;
    } else {
        xv_loop(&ctx, vertices, d, n_vertices);
        if (gt_on) { gXsdkGtTicks[XG_VTX_OWN] += xsdk_wk_tb() - gt1; }
    }
    gXsdkProfVertices += n_vertices;
    gXsdkProfVtxFast += n_vertices;
    return true;
}

static uint32_t sXvCheckCalls, sXvCheckVerts, sXvCheckBad, sXvCheckClip, sXvCheckLogged;
static float sXvCheckPos;
static int sXvCheckUV, sXvCheckCol, sXvCheckFog;

static void xsdk_vmx_check_report(void) {
    xsdk_log_write("vertex VMX check: %u calls, %u vertices; largest differences from the plain code: position %g "
                   "(relative), u/v %d, colour %d, fog %d; clip flags differing %u, vertices off %u: %s",
                   (unsigned)sXvCheckCalls, (unsigned)sXvCheckVerts, sXvCheckPos, sXvCheckUV, sXvCheckCol, sXvCheckFog,
                   (unsigned)sXvCheckClip, (unsigned)sXvCheckBad, sXvCheckBad ? "CHECK" : "ok");
}

static int xv_absdiff(int a, int b) {
    return a > b ? a - b : b - a;
}

// returns true when the vector path handled the call
static bool xsdk_vmx_vertices(size_t n_vertices, size_t dest_index, const Vtx *vertices, bool luaVertexColor) {
    static struct GfxVertex ref[MAX_VERTICES + 4];
    if (sXvCheckCalls >= XV_CHECK_CALLS) {
        return xsdk_vmx_vertices_run(n_vertices, dest_index, vertices, luaVertexColor);
    }
    if (!vertices || dest_index + n_vertices > MAX_VERTICES + 4) {
        return false;
    }
    // plain first (keeping the slots as they were, for the fog byte), then the vector path, then compare
    struct GfxVertex before[MAX_VERTICES + 4];
    memcpy(before, &rsp.loaded_vertices[dest_index], n_vertices * sizeof(struct GfxVertex));
    const uint8_t lights_changed = rsp.lights_changed;
    const unsigned int counted = gXsdkProfVertices;
    gfx_sp_vertex_timed(n_vertices, dest_index, vertices, luaVertexColor);
    memcpy(ref, &rsp.loaded_vertices[dest_index], n_vertices * sizeof(struct GfxVertex));
    memcpy(&rsp.loaded_vertices[dest_index], before, n_vertices * sizeof(struct GfxVertex));
    gXsdkProfVertices = counted;
    rsp.lights_changed = lights_changed;
    if (!xsdk_vmx_vertices_run(n_vertices, dest_index, vertices, luaVertexColor)) {
        // not for the vector path: keep the plain result
        memcpy(&rsp.loaded_vertices[dest_index], ref, n_vertices * sizeof(struct GfxVertex));
        gXsdkProfVertices = counted + n_vertices;
        return true;
    }
    sXvCheckCalls++;
    for (size_t i = 0; i < n_vertices; i++) {
        const struct GfxVertex *a = &ref[i], *b = &rsp.loaded_vertices[dest_index + i];
        const float pa[4] = {a->x, a->y, a->z, a->w}, pb[4] = {b->x, b->y, b->z, b->w};
        float pd = 0;
        for (int k = 0; k < 4; k++) {
            float m = fabsf(pa[k]) > 1.0f ? fabsf(pa[k]) : 1.0f;
            float e = fabsf(pa[k] - pb[k]) / m;
            if (!(e <= pd)) pd = e;  // NaN counts
        }
        const int uvd = xv_absdiff((int)a->u, (int)b->u) > xv_absdiff((int)a->v, (int)b->v)
                      ? xv_absdiff((int)a->u, (int)b->u) : xv_absdiff((int)a->v, (int)b->v);
        int cd = xv_absdiff(a->color.r, b->color.r);
        if (xv_absdiff(a->color.g, b->color.g) > cd) cd = xv_absdiff(a->color.g, b->color.g);
        if (xv_absdiff(a->color.b, b->color.b) > cd) cd = xv_absdiff(a->color.b, b->color.b);
        if (xv_absdiff(a->color.a, b->color.a) > cd) cd = xv_absdiff(a->color.a, b->color.a);
        const int fd = xv_absdiff(a->fog_z, b->fog_z);
        sXvCheckVerts++;
        if (!(pd <= sXvCheckPos)) sXvCheckPos = pd;
        if (uvd > sXvCheckUV) sXvCheckUV = uvd;
        if (cd > sXvCheckCol) sXvCheckCol = cd;
        if (fd > sXvCheckFog) sXvCheckFog = fd;
        if (a->clip_rej != b->clip_rej) sXvCheckClip++;
        if (!(pd <= 1e-3f) || uvd > 1 || cd > 2 || fd > 2) {
            sXvCheckBad++;
            if (sXvCheckLogged < 6) {
                sXvCheckLogged++;
                xsdk_log_write("vertex VMX check: vertex %u of %u (geometry 0x%08x): plain %g %g %g %g uv %g %g "
                               "rgba %u %u %u %u fog %u clip %u; vector %g %g %g %g uv %g %g rgba %u %u %u %u fog %u clip %u",
                               (unsigned)i, (unsigned)n_vertices, (unsigned)rsp.geometry_mode,
                               a->x, a->y, a->z, a->w, a->u, a->v, a->color.r, a->color.g, a->color.b, a->color.a,
                               a->fog_z, a->clip_rej, b->x, b->y, b->z, b->w, b->u, b->v, b->color.r, b->color.g,
                               b->color.b, b->color.a, b->fog_z, b->clip_rej);
            }
        }
    }
    if (sXvCheckCalls == XV_CHECK_CALLS) {
        xsdk_vmx_check_report();
    }
    return true;
}
