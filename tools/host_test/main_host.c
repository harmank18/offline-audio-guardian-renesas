// streams the golden WAVs through the real mic callback -> ring -> engine path
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "hal_data.h"
#include "app_config.h"
#include "mic_ssi.h"
#include "kws_engine.h"
#include "kws_net.h"
#include "timebase.h"
#include "selftest.h"
#include "ui.h"
#include "uart_link.h"

extern void *mock_ssi_dst; extern uint32_t mock_ssi_bytes;
void mic_i2s_callback(i2s_callback_args_t *p);
void SysTick_Handler(void);
void mock_uart_pump(void);
extern int mock_packets;
void mock_oled_dump(void);

static int run_audio(const int16_t *pcm, size_t n, const char *name, int *got)
{
    size_t pos = 0;
    int seen = -1;
    while (pos + 160 <= n) {
        int32_t *dst = (int32_t *)mock_ssi_dst;
        i2s_callback_args_t a = { I2S_EVENT_RX_FULL, 0 };
        kws_result_t r;
        int i;
        for (i = 0; i < 160; i++) {
            int32_t s24 = ((int32_t)pcm[pos + i] * 256) >> MIC_GAIN_SHIFT;   // undo the gain so the ring gets ~pcm
            dst[2 * i + MIC_CHANNEL] = s24 & 0xFFFFFF;                        // right justified, like the SSIE gives it
            dst[2 * i + (1 - MIC_CHANNEL)] = 0;
        }
        mic_i2s_callback(&a);
        for (i = 0; i < 10; i++) SysTick_Handler();
        kws_engine_poll(millis(), &r);
        if (r.accepted >= 0 && seen < 0) seen = r.accepted;
        link_service(millis()); mock_uart_pump();
        pos += 160;
    }
    *got = seen;
    printf("  %-10s -> %s\n", name, seen >= 0 ? kws_labels[seen] : "(nothing accepted)");
    return seen;
}

int main(int argc, char **argv)
{
    int i, ok = 0;
    timebase_init();
    ui_init();
    link_init();
    printf("== DA16600 bring-up ==\n");
    for (i = 0; i < 4000 && !link_ready(); i++) { SysTick_Handler(); link_service(millis()); mock_uart_pump(); }
    printf("link state after %lu ms: %s\n", (unsigned long)millis(), link_state_name());
    printf("== selftest ==\n");
    { int r = selftest_run(); mock_oled_dump(); printf("result: %s\n", r ? "PASS" : "FAIL"); }
    mic_init(); mic_start(); kws_engine_reset();
    printf("== streaming the golden clips through mic_i2s_callback ==\n");
    for (i = 1; i + 1 < argc; i += 2) {
        FILE *f = fopen(argv[i], "rb");
        static int16_t buf[16000 * 4];
        size_t n = fread(buf, 2, sizeof buf / 2, f);
        int got;
        fclose(f);
        run_audio(buf, n, argv[i + 1], &got);
        if (got >= 0 && strcmp(kws_labels[got], argv[i + 1]) == 0) ok++;
    }
    printf("streamed: %d/%d accepted as the right word\n", ok, (argc - 1) / 2);
    return 0;
}
