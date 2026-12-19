#ifndef UI_H
#define UI_H

#include <stdint.h>
#include "room.h"

void ui_init(void);
void ui_command(cmd_t c, const room_t *r, uint32_t now_ms);
void ui_status(const room_t *r, const char *status, uint32_t now_ms);   // second row while idle
void ui_text(const char *row0, const char *row1);

#endif
