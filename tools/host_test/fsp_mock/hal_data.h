// host-side stand-in for the FSP generated hal_data.h, just enough to compile and run the app on a PC
#ifndef HAL_DATA_H
#define HAL_DATA_H
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

typedef int fsp_err_t;
#define FSP_SUCCESS 0

typedef uint32_t bsp_io_port_pin_t;
typedef enum { BSP_IO_LEVEL_LOW = 0, BSP_IO_LEVEL_HIGH = 1 } bsp_io_level_t;
#define BSP_IO_PORT_03_PIN_04 0x0304u
#define BSP_IO_PORT_00_PIN_00 0x0000u
typedef struct { int dummy; } ioport_ctrl_t;
extern ioport_ctrl_t g_ioport_ctrl;
fsp_err_t R_IOPORT_PinWrite(ioport_ctrl_t *c, bsp_io_port_pin_t p, bsp_io_level_t l);
fsp_err_t R_IOPORT_PinRead(ioport_ctrl_t *c, bsp_io_port_pin_t p, bsp_io_level_t *l);

typedef enum { I2S_EVENT_IDLE, I2S_EVENT_TX_EMPTY, I2S_EVENT_RX_FULL } i2s_event_t;
typedef struct { i2s_event_t event; void const *p_context; } i2s_callback_args_t;
typedef enum { I2S_STATE_IN_USE, I2S_STATE_STOPPED } i2s_state_t;
typedef struct { i2s_state_t state; } i2s_status_t;
typedef struct { int dummy; } i2s_ctrl_t;
typedef struct { int dummy; } i2s_cfg_t;
extern i2s_ctrl_t g_i2s0_ctrl;
extern const i2s_cfg_t g_i2s0_cfg;
fsp_err_t R_SSI_Open(i2s_ctrl_t *c, i2s_cfg_t const *cfg);
fsp_err_t R_SSI_Read(i2s_ctrl_t *c, void *dst, uint32_t bytes);
fsp_err_t R_SSI_StatusGet(i2s_ctrl_t *c, i2s_status_t *st);

typedef enum { UART_EVENT_RX_COMPLETE = 1, UART_EVENT_TX_COMPLETE = 2, UART_EVENT_RX_CHAR = 4 } uart_event_t;
typedef struct { uart_event_t event; uint32_t data; } uart_callback_args_t;
typedef struct { int dummy; } uart_ctrl_t;
typedef struct { int dummy; } uart_cfg_t;
extern uart_ctrl_t g_uart0_ctrl;
extern const uart_cfg_t g_uart0_cfg;
fsp_err_t R_SCI_UART_Open(uart_ctrl_t *c, uart_cfg_t const *cfg);
fsp_err_t R_SCI_UART_Write(uart_ctrl_t *c, uint8_t const *src, uint32_t n);

extern uint32_t SystemCoreClock;
uint32_t SysTick_Config(uint32_t ticks);
typedef struct { volatile uint32_t DEMCR; } CoreDebug_Type;
typedef struct { volatile uint32_t CTRL, CYCCNT; } DWT_Type;
extern CoreDebug_Type mock_coredebug;
extern DWT_Type mock_dwt;
#define CoreDebug (&mock_coredebug)
#define DWT (&mock_dwt)
#define CoreDebug_DEMCR_TRCENA_Msk (1u << 24)
#define DWT_CTRL_CYCCNTENA_Msk 1u
static inline void __disable_irq(void) {}
static inline void __enable_irq(void) {}
#endif

// i2c master (OLED)
typedef enum { I2C_MASTER_EVENT_ABORTED = 1, I2C_MASTER_EVENT_RX_COMPLETE = 2, I2C_MASTER_EVENT_TX_COMPLETE = 3 } i2c_master_event_t;
typedef struct { i2c_master_event_t event; } i2c_master_callback_args_t;
typedef struct { int dummy; } i2c_master_ctrl_t;
typedef struct { int dummy; } i2c_master_cfg_t;
typedef struct { fsp_err_t (*open)(i2c_master_ctrl_t *, i2c_master_cfg_t const *);
                 fsp_err_t (*write)(i2c_master_ctrl_t *, uint8_t *, uint32_t, bool); } i2c_master_api_t;
typedef struct { i2c_master_ctrl_t *p_ctrl; i2c_master_cfg_t const *p_cfg; i2c_master_api_t const *p_api; } i2c_master_instance_t;
extern const i2c_master_instance_t g_i2c_oled;
// gpt
typedef struct { int dummy; } timer_ctrl_t;
typedef struct { int dummy; } timer_cfg_t;
extern timer_ctrl_t g_audio_clk_ctrl;
extern const timer_cfg_t g_audio_clk_cfg;
fsp_err_t R_GPT_Open(timer_ctrl_t *c, timer_cfg_t const *cfg);
fsp_err_t R_GPT_Start(timer_ctrl_t *c);
void oled_i2c_callback(i2c_master_callback_args_t *p_args);
#define IOPORT_CFG_PORT_DIRECTION_INPUT  0x00000000u
#define IOPORT_CFG_PORT_DIRECTION_OUTPUT 0x00000004u
#define IOPORT_CFG_PORT_OUTPUT_LOW       0x00000000u
#define BSP_IO_PORT_01_PIN_00 0x0100u
#define BSP_IO_PORT_01_PIN_01 0x0101u
fsp_err_t R_IOPORT_PinCfg(ioport_ctrl_t *c, bsp_io_port_pin_t p, uint32_t cfg);
#define IOPORT_CFG_PULLUP_ENABLE 0x00000010u
