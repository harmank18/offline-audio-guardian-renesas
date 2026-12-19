#include <math.h>
#include <stdint.h>
#include <string.h>

// round half to even like numpy, without needing lrintf (microlib)
static int32_t round_even(float x)
{
    volatile float r = x + 12582912.0f;
    return (int32_t)(r - 12582912.0f);
}
#include "kws_net.h"
#include "kws_weights.h"

const char *const kws_labels[KWS_CLASSES] = {
    "_silence_", "_unknown_", "yes", "no", "up", "down",
    "left", "right", "on", "off", "stop", "go"
};

#define OH   25
#define OW   5
#define CH   64
#define ACT_SIZE (OH * OW * CH)

// only 40 KB of ram on the RA6E2, so the fft scratch for the mfcc lives in the
// net's activation buffers. the two never run at the same time
static union {
    struct { int8_t a[ACT_SIZE]; int8_t b[ACT_SIZE]; } net;
    float fft[2][1024];
} scratch __attribute__((aligned(8)));

#define buf_a (scratch.net.a)
#define buf_b (scratch.net.b)

float *kws_scratch_re(void) { return scratch.fft[0]; }
float *kws_scratch_im(void) { return scratch.fft[1]; }

// fixed point helpers, same as tflite's reference kernels so the output is bit exact
static int32_t sat_rdh_mul(int32_t a, int32_t b)
{
    int64_t ab;
    int32_t nudge;
    if (a == b && a == INT32_MIN) return INT32_MAX;
    ab = (int64_t)a * (int64_t)b;
    nudge = ab >= 0 ? (1 << 30) : (1 - (1 << 30));
    return (int32_t)((ab + nudge) / (1LL << 31));
}

static int32_t rdiv_pot(int32_t x, int exponent)
{
    int32_t mask, remainder, threshold;
    if (exponent == 0) return x;
    mask = (int32_t)((1LL << exponent) - 1);
    remainder = x & mask;
    threshold = (mask >> 1) + ((x < 0) ? 1 : 0);
    return (x >> exponent) + ((remainder > threshold) ? 1 : 0);
}

// tflite's FC layer rounds in one step, the convs round twice (mbqm below).
// had to match this to get identical logits
static int32_t mbqm_single(int32_t x, int32_t mult, int shift)
{
    int total = 31 - shift;
    return (int32_t)(((int64_t)x * mult + (1LL << (total - 1))) >> total);
}

static int32_t mbqm(int32_t x, int32_t mult, int shift)
{
    int left  = shift > 0 ? shift : 0;
    int right = shift > 0 ? 0 : -shift;
    return rdiv_pot(sat_rdh_mul(x * (1 << left), mult), right);
}

static int8_t requant(int32_t acc, int32_t mult, int shift, int32_t zp, int32_t lo, int32_t hi)
{
    acc = mbqm(acc, mult, shift) + zp;
    if (acc < lo) acc = lo;
    if (acc > hi) acc = hi;
    return (int8_t)acc;
}

// ---- fast kernels ----
// same integer maths as before (bit exact), just reordered:
//  - activations here always have zp -128, so (x - zp) = x ^ 0x80 read as uint8
//  - 4 MACs per pair of SMLADs on the M33 DSP extension, weights read 32 bits at a time
#if defined(__ARM_FEATURE_SIMD32) && !defined(KWS_NET_PORTABLE)
#include <arm_acle.h>
#define KWS_SIMD 1
#define SXTB16(x)        __sxtb16(x)
#define UXTB16(x)        __uxtb16(x)
#define SMLAD(a, b, acc) __smlad((a), (b), (acc))
#elif defined(KWS_NET_EMULATE_SIMD)       // host test only: same semantics as the ACLE intrinsics
#define KWS_SIMD 1
static int32_t SXTB16(int32_t x)
{
    uint32_t u = (uint32_t)x;
    return (int32_t)(((uint32_t)(uint16_t)(int16_t)(int8_t)(u & 0xffu)) |
                     ((uint32_t)(uint16_t)(int16_t)(int8_t)((u >> 16) & 0xffu) << 16));
}
static int32_t UXTB16(int32_t x) { return (int32_t)((uint32_t)x & 0x00ff00ffu); }
static int32_t SMLAD(int32_t a, int32_t b, int32_t acc)
{
    uint32_t ua = (uint32_t)a, ub = (uint32_t)b;
    return acc + (int16_t)(ua & 0xffffu) * (int16_t)(ub & 0xffffu)
               + (int16_t)(ua >> 16) * (int16_t)(ub >> 16);
}
#endif

