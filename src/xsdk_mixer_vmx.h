// Sound mixer stages on the 360's vector unit (VMX), included into src/pc/mixer.c (needs its rspa and
// resample_table). The plain C stages are slow on the 360's CPU: the pitch stage is mostly `lha` (16-bit signed
// loads, microcoded), and the volume stage calls libgcc for every 64-bit multiply.
//
// Only VMX float maths is used (vmaddfp, vrfin/vrfim, vctsxs, vpkswss, permutes): the 360's VMX is sure to have
// those. Results can differ from the plain code by a unit or two in the last place, as upstream's SSE and NEON
// versions do. A self-test at the first mixer call runs both versions on the same data and logs the largest
// difference; if a stage is far off, the plain code is used for everything.
//
// The volume stage (env mixer) keeps its state as floats (like upstream's SSE version), so it is never mixed with
// the plain version: which one runs is decided once, before the first call.
#include <altivec.h>
#include "xsdk_vsplat.h"   // x60: vec_splat without the stack trip
#include <stdint.h>
#include "xsdk/log.h"

typedef __vector float xvf;
typedef __vector signed int xvsi;
typedef __vector unsigned int xvui;
typedef __vector signed short xvss;
typedef __vector unsigned char xvuc;

#define XV_ALIGN __attribute__((aligned(16)))
#define XV_NEG0 ((xvf){-0.0f, -0.0f, -0.0f, -0.0f})

static bool sXsdkVmxReady;   // self-test done
static bool sXsdkVmxOn;      // use the VMX stages

static void OPTIMIZE_O3 aADPCMdecImpl_timed(uint8_t flags, ADPCM_STATE state);
static void OPTIMIZE_O3 aResampleImpl_timed(uint8_t flags, uint16_t pitch, RESAMPLE_STATE state);
static void OPTIMIZE_O3 aEnvMixerImpl_timed(uint8_t flags, ENVMIX_STATE state);

static inline xvss xv_loadu_s16(const int16_t *p) {
    return vec_perm(vec_ld(0, p), vec_ld(15, p), vec_lvsl(0, p));
}

static inline xvuc xv_loadu_u8(const uint8_t *p) {
    return vec_perm(vec_ld(0, p), vec_ld(15, p), vec_lvsl(0, p));
}

static inline void xv_storeu_s16(xvss v, int16_t *p) {
    if (((uintptr_t)p & 15) == 0) {
        vec_st(v, 0, p);
        return;
    }
    xvuc align = vec_lvsr(0, p);
    xvss msq = vec_ld(0, p);
    xvss lsq = vec_ld(15, p);
    xvuc mask = vec_perm(vec_splat_u8(0), (xvuc)vec_splat_s8(-1), align);
    v = vec_perm(v, v, align);
    msq = vec_sel(msq, v, (__vector unsigned short)mask);
    lsq = vec_sel(v, lsq, (__vector unsigned short)mask);
    vec_st(lsq, 15, p);
    vec_st(msq, 0, p);
}

static inline xvf xv_splat_f(float f) {
    union { float f[4]; xvf v; } u XV_ALIGN;
    u.f[0] = f;
    return vec_splat(u.v, 0);
}

// float -> int16 with saturation, rounded to nearest
static inline xvss xv_pack_round(xvf hi, xvf lo) {
    return vec_packs(vec_cts(vec_round(hi), 0), vec_cts(vec_round(lo), 0));
}

/////////////////////////////////////////////////////////////////////////////// volume (env mixer)

