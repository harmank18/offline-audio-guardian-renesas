#include "hal_data.h"
#include "timebase.h"

static volatile uint32_t g_ms;

void SysTick_Handler(void);
void SysTick_Handler(void)
{
    g_ms++;
}

void timebase_init(void)
{
    SysTick_Config(SystemCoreClock / 1000U);

    // cycle counter for timing the mfcc and the net
#if defined(DCB)
    DCB->DEMCR |= DCB_DEMCR_TRCENA_Msk;
#else
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
#endif
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

uint32_t millis(void)       { return g_ms; }
uint32_t cycles_now(void)   { return DWT->CYCCNT; }
uint32_t cycles_to_us(uint32_t cyc) { return cyc / (SystemCoreClock / 1000000U); }
