#include <string.h>
#include "hal_data.h"
#include "timebase.h"
#include "lcd.h"

// 1.3"/0.96" I2C OLED (SH1106 or SSD1306, see lcd.h) on P100 = SCL, P101 = SDA.

extern const uint8_t font5x7[64][5];

// I2C is bit-banged on P100 (SCL) / P101 (SDA) as plain GPIO: "1" = pin released
// (input, the OLED board's pull-up takes it high), "0" = pin driven low. This does a
// real ACK check, so oled_ok / oled_addr tell the truth. The SCI0 I2C stack in the
// configurator is left in place but not used.
// if the two wires turn out to be crossed, lcd_init swaps these and carries on
static bsp_io_port_pin_t OLED_SCL = BSP_IO_PORT_01_PIN_00;
static bsp_io_port_pin_t OLED_SDA = BSP_IO_PORT_01_PIN_01;

volatile uint8_t oled_addr;     // address used on the bus
volatile uint8_t i2c_addr_seen; // result code for J-Link: 3C ok, C3 ok after swapping SCL/SDA, 00 none, E1/E2/E3 stuck

static void dly(void)           // ~5 us half period -> ~100 kHz
{
    uint32_t t0 = cycles_now();
    while (cycles_to_us(cycles_now() - t0) < 5u) {}
}
// released = input with the MCU's internal pull-up on, same as the ESP32 Wire library does
static void pin_rel(bsp_io_port_pin_t p)
{
    R_IOPORT_PinCfg(&g_ioport_ctrl, p, IOPORT_CFG_PORT_DIRECTION_INPUT | IOPORT_CFG_PULLUP_ENABLE);
}
static void pin_low(bsp_io_port_pin_t p)
{
    R_IOPORT_PinCfg(&g_ioport_ctrl, p, IOPORT_CFG_PORT_DIRECTION_OUTPUT | IOPORT_CFG_PORT_OUTPUT_LOW);
}
static int pin_get(bsp_io_port_pin_t p)
{
    bsp_io_level_t l = BSP_IO_LEVEL_LOW;
    R_IOPORT_PinRead(&g_ioport_ctrl, p, &l);
    return l == BSP_IO_LEVEL_HIGH;
}
static void i2c_start(void) { pin_rel(OLED_SDA); pin_rel(OLED_SCL); dly(); pin_low(OLED_SDA); dly(); pin_low(OLED_SCL); dly(); }
static void i2c_stop(void)  { pin_low(OLED_SDA); dly(); pin_rel(OLED_SCL); dly(); pin_rel(OLED_SDA); dly(); }
static int i2c_byte(uint8_t b)  // returns 1 if the device pulled SDA low (ACK)
{
    int i, ack;
    for (i = 7; i >= 0; i--) {
        if (b & (1u << i)) pin_rel(OLED_SDA); else pin_low(OLED_SDA);
        dly(); pin_rel(OLED_SCL); dly(); pin_low(OLED_SCL);
    }
    pin_rel(OLED_SDA); dly();
    pin_rel(OLED_SCL); dly();
    ack = !pin_get(OLED_SDA);
    pin_low(OLED_SCL); dly();
    return ack;
}
static int i2c_write(const uint8_t *buf, uint32_t n)
{
    uint32_t i;
    int ok;
    i2c_start();
    ok = i2c_byte((uint8_t)(oled_addr << 1));
    for (i = 0; ok && i < n; i++) ok = i2c_byte(buf[i]);
    i2c_stop();
    return ok ? 0 : -1;
}
// the configurator still has g_i2c_oled with this callback name; it is never opened
void oled_i2c_callback(i2c_master_callback_args_t *p_args) { (void)p_args; }

static int probe(uint8_t a)
{
    int ack;
    i2c_start();
    ack = i2c_byte((uint8_t)(a << 1));
    i2c_stop();
    return ack;
}

static int oled_ok;

static void cmds(const uint8_t *c, uint32_t n)
{
    uint8_t buf[16];
    if (n > sizeof buf - 1) return;
    buf[0] = 0x00;                                    // control byte: commands follow
    memcpy(buf + 1, c, n);
    if (i2c_write(buf, n + 1)) oled_ok = 0;
}

static void page_write(unsigned page, const uint8_t *data)   // 128 bytes
{
    uint8_t c[3], buf[129];
    unsigned col = OLED_COL_OFFSET;
    c[0] = (uint8_t)(0xB0 | page);
    c[1] = (uint8_t)(0x00 | (col & 0x0F));
    c[2] = (uint8_t)(0x10 | (col >> 4));
    cmds(c, 3);
    buf[0] = 0x40;                                    // control byte: display data follows
    memcpy(buf + 1, data, 128);
    if (i2c_write(buf, sizeof buf)) oled_ok = 0;
}

// stretch the 7 font rows to 14: bit r of the glyph lands on bits 2r, 2r+1
static uint16_t tall(uint8_t v)
{
    uint16_t o = 0;
    unsigned r;
    for (r = 0; r < 8; r++)
        if (v & (1u << r)) o |= (uint16_t)(3u << (2 * r));
    return o;
}

