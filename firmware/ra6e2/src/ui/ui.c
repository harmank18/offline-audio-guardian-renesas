// OLED user interface, 128x64, drawn page by page.
//
//   page 0   AUDIO GUARDIAN            wifi bars (or link state while joining)
//   page 1   divider line
//   page 2-3 big text: LISTENING / last command (2 s) / EMERGENCY (inverted)
//   page 4   model's top guess, small ("ON 92%"), blank while the gate is closed
//   page 5   mic level meter, -60..0 dB, with a tick at the VAD gate
//   page 6   FAN 2 RIGHT  LIGHT ON
//   page 7   CURT OPEN  MOTOR OFF
//
// Nothing is buffered: each page is rendered into a 128 byte stack buffer, hashed, and
// only written to the panel if it changed since the last write. Bit-banged I2C costs
// ~12 ms per page, so a call writes at most a few pages and the rest follow on the next
// status tick (every 250 ms). This keeps the display from stealing time from the mic.
//
// Power: full brightness on activity, dimmed after UI_DIM_MS, panel off after UI_SLEEP_MS.
// Activity = any command (voice or phone), sound above the VAD gate, a boot/self-test
// screen, or an emergency (the screen never sleeps during an emergency). While the panel
// is off nothing is written to it, which also gives the CPU back to the mic.
//
// The ui_* API is unchanged, so app_main.c and selftest.c need no edits. ui_status()
// still receives the status string app_main formats; the level and the top guess are
// read back out of it (both formats app_main produces are handled below).

#include <stdio.h>
#include <string.h>
#include "lcd.h"
#include "ui.h"
#include "app_config.h"
#include "uart_link.h"
#include "timebase.h"

#define HOLD_MS          2000u   // keep a command on screen this long
#define PAGES_PER_STATUS 3u      // max page writes per ui_status() call
#define PAGES_PER_CMD    4u      // max page writes per ui_command() call
#define UI_DIM_MS        30000u  // idle this long -> dim
#define UI_SLEEP_MS      120000u // idle this long -> panel off
#define UI_BRIGHT        0xFF
#define UI_DIMMED        0x08

extern const uint8_t font5x7[64][5];
void lcd_page(unsigned page, const uint8_t *data);   // lcd_oled.c (v8+)
void lcd_power(int on);                              // lcd_oled.c (v9)
void lcd_contrast(uint8_t v);                        // lcd_oled.c (v9)

// ---- what is on screen ----
static struct {
    char     big[17];        // pages 2-3
    char     small[22];      // page 4
    int      level_db;       // page 5
    uint8_t  show_level;
    uint8_t  show_room;      // pages 6-7
    room_t   room;
} s;

static uint32_t hold_until;
static uint32_t last_active;
static uint8_t  power_state;     // 0 on, 1 dimmed, 2 off
static uint32_t sent_hash[8];

// ---- drawing helpers ----
static unsigned glyph(char ch)
{
    if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
    if (ch < 32 || ch > 95) ch = '?';
    return (unsigned)(ch - 32);
}

static void text_small(uint8_t *pg, int x, const char *t)
{
    for (; *t; t++, x += 6) {
        unsigned g = glyph(*t), k;
        for (k = 0; k < 5; k++)
            if (x + (int)k >= 0 && x + (int)k < 128) pg[x + k] = font5x7[g][k];
    }
}

static int small_width(const char *t) { int n = (int)strlen(t); return n ? n * 6 - 1 : 0; }

// stretch the 7 font rows to 14: bit r of the glyph lands on bits 2r, 2r+1
static uint16_t tall(uint8_t v)
{
    uint16_t o = 0;
    unsigned r;
    for (r = 0; r < 8; r++)
        if (v & (1u << r)) o |= (uint16_t)(3u << (2 * r));
    return o;
}

