# Offline Audio Guardian (Renesas RA6E2)

Offline keyword spotting that controls a model room, entered in the **VLSID 2027 Design Contest** (final round).
Team: Harman Kishnadwala, Prashanth Kannan, Ayush Shukla (BITS Pilani K.K. Birla Goa).

Deliverables: PDF report + 8–10 min demo video on Google Drive ("anyone with link"), submitted via the contest form by **21 Dec 2026**.

## How it works

```
INMP441 I2S mic ──> RA6E2 (MFCC -> int8 DS-CNN -> decision logic) ──> SH1106 1.3" OLED
                          │ UART (SCI9, 115200)
                          v
                    DA16600 Wi-Fi Pmod (PMOD1) ── UDP ──> ESP32-WROOM room node (192.168.4.1:5005)
                                                              ├─ fan servo, curtain servo, LEDs, relay
                                                              └─ phone dashboard  http://192.168.4.1
```

- Board: Renesas QuickConnect Beginners Kit V2.0, FPB-RA6E2 (R7FA6E2BB3CFM, Cortex-M33 200 MHz).
- 12 classes: `_silence_ _unknown_ yes no up down left right on off stop go`.
- The RA6E2 owns the room state. Voice and phone commands both go through it, so OLED, actuators and phone always agree.
- Words: on/off = light, yes/no = curtain, up/down = fan speed 0–3, left/right = fan direction, stop = emergency, go = motor on / clear emergency.

## Repo layout

| Path | What |
|---|---|
| `firmware/ra6e2/` | The complete e² studio project (source **and** FSP config: `configuration.xml`, `ra/`, `ra_gen/`, `ra_cfg/`, `script/`). Builds as-is. |
| `firmware/ra6e2_release/` | `flash.jlink` and the last good build, so the board can be flashed without building. |
| `firmware/esp32/guardian_room_node/` | Single-file ESP32 sketch: actuators, Wi-Fi AP, phone dashboard (HTML embedded). |
| `hardware/case/` | 3D-printable case: base, lid, clamps (STEP) + the CadQuery script that generates them. |
| `docs/` | Phone dashboard / video handoff PDF, dashboard screenshot. |
| `tools/ml_handoff/` | Model (`kws_int8.tflite`, `kws_model_data.cc/.h`), labels, `norm.json`, mel filterbank, `FEATURE_SPEC.md`, golden clips. |
| `tools/host_test/` | PC-side test harness for the MFCC + network code (from the 18 Dec port snapshot). |
| `CLAUDE.md` | Context and rules for Claude Code working in this repo. |
| `expected_md5.txt` | md5 prefixes of the known-good RA6E2 files. |

## Branches and how to work

- `main` = the known-good, demo-ready version. Don't push half-finished work here.
- `harman`, `prashanth`, `shukla` = personal dev branches, all start identical to `main`.

```bash
git clone https://github.com/<owner>/offline-audio-guardian-renesas.git
cd offline-audio-guardian-renesas
git checkout harman            # your branch
# ...edit, build, test on the board...
git add -A && git commit -m "what you changed"
git push
# when it works, merge into main:
gh pr create --base main --fill     # then review + merge on GitHub
# or directly:  git checkout main && git pull && git merge harman && git push
```

Before starting work each day: `git checkout <your-branch> && git merge main` to pick up what others merged.

## Build and flash: RA6E2

Tools: e² studio 2026-10.1, FSP 6.7.0, xPack GCC 14.2.1 (`~/toolchains/xpack-arm-none-eabi-gcc-14.2.1-1.1`).

1. e² studio → File → Import → Existing Projects into Workspace → select `firmware/ra6e2`.
2. **Never click "Generate Project Content".** It overwrites the setup. The generated files are already committed.
3. Build with the hammer icon.
4. Flash from the project's `Debug` folder (created by the build; on a fresh clone, copy `firmware/ra6e2_release/flash.jlink` into it first). J-Link comes from the STM32CubeIDE install:

```bash
J=/home/harman/st/stm32cubeide_2.2.0/plugins/com.st.stm32cube.ide.mcu.externaltools.jlink.linux64_2.5.400.202603181158/tools/bin
cd firmware/ra6e2/Debug        # on Harman's laptop: ~/e2_studio/workspace/Offline_Audio_Guardian/Debug
LD_LIBRARY_PATH="$J" "$J/JLinkExe" -device R7FA6E2BB -if SWD -speed 4000 -autoconnect 1 -CommanderScript flash.jlink
```

Answer **No** if J-Link offers a firmware update. Adjust `J=` to your own J-Link path.

Decision settings (`app_config.h`): `MIC_GAIN_SHIFT 3`, `VAD_PEAK_DBFS -20`, `KWS_THRESHOLD 0.70`, `KWS_VOTES 2`, inference every 12 frames (240 ms), `MIC_RING_LEN 4096`. DC-blocker pole 0.96 in `mic_ssi.c`.

Measured on the board: model run 113.8 ms (237.5 ms before the DSP-instruction kernels), MFCC 2.9 ms per frame, 0 overruns, mic fs ≈ 15,920 Hz.

## Build and flash: ESP32

Arduino IDE 2.x → board "ESP32 Dev Module" → open `firmware/esp32/guardian_room_node/guardian_room_node.ino` → Upload (hold BOOT if it sticks at "Connecting…") → Serial Monitor 115200.

Pins: fan servo GPIO18, curtain servo 19 (both 360° continuous), yellow LED 22, red alarm LED 21 (330 Ω each), relay 23, status LED 2, UART fallback RX/TX 16/17. Servos on a separate 5 V supply, grounds shared.

Phone: join Wi-Fi `AudioGuardian` (password `guardian123`, demo network only), open `http://192.168.4.1`.

## Case

`hardware/case/`: base (v6), lid, clamps. Outer size about 104 × 71 × 37 mm plus screw ears. Print in PLA, no supports, lid printed upside down (flat top on the bed). 8 × M3 self-tapping screws about 8 mm long. The board sits on 4.8 mm pads (double-sided tape on top). To regenerate: `pip install cadquery && python3 guardian_case_v6.py`.

## Still to do

- Relay appliance on GPIO23 (optional).
- Accuracy results table for the report (real measurements only).
- Video script, recording, edit.
- Report PDF; Drive upload; form submission by 21 Dec 2026.