static void xsdk_vmx_envmix(uint8_t flags, ENVMIX_STATE state) {
    int16_t *in = rspa.buf.as_s16 + rspa.in / sizeof(int16_t);
    int16_t *dry[2] = {rspa.buf.as_s16 + rspa.out / sizeof(int16_t), rspa.buf.as_s16 + rspa.dry_right / sizeof(int16_t)};
    int16_t *wet[2] = {rspa.buf.as_s16 + rspa.wet_left / sizeof(int16_t), rspa.buf.as_s16 + rspa.wet_right / sizeof(int16_t)};
    int nbytes = ROUND_UP_16(rspa.nbytes);
    float vols_mem[2][8] XV_ALIGN;
    xvf vols[2][2], target[2], rate[2], gain_dry, gain_wet;
    bool increasing[2];
    float rate_float[2];
    int16_t target_s[2], vol_dry, vol_wet;
    int c;

    if (flags & A_INIT) {
        for (c = 0; c < 2; c++) {
            float vol_init = rspa.vol[c];
            float step_diff;
            int i;
            rate_float[c] = (float)rspa.rate[c] * (1.0f / 65536.0f);
            step_diff = vol_init * (rate_float[c] - 1.0f);
            for (i = 0; i < 8; i++) {
                vols_mem[c][i] = vol_init + step_diff * (float)(i + 1) * (1.0f / 8.0f);
            }
            target_s[c] = rspa.target[c];
        }
        vol_dry = rspa.vol_dry;
        vol_wet = rspa.vol_wet;
        memcpy(state + 32, &rate_float[0], 4);
        memcpy(state + 34, &rate_float[1], 4);
        state[36] = target_s[0];
        state[37] = target_s[1];
        state[38] = vol_dry;
        state[39] = vol_wet;
    } else {
        memcpy(vols_mem, state, 64);
        memcpy(&rate_float[0], state + 32, 4);
        memcpy(&rate_float[1], state + 34, 4);
        target_s[0] = state[36];
        target_s[1] = state[37];
        vol_dry = state[38];
        vol_wet = state[39];
    }
    for (c = 0; c < 2; c++) {
        vols[c][0] = vec_ld(0, vols_mem[c]);
        vols[c][1] = vec_ld(16, vols_mem[c]);
        increasing[c] = rate_float[c] >= 1.0f;
        target[c] = xv_splat_f(target_s[c]);
        rate[c] = xv_splat_f(rate_float[c]);
    }
    // in * round(vol * vol_dry / 32768) / 32768, with in already scaled by 1/32768
    gain_dry = xv_splat_f(vol_dry * (1.0f / 32768.0f));
    gain_wet = xv_splat_f(vol_wet * (1.0f / 32768.0f));

    do {
        xvss in_s = xv_loadu_s16(in);
        xvf in_hi = vec_ctf(vec_unpackh(in_s), 15);
        xvf in_lo = vec_ctf(vec_unpackl(in_s), 15);
        in += 8;
        for (c = 0; c < 2; c++) {
            xvf g_hi, g_lo;
            xvss d;
            if (increasing[c]) {
                vols[c][0] = vec_min(vols[c][0], target[c]);
                vols[c][1] = vec_min(vols[c][1], target[c]);
            } else {
                vols[c][0] = vec_max(vols[c][0], target[c]);
                vols[c][1] = vec_max(vols[c][1], target[c]);
            }

            g_hi = vec_madd(vols[c][0], gain_dry, XV_NEG0);
            g_lo = vec_madd(vols[c][1], gain_dry, XV_NEG0);
            d = xv_loadu_s16(dry[c]);
            xv_storeu_s16(xv_pack_round(vec_madd(in_hi, g_hi, vec_ctf(vec_unpackh(d), 0)),
                                        vec_madd(in_lo, g_lo, vec_ctf(vec_unpackl(d), 0))), dry[c]);
            dry[c] += 8;

            if (flags & A_AUX) {
                g_hi = vec_madd(vols[c][0], gain_wet, XV_NEG0);
                g_lo = vec_madd(vols[c][1], gain_wet, XV_NEG0);
                d = xv_loadu_s16(wet[c]);
                xv_storeu_s16(xv_pack_round(vec_madd(in_hi, g_hi, vec_ctf(vec_unpackh(d), 0)),
                                            vec_madd(in_lo, g_lo, vec_ctf(vec_unpackl(d), 0))), wet[c]);
                wet[c] += 8;
            }

            vols[c][0] = vec_madd(vols[c][0], rate[c], XV_NEG0);
            vols[c][1] = vec_madd(vols[c][1], rate[c], XV_NEG0);
        }
        nbytes -= 8 * sizeof(int16_t);
    } while (nbytes > 0);

    for (c = 0; c < 2; c++) {
        vec_st(vols[c][0], 0, vols_mem[c]);
        vec_st(vols[c][1], 16, vols_mem[c]);
    }
    memcpy(state, vols_mem, 64);
}