// big text across two pages; double width when it fits (<= 10 chars), else normal width
static void text_big(uint8_t *top, uint8_t *bot, const char *t)
{
    int n = (int)strlen(t), wide = n <= 10, cw = wide ? 12 : 6, w = n ? n * cw - (wide ? 2 : 1) : 0;
    int x = (128 - w) / 2, i;
    unsigned k;
    for (i = 0; i < n; i++, x += cw) {
        unsigned g = glyph(t[i]);
        for (k = 0; k < 5; k++) {
            uint16_t v = tall(font5x7[g][k]);
            int c = x + (int)(wide ? 2 * k : k), r;
            for (r = 0; r < (wide ? 2 : 1); r++) {
                if (c + r < 0 || c + r >= 128) continue;
                top[c + r] = (uint8_t)(v & 0xFF);
                bot[c + r] = (uint8_t)(v >> 8);
            }
        }
    }
}

static int db_to_x(int db)                    // -60..0 dB -> x 9..118
{
    if (db < -60) db = -60;
    if (db > 0) db = 0;
    return 9 + (db + 60) * 109 / 60;
}

static void render(unsigned p, uint8_t *pg)
{
    memset(pg, 0, 128);
    switch (p) {
    case 0:
        text_small(pg, 0, "AUDIO GUARDIAN");
        if (link_ready()) {                   // three signal bars, bottom aligned
            static const uint8_t bars[3] = { 0x60, 0x78, 0x7E };
            unsigned b;
            for (b = 0; b < 3; b++) { pg[116 + b * 4] = bars[b]; pg[117 + b * 4] = bars[b]; }
        } else {
            char st[7];
            snprintf(st, sizeof st, "%s", link_state_name());
            text_small(pg, 127 - small_width(st), st);
        }
        break;
    case 1:
        memset(pg, 0x02, 128);                // 1 px divider
        break;
    case 2:
    case 3: {
        uint8_t top[128], bot[128];
        unsigned i;
        memset(top, 0, sizeof top);
        memset(bot, 0, sizeof bot);
        text_big(top, bot, s.big);
        memcpy(pg, p == 2 ? top : bot, 128);
        if (s.show_room && s.room.emergency)  // inverted banner in an emergency
            for (i = 0; i < 128; i++) pg[i] = (uint8_t)~pg[i];
        break;
    }
    case 4:
        text_small(pg, (128 - small_width(s.small)) / 2, s.small);
        break;
    case 5:
        if (s.show_level) {
            int x, xl = db_to_x(s.level_db), xg = db_to_x(VAD_PEAK_DBFS);
            for (x = 8; x <= 119; x++) pg[x] = 0x42;           // outline top/bottom
            pg[8] = pg[119] = 0x7E;                            // ends
            for (x = 9; x < xl; x++) pg[x] |= 0x3C;            // fill
            pg[xg] |= 0x81;                                    // gate tick sticks out
        }
        break;
    case 6:
        if (s.show_room) {
            char t[22];
            snprintf(t, sizeof t, "FAN %u %s", s.room.fan_speed, s.room.fan_ccw ? "LEFT" : "RIGHT");
            text_small(pg, 1, t);
            snprintf(t, sizeof t, "LIGHT %s", s.room.light ? "ON" : "OFF");
            text_small(pg, 127 - small_width(t), t);
        }
        break;
    case 7:
        if (s.show_room) {
            char t[22];
            snprintf(t, sizeof t, "CURT %s", s.room.curtain_open ? "OPEN" : "SHUT");
            text_small(pg, 1, t);
            snprintf(t, sizeof t, "MOTOR %s", s.room.motor ? "ON" : "OFF");
            text_small(pg, 127 - small_width(t), t);
        }
        break;
    default:
        break;
    }
}

static uint32_t hash128(const uint8_t *d)
{
    uint32_t h = 2166136261u;
    unsigned i;
    for (i = 0; i < 128; i++) { h ^= d[i]; h *= 16777619u; }
    return h;
}

// write up to max changed pages, top first
static void flush(unsigned max)
{
    uint8_t pg[128];
    unsigned p, n = 0;
    for (p = 0; p < 8 && n < max; p++) {
        uint32_t h;
        render(p, pg);
        h = hash128(pg);
        if (h != sent_hash[p]) {
            lcd_page(p, pg);
            sent_hash[p] = h;
            n++;
        }
    }
}