int lcd_init(void)
{
#if OLED_SSD1306
    // same sequence as the Adafruit SSD1306 library, 128x64, internal charge pump,
    // page addressing mode so the page/column writes below work as on the SH1106
    static const uint8_t init1[] = { 0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40 };
    static const uint8_t init2[] = { 0x8D, 0x14, 0x20, 0x02, 0xA1, 0xC8, 0xDA, 0x12 };
    static const uint8_t init3[] = { 0x81, 0xCF, 0xD9, 0xF1, 0xDB, 0x40, 0xA4, 0xA6, 0x2E };
#else
    // same sequence as the Adafruit SH1106G library
    static const uint8_t init1[] = { 0xAE, 0xD5, 0x80, 0xA8, 0x3F, 0xD3, 0x00, 0x40 };
    static const uint8_t init2[] = { 0xAD, 0x8B, 0xA1, 0xC8, 0xDA, 0x12, 0x81, 0xFF };
    static const uint8_t init3[] = { 0xD9, 0x1F, 0xDB, 0x40, 0x33, 0xA6, 0xA4 };
#endif
    static const uint8_t on[]    = { 0xAF };
    static const uint8_t allon[] = { 0xA5 }, normal[] = { 0xA4 };
    // sanity check: with nothing pulling them low, both lines must idle high (pull-ups present)
    pin_rel(OLED_SCL); pin_rel(OLED_SDA); dly(); dly();
    // E1 = SCL stuck low, E2 = SDA stuck low, E3 = both
    if (!pin_get(OLED_SCL) || !pin_get(OLED_SDA)) {
        i2c_addr_seen = (uint8_t)(0xE0 | (pin_get(OLED_SCL) ? 0 : 1) | (pin_get(OLED_SDA) ? 0 : 2));
        return -1;
    }
    // 7-bit address 0x3C (0x78 on the board label). i2c_addr_seen after this:
    // 3C = answered, C3 = answered only with SCL/SDA swapped (driver keeps them swapped), 00 = no answer
    if (probe(0x3C)) oled_addr = 0x3C;
    else {
        bsp_io_port_pin_t t = OLED_SCL; OLED_SCL = OLED_SDA; OLED_SDA = t;
        pin_rel(OLED_SCL); pin_rel(OLED_SDA); dly(); dly();
        if (probe(0x3C)) oled_addr = 0xC3;
        else { i2c_addr_seen = 0; return -1; }
    }
    { uint8_t a = oled_addr; oled_addr = 0x3C; i2c_addr_seen = a; }
    oled_ok = 1;
    cmds(init1, sizeof init1);
    cmds(init2, sizeof init2);
    cmds(init3, sizeof init3);
    lcd_clear();
    {   // let the charge pump settle, then light every pixel for half a second as a boot check
        uint32_t t0 = millis();
        while (millis() - t0 < 100u) {}
        cmds(on, sizeof on);
        cmds(allon, sizeof allon);
        t0 = millis();
        while (millis() - t0 < 500u) {}
        cmds(normal, sizeof normal);
    }
    return oled_ok ? 0 : -1;
}

void lcd_clear(void)
{
    static const uint8_t zero[128];
    unsigned p;
    if (!oled_ok) return;
    for (p = 0; p < 8; p++) page_write(p, zero);
}

void lcd_print(unsigned row, const char *s)
{
    uint8_t top[128], bot[128];
    unsigned i, x, x0 = (128u - LCD_COLS * 6u) / 2u;
    int end = 0;
    if (!oled_ok || row >= LCD_ROWS) return;
    memset(top, 0, sizeof top);
    memset(bot, 0, sizeof bot);
    for (i = 0; i < LCD_COLS; i++) {
        char ch = end ? ' ' : s[i];
        if (!ch) { end = 1; ch = ' '; }
        if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32);
        if (ch < 32 || ch > 95) ch = '?';
        for (x = 0; x < 5; x++) {
            uint16_t t = tall(font5x7[ch - 32][x]);
            top[x0 + i * 6 + x] = (uint8_t)(t & 0xFF);
            bot[x0 + i * 6 + x] = (uint8_t)(t >> 8);
        }
    }
    // row 0 on pages 1-2, row 1 on pages 4-5
    page_write(1 + row * 3, top);
    page_write(2 + row * 3, bot);
}

// raw write of one 128 byte page (0..7), used by ui.c to draw the full-screen layout
void lcd_page(unsigned page, const uint8_t *data)
{
    if (!oled_ok || page > 7u) return;
    page_write(page, data);
}

// panel power and brightness, for the ui's dim / sleep (display RAM is kept while off)
void lcd_power(int on)
{
    uint8_t c = on ? 0xAF : 0xAE;
    if (!oled_ok) return;
    cmds(&c, 1);
}

void lcd_contrast(uint8_t v)
{
    uint8_t c[2];
    if (!oled_ok) return;
    c[0] = 0x81;
    c[1] = v;
    cmds(c, 2);
}