/////////////////////////////////////////////////////////////////////////////// pitch (resample)

#define XV_RS_MAX_IN 2600
static float sXvResampleIn[4][XV_RS_MAX_IN + 16] XV_ALIGN;  // the input as floats, copy j starting j samples on
static xvf sXvResampleTable[64];                            // resample_table / 32768
static int16_t sXvResampleOut[1264] XV_ALIGN;

static bool xsdk_vmx_resample(uint8_t flags, uint16_t pitch, RESAMPLE_STATE state) {
    int16_t tmp[16];
    int16_t *in_initial = rspa.buf.as_s16 + rspa.in / sizeof(int16_t);
    int16_t *in = in_initial;
    int16_t *out = rspa.buf.as_s16 + rspa.out / sizeof(int16_t);
    int nbytes = ROUND_UP_16(rspa.nbytes);
    int n_out = nbytes / (int)sizeof(int16_t);
    uint32_t step = (uint32_t)pitch << 1;
    uint32_t acc, end_acc;
    int n_in, i, o;

    if (n_out <= 0 || n_out > (int)(sizeof(sXvResampleOut) / sizeof(int16_t))) {
        return false;
    }
    if (flags & A_INIT) {
        memset(tmp, 0, 5 * sizeof(int16_t));
    } else {
        memcpy(tmp, state, 16 * sizeof(int16_t));
    }
    acc = (uint16_t)tmp[4];
    end_acc = acc + (uint32_t)n_out * step;
    n_in = (int)(end_acc >> 16) + 4;
    if (n_in > XV_RS_MAX_IN) {
        return false;
    }
    if (flags & 2) {
        memcpy(in - 8, tmp + 8, 8 * sizeof(int16_t));
        in -= tmp[5] / sizeof(int16_t);
    }
    in -= 4;
    memcpy(in, tmp, 4 * sizeof(int16_t));

    // input samples to floats (scaled 1/32768), four copies so that any 4 samples in a row are one aligned load
    for (i = 0; i < n_in + 4; i += 8) {
        xvss s = xv_loadu_s16(in + i);
        xvf hi = vec_ctf(vec_unpackh(s), 15);
        xvf lo = vec_ctf(vec_unpackl(s), 15);
        vec_st(hi, 0, &sXvResampleIn[0][i]);
        vec_st(lo, 16, &sXvResampleIn[0][i]);
    }
    for (i = 0; i < n_in; i += 4) {
        xvf a = vec_ld(0, &sXvResampleIn[0][i]);
        xvf b = vec_ld(16, &sXvResampleIn[0][i]);
        vec_st(vec_sld(a, b, 4), 0, &sXvResampleIn[1][i]);
        vec_st(vec_sld(a, b, 8), 0, &sXvResampleIn[2][i]);
        vec_st(vec_sld(a, b, 12), 0, &sXvResampleIn[3][i]);
    }

    for (o = 0; o < n_out; o += 8) {
        xvf sums[2];
        int h;
        for (h = 0; h < 2; h++) {
            xvf p[4];
            int k;
            for (k = 0; k < 4; k++) {
                uint32_t pos = acc >> 16;
                const float *src = &sXvResampleIn[pos & 3][pos & ~3u];
                p[k] = vec_madd(vec_ld(0, src), sXvResampleTable[(acc & 0xffff) >> 10], XV_NEG0);
                acc += step;
            }
            {
                xvf a = vec_mergeh(p[0], p[2]);
                xvf b = vec_mergel(p[0], p[2]);
                xvf c = vec_mergeh(p[1], p[3]);
                xvf d = vec_mergel(p[1], p[3]);
                xvf s1 = vec_add(a, b);
                xvf s2 = vec_add(c, d);
                sums[h] = vec_add(vec_mergeh(s1, s2), vec_mergel(s1, s2));
            }
        }
        // back to 16-bit: * 32768, rounded, saturated
        {
            xvf scale = (xvf){32768.0f, 32768.0f, 32768.0f, 32768.0f};
            vec_st(xv_pack_round(vec_madd(sums[0], scale, XV_NEG0), vec_madd(sums[1], scale, XV_NEG0)), 0,
                   &sXvResampleOut[o]);
        }
    }
    memcpy(out, sXvResampleOut, n_out * sizeof(int16_t));

    in += acc >> 16;
    state[4] = (int16_t)(acc & 0xffff);
    memcpy(state, in, 4 * sizeof(int16_t));
    i = (in - in_initial + 4) & 7;
    in -= i;
    if (i != 0) {
        i = -8 - i;
    }
    state[5] = i;
    memcpy(state + 8, in, 8 * sizeof(int16_t));
    return true;
}

