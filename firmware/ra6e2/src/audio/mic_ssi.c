#include "hal_data.h"
#include "app_config.h"
#include "mic_ssi.h"

// SSIE (FSP r_ssi, instance g_i2s0) as I2S master receive: 24 bit samples in
// 32 bit words, two words (L, R) per frame. The mic only drives one slot.
#define FRAMES_PER_HALF  160u                 // 10 ms at 16 kHz
#define WORDS_PER_HALF   (FRAMES_PER_HALF * 2u)

static int32_t rx[2][WORDS_PER_HALF] __attribute__((aligned(8)));
static int16_t ring[MIC_RING_LEN];
static volatile uint32_t written;
static volatile uint8_t  cur;
static volatile uint8_t  need_restart;
static uint32_t restarts;
static float dc_x1, dc_y1;

static void push_half(const int32_t *src)
{
    uint32_t i, w = written;
    for (i = 0; i < FRAMES_PER_HALF; i++) {
        int32_t s = src[i * 2u + MIC_CHANNEL];
        float x, y;
        int32_t v;
        s = (int32_t)((uint32_t)s << 8) >> 8;           // sign extend the 24 bit sample
        x = (float)(s >> (8 - MIC_GAIN_SHIFT));
        y = x - dc_x1 + 0.96f * dc_y1;                 // same dc blocker as the PDM version
        dc_x1 = x; dc_y1 = y;
        v = (int32_t)y;
        if (v > 32767) v = 32767;
        if (v < -32768) v = -32768;
        ring[(w + i) & (MIC_RING_LEN - 1u)] = (int16_t)v;
    }
    written = w + FRAMES_PER_HALF;                       // publish after the data is in
}

// name this function as the callback of g_i2s0 in the configurator
void mic_i2s_callback(i2s_callback_args_t *p_args)
{
    if (p_args->event == I2S_EVENT_RX_FULL) {
        uint8_t done = cur;
        cur ^= 1u;
        // queue the other half straight away so the fifo never overflows
        if (R_SSI_Read(&g_i2s0_ctrl, rx[cur], sizeof rx[0]) != FSP_SUCCESS) need_restart = 1;
        push_half(rx[done]);
    } else if (p_args->event == I2S_EVENT_IDLE) {
        need_restart = 1;                                // stopped (overrun) - restart from the main loop
    }
}

int mic_init(void)
{
    written = 0;
    cur = 0;
    // GPT3 makes the ~1.02 MHz audio clock on P111 (GTIOC3A); a wire takes it to P402 (AUDIO_CLK)
    if (R_GPT_Open(&g_audio_clk_ctrl, &g_audio_clk_cfg) != FSP_SUCCESS) return -1;
    if (R_GPT_Start(&g_audio_clk_ctrl) != FSP_SUCCESS) return -1;
    return R_SSI_Open(&g_i2s0_ctrl, &g_i2s0_cfg) == FSP_SUCCESS ? 0 : -1;
}

int mic_start(void)
{
    need_restart = 0;
    cur = 0;
    return R_SSI_Read(&g_i2s0_ctrl, rx[0], sizeof rx[0]) == FSP_SUCCESS ? 0 : -1;
}

void mic_service(void)
{
    if (need_restart) {
        i2s_status_t st;
        R_SSI_StatusGet(&g_i2s0_ctrl, &st);
        if (st.state == I2S_STATE_STOPPED && mic_start() == 0) restarts++;
    }
}

uint32_t mic_written(void)  { return written; }
uint32_t mic_restarts(void) { return restarts; }

int mic_read(uint32_t from, int16_t *dst, uint32_t n)
{
    uint32_t i;
    if (written - from > MIC_RING_LEN - FRAMES_PER_HALF) return 0;   // already overwritten
    for (i = 0; i < n; i++) dst[i] = ring[(from + i) & (MIC_RING_LEN - 1u)];
    return (written - from) <= MIC_RING_LEN - FRAMES_PER_HALF;       // did the isr lap us mid-copy?
}
