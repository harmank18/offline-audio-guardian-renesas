#include <stdio.h>
#include "selftest.h"
#include "golden.h"
#include "kws_features.h"
#include "kws_net.h"
#include "timebase.h"
#include "uart_link.h"
#include "ui.h"

static int check_out(const int8_t *out, const int8_t *want, int *maxdiff)
{
    int k, best = 0, d;
    *maxdiff = 0;
    for (k = 0; k < KWS_CLASSES; k++) {
        d = out[k] - want[k];
        if (d < 0) d = -d;
        if (d > *maxdiff) *maxdiff = d;
        if (out[k] > out[best]) best = k;
    }
    return best;
}

int selftest_run(void)
{
    static int8_t q[KWS_NFRAMES * KWS_NMFCC];
    char line[128], r0[32], r1[32];
    int i, k, pass = 0, all_ok;
    uint32_t t0, net_us = 0, feat_us = 0;
    int ndiff = 0, maxin = 0, b_ok, best, maxdiff;
    int8_t logits[KWS_CLASSES], out[KWS_CLASSES];
    float prob[KWS_CLASSES];

    ui_text("SELF-TEST", "running...");

    // part A: net only, golden int8 inputs
    for (i = 0; i < GOLDEN_COUNT; i++) {
        int ok;
        t0 = cycles_now();
        kws_net_run(golden_in[i], logits);
        kws_softmax(logits, prob, out);
        net_us = cycles_to_us(cycles_now() - t0);
        best = check_out(out, golden_out[i], &maxdiff);
        ok = (best == golden_label[i]) && maxdiff <= 1;
        pass += ok;
        snprintf(line, sizeof line, "selftest A clip%d %s -> %s %d%% d=%d %s", i,
                 kws_labels[golden_label[i]], kws_labels[best],
                 (int)(prob[best] * 100.0f + 0.5f), maxdiff, ok ? "PASS" : "FAIL");
        link_log(line);
    }
    all_ok = (pass == GOLDEN_COUNT);

    // part B: full mfcc + net on the stored clip
    t0 = cycles_now();
    kws_features_clip(golden_clip_pcm, 0, q);
    feat_us = cycles_to_us(cycles_now() - t0);
    for (k = 0; k < KWS_NFRAMES * KWS_NMFCC; k++) {
        int d = q[k] - golden_in[GOLDEN_CLIP_INDEX][k];
        if (d < 0) d = -d;
        if (d) ndiff++;
        if (d > maxin) maxin = d;
    }
    kws_net_run(q, logits);
    kws_softmax(logits, prob, out);
    best = check_out(out, golden_out[GOLDEN_CLIP_INDEX], &maxdiff);
    b_ok = maxin <= 1 && ndiff <= 5 && best == golden_label[GOLDEN_CLIP_INDEX];
    all_ok &= b_ok;
    snprintf(line, sizeof line, "selftest B %d/490 inputs differ (max %d), mfcc 1s %lu ms, %s -> %s %s",
             ndiff, maxin, (unsigned long)(feat_us / 1000), kws_labels[golden_label[GOLDEN_CLIP_INDEX]],
             kws_labels[best], b_ok ? "PASS" : "FAIL");
    link_log(line);

    snprintf(r0, sizeof r0, "A %d/%d  B %s", pass, GOLDEN_COUNT, b_ok ? "OK" : "FAIL");
    snprintf(r1, sizeof r1, "net%lums mf%luus", (unsigned long)(net_us / 1000), (unsigned long)(feat_us / KWS_NFRAMES));
    ui_text(r0, r1);
    return all_ok;
}