/////////////////////////////////////////////////////////////////////////////// sample decoding (ADPCM)

static int16_t sXvAdpcmOut[1280] XV_ALIGN;
static xvf sXvPow2[16];

// bytes of a frame's data to 32-bit words with the byte at the top: samples 0-3, 4-7, 8-11, 12-15
static const xvuc sXvNibblePerm[4] = {
    {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 1, 1, 1, 1},
    {2, 2, 2, 2, 2, 2, 2, 2, 3, 3, 3, 3, 3, 3, 3, 3},
    {4, 4, 4, 4, 4, 4, 4, 4, 5, 5, 5, 5, 5, 5, 5, 5},
    {6, 6, 6, 6, 6, 6, 6, 6, 7, 7, 7, 7, 7, 7, 7, 7},
};

struct XvAdpcmTable {
    xvf col[8][2];   // what input k adds to outputs 0-3 and 4-7, / 2048
    xvf prev2[2];    // tbl[0] / 2048
    xvf prev1[2];    // tbl[1] / 2048
};

static void xv_adpcm_table(struct XvAdpcmTable *t, int16_t (*tbl)[8]) {
    xvss t0 = xv_loadu_s16(tbl[0]);
    xvss t1 = xv_loadu_s16(tbl[1]);
    // {2048, t1[0], ..., t1[6]}: input k adds row[j - k] to output j >= k
    xvss row = vec_sld((xvss){0, 0, 0, 0, 0, 0, 0, 2048}, t1, 14);
    xvss zero = vec_splat_s16(0);
    t->prev2[0] = vec_ctf(vec_unpackh(t0), 11);
    t->prev2[1] = vec_ctf(vec_unpackl(t0), 11);
    t->prev1[0] = vec_ctf(vec_unpackh(t1), 11);
    t->prev1[1] = vec_ctf(vec_unpackl(t1), 11);
    t->col[0][0] = vec_ctf(vec_unpackh(row), 11);
    t->col[0][1] = vec_ctf(vec_unpackl(row), 11);
#define XV_COL(K) { xvss r = vec_sld(zero, row, 16 - 2 * (K)); \
        t->col[K][0] = vec_ctf(vec_unpackh(r), 11); t->col[K][1] = vec_ctf(vec_unpackl(r), 11); }
    XV_COL(1) XV_COL(2) XV_COL(3) XV_COL(4) XV_COL(5) XV_COL(6) XV_COL(7)
#undef XV_COL
}

