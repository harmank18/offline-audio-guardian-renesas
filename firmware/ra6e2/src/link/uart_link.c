#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "hal_data.h"
#include "app_config.h"
#include "timebase.h"
#include "uart_link.h"

// FSP r_sci_uart, instance g_uart0 (SCI9 on PMOD1), 115200 8N1.
// Frame to the ESP32 is the same as the STM32 version: $S,fan,dir,light,curtain,motor,emergency*XX
// With LINK_VIA_WIFI the bytes go to the DA16600 instead, wrapped in its UDP send command.

#define TX_RING 1024u
static char tx_buf[TX_RING];
static volatile uint32_t tx_head, tx_tail, tx_busy_len;
static volatile uint8_t  tx_busy;

static void kick(void)
{
    uint32_t tail = tx_tail, head = tx_head, idx, n;
    if (tx_busy || tail == head) return;
    idx = tail & (TX_RING - 1u);
    n = head - tail;
    if (n > TX_RING - idx) n = TX_RING - idx;      // only up to the end of the ring, the rest goes next time
    tx_busy = 1;
    tx_busy_len = n;
    if (R_SCI_UART_Write(&g_uart0_ctrl, (uint8_t const *)&tx_buf[idx], n) != FSP_SUCCESS) {
        tx_busy = 0;
        tx_tail = head;                            // drop it rather than get stuck
    }
}

static void put_bytes(const char *s, uint32_t n)
{
    uint32_t head, i;
    __disable_irq();
    head = tx_head;
    if (TX_RING - 1u - (head - tx_tail) >= n) {    // ring full: just drop it
        for (i = 0; i < n; i++) tx_buf[(head + i) & (TX_RING - 1u)] = s[i];
        tx_head = head + n;
    }
    kick();
    __enable_irq();
}

static void put_str(const char *s) { put_bytes(s, (uint32_t)strlen(s)); }

// ---- rx: lines from the DA16600 (only used in wifi mode) ----
#define RX_LINES 4u
static char rx_line[RX_LINES][96];
static volatile uint32_t rx_wr, rx_rd;
static uint32_t rx_len;

// name this function as the callback of g_uart0 in the configurator
void link_uart_callback(uart_callback_args_t *p_args)
{
    if (p_args->event == UART_EVENT_TX_COMPLETE) {
        tx_tail += tx_busy_len;
        tx_busy = 0;
        kick();
    } else if (p_args->event == UART_EVENT_RX_CHAR) {
        char ch = (char)p_args->data;
        char *line = rx_line[rx_wr % RX_LINES];
        if (ch == '\r') return;
        if (ch == '\n') {
            if (rx_len) {
                line[rx_len] = 0;
                if (rx_wr - rx_rd < RX_LINES) rx_wr++;   // full: overwrite the newest
                rx_len = 0;
            }
            return;
        }
        if (rx_len < sizeof rx_line[0] - 1u) line[rx_len++] = ch;
    }
}

static const char *next_line(void)
{
    static char copy[96];
    if (rx_rd == rx_wr) return 0;
    memcpy(copy, rx_line[rx_rd % RX_LINES], sizeof copy);
    rx_rd++;
    return copy;
}

// ---- commands from the phone dashboard: phone -> ESP32 -> UDP -> DA16600 -> here ----
// The DA16600 reports a received datagram as  +TRDUS:2,<ip>,<port>,<len>,<data>
// and the ESP32 sends  $C,<cmd>*XX  (cmd = cmd_t number, XX = xor of the chars between $ and *)
#define PCMD_Q 4u
static int8_t   pcmd_q[PCMD_Q];
static uint32_t pcmd_wr, pcmd_rd;

static void phone_line(const char *l)
{
    const char *p = l, *star, *q;
    int commas = 0;
    uint8_t x = 0;
    long n;
    while (*p && commas < 4) { if (*p == ',') commas++; p++; }   // skip cid, ip, port, len
    if (commas < 4 || p[0] != '$' || p[1] != 'C' || p[2] != ',') return;
    star = strchr(p, '*');
    if (!star) return;
    for (q = p + 1; q < star; q++) x ^= (uint8_t)*q;
    if ((uint8_t)strtoul(star + 1, 0, 16) != x) return;
    n = strtol(p + 3, 0, 10);
    if (n <= (long)CMD_NONE || n >= (long)CMD_COUNT) return;
    if (pcmd_wr - pcmd_rd < PCMD_Q) pcmd_q[pcmd_wr++ % PCMD_Q] = (int8_t)n;
}

int link_take_cmd(void)
{
    if (pcmd_rd == pcmd_wr) return -1;
    return pcmd_q[pcmd_rd++ % PCMD_Q];
}

