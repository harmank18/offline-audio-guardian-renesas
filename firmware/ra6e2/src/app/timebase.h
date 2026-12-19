#ifndef TIMEBASE_H
#define TIMEBASE_H

#include <stdint.h>

void     timebase_init(void);
uint32_t millis(void);
uint32_t cycles_now(void);
uint32_t cycles_to_us(uint32_t cyc);

#endif