static bool xsdk_vmx_adpcm(uint8_t flags, ADPCM_STATE state) {
    static struct XvAdpcmTable tables[8] XV_ALIGN;
    uint8_t *in = rspa.buf.as_u8 + rspa.in;
    int16_t *out = rspa.buf.as_s16 + rspa.out / sizeof(int16_t);
    int nbytes = ROUND_UP_32(rspa.nbytes);
    int n_out = nbytes / (int)sizeof(int16_t);
    unsigned made = 0;
    int16_t *dst = sXvAdpcmOut;
    xvf p1, p2;
    const xvui shifts = {0, 4, 0, 4};
    const xvui by28 = {28, 28, 28, 28};
    const xvf lo_limit = {-32768.0f, -32768.0f, -32768.0f, -32768.0f};
    const xvf hi_limit = {32767.0f, 32767.0f, 32767.0f, 32767.0f};

    if (n_out > (int)(sizeof(sXvAdpcmOut) / sizeof(int16_t))) {
        return false;
    }
    if (flags & A_INIT) {
        memset(out, 0, 16 * sizeof(int16_t));
    } else if (flags & A_LOOP) {
        memcpy(out, rspa.adpcm_loop_state, 16 * sizeof(int16_t));
    } else {
        memcpy(out, state, 16 * sizeof(int16_t));
    }
    p1 = xv_splat_f(out[15]);
    p2 = xv_splat_f(out[14]);
    out += 16;

    while (nbytes > 0) {
        int shift = *in >> 4;
        int table_index = *in++ & 0xf;
        struct XvAdpcmTable *t;
        xvuc data = xv_loadu_u8(in);
        xvf scale = sXvPow2[shift & 15];
        int g;
        table_index &= 7;
        t = &tables[table_index];
        if (!(made & (1u << table_index))) {
            xv_adpcm_table(t, rspa.adpcm_table[table_index]);
            made |= 1u << table_index;
        }
        in += 8;
        for (g = 0; g < 2; g++) {
            // the 8 residuals of this group, as floats << shift
            xvsi wa = (xvsi)vec_perm(data, data, sXvNibblePerm[2 * g]);
            xvsi wb = (xvsi)vec_perm(data, data, sXvNibblePerm[2 * g + 1]);
            xvf ia = vec_madd(vec_ctf(vec_sra(vec_sl(wa, shifts), by28), 0), scale, XV_NEG0);
            xvf ib = vec_madd(vec_ctf(vec_sra(vec_sl(wb, shifts), by28), 0), scale, XV_NEG0);
            xvf s;
            // outputs 0-3 depend on inputs 0-3, outputs 4-7 on all eight
            xvf lo0, lo1, hi0, hi1, lo, hi;
            s = vec_splat(ia, 0);
            lo0 = vec_madd(s, t->col[0][0], XV_NEG0);
            hi0 = vec_madd(s, t->col[0][1], XV_NEG0);
            s = vec_splat(ia, 1);
            lo1 = vec_madd(s, t->col[1][0], XV_NEG0);
            hi1 = vec_madd(s, t->col[1][1], XV_NEG0);
            s = vec_splat(ia, 2);
            lo0 = vec_madd(s, t->col[2][0], lo0);
            hi0 = vec_madd(s, t->col[2][1], hi0);
            s = vec_splat(ia, 3);
            lo1 = vec_madd(s, t->col[3][0], lo1);
            hi1 = vec_madd(s, t->col[3][1], hi1);
            s = vec_splat(ib, 0);
            hi0 = vec_madd(s, t->col[4][1], hi0);
            s = vec_splat(ib, 1);
            hi1 = vec_madd(s, t->col[5][1], hi1);
            s = vec_splat(ib, 2);
            hi0 = vec_madd(s, t->col[6][1], hi0);
            s = vec_splat(ib, 3);
            hi1 = vec_madd(s, t->col[7][1], hi1);
            lo = vec_add(lo0, lo1);
            hi = vec_add(hi0, hi1);
            // the previous two outputs (the feedback)
            lo = vec_madd(p2, t->prev2[0], lo);
            hi = vec_madd(p2, t->prev2[1], hi);
            lo = vec_madd(p1, t->prev1[0], lo);
            hi = vec_madd(p1, t->prev1[1], hi);
            // >> 11 (floor) and clamp to 16 bits, in floats
            lo = vec_max(vec_min(vec_floor(lo), hi_limit), lo_limit);
            hi = vec_max(vec_min(vec_floor(hi), hi_limit), lo_limit);
            vec_st(vec_packs(vec_cts(lo, 0), vec_cts(hi, 0)), 0, dst);
            dst += 8;
            p1 = vec_splat(hi, 3);
            p2 = vec_splat(hi, 2);
        }
        nbytes -= 16 * sizeof(int16_t);
    }
    memcpy(out, sXvAdpcmOut, (size_t)(dst - sXvAdpcmOut) * sizeof(int16_t));
    out += dst - sXvAdpcmOut;
    memcpy(state, out - 16, 16 * sizeof(int16_t));
    return true;
}

/////////////////////////////////////////////////////////////////////////////// self-test

static uint32_t sXvRand = 12345;
static uint32_t xv_rand(void) {
    sXvRand = sXvRand * 1103515245u + 12345u;
    return sXvRand >> 8;
}

static int xv_maxdiff(const int16_t *a, const int16_t *b, int n) {
    int m = 0, i;
    for (i = 0; i < n; i++) {
        int d = a[i] - b[i];
        if (d < 0) d = -d;
        if (d > m) m = d;
    }
    return m;
}