// ---- DA16600 bring-up ----
typedef enum { W_BOOT, W_AT, W_JOIN, W_CLOSE, W_UDP, W_PEER, W_READY } wstate_t;
static wstate_t ws = W_BOOT;
static uint32_t w_deadline, w_tries;

static const char *const wnames[] = { "boot", "at", "join", "close", "udp", "peer", "ready" };

const char *link_state_name(void) { return LINK_VIA_WIFI ? wnames[ws] : "uart"; }
int link_ready(void) { return LINK_VIA_WIFI ? ws == W_READY : 1; }

static void go(wstate_t s, uint32_t now, uint32_t timeout_ms, const char *cmd)
{
    ws = s;
    w_deadline = now + timeout_ms;
    if (cmd) put_str(cmd);
}

void link_service(uint32_t now)
{
#if LINK_VIA_WIFI
    const char *l;
    int ok = 0, err = 0, joined = 0, dropped = 0;

    while ((l = next_line()) != 0) {
        if (!strcmp(l, "OK")) ok = 1;
        else if (!strncmp(l, "ERROR", 5)) err = 1;
        else if (!strncmp(l, "+WFJAP:1", 8)) joined = 1;
        else if (!strncmp(l, "+WFJAP:0", 8)) err = 1;
        else if (!strncmp(l, "+WFDAP:0", 8)) dropped = 1;   // lost the access point
        else if (!strncmp(l, "+TRDUS", 6)) phone_line(l);  // a command from the phone dashboard
    }
    if (dropped && ws >= W_JOIN) { w_tries = 0; go(W_JOIN, now, 0, 0); }

    switch (ws) {
    case W_BOOT:   // give the module time to boot after power-up
        if ((int32_t)(now - w_deadline) >= 0) go(W_AT, now, 500, "AT\r\n");
        break;
    case W_AT:
        if (ok) { w_tries = 0; go(W_JOIN, now, 0, 0); }
        else if ((int32_t)(now - w_deadline) >= 0) go(W_AT, now, 500, "AT\r\n");
        break;
    case W_JOIN:
        if (joined) { go(W_CLOSE, now, 2000, "AT+TRTALL\r\n"); break; }
        if (err || (int32_t)(now - w_deadline) >= 0) {
            w_tries++;
            go(W_JOIN, now, 20000, "AT+WFJAPA=" WIFI_SSID "," WIFI_PASS "\r\n");
        }
        break;
    case W_CLOSE:  // close any old sessions, ERROR is fine here
        if (ok || err || (int32_t)(now - w_deadline) >= 0) {
            char cmd[40];
            snprintf(cmd, sizeof cmd, "AT+TRUSE=%d\r\n", WIFI_LOCAL_PORT);
            go(W_UDP, now, 2000, cmd);
        }
        break;
    case W_UDP:
        if (ok) {
            char cmd[48];
            snprintf(cmd, sizeof cmd, "AT+TRUR=%s,%d\r\n", WIFI_PEER_IP, WIFI_PEER_PORT);
            go(W_PEER, now, 2000, cmd);
        } else if (err || (int32_t)(now - w_deadline) >= 0) go(W_CLOSE, now, 2000, "AT+TRTALL\r\n");
        break;
    case W_PEER:
        if (ok) go(W_READY, now, 0, 0);
        else if (err || (int32_t)(now - w_deadline) >= 0) go(W_CLOSE, now, 2000, "AT+TRTALL\r\n");
        break;
    case W_READY:
    default:
        break;
    }
#else
    (void)now;
#endif
}

// one datagram per frame: <ESC>S <cid=2><len>,0,0,<data>  (0,0 = the peer set with AT+TRUR)
static void send_packet(const char *data)
{
#if LINK_VIA_WIFI
    char hdr[24];
    if (ws != W_READY) return;
    snprintf(hdr, sizeof hdr, "\x1bS2%u,0,0,", (unsigned)strlen(data));
    put_str(hdr);
    put_str(data);
#else
    put_str(data);
#endif
}

int link_init(void)
{
    ws = W_BOOT;
    w_deadline = millis() + 1500u;
    return R_SCI_UART_Open(&g_uart0_ctrl, &g_uart0_cfg) == FSP_SUCCESS ? 0 : -1;
}

void link_send_state(const room_t *r)
{
    char body[40], line[52];
    unsigned i;
    uint8_t x = 0;
    snprintf(body, sizeof body, "S,%u,%u,%u,%u,%u,%u", r->fan_speed, r->fan_ccw, r->light,
             r->curtain_open, r->motor, r->emergency);
    for (i = 0; body[i]; i++) x ^= (uint8_t)body[i];   // nmea style xor checksum
    snprintf(line, sizeof line, "$%s*%02X\n", body, x);
    send_packet(line);
}

void link_log(const char *s)
{
    char line[100];
    snprintf(line, sizeof line, "#%s\n", s);
    send_packet(line);
}