static void set_str(char *dst, unsigned n, const char *src)
{
    snprintf(dst, n, "%s", src ? src : "");
}

static const char *short_name(cmd_t c)       // fits the 10 char double width row
{
    static const char *const n[CMD_COUNT] = {
        "LISTENING", "FAN UP", "FAN DOWN", "FAN LEFT", "FAN RIGHT", "LIGHT ON", "LIGHT OFF",
        "CURT OPEN", "CURT SHUT", "STOP", "GO"
    };
    return (c < CMD_COUNT) ? n[c] : "?";
}

// ---- dim / sleep ----
static void wake(uint32_t now)
{
    last_active = now;
    if (power_state == 2) lcd_power(1);
    if (power_state != 0) lcd_contrast(UI_BRIGHT);
    power_state = 0;
}

static void idle_check(uint32_t now)
{
    uint32_t idle = now - last_active;
    if (s.show_room && s.room.emergency) { wake(now); return; }
    if (idle >= UI_SLEEP_MS) {
        if (power_state != 2) { lcd_power(0); power_state = 2; }
    } else if (idle >= UI_DIM_MS && power_state == 0) {
        lcd_contrast(UI_DIMMED);
        power_state = 1;
    }
}

// ---- API ----
void ui_init(void)
{
    static const uint8_t zero[128];
    unsigned p;
    lcd_init();
    lcd_clear();
    for (p = 0; p < 8; p++) sent_hash[p] = hash128(zero);   // panel is blank now
    ui_text("AUDIO GUARDIAN", "STARTING...");
}

// boot / self-test / error screens: draw everything now
void ui_text(const char *row0, const char *row1)
{
    set_str(s.big, sizeof s.big, row0);
    set_str(s.small, sizeof s.small, row1);
    s.show_level = 0;
    s.show_room = 0;
    wake(millis());
    flush(8);
}

void ui_command(cmd_t c, const room_t *r, uint32_t now_ms)
{
    s.room = *r;
    s.show_room = 1;
    if (r->emergency) {
        set_str(s.big, sizeof s.big, "EMERGENCY");
        set_str(s.small, sizeof s.small, "SAY GO TO CLEAR");
        hold_until = now_ms;
    } else {
        set_str(s.big, sizeof s.big, short_name(c));
        s.small[0] = 0;
        hold_until = now_ms + HOLD_MS;
    }
    wake(now_ms);
    flush(PAGES_PER_CMD);
}

// status from app_main is either "-31dB wifi:ready" (model gated off)
// or "SILENCE 99% -18" / "_silence_ 99% -18dB" (model ran: label, prob, level)
void ui_status(const room_t *r, const char *status, uint32_t now_ms)
{
    int lvl, prob;
    char name[16];

    int holding = (int32_t)(now_ms - hold_until) < 0;      // a command is on screen

    s.room = *r;
    s.show_room = 1;
    if (sscanf(status, "%d", &lvl) == 1) {                     // gated
        s.level_db = lvl;
        s.show_level = 1;
        if (!r->emergency && !holding) s.small[0] = 0;
    } else if (sscanf(status, "%15s %d%% %d", name, &prob, &lvl) == 3) {
        char clean[16];
        unsigned i, k = 0;
        for (i = 0; name[i] && k < sizeof clean - 1; i++) if (name[i] != '_') clean[k++] = name[i];
        clean[k] = 0;
        s.level_db = lvl;
        s.show_level = 1;
        if (!r->emergency && !holding) snprintf(s.small, sizeof s.small, "%s %d%%", clean, prob);
    }

    if (r->emergency) {
        set_str(s.big, sizeof s.big, "EMERGENCY");
        set_str(s.small, sizeof s.small, "SAY GO TO CLEAR");
    } else if (!holding) {
        set_str(s.big, sizeof s.big, "LISTENING");
    }

    if (s.show_level && s.level_db >= VAD_PEAK_DBFS) wake(now_ms);   // someone is speaking
    idle_check(now_ms);
    if (power_state == 2) return;                                    // panel off: draw nothing
    flush(PAGES_PER_STATUS);
}
