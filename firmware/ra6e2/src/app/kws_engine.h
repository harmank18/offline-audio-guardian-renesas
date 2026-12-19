#ifndef KWS_ENGINE_H
#define KWS_ENGINE_H

#include <stdint.h>

typedef struct {
    uint8_t  inferred;
    uint8_t  gated;
    int8_t   top;
    float    top_p;
    int8_t   accepted;
    uint32_t feat_us;
    uint32_t infer_us;
    int      peak_dbfs;
    uint32_t overruns;
} kws_result_t;

void kws_engine_reset(void);
void kws_engine_poll(uint32_t now_ms, kws_result_t *r);

#endif
