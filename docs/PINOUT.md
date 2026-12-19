# Pin configuration: Offline Audio Guardian

Every wire in the system. The RA6E2 pins come from the source (`src/ui/lcd_oled.c`, `src/link/uart_link.c`, `src/audio/mic_ssi.c`, `src/app/board_cfg.h`) and the FSP setup used on 18 Dec 2026. The ESP32 pins come from `guardian_room_node.ino`.
If you change a pin, change it in the e² studio **Pins tab / `configuration.xml`** (or the sketch) **and** here.

## RA6E2 (FPB-RA6E2, R7FA6E2BB3CFM)

### INMP441 I²S microphone (SSIE0, pin group _C)

| INMP441 pin | RA6E2 pin | Function |
|---|---|---|
| SCK | **P407** | SSIBCK0 (bit clock, ≈1.02 MHz) |
| WS | **P207** | SSILRCK0 (word select, ≈16 kHz) |
| SD | **P301** | SSIRXD0 (data from the mic) |
| L/R | GND | selects the left slot (`MIC_CHANNEL 0`) |
| VDD | +3V3_MCU | 3.3 V only |
| GND | GND | |

**Required jumper: P111 → P402.** GPT3 (`g_audio_clk`) outputs ≈1.0204 MHz on P111 (GTIOC3A). P402 is the SSIE AUDIO_CLK input. Without this wire there is no mic clock and no audio.
Sample rate = 100 MHz / 98 / 64 ≈ 15.94 kHz. The firmware measures it and reports `fs=` in `#stats` (≈15,920 Hz measured).

### SH1106 1.3" OLED (I²C, bit-banged)

| OLED pin | RA6E2 pin | Function |
|---|---|---|
| GND | GND | |
| VCC | +3V3_MCU | |
| SCK | **P100** | SCL (GPIO, open-drain style) |
| SDA | **P101** | SDA (GPIO, open-drain style) |

- Address 0x3C. The pull-ups are on the OLED module.
- `lcd_oled.c` drives these as plain GPIO. The SCI0 I²C instance (`g_i2c_oled`) is still in the configurator but unused.
- If SCL and SDA are crossed, the driver detects it and swaps them automatically.
- **Leave PMOD2 empty**: its I²C mode uses the same P100/P101 pins.

### DA16600 Wi-Fi Pmod (PMOD1)

| Pmod | RA6E2 pin | Function |
|---|---|---|
| PMOD1 (pin 1 to pin 1) | **P109** | SCI9 TX → DA16600 RX |
| | **P110** | SCI9 RX ← DA16600 TX |

UART `g_uart0` = SCI9, 115200 8N1. The module plugs straight into PMOD1, with no jumpers.

### On-board

| Item | Pin | Use |
|---|---|---|
| S1 user switch | P304 (active low) | Re-runs the boot self-test |
| S2 | RESET | Reset |
| Buzzer / status LED | not assigned | `HAS_BUZZER 0`, `HAS_STATUS_LED 0` in `board_cfg.h` |

### RA6E2 FSP instances

| Instance | Driver | Settings |
|---|---|---|
| `g_i2s0` | r_ssi | ch 0, master, 24-bit data / 32-bit word, WS continue, external AUDIO_CLK ÷1, callback `mic_i2s_callback`, RX via DTC (SSI0 RXI) |
| `g_audio_clk` | r_gpt | ch 3, saw-wave PWM, period 98 counts (PCLKD 100 MHz), 50 % duty, GTIOCA on P111 |
| `g_uart0` | r_sci_uart | SCI9, 115200 8N1, callback `link_uart_callback`, P109 TX / P110 RX |
| `g_i2c_oled` | r_sci_i2c | SCI0 on P100/P101 (unused by the current bit-banged driver) |

## ESP32-WROOM room node

| GPIO | Connects to | Notes |
|---|---|---|
| 18 | Fan servo signal | 360° continuous; stop pulse 1500 µs |
| 19 | Curtain servo signal | 360° continuous; 5 s timed wind |
| 22 | Yellow light LED | via 330 Ω |
| 21 | Red alarm LED | via 330 Ω; flashes ≈2.5 Hz in an emergency |
| 23 | Relay IN | optional, not wired yet; `RELAY_ACTIVE_HIGH true` (flip for active-low modules) |
| 2 | On-board status LED | solid = link ok, slow blink = no link, fast = emergency |
| 16 | UART fallback RX | only for the wired fallback (`LINK_VIA_WIFI 0`): RA6E2 SCI9 TX (P109) → GPIO16, plus common GND |
| 17 | UART fallback TX | unused |

LEDs are active high (`LED_ACTIVE_HIGH true`): GPIO → 330 Ω → LED anode, cathode → GND.

**Servo power:** red to a separate 5 V supply, brown/black to that supply's GND, **supply GND tied to ESP32 GND**, orange/yellow signal to the GPIO. Don't power the servos from the ESP32's 3V3 pin.

## Network (no wires, listed for completeness)

ESP32 SoftAP `AudioGuardian` / `guardian123`, ESP32 = 192.168.4.1, UDP 5005. DA16600 local UDP port 5006.

## Check that this matches the code

```bash
cd ~/offline-audio-guardian-renesas/firmware/ra6e2
grep -in "P407\|P207\|P301\|P402\|P111\|P109\|P110\|P100\|P101" configuration.xml | head -40
grep -n "BSP_IO_PORT" src/ui/lcd_oled.c src/app/board_cfg.h
grep -n "PIN_" ../esp32/guardian_room_node/guardian_room_node.ino | head
```
