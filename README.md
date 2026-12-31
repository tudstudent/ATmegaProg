# ATmegaProg (maintained fork)

**Turn an Arduino Mega 2560 into a universal AVR programmer — STK500v2 / STK600 XPROG, avrdude-compatible.**

ATmegaProg is a serial AVR programmer for classic AVR tiny/mega microcontrollers, reduced-core tinyAVRs, XMEGA devices and modern UPDI parts. It speaks the Atmel STK500v2 and STK600 XPROG protocols over USB serial — 115200 baud with stock Mega 2560 16U2 firmware (default), or 1,000,000 baud with the custom 1 Mbaud full-duplex 16U2 bridge — and works with either the stock ATmegaProg Mega 2560 shield or a bare no-socket Mega 2560 wired directly to the target. This repository is a maintained fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (upstream v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`), distributed under the same **GNU GPL v3.0** ([`LICENSE`](LICENSE), unchanged).

## Targets and interfaces

| Target family / feature | Interface / mode | Notes |
|---|---|---|
| Classic AVR tiny/mega/AT90 | ISP, HVPP, HVSP (STK500v2); JTAG (XPROG mode 1, variant 1) | HVPP restores parts with disabled reset/ISP fuses; HVSP includes ATtiny15L 16-pulse SCI mode and STK600 `0x3D`/`0x3E` aliases; classic JTAG includes boundary scan, OCD debugger and both page modes. |
| Reduced-core tinyAVR (ATtiny4/5/9/10/20/40/102/104) | TPI (XPROG mode 2) | Bit-bang default with optional USART3 fast path; enter/leave, memory, erase and polling. |
| XMEGA with PDI | PDI / XMEGA NVM (XPROG mode 0) and JTAG (XPROG mode 1, XMEGA variant 2 default) | Built-in table auto-configures NVM geometry at ENTER; optional USART3 fast path on PDI; JTAG supports chains of 1–16 devices. |
| UPDI parts (tinyAVR 0/1/2, megaAVR 0, AVR-Dx/AVR8X) | UPDI (XPROG mode 3) | Single-wire open-drain; firmware-emulated CRC and APP/BOOT section erase; software chip-erase-to-enter unlock and one-shot 12 V HV-UPDI pulse through the external protection adapter. |
| Classic AVR with debugWIRE | debugWIRE (XPROG mode 4) | Programming plus debugger/OCD extension (`DW_*`) and GDB RSP stub helper; >64 KiB RAMPZ/ELPM, partial-page writes, EEPROM EEPM modes and ready polling. |
| STK500v2 / STK600 general commands | General protocol commands | `SIGN_ON`, `GET/SET_PARAMETER` (AVR068 and STK600 parameters), `LOAD_ADDRESS`, `SET_CONTROL_STACK`, legacy `SET_DEVICE_PARAMETERS` (`0x04`) fallbacks/gates/bounds, AVR053 `OSCCAL` (`0x05`) on ISP and classic JTAG, `CHECK_TARGET_CONNECTION`, `LOAD_RC_ID_TABLE`/`LOAD_EC_ID_TABLE`, `PARAM_DATA`, `PARAM_DISCHARGEDELAY`, clock-out (`PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH`, `PARAM2_CLOCK_CONF`), STK600 status/cards/AREF/clock/reset emulation. |

All protocols are available on both frontends. Per-device lists and package profiles are in [`docs/supported-ics.md`](docs/supported-ics.md); command, timing, SCK-duration and vendor-extension details are in [`docs/protocol-reference.md`](docs/protocol-reference.md); the frontend capability matrix is in [`FRONTENDS.md`](FRONTENDS.md).

## Hardware options

- **`shield`** frontend — stock ATmegaProg Mega 2560 add-on board: ZIF40 socket with package detection, 4053 HV routing, 12 V switch, switched target VCC, IDC06 ISP header, HV fault sense, OLED/keys/LEDs, and XPROG, JTAG and debugWIRE access through the documented adapters/headers.
- **`bare_mega2560`** frontend — bare no-socket Mega 2560 wired directly to the target: target-independent fixed-signal HVPP fixture (D22–D40) with the external D39/D40 reset driver, direct ISP (D50–D53), XPROG (D41–D43; UPDI uses D42), HVSP (D44–D49/A8) and JTAG (D4–D7) headers, and debugWIRE on D2/PE4. It has no ZIF/4053/OLED/UI, no switched target VCC, no VTG ADC and no HV fault sense; the user adds passive package adapters and external circuits. Build options: `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` selects the 14-pin HVSP wiring preset (default `12` is the 8-pin preset); `-DATMEGAPROG_BARE_VCC_SWITCH=1` enables the optional external high-side target-VCC load switch on D3/PE5.

### USB-serial (ATmega16U2) profiles: stock vs custom

| 16U2 firmware | PlatformIO envs | Normal host baud | Notes |
|---|---|---|---|
| Stock Mega 2560 16U2 | `shield_stock` (default), `bare_mega2560_stock` | 115200 | Works out of the box; host tools default to `--baud 115200`. |
| Custom 1 Mbaud full-duplex 16U2 bridge | `shield_custom`, `bare_mega2560_custom` | 1,000,000 | Fixed 1,000,000 8N1 full duplex; host virtual line coding is ignored and 1 Mbaud is non-whitelisted so the bridge stays in probe mode. Pass `--baud 1000000` (or `-Baud 1000000` to the preflight helper). The 16U2 firmware is maintained outside this repository; its neutral default USB identity is `ATmega16U2` / `ATmega16U2 USB Bridge` (build-time profile `USB_PROFILE=atmegaprog` selects `ATmegaProg` / `ATmegaProg USB Bridge`; build-time only). VID/PID is `2341:0042` for stock and custom, so do not rely on USB ID to distinguish them. |

- **Match firmware to the 16U2:** flash a `*_stock` env for stock 16U2 firmware or a `*_custom` env for the custom bridge. `ATMEGAPROG_BAUDRATE` defaults to 115200 and custom envs pass `-DATMEGAPROG_BAUDRATE=1000000UL`; 2 Mbaud and any other rate fail the build with `#error`. Only the USB-serial rate changes — protocol behavior, target timing and ISP/HVPP/HVSP behavior are unchanged.
- **Bootloader uploads stay 115200 + DTR:** `pio run -e <env> -t upload` (all envs keep `upload_speed = 115200`) or `avrdude -c wiring -b 115200`; the Mega 2560 bootloader is flashed through the 16U2 DTR pass-through, never at the normal-session baud.
- **Normal host sessions keep DTR/RTS deasserted:** the Python host tools open the port with DTR/RTS low before open, so the Mega is not reset into the bootloader. Monitors/config select the baud from the env (`monitor_dtr = 0`, `monitor_rts = 0`).
- **Verification scope:** baud-profile selection, the unsupported-rate guard, DTR/RTS-before-open ordering, host-tool baud propagation and the fixed-at-open receive timeout (no post-open timeout/port reconfiguration) are host-tested. Bench validation so far is limited to one bare Mega 2560 R3: with the installed custom 1 Mbaud bridge (prior, COM13) the fixed 1 Mbaud session link (three read-only `serial_smoke.py` runs) and the 115200 bootloader upload path (two uploads) passed; after restoring stock 16U2 firmware (current, COM7) the stock 115200 link (`serial_smoke.py` 4/4 runs after host transport fix `33df757`) and stock upload path (two uploads) passed. Target-chip/protocol programming and shield hardware remain unvalidated (see Verification status and safety below).

**Wiring requirements**

- **Supplies and ground:** target VDD and common ground are always external — the Mega never drives target VCC. On bare, HVPP/HVSP/HV-UPDI need an external +12 V rail for the D39/D40 reset driver ([`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md)).
- **3.3 V-class targets:** ATmega2560 I/O is 5 V only. Power the target from an external 3.3 V supply. For **push-pull signal lines — JTAG (TCK/TMS/TDI/TDO) and SPI/ISP (SCK/MOSI/MISO/CS) — a TXS0108E auto-direction level converter is a generic 5 V↔3.3 V solution** (VCCA = target 3.3 V rail, VCCB = Mega 5 V, OE high to VCCA, common GND, 100 nF at both rails; or an equivalent level-safe adapter such as 74LVC1T45/BSS138 where suitable) for any target family (AVR, XMEGA, ATtiny, etc.). **TXS0108E is NOT applicable to PDI**: PDI_DATA is a half-duplex bus-keeper line and needs a BSS138/2N7002 pass-MOSFET shifter with pull-ups; PDI_CLK uses a divider or 74LVC buffer. See [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md), [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md), [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md).
- **HV-UPDI protection adapter:** the one-shot 12 V pulse (shield ZIF pin 4 route with `VPP_CSENSE` abort, or bare D39/D40 reset-driver output) must go through the external adapter in [`docs/hardware/schematics/updi_hv_wiring.svg`](docs/hardware/schematics/updi_hv_wiring.svg): R_HV ≈ 100 Ω to the target UPDI/RESET node, R_DATA ≈ 1 kΩ from the Mega DATA pin, a 5.1 V clamp and a 4.7–10 kΩ pull-up to target VDD. Never apply 12 V directly to the UPDI DATA pin (shield ZIF pin 3 or bare D42).
- **Pull-ups and reset:** UPDI DATA needs an external pull-up to target VDD. debugWIRE needs an external 10–20 kΩ pull-up to target VDD and no reset capacitor or external reset source.
- **Optional USART3 fast paths (PDI/TPI):** requires D14/TXD3 and D15/RXD3 through 220 Ω resistors to the data line and XCK3 (PJ2, ATmega2560 TQFP-100 pin 65, not on the Arduino headers) to the clock line. On the shield D14 is shared with the OK key SW4 (`KEY_O`): do not press OK while a fast path is active (D15 is free). Bare D14/D15 are free of keys. Default bit-bang paths need no extra wiring.
- **Optional 510 Ω TPI reset discharge sink:** external NPN/MOSFET + 510 Ω circuit on D17/PH0 controlled by `PARAM_DISCHARGEDELAY` (discharge-only shunt, not series resistance; [`docs/hardware/schematics/discharge_sink.svg`](docs/hardware/schematics/discharge_sink.svg)). Connect it to shield ZIF pin 4 or bare D43 TPI RESET, never to IDC06 reset or the 12 V reset driver.
- **Programmable clock-out:** D13/PB7 (Timer1 OC1C) provides the AVR068/STK500 and STK600 `PARAM2_CLOCK_CONF` clock; wire it to target XTAL1/CLKI. The AVR068 7.3728 MHz formula renders a default 1/80 = 45,511 Hz target as 45,455 Hz on the 16 MHz Mega. On bare it is separate from the HVPP fixture XTAL1 on D38/PD7; the shield can also drive arbitrary ZIF pins through the manual `xtalSetup()` Timer2 fallback.
- **STK600 board emulation:** physical STK600 routing/socket cards, relay rails, programmable VCC/AREF regulators and card/short-circuit sensors do not exist. Firmware provides deterministic virtual card/periphery IDs and table revisions, validated virtual `PARAM2_AREF0/1` values, `PARAM_RESET`, clock mapping, and target-connection status from the shield VTG_PIN ADC (bare uses the documented `PARAM_VTARGET` emulation). `PARAM_VTARGET`/`PARAM_VADJUST` are host-commanded compatibility values.

Full pin maps, adapters and schematics: [`FRONTENDS.md`](FRONTENDS.md), [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md), [`docs/hardware/schematics/README.md`](docs/hardware/schematics/README.md).

## Quick start

1. **Build and flash** with PlatformIO (Arduino framework, Mega 2560):

```powershell
pio run -e shield_stock                                  # shield frontend + stock 16U2 (115200, default)
pio run -e shield_custom                                 # shield frontend + custom 1 Mbaud 16U2 bridge
pio run -e bare_mega2560_stock                           # bare Mega 2560 frontend + stock 16U2 (115200)
pio run -e bare_mega2560_custom                          # bare Mega 2560 frontend + custom 1 Mbaud bridge
pio run -e shield_stock -t upload --upload-port COMx     # bootloader upload: always 115200 + DTR
pio run -e bare_mega2560_stock -t upload --upload-port COMx
pio run -e shield_custom -t upload --upload-port COMx    # custom build still uploads at 115200 + DTR
pio device monitor -e shield_stock                       # 115200 monitor (stock 16U2)
pio device monitor -e shield_custom                      # 1,000,000 monitor, DTR/RTS off (custom 16U2)
```

2. **Run the host test suite** (offline; requires MinGW `g++`, GNU `make`, Python 3 stdlib and PlatformIO for the size gate):

```powershell
.\test\run_host_tests.ps1
```

3. **Program a target with avrdude** (wired, externally powered target):

```powershell
avrdude -c stk500v2   -p m328p -P COMx -b 115200  -U flash:w:app.hex:i   # classic AVR over ISP (stock 16U2 / *_stock)
avrdude -c stk500v2   -p m328p -P COMx -b 1000000 -U flash:w:app.hex:i   # custom 1 Mbaud 16U2 build (*_custom)
avrdude -c stk500pp   -p m328p -P COMx -b 115200  -U signature:r:-:h     # HVPP over bare fixed-signal fixture (adapter required)
avrdude -c stk500hvsp -p t85   -P COMx -b 115200  -U flash:v:app.hex:i   # HVSP tiny (ATtiny15L: -p t15, 16-pulse SCI mode)
```

4. **XPROG modes and helpers:** TPI, PDI, UPDI, JTAG and debugWIRE are selected with `CMD_XPROG_SETMODE` (`0x51`) and driven through `CMD_XPROG` (`0x50`). Use a custom/generic STK500v2/XPROG client, the GDB RSP stub helpers `tools/avr_dw_gdbstub.py` and `tools/avr_jtag_gdbstub.py` (`--self-test` offline; `--port`/`--tcp`/`--allow-debug` for hardware; `--baud 1000000` for `*_custom` firmware), and the safe read-only helpers `tools/serial_smoke.py`, `tools/xprog_pdi_smoke.py` (automated self-tests in `tools/test_*.py`; add `--baud 1000000` for `*_custom` firmware) and `tools/avrdude_preflight.ps1` (manual-only operator helper requiring PowerShell and avrdude on PATH, not part of the automated test suite; dry-run by default, `-Baud 1000000` for `*_custom` firmware, `-Execute` runs the read-only ATmega64A preflight on a spare target only). All Python serial tools open with DTR/RTS deasserted; the host tools default to 115200 for stock 16U2 firmware. Bench setup, smoke order and stop rules: [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md). Test layers and manual commands: [`test/README.md`](test/README.md), [`docs/test-plan.md`](docs/test-plan.md).

**Host tooling note:** stock avrdude 8.3 cannot select XPROG over this firmware's serial `STK500_2` identity (its XPROG support is tied to USB STK600/AVRISP-MKII/JTAGICE-MKII programmer types); this affects TPI, PDI, UPDI, JTAG and debugWIRE. Generic upstream STK600-over-serial support is proposed in [avrdudes/avrdude PR #2260](https://github.com/avrdudes/avrdude/pull/2260) (pending, not merged). Use the helpers above or a custom/generic STK500v2/XPROG client for those modes; ISP, HVPP and HVSP work with stock avrdude.

## Limitations and requirements

### AVR target and protocol limits

Defined by Atmel/Microchip AVR silicon and protocol specifications; implementation details and source citations are in [`docs/protocol-reference.md`](docs/protocol-reference.md).

- **UPDI:** NVMCTRL has no native CRC or section-erase instruction and no `CONFIG` section. The firmware emulates CRC-16/CCITT-FALSE and APP/BOOT section erase over real UPDI reads and normal page erases; `CONFIG` erase is TPI-only and fuses are written as `FUSE` memory. Locked parts need `CHIP_ERASE_TO_ENTER` (chip erase including lock) or a 12 V HV-UPDI pulse for parts with UPDI disabled by fuse/reset configuration.
- **TPI:** maximum TPICLK is 2 MHz and NVM programming requires 5 V on the target. There is no CRC command (returns `XPRG_ERR_FAILED`); `ERASE CONFIG` is TPI-only and `WRITE_MEM` requires an even length.
- **debugWIRE:** exposes one hardware comparator shared with run-to and single-step (host/GDB gets a single `Z1` slot; user breakpoints are software `BREAK` `0x9598` instructions written into flash, with flash-wear and two-word-instruction caveats). CPU EEPROM is byte-programmable with EEPM `00`/`01`/`10` and EEPE ready polling — the EEPROM page buffer belongs only to parallel/SPI/JTAG programming, which debugWIRE cannot enter. The debugWIRE wire protocol has no fuse, lock, user-signature or chip-erase commands; use `LEAVE` (`0x06`) then ISP/HVSP/HVPP. Requires the DWEN fuse programmed, lock bits clear and a running target clock (plus the reset/pull-up wiring above).
- **Classic AVR JTAG:** the classic debug/programming protocol has a 16-bit word PC, so on parts above 64K words (ATmega2560/2561/256RFR2/2564RFR2) the top boot page is unreachable and OCD flash writes fail cleanly while reads and other debug functions work. OCD requires the OCDEN fuse programmed and lock bits clear. PDMSB doubles as the PDSB range mask, so range mode and an independent PDMSB comparator are mutually exclusive; `EXEC_INSTR` executes a single word; EEPROM uses CPU EECR/EEPM without a page buffer. Boundary scan supports IDCODE/BYPASS/EXTEST/SAMPLE-PRELOAD/AVR_RESET, host-supplied USERCODE, raw IR/DR scans up to 1024 bits and chains up to 16 devices; host BSDL overrides cover custom or unknown parts.
- **XPROG transfers:** `READ_MEM`/`WRITE_MEM` are limited to 256 bytes per request for all XPROG targets (TPI/PDI/UPDI/JTAG/debugWIRE); only the defined STK500v2/XPROG commands exist.

### ATmega2560 peripheral facts

- **USART3 synchronous master:** maximum baud is `F_CPU/2` = 8 MHz at 16 MHz (`UBRR=0`, ATmega2560 datasheet), which caps the optional PDI USART3 fast path at 8 MHz. The TPI fast path selects at most 2 MHz because of the TPI target limit. Default bit-bang paths are independent of USART3.

### Command and firmware behavior

- **`CMD_FIRMWARE_UPGRADE` (`0x07`):** validates the exact 11-byte body/`"fwupgrade"` magic and returns `STATUS_CMD_FAILED` with no side effects. ATmegaProg is not an Atmel STK500/STK600/AVRISP programmer and has no Atmel-compatible upgrade mode; Atmel software may invoke this command and must receive FAILED. Firmware updates use the Arduino Mega 2560 bootloader via PlatformIO or `avrdude -c wiring`.
- **Built-in device tables and coverage:** XMEGA PDI/JTAG 38 signatures / 50 parts; UPDI 131 / 140; debugWIRE 54 / 87; classic AVR JTAG 55 / 81, of which 54 rows / 80 parts carry BSR/IR/opcodes (ATmega406 needs a host-supplied BSR length, and USERCODE opcode and cell-to-pin mapping are host-supplied/not modeled). Auto-identification at ENTER (and classic JTAG boundary-scan/OCD ENTER) needs zero per-device `SET_PARAM` calls; explicit host `SET_PARAM` overrides win, and unknown/new parts or UPDI SIB-version mismatches fall back to host-supplied parameters. `XPRG_CMD_GET_DEVICE` (`0x11`) reports the selected row. Full lists: [`docs/supported-ics.md`](docs/supported-ics.md); table checkers: `tools/check_device_tables.py`, `tools/gen_device_tables.py`.

### Verification status and safety

- **Automated host tests pass; bench validation is on one bare Mega 2560 R3 with full ATmega64A ISP, classic JTAG, and HVPP validation.** Final host gate (2026-12-31, after HVPP protocol completeness + audit fixes): C++ host tests **375** bare / **371** shield / **4** bare VCC-switch variant / **1** focused custom-1 Mbaud baud-profile test; **32** Python simulator/golden-vector tests; **63** tools tests; all passing. Firmware size/symbol gate: `shield_stock` **116,986 B flash / 2,609 B RAM** (limits 121,829 / 2,736); `shield_custom` **116,976 B / 2,801 B** (121,762 / 2,937); `bare_mega2560_stock` **97,318 B / 1,344 B** (101,131 / 1,408); `bare_mega2560_custom` **97,308 B / 1,536 B** (101,121 / 1,609). Test layers: [`docs/test-plan.md`](docs/test-plan.md) and [`test/README.md`](test/README.md).
- **Bench evidence (current):** one bare Arduino Mega 2560 R3 (no shield); **current bench state is the P1 custom 1 Mbaud profile** (custom 16U2 bridge with stock bootloader preserved + `bare_mega2560_custom` 97,460 B with active-low VCC-switch flags, COM13/1,000,000, smoke 8/8). **ATmega64A HVPP full validation PASS 2026-12-30/31 on BOTH P2 stock COM7/115200 and P1 custom COM13/1,000,000:** Q2.3 read-only/preflight/full verify, Q2.4 erase/blank/full flash+EEPROM write/verify, Q2.5-HVPP fuses + locks `0xEF`/`0xFE`/`0xFC`, Q2.10 PR-vs-baseline `-c stk600pp`; normal entry + alternate entry both PASS; final target `1e9602 fuses=BF/97/FF lock=FF`, test flash SHA-256 `421b7ebf…`, EEPROM SHA-256 `0b0921c6…`. On that example part, the generic alternate-entry path (`PARAM_HVPP_ENTRY_ALT=1`, DS8160 §31.6.1) was required for `lfuse=0xBF`/`CKSEL=1111` (the same generic condition applies to any HVPP AVR with `RSTDISBL` or External Crystal/RC fuses); evidence [`docs/hardware/atmega64a_hvpp_validation.md`](docs/hardware/atmega64a_hvpp_validation.md). Stock 16U2 + `bare_mega2560_stock` restore path verified/available. XMEGA JTAG PASS on XM64; XMEGA PDI pending shifter hardware. See validation docs for detailed chip-specific evidence and limitations.
- **Historical bench evidence (ISP/JTAG stages; current state above supersedes sizes and status):** one bare Arduino Mega 2560 R3 (no shield). **ATmega64A ISP full end-to-end PASS on both 16U2 profiles (2026-12-25/26):** D51/MOSI → **PE0 pin 2**, D50/MISO → **PE1 pin 3** (ATmega64A programming data uses PE0/PE1, not PB2/PB3 pins 12/13), D52/SCK → PB1 pin 11, D53/RESET → pin 20, D13/PB7 ~8 MHz clock → XTAL1 pin 24; signature `1E 96 02`, initial fuses `BF/97/FF`, original lock `FC`→`FF`; each profile passed **3/3 back-to-back cycles** of chip erase + 64 KiB flash program/verify/raw readback + 2 KiB EEPROM program/verify/raw readback with exact SHA-256 matches (stock ~55.5 s write/verify per cycle; custom 1 Mbaud ~35.5 s; 1 Mbaud `serial_smoke.py` 8/8). Two firmware defects were found and fixed: non-paged EEPROM per-byte termination (`7c46f58`) and custom-1M RX starvation/64-byte overflow on 266-byte page frames (`while (halSerialAvailable())` drain + `SERIAL_RX_BUFFER_SIZE=256` on custom envs only). **Final chip state:** test images programmed, lock `FF`, fuses restored to `BF/97/FF` and readback-verified after the stress accident (stray fuse-write ISP opcodes from a bit-shifted SPI stream after a target clock glitch had temporarily changed them to `1B/03/FC`; root cause and restore in validation doc). Details: [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md). **Classic AVR JTAG PASS on the same ATmega64A (2026-12-26, standalone bare Mega 2560, stock 16U2):** IDCODE `0x5960203F`, signature `1E 96 02`, fuses `BF/97/FF`, lock `FF`, full 64 KiB flash + 2 KiB EEPROM write/verify/readback and boundary-scan IDCODE + 205-bit SAMPLE all PASS after fitting the **required 10 kΩ TDO→target VDD pull-up**; see [`docs/hardware/atmega64a_jtag_validation.md`](docs/hardware/atmega64a_jtag_validation.md). **Stock 16U2 restored (current state, COM7, 115200):** `bare_mega2560_stock` 90,056 B uploaded/verified; unmodified `tools\serial_smoke.py --port COM7 --baud 115200` passed **4/4 runs, 8/8 checks each** after host transport fix `33df757`; final 3/3 full cycles PASS. Custom 16U2 reflashed from sibling `atmega16u2_bridge.hex` with stock bootloader preserved and EEPROM restored, then stock image restored and readback-verified; both need a USB replug after JTAGICE ISP to leave the 16U2 DFU bootloader. **Classic AVR JTAG OCD/GDB stub PASS on ATmega64A (2026-12-27, stock COM7/115200 same wiring):** generic revision-aware OCD core keyed only by generated avrdude/ATDF `ocdRev` profiles rev1..rev4 + `XPRG_PARAM_JTAG_OCD_REVISION` override (no ATmega64A code branch); rev2 hardware-validated/revalidated, rev1 experimental/rev3/4 host-fake-validated only; Q2.5-JTAG lock `0xEF`/`0xFE` PASS; final fuses `BF/97/FF`, lock `FF`, full test images exact, target clock held off `C1=0000`. OpenOCD has no classic AVR JTAG OCD implementation; protocol evidence uses OpenMUPP rev3/4, FreeICE rev2 traces and ATDF/avrdude metadata. **Not yet validated:** ATmega64A HVPP, multi-device JTAG chains, XMEGA PDI/JTAG under ATmegaProg (XM64 direct mkII PDI works, signature `1E 97 42`; ATmegaProg PDI is blocked pending a BSS138/2N7002 PDI_DATA shifter — TXS0108E on PDI_DATA failed), TPI/UPDI/HVSP/debugWIRE target programming, shield hardware/bench, temperature behavior and a second board. Use spare/sacrificial targets only, never original or production chips, and stop immediately on an unexpected signature, overcurrent, heating, smoke or repeated timeout. Follow [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).

## Documentation

| Document | Contents |
|---|---|
| [`docs/supported-ics.md`](docs/supported-ics.md) | Supported ICs, signatures, package profiles and not-supported list |
| [`docs/protocol-reference.md`](docs/protocol-reference.md) | STK500v2/XPROG protocol, command and behavior reference |
| [`FRONTENDS.md`](FRONTENDS.md) | Frontend selection, capabilities, wiring, reset sequencing and avrdude usage |
| [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) | Bare Mega 2560 direct-wire wiring for HVPP, ISP, XPROG, HVSP, UPDI, JTAG and debugWIRE |
| [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) | Bare fixture RESET driver schematic, BOM, netlist and checks |
| [`docs/hardware/schematics/README.md`](docs/hardware/schematics/README.md) | Per-protocol wiring schematics (SVG/PNG/PDF) for every protocol, fast path and bare circuit |
| [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) | Shield XPROG adapter and TPI/PDI/UPDI/HV-UPDI/debugWIRE level/power safety and fast-path wiring |
| [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md) | JTAG header pin maps, classic AVR/XMEGA wiring, 3.3 V level safety, boundary-scan/OCD usage and limits |
| [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) | Manual hardware bring-up plan, stop rules, avrdude preflight and smoke order |
| [`docs/architecture.md`](docs/architecture.md) | Source layout, HAL, frontends, session state and module roles |
| [`docs/test-plan.md`](docs/test-plan.md) | Test layers, current results, coverage map and quality gates |
| [`docs/fake-target-spec.md`](docs/fake-target-spec.md) | Signal-level fake target models and event trace format |
| [`test/README.md`](test/README.md) | Host test harness layout and manual build/run commands |
| [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) | Third-party attribution and license notices |
| [`docs/upstream-README.md`](docs/upstream-README.md) | Historical upstream ATmegaProg README (credits, background, upstream list) |
| [`LICENSE`](LICENSE) | GNU GPL v3.0 license text (unchanged from upstream) |

## License and credits

This fork is distributed under the **GNU General Public License v3.0** ([`LICENSE`](LICENSE), unchanged from upstream). It is derived from [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (upstream v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`); upstream authors and contributors are credited for the original architecture, shield hardware, ZIF40/4053 design and STK500v2 base. Additional credits are in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md): ScratchMonkey (Matthias Neeracher, BSD-2-Clause), LUFA AVRISP-MKII (Dean Camera, MIT), avrdude (GPL-2.0, reference only), U8g2 (PlatformIO display library dependency) and Microchip/Atmel protocol documentation. The upstream README and Slovak README are preserved in [`docs/upstream-README.md`](docs/upstream-README.md) and [`README_SK.md`](README_SK.md).
