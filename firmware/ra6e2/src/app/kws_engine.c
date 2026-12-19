#include <math.h>
#include <string.h>
#include "app_config.h"
#include "kws_engine.h"
#include "kws_features.h"
#include "kws_net.h"
#include "mic_ssi.h"
#include "timebase.h"

static int8_t   feat[KWS_NFRAMES][KWS_NMFCC];
static uint16_t frame_peak[KWS_NFRAMES];
static uint32_t frames;
static uint32_t next_start;
static uint32_t since_infer;
static uint32_t overruns;
static uint32_t last_feat_us, last_infer_us;

static int8_t   vote_cls = -1;
static uint8_t  vote_n;
static uint32_t refractory_until;

void kws_engine_reset(void)
{
    frames = 0;
    since_infer = 0;
    next_start = mic_written();
    vote_cls = -1; vote_n = 0;
    memset(frame_peak, 0, sizeof frame_peak);
}

static int peak_dbfs_last_second(void)
{
    uint16_t pk = 0;
    int i;
    for (i = 0; i < KWS_NFRAMES; i++) if (frame_peak[i] > pk) pk = frame_peak[i];
    if (pk == 0) return -100;
    { float d = 20.0f * log10f(pk / 32768.0f); return (int)(d - 0.5f); }
}

// class 0/1 are silence/unknown, never accepted
static void decide(int8_t cls, float p, uint32_t now, kws_result_t *r)
{

    if (cls <= 1 || p < KWS_THRESHOLD) { vote_cls = -1; vote_n = 0; return; }
    if (cls == vote_cls) vote_n++;
    else { vote_cls = cls; vote_n = 1; }

    if (vote_n >= KWS_VOTES && (int32_t)(now - refractory_until) >= 0) {
        r->accepted = cls;
        refractory_until = now + KWS_REFRACTORY_MS;
        vote_cls = -1; vote_n = 0;
    }
}

void kws_engine_poll(uint32_t now_ms, kws_result_t *r)
{
    static int16_t frame[KWS_FRAME_LEN];
    static int8_t  input[KWS_NFRAMES * KWS_NMFCC];
    int guard = 0;

    r->inferred = 0; r->gated = 0; r->top = -1; r->top_p = 0.0f; r->accepted = -1;

    while (guard++ < 8 && mic_written() - next_start >= KWS_FRAME_LEN) {
        float m[KWS_NMFCC];
        uint32_t t0, slot, i;
        uint16_t pk = 0;

        if (!mic_read(next_start, frame, KWS_FRAME_LEN)) {   // fell too far behind the mic, start over
            overruns++;
            kws_engine_reset();
            break;
        }
        for (i = 0; i < KWS_FRAME_LEN; i++) {
            int a = frame[i] < 0 ? -frame[i] : frame[i];
            if (a > pk) pk = (uint16_t)(a > 65535 ? 65535 : a);
        }
        t0 = cycles_now();
        kws_mfcc_frame(frame, m);
        slot = frames % KWS_NFRAMES;
        kws_mfcc_quant(m, feat[slot]);
        frame_peak[slot] = pk;
        last_feat_us = cycles_to_us(cycles_now() - t0);

        frames++;
        since_infer++;
        next_start += KWS_HOP;

        if (frames >= KWS_NFRAMES && since_infer >= INFER_EVERY_FRAMES) {
            since_infer = 0;
            if (peak_dbfs_last_second() < VAD_PEAK_DBFS) {
                r->gated = 1;
                decide(0, 1.0f, now_ms, r);
            } else {
                int8_t logits[KWS_CLASSES];
                float prob[KWS_CLASSES];
                uint32_t f, oldest = frames % KWS_NFRAMES, k;
                int8_t best = 0;
                // oldest frame first, same order as training
                for (f = 0; f < KWS_NFRAMES; f++)
                    memcpy(&input[f * KWS_NMFCC], feat[(oldest + f) % KWS_NFRAMES], KWS_NMFCC);
                t0 = cycles_now();
                kws_net_run(input, logits);
                kws_softmax(logits, prob, 0);
                last_infer_us = cycles_to_us(cycles_now() - t0);
                for (k = 1; k < KWS_CLASSES; k++) if (prob[k] > prob[best]) best = (int8_t)k;
                r->inferred = 1;
                r->top = best;
                r->top_p = prob[best];
                decide(best, prob[best], now_ms, r);
            }
            break;
        }
    }
    r->feat_us = last_feat_us;
    r->infer_us = last_infer_us;
    r->peak_dbfs = peak_dbfs_last_second();
    r->overruns = overruns;
}
