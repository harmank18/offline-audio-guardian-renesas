#ifndef UART_LINK_H
#define UART_LINK_H

#include <stdint.h>
#include "room.h"

int  link_init(void);
void link_service(uint32_t now_ms);   // call every loop, runs the DA16600 bring-up
int  link_ready(void);                // 1 once frames can actually reach the ESP32
const char *link_state_name(void);
void link_send_state(const room_t *r);
void link_log(const char *s);
int  link_take_cmd(void);              // next command from the phone dashboard, -1 if none

#endif
