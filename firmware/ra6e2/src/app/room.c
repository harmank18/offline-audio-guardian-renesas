#include "board_cfg.h"
#include "room.h"

static room_t room;

static const char *const names[CMD_COUNT] = {
    "LISTENING", "FAN UP", "FAN DOWN", "FAN LEFT", "FAN RIGHT", "LIGHT ON", "LIGHT OFF",
    "CURTAIN OPEN", "CURTAIN CLOSE", "STOP / EMERGENCY", "GO"
};

const char *cmd_name(cmd_t c) { return (c < CMD_COUNT) ? names[c] : "?"; }

static void out_pin(bsp_io_port_pin_t pin, int on)
{
    R_IOPORT_PinWrite(&g_ioport_ctrl, pin, on ? BSP_IO_LEVEL_HIGH : BSP_IO_LEVEL_LOW);
}

static void buzzer(int on)
{
#if HAS_BUZZER
    out_pin(PIN_BUZZER, on);
#else
    (void)on;
#endif
}

void room_init(void)
{
    room.fan_speed = 0; room.fan_ccw = 0; room.light = 0;
    room.curtain_open = 0; room.motor = 0; room.emergency = 0;
    buzzer(0);
#if HAS_STATUS_LED
    out_pin(PIN_STATUS_LED, 0);
#endif
    (void)out_pin;
}

const room_t *room_get(void) { return &room; }

int room_apply(cmd_t c)
{
    if (c <= CMD_NONE || c >= CMD_COUNT) return 0;
    if (room.emergency && c != CMD_GO) return 0;   // stop latches, only go gets us out

    switch (c) {
    case CMD_FAN_UP:        if (room.fan_speed < FAN_MAX) room.fan_speed++; break;
    case CMD_FAN_DOWN:      if (room.fan_speed > 0)       room.fan_speed--; break;
    case CMD_FAN_CCW:       room.fan_ccw = 1;      break;
    case CMD_FAN_CW:        room.fan_ccw = 0;      break;
    case CMD_LIGHT_ON:      room.light = 1;        break;
    case CMD_LIGHT_OFF:     room.light = 0;        break;
    case CMD_CURTAIN_OPEN:  room.curtain_open = 1; break;
    case CMD_CURTAIN_CLOSE: room.curtain_open = 0; break;
    case CMD_STOP:
        room.emergency = 1;
        room.fan_speed = 0;
        room.motor = 0;
        buzzer(1);                                  // stays on until go
        break;
    case CMD_GO:
        if (room.emergency) { room.emergency = 0; buzzer(0); }
        room.motor = 1;
        break;
    default: break;
    }
    return 1;
}

void room_tick(uint32_t now_ms)
{
#if HAS_STATUS_LED
    // blink fast in an emergency, otherwise mirror the light
    if (room.emergency) out_pin(PIN_STATUS_LED, (now_ms / 150u) & 1u);
    else                out_pin(PIN_STATUS_LED, room.light);
#else
    (void)now_ms;
#endif
}
