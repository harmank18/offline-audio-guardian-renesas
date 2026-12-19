# CLAUDE.md: Offline Audio Guardian (Renesas RA6E2)

Read `README.md` first for the architecture, layout, build and flash steps. This file adds what an AI assistant must know and must not break.

## State (20 Dec 2026)

Everything works end to end on hardware: voice recognition, OLED UI with sleep, Wi-Fi link, phone dashboard with control, both 360° servos (curtain on a 5 s timed wind), both LEDs. `main` is the demo build. **Keep `main` working**; do new work on a personal branch (`harman`, `prashanth`, `shukla`) and merge only after testing on the board.

Deadline: report + video submitted by 21 Dec 2026.

## Hard rules

1. **Never run or suggest "Generate Project Content"** in e² studio. The generated FSP files (`ra/`, `ra_gen/`, `ra_cfg/`) are committed and must not be regenerated.
2. **Before replacing an RA6E2 source file, state the expected md5 of the new file.** The user checks it with `md5sum`; stop if it doesn't match. Known-good prefixes are in `expected_md5.txt`.
3. **J-Link scripts must not halt the core.** Scripts with `h` / `g` can hang the firmware. For reading memory, use `mem32` lines only.
4. **Only real, measured numbers** go into the report, README or slides. Never invent accuracy, latency or test results. Ask for the measurement.
5. **No AI attribution in commits.** No "Co-authored-by", no "Generated with Claude" lines in commit messages or PR bodies.
6. **No secrets in the repo.** Never ask for, store or reuse a GitHub token. Use `gh auth login`.
7. The ESP32 sketch stays a **single paste-able `.ino`** (the team flashes by pasting into Arduino IDE). The dashboard HTML lives inside it as `PAGE[] PROGMEM`. No CDNs or external files; keep it under about 20 KB.
8. Give **full commands** (paths included). The team is new to e² studio.
9. Files sent to the team get a **unique, versioned filename** (e.g. `ui_v4_x.c`), never a reused name.

## RA6E2 firmware map (`firmware/ra6e2/src/`)

| File | Role |
|---|---|
| `app/app_main.c` | Main loop: audio → features → inference → decision → state → OLED + link; applies phone commands; `#stats` every 5 s. |
| `app/app_config.h` | Tunables: `MIC_GAIN_SHIFT 3`, `VAD_PEAK_DBFS -20`, `KWS_THRESHOLD 0.70f`, `KWS_VOTES 2`, `INFER_EVERY_FRAMES 12`, `MIC_RING_LEN 4096` (verify the exact header with grep before editing). |
| `audio/mic_ssi.c` | INMP441 over I²S (SSIE), DC blocker pole 0.96. |
| `kws/kws_net.c` | int8 DS-CNN kernels using Cortex-M33 DSP (SIMD) instructions; bit-exact with the reference. |
| `link/uart_link.c/.h` | DA16600 AT link on SCI9 @115200; parses `+TRDUS:2,<ip>,<port>,<len>,<data>`; `link_take_cmd()` queue (4). |
| `ui/ui.c`, `ui/lcd_oled.c` | SH1106 OLED (bit-banged I²C): layout, dim at 30 s, off at 2 min, wake on speech/command/emergency. |
| `selftest/` | Boot self-test (S1 re-runs it; S2 resets). |

Measured: model 113.8 ms per run, MFCC 2.9 ms per frame, 0 overruns, fs ≈ 15,920 Hz; silent room ≈ −30 dB, speech ≈ −20 dB at gain 3.
Past root cause worth knowing: "words recognised but never accepted" was overrun resets wiping the votes. The speed-up fixed it, so keep inference + MFCC inside the 240 ms budget.

## Wire protocol (both sides must change together)

- RA6E2 → ESP32 state: `$S,...*XX` (XX = hex XOR of the chars between `$` and `*`), on every change + 1 s heartbeat.
- RA6E2 → ESP32 logs: lines starting `#`: `#stats inf=.. feat=.. ovr=.. fs=.. lvl=..`, `#heard <word> <prob>%`, `phone <NAME>`.
- ESP32 → RA6E2 command: `$C,<N>*XX` by UDP to the DA16600 (port 5006). N: 1 fan+, 2 fan−, 3 left, 4 right, 5 light on, 6 light off, 7 curtain open, 8 curtain close, 9 stop (emergency), 10 go. In an emergency only 10 is accepted.
- DA16600 bring-up: `AT+WFJAPA` (join AudioGuardian), `AT+TRUSE=5006`, `AT+TRUR=192.168.4.1,5005`, then ESC-S data frames.

## ESP32 room node (`firmware/esp32/guardian_room_node/guardian_room_node.ino`)

SoftAP `AudioGuardian` / `guardian123`, 192.168.4.1, UDP 5005. HTTP: `GET /` page, `GET /s` state JSON, `GET /c?k=N` command (503 when the board link is down). Pins: fan servo 18, curtain servo 19, yellow LED 22, red LED 21 (flashes about 2.5 Hz in an emergency), relay 23, status LED 2, UART fallback 16/17. Stopped servos get duty 0 (no pulses) so 360° servos cannot creep. The tunables at the top of the sketch are documented in `docs/handoff_phone_dashboard_and_video.pdf`.

## Case (`hardware/case/`)

CadQuery 2.8 script `guardian_case_v6.py` → base, lid, clamps STEP. Top view: X = PMOD end (left) → USB end (right); Y = DA16600/PMOD1 side (bottom) → PMOD2 side (top). Board component side up on 4.8 mm pads; perf (96 × 60) plugs into the board's black female sockets; OLED + mic flush in the lid on screw clamps (M3, no foam). USB opening: USB nearest edge 28 mm from the PMOD1 long edge, 16.8 mm from the PMOD2 long edge.

## Open items

Relay on GPIO23 (optional), accuracy table (real data), video script/recording, report PDF, Drive upload + form by 21 Dec 2026.
