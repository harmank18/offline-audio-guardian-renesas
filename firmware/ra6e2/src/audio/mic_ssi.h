#ifndef MIC_SSI_H
#define MIC_SSI_H

#include <stdint.h>

int      mic_init(void);      // 0 = ok
int      mic_start(void);     // 0 = ok
void     mic_service(void);   // call from the main loop, restarts the ssi after an overrun
uint32_t mic_written(void);   // total samples ever written to the ring
int      mic_read(uint32_t from, int16_t *dst, uint32_t n);
uint32_t mic_restarts(void);

#endif
