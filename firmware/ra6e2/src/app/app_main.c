#include <stdio.h>
#include "board_cfg.h"
#include "app_config.h"
#include "app_main.h"
#include "timebase.h"
#include "mic_ssi.h"
#include "kws_engine.h"
#include "kws_net.h"
#include "room.h"
#include "ui.h"
#include "uart_link.h"
#include "selftest.h"

static const cmd_t cmd_map[KWS_CLASSES] = KWS_CMD_MAP;

static int user_sw_pressed(uint32_t now)
{
    static uint8_t held;
    static uint32_t t_change;
    bsp_io_level_t lv;
    uint8_t pressed;
    R_IOPORT_PinRead(&g_ioport_ctrl, PIN_USER_SW, &lv);
    pressed = (lv == USER_SW_ACTIVE);
    if (pressed != held && (now - t_change) > 30U) {   // 30 ms debounce
        held = pressed;
        t_change = now;
        return pressed;                                 // only the press edge
    }
    return 0;
}

static void fatal(const char *what)
{
    ui_text("ERROR", what);
    link_log(what);
    for (;;) {}
}

void app_main(void)
{
    uint32_t next_beat, next_status = 0, next_stats = 0, fs_meas = 0;
    char status[24], logbuf[80];
    int8_t last_top = -1;
    float  last_p = 0.0f;

    timebase_init();
    ui_init();
    if (link_init() != 0) fatal("uart open failed");
    room_init();
    link_log("audio guardian ra6e2 up");

    selftest_run();                                     // quick proof on every boot, ~1 s
    link_send_state(room_get());
    next_beat = millis() + LINK_HEARTBEAT_MS;

    if (mic_init() != 0)  fatal("ssi open failed");
    if (mic_start() != 0) fatal("ssi read failed");

    // measure the real sample rate once - should read close to 16000. If it
    // doesn't, the SSIE bit clock settings in the configurator are off
    {
        uint32_t t0 = millis(), w0 = mic_written(), fs;
        while (millis() - t0 < 2000u) { mic_service(); link_service(millis()); }
        fs = (mic_written() - w0) / 2u;
        fs_meas = fs;
        snprintf(status, sizeof status, "fs %lu Hz", (unsigned long)fs);
        snprintf(logbuf, sizeof logbuf, "mic sample rate %lu Hz", (unsigned long)fs);
        ui_text("MIC CHECK", status);
        link_log(logbuf);
        if (fs < 15000u || fs > 17000u) link_log("sample rate is off, check the SSIE/GPT clock");
    }
    kws_engine_reset();

    for (;;) {
        uint32_t now = millis();
        kws_result_t r;

        mic_service();
        link_service(now);

        if (user_sw_pressed(now) && !room_get()->emergency) {
            selftest_run();
            kws_engine_reset();
            next_status = now + 3000u;                  // leave the result up for a bit
        }

        kws_engine_poll(now, &r);
        if (r.inferred) { last_top = r.top; last_p = r.top_p; }
        if (r.gated)    last_top = -1;

        if (r.accepted >= 0) {
            cmd_t c = cmd_map[r.accepted];
            if (c != CMD_NONE && room_apply(c)) {
                ui_command(c, room_get(), now);
                link_send_state(room_get());            // push it now, don't wait for the heartbeat
                next_beat = now + LINK_HEARTBEAT_MS;
            }
#if LINK_LOG_DETECTIONS
            snprintf(logbuf, sizeof logbuf, "heard %s %d%%", kws_labels[r.accepted],
                     (int)(r.top_p * 100.0f + 0.5f));
            link_log(logbuf);
#endif
        }

        // phone dashboard: same path as a voice command, so OLED, ESP32 and phone stay in step
        {
            int pc = link_take_cmd();
            if (pc > 0 && room_apply((cmd_t)pc)) {
                ui_command((cmd_t)pc, room_get(), now);
                link_send_state(room_get());
                next_beat = now + LINK_HEARTBEAT_MS;
                snprintf(logbuf, sizeof logbuf, "phone %s", cmd_name((cmd_t)pc));
                link_log(logbuf);
            }
        }

        // board health for the phone dashboard, every 5 s
        if ((int32_t)(now - next_stats) >= 0) {
            next_stats = now + 5000u;
            snprintf(logbuf, sizeof logbuf, "stats inf=%lu feat=%lu ovr=%lu fs=%lu lvl=%d",
                     (unsigned long)r.infer_us, (unsigned long)r.feat_us,
                     (unsigned long)r.overruns, (unsigned long)fs_meas, r.peak_dbfs);
            link_log(logbuf);
        }

        if ((int32_t)(now - next_status) >= 0) {
            next_status = now + STATUS_PERIOD_MS;
            if (last_top >= 0) {
                // fits the 16-char OLED row: "SILENCE 100% -42"  (underscores dropped)
                const char *lb = kws_labels[last_top];
                char name[8];
                unsigned k = 0;
                for (; *lb && k < sizeof name - 1u; lb++) if (*lb != '_') name[k++] = *lb;
                name[k] = 0;
                snprintf(status, sizeof status, "%s %d%% %d", name,
                         (int)(last_p * 100.0f + 0.5f), r.peak_dbfs);
            }
            else
                snprintf(status, sizeof status, "%ddB wifi:%s", r.peak_dbfs, link_state_name());
            ui_status(room_get(), status, now);
        }

        if ((int32_t)(now - next_beat) >= 0) {
            next_beat = now + LINK_HEARTBEAT_MS;
            link_send_state(room_get());
        }

        room_tick(now);
    }
}