static inline int32_t ld32(const int8_t *p) { int32_t v; memcpy(&v, p, 4); return v; }
static inline int32_t ror8(int32_t x) { uint32_t u = (uint32_t)x; return (int32_t)((u >> 8) | (u << 24)); }

static void conv0(const int8_t *in, int8_t *out)
{
    enum { IH = 49, IW = 10, KH = 10, KW = 4, PT = 4, PL = 1, NT = KH * KW };   // SAME padding: 4 rows top, 1 col left
    int16_t patch[NT];
    int oy, ox, oc, ky, kx, k;
    for (oy = 0; oy < OH; oy++) {
        for (ox = 0; ox < OW; ox++) {
            // gather the 10x4 input patch once, padding taps contribute 0 (x == zp)
            for (ky = 0; ky < KH; ky++) {
                int iy = oy * 2 - PT + ky;
                for (kx = 0; kx < KW; kx++) {
                    int ix = ox * 2 - PL + kx;
                    patch[ky * KW + kx] = (iy < 0 || iy >= IH || ix < 0 || ix >= IW) ? 0 :
                                          (int16_t)((int32_t)in[iy * IW + ix] - K_CONV0_IN_ZP);
                }
            }
#ifdef KWS_SIMD
            int32_t pe[NT / 4], po[NT / 4];
            for (k = 0; k < NT / 4; k++) {
                pe[k] = (int32_t)(((uint32_t)(uint16_t)patch[4 * k])     | ((uint32_t)(uint16_t)patch[4 * k + 2] << 16));
                po[k] = (int32_t)(((uint32_t)(uint16_t)patch[4 * k + 1]) | ((uint32_t)(uint16_t)patch[4 * k + 3] << 16));
            }
#endif
            for (oc = 0; oc < CH; oc++) {
                const int8_t *w = &k_conv0_w[oc * NT];
                int32_t acc = k_conv0_b[oc];
#ifdef KWS_SIMD
                for (k = 0; k < NT / 4; k++) {
                    int32_t wv = ld32(&w[4 * k]);
                    acc = SMLAD(pe[k], SXTB16(wv), acc);
                    acc = SMLAD(po[k], SXTB16(ror8(wv)), acc);
                }
#else
                for (k = 0; k < NT; k++) acc += patch[k] * w[k];
#endif
                out[(oy * OW + ox) * CH + oc] =
                    requant(acc, k_conv0_mult[oc], k_conv0_shift[oc],
                            K_CONV0_OUT_ZP, K_CONV0_ACT_MIN, K_CONV0_ACT_MAX);
            }
        }
    }
}

static void dwconv(const int8_t *in, int8_t *out, const int8_t *w, const int32_t *b,
                   const int32_t *mult, const int8_t *shift,
                   int32_t in_zp, int32_t out_zp, int32_t lo, int32_t hi)
{
    int32_t acc[CH];
    int oy, ox, c, ky, kx;
    for (oy = 0; oy < OH; oy++) {
        for (ox = 0; ox < OW; ox++) {
            for (c = 0; c < CH; c++) acc[c] = b[c];
            for (ky = 0; ky < 3; ky++) {
                int iy = oy - 1 + ky;
                if (iy < 0 || iy >= OH) continue;
                for (kx = 0; kx < 3; kx++) {
                    int ix = ox - 1 + kx;
                    const int8_t *xi, *wk;
                    if (ix < 0 || ix >= OW) continue;
                    xi = &in[(iy * OW + ix) * CH];
                    wk = &w[(ky * 3 + kx) * CH];
                    for (c = 0; c < CH; c++) acc[c] += ((int32_t)xi[c] - in_zp) * wk[c];
                }
            }
            for (c = 0; c < CH; c++)
                out[(oy * OW + ox) * CH + c] = requant(acc[c], mult[c], shift[c], out_zp, lo, hi);
        }
    }
}

static void pwconv(const int8_t *in, int8_t *out, const int8_t *w, const int32_t *b,
                   const int32_t *mult, const int8_t *shift,
                   int32_t in_zp, int32_t out_zp, int32_t lo, int32_t hi)
{
    int p, oc, ic;
    for (p = 0; p < OH * OW; p++) {
        const int8_t *x = &in[p * CH];
#ifdef KWS_SIMD
        if (in_zp == -128) {
            int32_t xe[CH / 4], xo[CH / 4];          // (x + 128) as uint8, bytes 0,2 and 1,3 split into 16 bit pairs
            for (ic = 0; ic < CH / 4; ic++) {
                int32_t u = ld32(&x[4 * ic]) ^ (int32_t)0x80808080u;
                xe[ic] = UXTB16(u);
                xo[ic] = UXTB16(ror8(u));
            }
            for (oc = 0; oc < CH; oc++) {
                const int8_t *wr = &w[oc * CH];
                int32_t acc = b[oc];
                for (ic = 0; ic < CH / 4; ic++) {
                    int32_t wv = ld32(&wr[4 * ic]);
                    acc = SMLAD(xe[ic], SXTB16(wv), acc);
                    acc = SMLAD(xo[ic], SXTB16(ror8(wv)), acc);
                }
                out[p * CH + oc] = requant(acc, mult[oc], shift[oc], out_zp, lo, hi);
            }
            continue;
        }
#endif
        for (oc = 0; oc < CH; oc++) {
            const int8_t *wr = &w[oc * CH];
            int32_t acc = b[oc];
            for (ic = 0; ic < CH; ic++)
                acc += ((int32_t)x[ic] - in_zp) * wr[ic];
            out[p * CH + oc] = requant(acc, mult[oc], shift[oc], out_zp, lo, hi);
        }
    }
}

