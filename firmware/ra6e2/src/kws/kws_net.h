#ifndef KWS_NET_H
#define KWS_NET_H

#include <stdint.h>

#define KWS_FRAMES   49
#define KWS_COEFFS   10
#define KWS_CLASSES  12

void kws_net_run(const int8_t *in, int8_t *logits);

void kws_softmax(const int8_t *logits, float *prob, int8_t *q);

extern const char *const kws_labels[KWS_CLASSES];

float *kws_scratch_re(void);
float *kws_scratch_im(void);

#endif