// a stable 2-pole predictor as the codec builds it: row 0 = response to prev2, row 1 to prev1, in Q11
static void xv_make_book(int16_t (*tbl)[8], float c1, float c2) {
    int r, j;
    for (r = 0; r < 2; r++) {
        float y2 = (r == 0), y1 = (r == 1);
        for (j = 0; j < 8; j++) {
            float y = c1 * y1 + c2 * y2;
            float q = y * 2048.0f;
            tbl[r][j] = (int16_t)(q < 0 ? q - 0.5f : q + 0.5f);
            y2 = y1;
            y1 = y;
        }
    }
}

static void xsdk_vmx_selftest(void) {
    static uint8_t saved[sizeof(rspa)];
    static int16_t ref[1300], got[1300];
    int16_t st_ref[40], st_got[40];
    int worst_adpcm = 0, worst_resample = 0, worst_env = 0, round, i;
    int n;

    memcpy(saved, &rspa, sizeof(rspa));
    for (i = 0; i < 16; i++) {
        sXvPow2[i] = xv_splat_f((float)(1 << i));
    }
    for (i = 0; i < 64; i++) {
        sXvResampleTable[i] = (xvf){resample_table[i][0] / 32768.0f, resample_table[i][1] / 32768.0f,
                                    resample_table[i][2] / 32768.0f, resample_table[i][3] / 32768.0f};
    }

    for (round = 0; round < 24; round++) {
        uint8_t flags = (round % 3 == 0) ? A_INIT : 0;
        // ADPCM: 8 books, frames of random data (shift 0-12)
        for (i = 0; i < 8; i++) {
            float c1 = ((int)(xv_rand() % 3400) - 1700) / 1000.0f;
            float c2 = -((int)(xv_rand() % 900)) / 1000.0f;
            if (c1 > 1.0f - c2 - 0.05f) c1 = 1.0f - c2 - 0.05f;
            if (c1 < -(1.0f - c2 - 0.05f)) c1 = -(1.0f - c2 - 0.05f);
            xv_make_book(rspa.adpcm_table[i], c1, c2);
        }
        rspa.in = 0x10 + (round & 7) * 2 + 1;  // odd on purpose: frames are 9 bytes
        rspa.out = 0x200 + (round & 3) * 2;
        rspa.nbytes = 0x100 + (round & 3) * 0x20;
        for (i = 0; i < 0x1c0; i++) {
            rspa.buf.as_u8[rspa.in + i] = (i % 9 == 0) ? (uint8_t)(((xv_rand() % 13) << 4) | (xv_rand() & 7))
                                                       : (uint8_t)xv_rand();
        }
        for (i = 0; i < 16; i++) st_ref[i] = st_got[i] = (int16_t)(xv_rand() & 0x3fff) - 0x2000;
        n = 16 + ROUND_UP_32(rspa.nbytes) / 2;
        aADPCMdecImpl_timed(flags, st_ref);
        memcpy(ref, rspa.buf.as_s16 + rspa.out / 2, n * 2);
        xsdk_vmx_adpcm(flags, st_got);
        memcpy(got, rspa.buf.as_s16 + rspa.out / 2, n * 2);
        i = xv_maxdiff(ref, got, n);
        if (xv_maxdiff(st_ref, st_got, 16) > i) i = xv_maxdiff(st_ref, st_got, 16);
        if (i > worst_adpcm) worst_adpcm = i;

        // resample: random pitch 0.25x-2x, then a second call carrying the state on (flags 2: A_LOOP's bit)
        {
            uint16_t pitch = (uint16_t)(0x2000 + xv_rand() % 0xe000);
            int call;
            for (i = 0; i < 1256; i++) rspa.buf.as_s16[i] = (int16_t)xv_rand();
            memset(st_ref, 0, sizeof(st_ref));
            memset(st_got, 0, sizeof(st_got));
            for (call = 0; call < 2; call++) {
                uint8_t f = call == 0 ? A_INIT : 2;
                static int16_t keep[1256];
                rspa.in = 0x400 + (round & 7) * 2;
                rspa.out = 0x40 + (round & 3) * 2;
                rspa.nbytes = 0xb8 + (round & 1) * 0x40;
                memcpy(keep, rspa.buf.as_s16, sizeof(keep));
                aResampleImpl_timed(f, pitch, st_ref);
                memcpy(ref, rspa.buf.as_s16 + rspa.out / 2, ROUND_UP_16(rspa.nbytes));
                memcpy(rspa.buf.as_s16, keep, sizeof(keep));
                xsdk_vmx_resample(f, pitch, st_got);
                memcpy(got, rspa.buf.as_s16 + rspa.out / 2, ROUND_UP_16(rspa.nbytes));
                i = xv_maxdiff(ref, got, ROUND_UP_16(rspa.nbytes) / 2);
                if (i > worst_resample) worst_resample = i;
                if (st_ref[4] != st_got[4] || st_ref[5] != st_got[5]) worst_resample = 99999;
            }
        }

        // env mixer: A_INIT then two more calls, volume going up or down, with and without the wet output
        {
            int call;
            uint8_t aux = (round & 1) ? A_AUX : 0;
            static int16_t keep[1256];
            rspa.vol[0] = (int16_t)(xv_rand() & 0x7fff);
            // the same start volume both sides: the plain code ramps the right side from the left's volume
            // (rspa.vol[0] in both step_diff lines), where upstream's SSE and NEON versions and this one use each
            // side's own
            rspa.vol[1] = rspa.vol[0];
            rspa.target[0] = (int16_t)(xv_rand() & 0x7fff);
            rspa.target[1] = (int16_t)(xv_rand() & 0x7fff);
            rspa.rate[0] = (int32_t)(0x10000 + (int32_t)(xv_rand() % 0x1000) - 0x800);
            rspa.rate[1] = (round & 2) ? 0x10000 : (int32_t)(0x10000 + (int32_t)(xv_rand() % 0x1000) - 0x800);
            rspa.vol_dry = (int16_t)(xv_rand() & 0x7fff);
            rspa.vol_wet = (int16_t)(xv_rand() & 0x7fff);
            rspa.in = 0x20;
            rspa.out = 0x200;
            rspa.dry_right = 0x400;
            rspa.wet_left = 0x600;
            rspa.wet_right = 0x800;
            rspa.nbytes = 0xb8 + (round & 1) * 0x40;
            for (i = 0; i < 1256; i++) rspa.buf.as_s16[i] = (int16_t)xv_rand() / 4;
            for (call = 0; call < 3; call++) {
                uint8_t f = (call == 0 ? A_INIT : 0) | aux;
                int len = ROUND_UP_16(rspa.nbytes) / 2;
                int bufs[4] = {0x200, 0x400, 0x600, 0x800};
                int b;
                memcpy(keep, rspa.buf.as_s16, sizeof(keep));
                aEnvMixerImpl_timed(f, st_ref);
                for (b = 0; b < 4; b++) memcpy(ref + b * len, rspa.buf.as_s16 + bufs[b] / 2, len * 2);
                memcpy(rspa.buf.as_s16, keep, sizeof(keep));
                xsdk_vmx_envmix(f, st_got);
                for (b = 0; b < 4; b++) memcpy(got + b * len, rspa.buf.as_s16 + bufs[b] / 2, len * 2);
                i = xv_maxdiff(ref, got, 4 * len);
                if (i > worst_env) worst_env = i;
                // carry on from the plain version's output, so both continue from the same buffers
                for (b = 0; b < 4; b++) memcpy(rspa.buf.as_s16 + bufs[b] / 2, ref + b * len, len * 2);
            }
        }
    }

    memcpy(&rspa, saved, sizeof(rspa));
    sXsdkVmxOn = worst_adpcm <= 8 && worst_resample <= 4 && worst_env <= 8;
    xsdk_log_write("mixer: VMX self-test, largest difference from the plain code: adpcm %d, resample %d, env %d: %s",
                   worst_adpcm, worst_resample, worst_env, sXsdkVmxOn ? "VMX mixer on" : "plain mixer kept");
    sXsdkVmxReady = true;
}

static inline bool xsdk_vmx_on(void) {
    if (!sXsdkVmxReady) {
        xsdk_vmx_selftest();
    }
    return sXsdkVmxOn;
}
