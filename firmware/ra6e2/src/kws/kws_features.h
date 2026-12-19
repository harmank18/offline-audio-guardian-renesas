#ifndef KWS_FEATURES_H
#define KWS_FEATURES_H

#include <stdint.h>

#define KWS_FRAME_LEN   640
#define KWS_HOP         320
#define KWS_NMFCC       10
#define KWS_NFRAMES     49
#define KWS_WINDOW      16000

void kws_mfcc_frame(const int16_t *x, float *mfcc);

void kws_mfcc_quant(const float *mfcc, int8_t *q);

void kws_features_clip(const int16_t *clip, float *mfcc_raw, int8_t *q);

#endif
