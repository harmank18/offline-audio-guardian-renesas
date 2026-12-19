#ifndef ROOM_H
#define ROOM_H

#include <stdint.h>

typedef enum {
    CMD_NONE = 0,
    CMD_FAN_UP,
    CMD_FAN_DOWN,
    CMD_FAN_CCW,
    CMD_FAN_CW,
    CMD_LIGHT_ON,
    CMD_LIGHT_OFF,
    CMD_CURTAIN_OPEN,
    CMD_CURTAIN_CLOSE,
    CMD_STOP,
    CMD_GO,
    CMD_COUNT
} cmd_t;

#define FAN_MAX  3

typedef struct {
    uint8_t fan_speed;
    uint8_t fan_ccw;
    uint8_t light;
    uint8_t curtain_open;
    uint8_t motor;
    uint8_t emergency;
} room_t;

void          room_init(void);
const room_t *room_get(void);
int           room_apply(cmd_t c);       // 1 if the state changed or the command was accepted
void          room_tick(uint32_t now_ms); // buzzer pattern while in emergency
const char   *cmd_name(cmd_t c);

#endif
