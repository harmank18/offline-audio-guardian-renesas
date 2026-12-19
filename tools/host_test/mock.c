#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "hal_data.h"

ioport_ctrl_t g_ioport_ctrl;
i2s_ctrl_t g_i2s0_ctrl; const i2s_cfg_t g_i2s0_cfg;
uart_ctrl_t g_uart0_ctrl; const uart_cfg_t g_uart0_cfg;
uint32_t SystemCoreClock = 200000000u;
CoreDebug_Type mock_coredebug; DWT_Type mock_dwt;

void *mock_ssi_dst; uint32_t mock_ssi_bytes; int mock_ssi_state = I2S_STATE_STOPPED;
void link_uart_callback(uart_callback_args_t *p);

fsp_err_t R_IOPORT_PinWrite(ioport_ctrl_t *c, bsp_io_port_pin_t p, bsp_io_level_t l) { (void)c; (void)p; (void)l; return 0; }
fsp_err_t R_IOPORT_PinRead(ioport_ctrl_t *c, bsp_io_port_pin_t p, bsp_io_level_t *l) { (void)c; (void)p; *l = BSP_IO_LEVEL_HIGH; return 0; }
fsp_err_t R_SSI_Open(i2s_ctrl_t *c, i2s_cfg_t const *cfg) { (void)c; (void)cfg; return 0; }
fsp_err_t R_SSI_Read(i2s_ctrl_t *c, void *dst, uint32_t bytes) { (void)c; mock_ssi_dst = dst; mock_ssi_bytes = bytes; mock_ssi_state = I2S_STATE_IN_USE; return 0; }
fsp_err_t R_SSI_StatusGet(i2s_ctrl_t *c, i2s_status_t *st) { (void)c; st->state = (i2s_state_t)mock_ssi_state; return 0; }
fsp_err_t R_SCI_UART_Open(uart_ctrl_t *c, uart_cfg_t const *cfg) { (void)c; (void)cfg; return 0; }
// pretends to be a DA16600 running the AT firmware
static char at_cmd[256]; static int at_len, in_pkt, pkt_left; static char pkt[256]; static int pkt_n;
static char replies[1024]; static int rep_len;
int mock_packets;
static void reply(const char *r) { int n = (int)strlen(r); memcpy(replies + rep_len, r, n); rep_len += n; }
static void at_line(const char *c)
{
    printf("  [DA16600 <- %s]\n", c);
    if (!strncmp(c, "AT+WFJAPA=", 10)) { reply("OK\r\n"); reply("+WFJAP:1,'AudioGuardian',192.168.4.2\r\n"); }
    else reply("OK\r\n");
}
fsp_err_t R_SCI_UART_Write(uart_ctrl_t *c, uint8_t const *src, uint32_t n)
{
    uart_callback_args_t a = { UART_EVENT_TX_COMPLETE, 0 };
    uint32_t i;
    (void)c;
    for (i = 0; i < n; i++) {
        char ch = (char)src[i];
        if (in_pkt == 0 && ch == 0x1b) { in_pkt = 1; pkt_n = 0; continue; }
        if (in_pkt) {   // ESC S 2 <len> , 0 , 0 , data
            pkt[pkt_n++] = ch;
            if (in_pkt == 1) {
                if (pkt_n >= 7 && pkt[pkt_n - 1] == ',' ) {
                    int commas = 0, k; for (k = 0; k < pkt_n; k++) commas += pkt[k] == ',';
                    if (commas == 3) { pkt[pkt_n] = 0; pkt_left = atoi(pkt + 2); in_pkt = 2; pkt_n = 0; }
                }
            } else if (--pkt_left == 0) {
                pkt[pkt_n] = 0; mock_packets++;
                printf("  [UDP -> esp32] %s", pkt); in_pkt = 0; reply("OK\r\n");
            }
            continue;
        }
        if (ch == '\n') { at_cmd[at_len] = 0; if (at_len) at_line(at_cmd); at_len = 0; }
        else if (ch != '\r' && at_len < 255) at_cmd[at_len++] = ch;
    }
    link_uart_callback(&a);
    return 0;
}
void mock_uart_pump(void)
{
    int i;
    for (i = 0; i < rep_len; i++) { uart_callback_args_t a = { UART_EVENT_RX_CHAR, (uint8_t)replies[i] }; link_uart_callback(&a); }
    rep_len = 0;
}
uint32_t SysTick_Config(uint32_t t) { (void)t; return 0; }

// fake SH1106: 132 x 8 pages
static i2c_master_ctrl_t oled_ctrl; static const i2c_master_cfg_t oled_cfg;
static uint8_t oled_ram[8][132]; static unsigned o_page, o_col;
static fsp_err_t m_open(i2c_master_ctrl_t *c, i2c_master_cfg_t const *cfg) { (void)c; (void)cfg; return 0; }
static fsp_err_t m_write(i2c_master_ctrl_t *c, uint8_t *src, uint32_t n, bool restart)
{
    i2c_master_callback_args_t a = { I2C_MASTER_EVENT_TX_COMPLETE };
    uint32_t i;
    (void)c; (void)restart;
    if (src[0] == 0x00) {
        for (i = 1; i < n; i++) {
            uint8_t b = src[i];
            if ((b & 0xF0) == 0xB0) o_page = b & 7;
            else if ((b & 0xF0) == 0x00) o_col = (o_col & 0xF0) | (b & 0x0F);
            else if ((b & 0xF0) == 0x10) o_col = (o_col & 0x0F) | ((b & 0x0F) << 4);
        }
    } else if (src[0] == 0x40) {
        for (i = 1; i < n; i++) if (o_col < 132) oled_ram[o_page][o_col++] = src[i];
    }
    oled_i2c_callback(&a);
    return 0;
}
void mock_oled_dump(void)
{
    unsigned y, x;
    FILE *f = fopen("oled.pbm", "w");
    if (!f) return;
    fprintf(f, "P1\n128 64\n");
    for (y = 0; y < 64; y++) {
        for (x = 0; x < 128; x++) fprintf(f, "%d ", (oled_ram[y / 8][x + 2] >> (y % 8)) & 1);
        fprintf(f, "\n");
    }
    fclose(f);
}

static const i2c_master_api_t oled_api = { m_open, m_write };
const i2c_master_instance_t g_i2c_oled = { &oled_ctrl, &oled_cfg, &oled_api };
timer_ctrl_t g_audio_clk_ctrl; const timer_cfg_t g_audio_clk_cfg;
fsp_err_t R_GPT_Open(timer_ctrl_t *c, timer_cfg_t const *cfg) { (void)c; (void)cfg; return 0; }
fsp_err_t R_GPT_Start(timer_ctrl_t *c) { (void)c; return 0; }
