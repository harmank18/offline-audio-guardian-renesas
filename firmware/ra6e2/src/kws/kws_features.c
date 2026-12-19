#include <math.h>
#include <stdint.h>

// round half to even like numpy, without needing lrintf (microlib)
static int32_t round_even(float x)
{
    volatile float r = x + 12582912.0f;
    return (int32_t)(r - 12582912.0f);
}
#include "kws_features.h"
#include "kws_tables.h"
#include "kws_net.h"

#define NFFT 1024

// borrowed from the net (see kws_net.c)
#define fre (kws_scratch_re())
#define fim (kws_scratch_im())

static void fft1024(float *re, float *im)
{
    unsigned i, j, k, len;
    for (i = 1, j = 0; i < NFFT; i++) {
        unsigned bit = NFFT >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i]; re[i] = re[j]; re[j] = t;
            t = im[i]; im[i] = im[j]; im[j] = t;
        }
    }
    for (len = 2; len <= NFFT; len <<= 1) {
        unsigned half = len >> 1, step = NFFT / len;
        for (i = 0; i < NFFT; i += len) {
            for (k = 0; k < half; k++) {
                float wr = kws_twiddle_re[k * step], wi = kws_twiddle_im[k * step];
                unsigned a = i + k, b = a + half;
                float tr = re[b] * wr - im[b] * wi;
                float ti = re[b] * wi + im[b] * wr;
                re[b] = re[a] - tr; im[b] = im[a] - ti;
                re[a] += tr;        im[a] += ti;
            }
        }
    }
}

void kws_mfcc_frame(const int16_t *x, float *mfcc)
{
    float logmel[40];
    int n, b, k;

    for (n = 0; n < KWS_FRAME_LEN; n++) {
        fre[n] = (x[n] * (1.0f / 32768.0f)) * kws_hann[n];   // int16 -> float, periodic hann
        fim[n] = 0.0f;
    }
    for (; n < NFFT; n++) { fre[n] = 0.0f; fim[n] = 0.0f; }

    fft1024(fre, fim);

    // mel bank never goes past ~4kHz so skip the rest of the spectrum
    for (k = 0; k < KWS_MEL_MAX_BIN; k++)
        fre[k] = fre[k] * fre[k] + fim[k] * fim[k];

    for (b = 0; b < 40; b++) {
        const float *w = &kws_mel_w[kws_mel_off[b]];
        const float *p = &fre[kws_mel_start[b]];
        float e = 0.0f;
        for (k = 0; k < kws_mel_len[b]; k++) e += p[k] * w[k];
        logmel[b] = logf(e + 1e-6f);   // +1e-6 matches FEATURE_SPEC
    }

    for (k = 0; k < KWS_NMFCC; k++) {
        const float *d = &kws_dct[k * 40];
        float s = 0.0f;
        for (n = 0; n < 40; n++) s += logmel[n] * d[n];
        mfcc[k] = s;
    }
}

void kws_mfcc_quant(const float *mfcc, int8_t *q)
{
    int k;
    for (k = 0; k < KWS_NMFCC; k++) {
        float x = (mfcc[k] - kws_mean[k]) * kws_inv_std[k];
        int32_t v = round_even(x / KWS_IN_SCALE) + KWS_IN_ZP;
        q[k] = (int8_t)(v < -128 ? -128 : (v > 127 ? 127 : v));
    }
}

void kws_features_clip(const int16_t *clip, float *mfcc_raw, int8_t *q)
{
    float m[KWS_NMFCC];
    int f, k;
    for (f = 0; f < KWS_NFRAMES; f++) {
        kws_mfcc_frame(&clip[f * KWS_HOP], m);
        kws_mfcc_quant(m, &q[f * KWS_NMFCC]);
        if (mfcc_raw)
            for (k = 0; k < KWS_NMFCC; k++) mfcc_raw[f * KWS_NMFCC + k] = m[k];
    }
}