// avg pool over 25x5. the 1/125 is folded into the multiplier like QuantizedMeanOrSum
static void mean_hw(const int8_t *in, int8_t *out)
{
    const int32_t n = OH * OW;
    int s = 0, c, p;
    int32_t mult;
    while ((2 << s) <= n) s++;
    if (s > 31 + K_MEAN_SHIFT) s = 31 + K_MEAN_SHIFT;
    mult = (int32_t)(((int64_t)K_MEAN_MULT << s) / n);
    for (c = 0; c < CH; c++) {
        int32_t acc = 0;
        for (p = 0; p < n; p++) acc += (int32_t)in[p * CH + c] - K_MEAN_IN_ZP;
        acc = mbqm(acc, mult, K_MEAN_SHIFT - s);
        acc += K_MEAN_OUT_ZP;
        if (acc < -128) acc = -128;
        if (acc > 127)  acc = 127;
        out[c] = (int8_t)acc;
    }
}

static void fc(const int8_t *in, int8_t *out)
{
    int o, i;
    for (o = 0; o < KWS_CLASSES; o++) {
        int32_t acc = k_fc10_b[o];
        for (i = 0; i < CH; i++)
            acc += ((int32_t)in[i] - K_FC10_IN_ZP) * k_fc10_w[o * CH + i];
        acc = mbqm_single(acc, k_fc10_mult[o], k_fc10_shift[o]) + K_FC10_OUT_ZP;
        if (acc < K_FC10_ACT_MIN) acc = K_FC10_ACT_MIN;
        if (acc > K_FC10_ACT_MAX) acc = K_FC10_ACT_MAX;
        out[o] = (int8_t)acc;
    }
}

#define DW(n, i, o)  dwconv(i, o, k_dw##n##_w, k_dw##n##_b, k_dw##n##_mult, k_dw##n##_shift, \
                            K_DW##n##_IN_ZP, K_DW##n##_OUT_ZP, K_DW##n##_ACT_MIN, K_DW##n##_ACT_MAX)
#define PW(n, i, o)  pwconv(i, o, k_conv##n##_w, k_conv##n##_b, k_conv##n##_mult, k_conv##n##_shift, \
                            K_CONV##n##_IN_ZP, K_CONV##n##_OUT_ZP, K_CONV##n##_ACT_MIN, K_CONV##n##_ACT_MAX)

void kws_net_run(const int8_t *in, int8_t *logits)
{
    static int8_t pooled[CH];
    conv0(in, buf_a);
    DW(1, buf_a, buf_b);  PW(2, buf_b, buf_a);
    DW(3, buf_a, buf_b);  PW(4, buf_b, buf_a);
    DW(5, buf_a, buf_b);  PW(6, buf_b, buf_a);
    DW(7, buf_a, buf_b);  PW(8, buf_b, buf_a);
    mean_hw(buf_a, pooled);
    fc(pooled, logits);
}

// softmax in float, only used for the argmax/probability
void kws_softmax(const int8_t *logits, float *prob, int8_t *q)
{
    float mx = -1e30f, sum = 0.0f;
    float z[KWS_CLASSES];
    int i;
    for (i = 0; i < KWS_CLASSES; i++) {
        z[i] = ((int32_t)logits[i] - K_LOGIT_ZP) * K_LOGIT_SCALE;
        if (z[i] > mx) mx = z[i];
    }
    for (i = 0; i < KWS_CLASSES; i++) { z[i] = expf(z[i] - mx); sum += z[i]; }
    for (i = 0; i < KWS_CLASSES; i++) {
        prob[i] = z[i] / sum;
        if (q) {
            int32_t v = round_even(prob[i] / K_PROB_SCALE) + K_PROB_ZP;
            q[i] = (int8_t)(v < -128 ? -128 : (v > 127 ? 127 : v));
        }
    }
}
