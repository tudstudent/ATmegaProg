# Supported ICs, package profiles and target families

This document is the authoritative list of what the firmware tables and protocol engines support, and in what manner. It is derived from the active firmware tables and engines, not from marketing lists:

- `src/targets/device_db.cpp` — active `signatureTable[]` entries (117 AVR entries; matches signature bytes 2 and 3, the first byte is implicitly `0x1E` for all entries and is used as printed in avrdude listings). Legacy non-AVR AT89/MCS-51 names have been removed from the table.
- `src/targets/package_db.cpp` — `packageTable[]` (package pin map, ISP pins, VCC/GND) and `HVxPpinsTable[]` (HVPP control/data pins or HVSP pins; index-matched by profile number).
- `src/targets/isp.cpp`, `hvpp.cpp`, `hvsp.cpp`, `tpi.cpp`, `pdi.cpp`, `xmega_nvm.cpp`, `updi.cpp`, `updi_nvm.cpp`, `jtag_tap.cpp`, `jtag.cpp`, `classic_jtag.cpp`, `debugwire.cpp` and `src/protocol/cmd_*.cpp` for engine/command behaviour.

> **Status:** all verification in this fork is host-side (unit tests, fake HAL/targets, simulator, golden vectors, size/symbol gate). Hardware bring-up is pending. "Supported" here means source-verified against the primary references in [§8](#8-sources--verification) and implemented in the firmware tables/engines; it is not a claim of hardware validation. See [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md).

## How support is determined

A device name in `signatureTable` is only an identification/UI label. Actual programming depends on three independent layers:

1. **Package profile** (`packageTable[n]` / `HVxPpinsTable[n]`, number `n`): defines pin numbers, VCC/GND, ISP pins, and either an HVPP control/data bus (`HVxPpinsTable[n].DATA[0] != 0`) or HVSP pins (`DATA` all zero, fields reused as PEN/SCI/SDI/SII/SDO). A signature entry with profile `0` has **no** package profile.
2. **Frontend** (`shield` or bare `bare_atmega64a`): maps logical ZIF/fixture pins to Mega 2560 pins and supplies HV/reset/VCC hooks. The shield exposes ZIF40 + IDC06 + XPROG adapter; the bare frontend exposes direct-wire HVPP, ISP, HVSP and XPROG headers. On the bare frontend the HVPP header is a **target-independent fixed-signal fixture** (D22–D40); the user connects any HVPP-capable target package to those signals through a passive adapter. **Target VCC is always external on the bare frontend** (an optional D3/PE5 external high-side load switch, `-DATMEGAPROG_BARE_VCC_SWITCH=1`, only gates that external supply for HVPP/HVSP `toggleVtg`; the Mega never drives target VCC).
3. **Protocol engine**: ISP, HVPP, HVSP (+ STK600 aliases `0x3D`/`0x3E`), XPROG/TPI, XPROG/PDI-XMEGA, XPROG/UPDI, XPROG/JTAG and XPROG/debugWIRE. The host (avrdude or a custom STK500v2 client) supplies device parameters (memory sizes, page sizes, timings, control stack, XPROG `NVMBASE`/`EEPPAGESIZE` for PDI; `NVMCMD_ADDRX`/`FLPAGESIZE`/`EEPPAGESIZE` plus section geometry `UPDI_{APP,BOOT,FLASH}_{BASE,SIZE}` for UPDI; `JTAG_VARIANT`/`JTAG_PAGESIZE`/`JTAG_PAGE_MODE`/`JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS`/`JTAG_HALF_US` for JTAG; `DW_DWDR_ADDR`/`DW_SPMCSR_ADDR`/`DW_EEPROM_REGS`/`DW_SPM_PC`/`DW_RAMPZ_ADDR` for debugWIRE). For HVPP the host supplies the part-specific 32-byte control stack (`pp_controlstack` in avrdude); the firmware also has a built-in default stack.

### Protocol support at a glance

| Protocol / interface | Target families | Shield (`shield`) | Bare (`bare_atmega64a`) | Notes |
|---|---|---|---|---|
| **ISP** (STK500v2 `0x10`–`0x1D`) | Classic tinyAVR/megaAVR with ISP (`PM_ISP` in avrdude) | Yes: ZIF40 bit-bang via package profile + IDC06 hardware SPI header; VCC switched by shield | Yes: hardware-SPI direct header **D50–D53** (MISO, MOSI, SCK, RESET) + external VCC | Generic engine; host supplies part parameters; honors ENTER `stabDelay`/`cmdexeDelay`/`byteDelay` and LEAVE pre/post delays. Extended flash address (`0x4D`) supported; software-SPI limp mode; 166.7 kHz nominal bit-bang / SPI clock. General STK500v2 commands: `CMD_SIGN_ON`/`SET`/`GET_PARAMETER`, `CMD_SET_DEVICE_PARAMETERS` (stored legacy 20-byte body), `CMD_OSCCAL` (AVR053 calibration clock/handshake on ISP MOSI/MISO), `CMD_LOAD_ADDRESS`, `CMD_FIRMWARE_UPGRADE` (validated, honestly FAILED: no upgrade/bootloader handoff), `CMD_SET_CONTROL_STACK`. |
| **HVPP** (STK500v2 `0x20`–`0x2D`) | All classic AVR parts with `PM_HVPP` in avrdude: ATtiny26/261/461/861, ATtiny2313/4313, ATtiny48/88, ATtiny28, ATmega48/88/168/328, ATmega8, ATmega16/32/8535, ATmega164/324/644/1284, ATmega162/8515, ATmega64/64A, legacy AT90S HVPP parts | Yes: package profiles 1, 2, 3, 6, 7 in ZIF40 with 4053 HV routing, 12 V switch, VCC switching, `VPP_CSENSE` fault sense | Yes: **target-independent fixed-signal HVPP fixture** on D22–D40 (profile 10 logical routing) with external RESET driver (D39 12 V high-side / D40 low-side sink) and external target VCC; any HVPP target/package wires to those signals through a user-supplied passive adapter | 32-byte host control stack (default stack or `CMD_SET_CONTROL_STACK`), page-mode flash/EEPROM, fuses/lock/signature/OSCCAL/erase, bounded RDY polling. On 20-pin profiles 2/3 the target shares PAGEL/BS1 and XA1/BS2 pins; the adapter connects those pins to the fixture PAGEL and XA1 signals only. See [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md) for DIP20/28/40 adapter tables. |
| **HVSP** (STK500v2 `0x30`–`0x3C` + STK600 aliases `0x3D`/`0x3E`) | Classic tinyAVR with `PM_HVSP` in avrdude: ATtiny11/12/15/22/13, ATtiny24/44/84, ATtiny25/45/85, legacy AT90S2323/2343 | Yes: ZIF40 profiles 4 and 5, HV via 4053 | Yes: direct HVSP header D44–D49/A8 + `HVPP_Reset` driver + external VCC; profiles **12** (default wiring preset) and **13** (build-time alternative) are pin-map presets, not a restriction on which parts can be wired | Page/word/byte modes, bounded SDO polling. **ATtiny15L is supported**: its HVSP SCI is PB3 (physical pin 2) and uses 16 SCI pulses per internal clock bit; the engine enters 16-pulse mode when `latchCycles >= 16` (avrdude `t15` sets `latchcycles = 16`). |
| **TPI via XPROG** (`CMD_XPROG_SETMODE`, `CMD_XPROG`) | Reduced-core tinyAVR: ATtiny4, 5, 9, 10, 20, 40, 102, 104 | Yes: XPROG adapter logical pins 1 VCC / 2 CLK / 3 DATA / 4 RESET / 40 GND (drives 5 V VCC; TPI range 1.8–5.5 V) | Yes: XPROG header **D41 = CLK, D42 = DATA, D43 = TPI RESET** + external VCC | Bit-bang ~333 kbit/s nominal (phase delay selectable via `XPRG_PARAM_TPI_DELAY_US` 0xE4, 1..20 us, default 1) or optional USART3 synchronous fast path (`XPRG_PARAM_TPI_USART` 0xE5=1, baud `XPRG_PARAM_TPI_USART_BAUD_KHZ` 0xE6 50..2000 kHz, default 1000 kHz; D14/D15+XCK3 wiring with RESET on D43 / shield pin 4); enter/leave, chip/section erase, word write/read (≤256 B, even write length), NVM polling; no CRC; `SET_PARAM` can relocate NVMCMD/NVMCSR. |
| **PDI / XMEGA via XPROG** (`CMD_XPROG_SETMODE`, `CMD_XPROG`) | XMEGA devices with PDI (XMEGA A/B/C/D/E family level; **no per-device table**) | Yes: XPROG adapter pins 2 (CLK), 3 (DATA), 40 (GND); **pin 1 kept high-Z, never drives XMEGA VCC**; optional USART3 fast path on D14/D15 + XCK3 TQFP pin 65 | Yes: XPROG header D41-D43 + **external 3.3 V** XMEGA VCC and level-safe adapter; optional USART3 fast path on D14/D15 + XCK3 TQFP pin 65 | Software bit-bang PDI ~500 kHz nominal (half-bit selectable via `XPRG_PARAM_PDI_BIT_US` 0xE1, 1..50 us, default 1); optional synchronous USART3 fast path (`XPRG_PARAM_PDI_USART (0xE0)=1`, baud selectable via `XPRG_PARAM_PDI_USART_BAUD_KHZ` 0xE2, 50..8000 kHz, default 2000 kHz, wiring in [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md)). Generic NVM engine: app/boot flash, EEPROM, fuses, lockbits, user signature, factory-calibration read; erase modes; CRC. Host supplies `NVMBASE`/`EEPPAGESIZE` via `XPROG_SET_PARAM`. Mega I/O is 5 V: use series resistors/level shifting. |
| **UPDI via XPROG** (`CMD_XPROG_SETMODE`, `CMD_XPROG`) | tinyAVR 0/1/2-series, megaAVR 0-series, AVR-Dx and related UPDI parts (SIB NVM versions 0, 2, 3, 4, 5, 6; family-level, **no per-device table**) | Yes: XPROG adapter DATA pin 3 only (logical pin 1 kept input/high-Z, never drives target VCC), external target VDD + external DATA pull-up | Yes: XPROG header **D42 = DATA only** + external target VDD + external DATA pull-up (level-safe adapter for 3.3 V parts); D41/D43 unused | Single-wire open-drain UPDI 8E2 ~100 kbaud nominal (bit time selectable via `XPRG_PARAM_UPDI_BIT_US` 0xE3, 4..100 us, default 10); ENTER/LEAVE, SIB read, DATA/SIB reads, flash/EEPROM/user-row/fuse/lock writes, chip/page/EEPROM/user-row erase, **firmware-emulated APP/BOOT section erase and CRC** (host supplies section geometry via `UPDI_{APP,BOOT,FLASH}_{BASE,SIZE}` 0x18..0x1D; native UPDI NVMCTRL has no CRC/section-erase command, so the firmware uses real UPDI data-space reads and normal NVM page erases), software chip-erase-to-enter unlock; `CONFIG` erase remains unsupported (no UPDI CONFIG section; TPI-only); 12 V HV-UPDI activation implemented via one-shot `XPRG_PARAM_12V_UPDI_ACTIVATION` 0x07 + `UPDI_HV_PULSE_US` 0x1E (100..1000 us, default 500) using shield ZIF pin 4 4053 route or bare D39/D40 reset driver with the documented external R_HV/R_DATA/clamp/pull-up adapter (never 12 V on DATA; fuse-disabled UPDI needs that adapter). Host-tested only; hardware bring-up pending. |
| **JTAG via XPROG** (`CMD_XPROG_SETMODE` mode `1`) | Classic AVR with JTAG (`JTAG_VARIANT=1`: virtual page-register parts such as ATmega128/64/32/16/162 use `JTAG_PAGE_MODE=1`; FDBR parts such as ATmega16U4/32U4/AT90USB use `JTAG_PAGE_MODE=2`) and JTAG-capable XMEGA (`JTAG_VARIANT=2`, default); multi-device scan chains 1..16 devices | Yes: passive JTAG header on ZIF pins 5 TCK / 6 TMS / 7 TDI / 8 TDO / 40 GND; VCC pin 1 input-only, external target supply | Yes: direct JTAG header **D4 TCK, D5 TMS, D6 TDI, D7 TDO** + external target supply | Bit-bang TAP with configurable half-period 1..50 µs (`JTAG_HALF_US`, default 2 µs ≈ 250 kHz); multi-device chain (`JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS`, BYPASS for other devices); IDCODE validation of selected target; classic AVR 15-bit PROG_COMMANDS, chip erase, flash page load/read in virtual page-register mode 1 or 8-bit Flash Data Byte Register mode 2, EEPROM/fuse/lock/signature/OSCCAL; XMEGA PDICOM 9-bit frames reusing the XMEGA NVM engine (read/write/erase/CRC). External target VCC only; 3.3 V XMEGA JTAG needs level-safe adapter. Host-tested only; hardware bring-up pending. |
| **debugWIRE via XPROG** (`CMD_XPROG_SETMODE`, `CMD_XPROG`, mode `4`) | Classic AVR with debugWIRE (DWEN fuse programmed, lock bits clear; family-level, **no per-device table**) | Yes: IDC06 RESET logical pin 41 as open-drain dW/RESET, external 10–20 kΩ pull-up and external target VCC | Yes: dedicated D2/PE4 logical pin 39 + external 10–20 kΩ pull-up and external target VCC | Single-wire open-drain 8N1; BREAK/0x55 auto-baud at target clock/128; signature/ID (`0xF3`), CPU registers, SRAM, flash page erase/program/read via LPM/ELPM+SPM (≤64 KiB by default; 24-bit RAMPZ:Z up to 0xFFFFFF when `DW_RAMPZ_ADDR` 0x14 is configured), partial/unaligned page writes via read-modify-write, EEPROM byte read/write via instructions with configurable per-byte delay; host supplies `FLPAGESIZE`, `DW_DWDR_ADDR`/`DW_SPMCSR_ADDR`/`DW_EEPROM_REGS`/`DW_SPM_PC` (full 16-bit word PC 0..0xFFFF), optional `DW_RAMPZ_ADDR` (1..0x3F I/O address; 0=off default) and `DW_SPM_DELAY_MS`/`DW_EEPROM_DELAY_MS` (0..50 ms, default 5). No fuse/lock/user-signature programming or chip erase over debugWIRE (use `LEAVE` `0x06` then ISP/HVSP/HVPP); EEPROM page mode/ready polling not implemented (part-specific; per-byte delay required); host-tested only; hardware bring-up pending. |

---

## 1. Classic AVR devices with package profiles (shield ZIF40; generic ISP header on bare)

The following devices have active signature entries assigned to package profiles 1–7. "Protocols" are those provided by the package profile and its corresponding HV table entry (`HVxPpinsTable`): profiles 1, 2, 3, 6, 7 have a parallel data bus (HVPP); profiles 4 and 5 have HVSP pins and no parallel data bus (HVSP).

### Profile summary

| Profile | Package | `packageTable` pins (size, GND, VCC, HVPP/RESET, ISP MOSI/MISO/SCK, XTAL) | Protocols | Shield | Bare |
|---:|---|---|---|---|---|
| 1 | DIP28: ATmega48/88/168/328 family, ATmega8, ATtiny28/48/88, AT90S2333/4433, LGT8F clones | size 28; GND1=8, GND2=22; VCC=7; HVPP=RESET=1; ISP MOSI=17, MISO=18, SCK=19; XTAL=9 | ISP + HVPP (ATtiny28: HVPP only, no ISP) | ZIF40 DIP28 socket/offset mapping + 4053 HV | Generic ISP header; generic fixed-signal HVPP fixture via DIP28 passive adapter table |
| 2 | DIP20: ATtiny2313/4313, AT90S1200/2313 | size 20; GND=10; VCC=20; HVPP=RESET=1; ISP MOSI=17, MISO=18, SCK=19; XTAL=5 | ISP + HVPP | ZIF40 DIP20 + 4053 HV | Generic ISP header; generic fixed-signal HVPP fixture via DIP20 passive adapter table |
| 3 | DIP20: ATtiny26/261/461/861 | size 20; GND1=6, GND2=16; VCC=5; HVPP=RESET=10; ISP MOSI=1, MISO=2, SCK=3; XTAL=7 | ISP + HVPP | ZIF40 DIP20 + 4053 HV (pin-multiplexed 20-pin HVPP control/data) | Generic ISP header; generic fixed-signal HVPP fixture via DIP20 passive adapter table |
| 4 | DIP14: ATtiny24/44/84 | size 14; GND=14; VCC=1; HVPP=RESET=4 (HVSP pins instead); ISP MOSI=7, MISO=8, SCK=9; XTAL=2 | ISP + HVSP | ZIF40 DIP14 + 4053 HV | Bare HVSP direct header preset 13 (or any wiring adapter to the same signals); generic ISP header |
| 5 | DIP8: ATtiny25/45/85/13, ATtiny11/12/15/22 and legacy AT90S2323/2343 | size 8; GND=4; VCC=8; HVPP=RESET=1 (HVSP pins instead); ISP MOSI=5, MISO=6, SCK=7; XTAL=2 | ISP + HVSP (ATtiny11: HVSP only; ATtiny15: 16-pulse SCI mode) | ZIF40 DIP8 + 4053 HV | Bare HVSP direct header preset 12 (or any wiring adapter to the same signals); generic ISP header |
| 6 | DIP40: ATmega16/32/8535, ATmega164/324/644/1284, AT90S4434/8535 | size 40; GND1=11, GND2=31; VCC=10; HVPP=RESET=9; ISP MOSI=6, MISO=7, SCK=8; XTAL=13 | ISP + HVPP | ZIF40 DIP40 + 4053 HV | Generic ISP header; generic fixed-signal HVPP fixture via DIP40 passive adapter table |
| 7 | DIP40: ATmega162/8515, AT90S4414/8515 | size 40; GND=20; VCC=40; HVPP=RESET=9; ISP MOSI=6, MISO=7, SCK=8; XTAL=19 | ISP + HVPP | ZIF40 DIP40 + 4053 HV | Generic ISP header; generic fixed-signal HVPP fixture via DIP40 passive adapter table |

> On the bare frontend, ISP is a **generic** direct header (D50–D53 + external VCC) and HVPP uses the target-independent fixed-signal fixture on D22–D40 (profile 10 logical routing) with a user-supplied passive adapter for the target package. The DIP ZIF package profiles above describe the physical package pinouts used by the shield ZIF socket; the same pinout tables drive the bare HVPP adapter tables. Bare HVSP profiles 12/13 are direct-header wiring presets. See [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md).

### Profile 1 — DIP28 (21 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S2333 | `1E 91 05` | 1 | ISP + HVPP | Legacy AT90 DIP28; ISP + HVPP per avrdude `prog_modes` and DS0839-class datasheet. |
| AT90S4433 | `1E 92 03` | 1 | ISP + HVPP | Legacy AT90 DIP28; ISP + HVPP per avrdude `prog_modes`. |
| ATtiny28L/V | `1E 91 07` | 1 | HVPP only | ATtiny28L/V datasheet 1062/avrdude `PM_HVPP` only: no ISP in silicon; profile-1 DIP28 HVPP pin table applies. |
| ATtiny48 | `1E 92 09` | 1 | ISP + HVPP | 28-pin tinyAVR, DIP28 profile 1; avrdude `PM_ISP | PM_HVPP`. |
| ATtiny88 | `1E 93 11` | 1 | ISP + HVPP | 28-pin tinyAVR, DIP28 profile 1; avrdude `PM_ISP | PM_HVPP`. |
| ATmega8/L/A | `1E 93 07` | 1 | ISP + HVPP | 28-pin mega profile 1; avrdude `PM_ISP | PM_HVPP`, DS2486. |
| ATmega48/A | `1E 92 05` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega48P | `1E 92 0A` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega48PB | `1E 92 10` | 1 | ISP + HVPP | 28-pin mega profile 1; avrdude `PM_ISP | PM_HVPP`. |
| ATmega88/A | `1E 93 0A` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega88P | `1E 93 0F` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega88PB | `1E 93 16` | 1 | ISP + HVPP | 28-pin mega profile 1; avrdude `PM_ISP | PM_HVPP`. |
| ATmega168/A | `1E 94 06` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega168P | `1E 94 0B` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega168PB | `1E 94 15` | 1 | ISP + HVPP | 28-pin mega profile 1; avrdude `PM_ISP | PM_HVPP`. |
| ATmega328 | `1E 95 14` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega328P | `1E 95 0F` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega328PB | `1E 95 16` | 1 | ISP + HVPP | 28-pin mega profile 1; avrdude `PM_ISP | PM_HVPP`. |
| LGT8F88P | `1E 93 0F` | 1 | ISP + HVPP | Logic Green clone entry; shares signature 1E 93 0F with ATmega88P; findDevice() returns the earlier ATmega88P entry; profile 1. |
| LGT8F168P | `1E 94 0B` | 1 | ISP + HVPP | Logic Green clone entry; shares signature 1E 94 0B with ATmega168P; findDevice() returns the earlier ATmega168P entry; profile 1. |
| LGT8F328P | `1E 95 0F` | 1 | ISP + HVPP | Logic Green clone entry; shares signature 1E 95 0F with ATmega328P; findDevice() returns the earlier ATmega328P entry; profile 1. |

### Profile 2 — DIP20 ATtiny2313/4313 and AT90S (4 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S1200/A | `1E 90 01` | 2 | ISP + HVPP | Legacy AT90 DIP20; ISP + HVPP per avrdude `prog_modes`; chip erase has no polling. |
| AT90S2313 | `1E 91 01` | 2 | ISP + HVPP | Legacy AT90 DIP20; ISP + HVPP per avrdude `prog_modes`. |
| ATtiny2313/A | `1E 91 0A` | 2 | ISP + HVPP | 20-pin tiny DIP20 profile 2; avrdude `PM_ISP | PM_HVPP`, DS2543/DS8246. |
| ATtiny4313 | `1E 92 0D` | 2 | ISP + HVPP | 20-pin tiny DIP20 profile 2; avrdude `PM_ISP | PM_HVPP`, DS8246. |

### Profile 3 — DIP20 ATtiny26/261/461/861 (4 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| ATtiny26/L | `1E 91 09` | 3 | ISP + HVPP | 20-pin tiny DIP20 profile 3; avrdude `PM_ISP | PM_HVPP`, DS1477. |
| ATtiny261/A | `1E 91 0C` | 3 | ISP + HVPP | 20-pin tiny DIP20 profile 3; avrdude `PM_ISP | PM_HVPP`, DS2588. |
| ATtiny461/A | `1E 92 08` | 3 | ISP + HVPP | 20-pin tiny DIP20 profile 3; avrdude `PM_ISP | PM_HVPP`, DS2588. |
| ATtiny861/A | `1E 93 0D` | 3 | ISP + HVPP | 20-pin tiny DIP20 profile 3; avrdude `PM_ISP | PM_HVPP`, DS2588. |

### Profile 4 — DIP14 ATtiny24/44/84, HVSP (3 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| ATtiny24/A/V | `1E 91 0B` | 4 | ISP + HVSP | 14-pin HVSP tiny; shield profile 4; bare HVSP header preset 13. Source: avrdude `PM_ISP | PM_HVSP`, DS8006/DS7701. |
| ATtiny44/A/V | `1E 92 07` | 4 | ISP + HVSP | 14-pin HVSP tiny; shield profile 4; bare HVSP header preset 13. Source: avrdude `PM_ISP | PM_HVSP`, DS8006/DS7701. |
| ATtiny84/A/V | `1E 93 0C` | 4 | ISP + HVSP | 14-pin HVSP tiny; shield profile 4; bare HVSP header preset 13. Source: avrdude `PM_ISP | PM_HVSP`, DS8006/DS7701. |

### Profile 5 — DIP8 ATtiny25/45/85/13 and legacy 8-pin devices, HVSP (10 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S2323 | `1E 91 02` | 5 | ISP + HVSP | Legacy AT90 DIP8 profile 5; ISP + HVSP per avrdude `prog_modes`. |
| AT90S2343 | `1E 91 03` | 5 | ISP + HVSP | Legacy AT90 DIP8 profile 5; ISP + HVSP per avrdude `prog_modes`. |
| ATtiny11/L | `1E 90 04` | 5 | HVSP only | DS1006/avrdude `PM_HVSP` only: ATtiny11 has no ISP; profile-5 DIP8 HVSP pins apply. |
| ATtiny12/L/V | `1E 90 05` | 5 | ISP + HVSP | Legacy small AVR DIP8 profile 5; avrdude `PM_ISP | PM_HVSP`, DS1006. |
| ATtiny15/L | `1E 90 06` | 5 | ISP + HVSP (16-pulse SCI mode) | Profile 5 DIP8 pinout; **implemented**: HVSP SCI is PB3 (physical pin 2), 16 SCI pulses per internal clock bit; `latchCycles >= 16` selects the mode (avrdude `t15` `latchcycles = 16`; ATtiny15L DS1187H Tables 25/26, Figures 30/31). |
| ATtiny13/A | `1E 90 07` | 5 | ISP + HVSP | Small tinyAVR DIP8 profile 5; avrdude `PM_ISP | PM_HVSP`; DS2535/DS40002307. |
| ATtiny22/L | `1E 91 06` | 5 | ISP + HVSP | Legacy small AVR DIP8 profile 5; avrdude `PM_ISP | PM_HVSP`. |
| ATtiny25/V | `1E 91 08` | 5 | ISP + HVSP | 8-pin HVSP tiny; shield profile 5; bare profile 12 (default). |
| ATtiny45/V | `1E 92 06` | 5 | ISP + HVSP | 8-pin HVSP tiny; shield profile 5; bare profile 12 (default). |
| ATtiny85/V | `1E 93 0B` | 5 | ISP + HVSP | 8-pin HVSP tiny; shield profile 5; bare profile 12 (default). (Upstream README mislabeled it HVPP.) |

### Profile 6 — DIP40 ATmega16/32/8535 + ATmega164/324/644/1284 (15 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S4434 | `1E 92 02` | 6 | ISP + HVPP | Legacy AT90 DIP40 profile 6; ISP + HVPP per avrdude `prog_modes`. |
| AT90S8535 | `1E 93 03` | 6 | ISP + HVPP | Legacy AT90 DIP40 profile 6; ISP + HVPP per avrdude `prog_modes`. |
| ATmega16/L/A | `1E 94 03` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8154/DS2503. |
| ATmega32/L/A | `1E 95 02` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS2503. |
| ATmega8535/L | `1E 93 08` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS2502. |
| ATmega164P/PA | `1E 94 0A` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega164A | `1E 94 0F` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega324P | `1E 95 08` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega324A | `1E 95 15` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega324PA | `1E 95 11` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega324PB | `1E 95 17` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega644P/PA | `1E 96 0A` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega644A | `1E 96 09` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega1284P | `1E 97 05` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |
| ATmega1284 | `1E 97 06` | 6 | ISP + HVPP | 40-pin mega DIP40 profile 6; avrdude `PM_ISP | PM_HVPP`, DS8272. |

### Profile 7 — DIP40 ATmega162/8515 (4 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S4414 | `1E 92 01` | 7 | ISP + HVPP | Legacy AT90 DIP40 profile 7; ISP + HVPP per avrdude `prog_modes`, DS0841. |
| AT90S8515 | `1E 93 01` | 7 | ISP + HVPP | Legacy AT90 DIP40 profile 7; ISP + HVPP per avrdude `prog_modes`, DS0841. |
| ATmega162/V | `1E 94 04` | 7 | ISP + HVPP | 40-pin mega DIP40 profile 7 (different VCC/GND pinout from profile 6); avrdude `PM_ISP | PM_HVPP`, DS2513. |
| ATmega8515/L | `1E 93 06` | 7 | ISP + HVPP | 40-pin mega DIP40 profile 7 (different VCC/GND pinout from profile 6); avrdude `PM_ISP | PM_HVPP`, DS2512. |

---

## 2. Reduced-core tinyAVR via TPI (profiles 8, 9, 11)

TPI targets are reached through the XPROG protocol (`CMD_XPROG_SETMODE` with `XPRG_MODE_TPI`, then `CMD_XPROG` subcommands). On the shield the XPROG adapter uses fixed logical ZIF40 pins 1 (VCC), 2 (CLK), 3 (DATA), 4 (RESET), 40 (GND) and drives 5 V on pin 1 (TPI tinyAVRs accept 1.8–5.5 V). On the bare frontend the same engine uses the direct XPROG header D41 = CLK, D42 = DATA, D43 = TPI RESET and requires external target VCC. Profiles 8/9 (ATtiny102/104) and 11 (ATtiny4/5/9/10/20/40) are used for identification/UI and adapter selection; the engine itself always uses the fixed XPROG adapter pins (see [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md)).

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| ATtiny102 | `1E 90 0C` | 8 | TPI (XPROG) | TPI-only reduced-core tiny; profile 8 is an identification/legacy adapter entry; the TPI engine uses the fixed XPROG adapter pins. |
| ATtiny104 | `1E 90 0B` | 9 | TPI (XPROG) | TPI-only reduced-core tiny; profile 9 is an identification/legacy adapter entry; the TPI engine uses the fixed XPROG adapter pins. |
| ATtiny4 | `1E 8F 0A` | 11 | TPI (XPROG) | TPI-only reduced-core tiny; SOT23-6; profile 11 (adapter). |
| ATtiny5 | `1E 8F 09` | 11 | TPI (XPROG) | TPI-only reduced-core tiny; SOT23-6; profile 11 (adapter). |
| ATtiny9 | `1E 90 08` | 11 | TPI (XPROG) | TPI-only reduced-core tiny; SOT23-6; profile 11 (adapter). |
| ATtiny10 | `1E 90 03` | 11 | TPI (XPROG) | TPI-only reduced-core tiny; SOT23-6; profile 11 (adapter). |
| ATtiny20 | `1E 91 0F` | 11 | TPI (XPROG) | TPI-only reduced-core tiny; SO14/TSSOP14; profile 11 (adapter). |
| ATtiny40 | `1E 92 0E` | 11 | TPI (XPROG) | TPI-only reduced-core tiny; SO20/TSSOP20; profile 11 (adapter). |

TPI engine constraints: max 256 bytes per `READ_MEM`/`WRITE_MEM`, `WRITE_MEM` requires an even length, no CRC command (`XPRG_CMD_CRC` returns `XPRG_ERR_FAILED`), bounded NVMEN/NVMCSR polling and response start-bit scan. The default bit-bang phase delay is 1 us (~333 kbit/s) and selectable via `XPRG_PARAM_TPI_DELAY_US` (0xE4, 1..20 us); the optional ATmega2560 USART3 synchronous fast path is enabled with `XPRG_PARAM_TPI_USART` (0xE5) and baud `XPRG_PARAM_TPI_USART_BAUD_KHZ` (0xE6, 50..2000 kHz, default 1000 kHz; 2 MHz is the TPI target limit in ATtiny4/5/9/10 DS40002060A Table 17-9). See `src/targets/tpi.cpp` and [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md).

---

## 3. XMEGA via PDI/XPROG (family-level, no per-device table)

XMEGA devices are programmed through the generic PDI/XPROG engine (`src/targets/pdi.cpp`, `src/targets/xmega_nvm.cpp`, `src/protocol/cmd_xprog.cpp`). There is **no per-device table**: the host device configuration supplies the memory map/addresses, and the firmware receives XPROG parameters via `XPROG_CMD_SET_PARAM`:

- `NVMBASE` (4-byte, default `0x010001C0`)
- `EEPPAGESIZE` (2-byte, default `32`)
- `PDI_BIT_US` (1-byte half-bit delay 1..50 us, default 1)
- `PDI_USART` (1-byte enable, default 0) and `PDI_USART_BAUD_KHZ` (2-byte 50..8000 kHz, default 2000; 8 MHz is the ATmega2560 synchronous-master limit at 16 MHz)

Family coverage: any XMEGA device with a PDI interface (XMEGA A/B/C/D/E families; e.g. ATxmega* parts configured in avrdude) that is compatible with the generic NVM controller command set below. This is family-level engine support, not an individually validated device list.

Supported operations:

| Operation | Details |
|---|---|
| Enter / leave PDI | Physical enable sequence + `STCS RESET 0x59`, `STCS CTRL 0x02`, NVM key, bounded `LDCS STATUS.NVMEN` poll; leave clears reset key and tristates DATA/CLK/VCC. |
| Read memory | `READ_MEM` for application/boot flash, EEPROM, fuses, lockbits, user signature and factory calibration (host supplies address/length; max 256 bytes per request). |
| Write memory | Application/boot flash pages, EEPROM pages, user signature, fuses, lockbits. Write-mode bits select erase/write page-buffer phases. Factory-calibration writes are rejected (`XPRG_ERR_FAILED`). |
| Erase | Chip, application section, boot section, EEPROM, application page, boot page, EEPROM page, user signature. `CONFIG` erase is TPI-only; unknown/other modes rejected. |
| CRC | Application, boot, or full flash CRC (`XPRG_CMD_CRC`); 3 CRC bytes returned in XPROG order. |
| Parameters | `NVMBASE`, `EEPPAGESIZE`, plus NVMCMD/NVMCSR register relocation. |

Electrical/physical constraints:

- **XMEGA VCC is 3.3 V class and must be supplied externally** (shield XPROG adapter pin 1 is kept high-Z for PDI; bare frontend never drives target VCC on any header). Never connect XMEGA VCC to the shield's 5 V VCC pin.
- Mega 2560 GPIO (shield adapter and bare XPROG header) is 5 V logic; use series resistors and/or level shifting on PDI_CLK/PDI_DATA as described in [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md) and [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md).
- Default PDI is software bit-banged at ~500 kHz nominal (1 µs half-bit, selectable 1..50 µs via `XPRG_PARAM_PDI_BIT_US` 0xE1); the optional synchronous hardware-USART3 fast path is available via `XPRG_PARAM_PDI_USART=1` on D14/D15 + XCK3 (TQFP pin 65), with baud selectable 50..8000 kHz via `XPRG_PARAM_PDI_USART_BAUD_KHZ` 0xE2 (default 2 MHz; 8 MHz is the ATmega2560 synchronous-master limit at 16 MHz). JTAG is available on JTAG-capable XMEGA devices through `XPRG_MODE_JTAG` (variant `2`, PDICOM); XMEGA JTAG requires Fuse Byte 4 `JTAGEN` programmed and `MCUCR.JTAGD` clear, external 3.3 V VCC and level-safe TCK/TMS/TDI wiring (see [`hardware/jtag_adapter.md`](hardware/jtag_adapter.md)). JTAG is available on JTAG-capable XMEGA devices through `XPRG_MODE_JTAG` (variant `2`, PDICOM), with configurable TCK half-period (`JTAG_HALF_US` 1..50 ?s, default 2 ?s ? 250 kHz) and optional multi-device scan chain (`JTAG_CHAIN_LEN` 1..16, `JTAG_CHAIN_POS` counted from TDO); XMEGA JTAG requires Fuse Byte 4 `JTAGEN` programmed and `MCUCR.JTAGD` clear, external 3.3 V VCC and level-safe TCK/TMS/TDI wiring (see [`hardware/jtag_adapter.md`](hardware/jtag_adapter.md)). Classic AVR JTAG is supported through variant `1`: `JTAG_PAGE_MODE=1` (default) selects ATmega128/64/32/16/162-class virtual `PROG_PAGELOAD`/`PROG_PAGEREAD` page registers, while `JTAG_PAGE_MODE=2` selects the ATmega16U4/32U4/AT90USB-class 8-bit Flash Data Byte Register page sequence.

> **Host tooling note:** avrdude's `stk500v2`/XPROG device-programmer selection and exact invocations for TPI/PDI are documented in [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md) and [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md); stock avrdude XPROG programmer selection is version-dependent; use the documented [avrdude serial STK500_2 finding](hardware/bringup_checklist.md) and `tools/xprog_pdi_smoke.py` for this firmware. XMEGA JTAG uses the standard XPROG JTAG commands/`NVMBASE`/`EEPPAGESIZE` (default variant 2); classic AVR JTAG uses the documented `JTAG_VARIANT=1`, `JTAG_PAGESIZE` and memory-type/address mapping in [`protocol-reference.md`](protocol-reference.md) and requires a custom STK500v2/XPROG host client. Classic JTAG scope covers both flash page generations with host-selected `JTAG_PAGE_MODE`: mode `1` for ATmega128-style virtual `PROG_PAGELOAD`/`PROG_PAGEREAD` page registers (ATmega16/32/64/128/1280/2560-class) and mode `2` for the 8-bit Flash Data Byte Register sequence (ATmega16U4/32U4/AT90USB-class). The modes are not interchangeable; the host selects the one matching its target class. Optional multi-device chains (`JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS`, BYPASS for non-target devices) and `JTAG_HALF_US` timing apply to both classic and XMEGA JTAG.

---

### UPDI family-level support (`src/targets/updi.*`, `updi_nvm.*`)

UPDI is reached through the XPROG protocol (`CMD_XPROG_SETMODE` `XPRG_MODE_UPDI = 3`, then `CMD_XPROG`). It is a **family-level engine with no per-device table**: the host supplies absolute memory-map addresses and page sizes (`FLPAGESIZE` 0x05, `EEPPAGESIZE` 0x02, `NVMCMD_ADDRX` 0x06) and, for the emulated section erase/CRC operations, the section geometry parameters `UPDI_APP_BASE`/`UPDI_APP_SIZE` (0x18/0x19), `UPDI_BOOT_BASE`/`UPDI_BOOT_SIZE` (0x1A/0x1B) and `UPDI_FLASH_BASE`/`UPDI_FLASH_SIZE` (0x1C/0x1D) — all 4-byte big-endian, exact body length 7, default 0 = unset; the firmware detects the NVMCTRL generation from the target's 32-byte SIB (NVM field at bytes 8..10, version character after `':'`: `'0'`, `'2'`, `'3'`, `'4'`, `'5'`, `'6'`; `'0'` uses the 16-bit datalink, `'2'`..`'6'` use 24-bit addressing). Family coverage is therefore: **tinyAVR 0/1/2-series, megaAVR 0-series, AVR-Dx (DA/DB/DD and related AVR8X UPDI devices)**, and any other UPDI part reporting one of those SIB NVM versions. It is not an individually validated device list and signed-off hardware bring-up is still pending.

| Operation / area | Implementation |
|---|---|
| Physical / Data Link | Single-wire half-duplex open-drain UPDI on XPROG DATA (shield logical pin 3 / bare D42); 8E2 frames, SYNCH `0x55`, ACK `0x40`, BREAK >= 12 low bits / double-BREAK recovery, ~100 kbaud nominal (10 µs bit, selectable 4..100 µs via `XPRG_PARAM_UPDI_BIT_US` 0xE3), 5 ms bounded RX timeout, parity/stop checks; VCC/CLK/RESET never driven for UPDI. |
| Enter / leave | ENTER: pins safe + BREAK + link init (`STCS CTRLB=0x08`, `CTRLA=0x80`, `LDCS STATUSA != 0`, double-BREAK fallback), SIB read, lock check, optional `NVMErase` chip-erase unlock when `CHIP_ERASE_TO_ENTER=1`, then `NVMProg ` key + reset pulse and bounded unlock/NVMPROG polling. LEAVE: reset pulse, `CTRLB=0x0C` (UPDIDIS|CCDETDIS), pins released; idempotent/pin-silent when inactive. |
| Read / write | `READ_MEM` supports `DATA (0)` direct data-space and `SIB (8)`; `WRITE_MEM` supports `DATA`, flash `APPL`/`BOOT` (even length, <= `FLPAGESIZE`, >256-byte pages handled as 256-byte chunks), `EEPROM`, `FUSE`, `LOCKBITS` and `USERSIG` (user row); XPROG `READ_MEM`/`WRITE_MEM` max 256 bytes per transfer. |
| Erase | `CHIP`, `APP_PAGE`, `BOOT_PAGE`, `EEPROM`, `EEPROM_PAGE`, `USERSIG`; plus **firmware-emulated `APP` (2) and `BOOT` (3) section erase** using the host-supplied geometry (request address ignored, geometry validated before pin activity, then normal per-version page erases in ascending order stopping on first error). `CONFIG` (9) and unknown erase types return `XPRG_ERR_FAILED` with no pin activity: UPDI NVMCTRL has no CONFIG section (CONFIG erase is TPI-only). NVMCTRL command differences for v0/v2/v3/v4/v5/v6 follow avrdude/Microchip primary references (see [`protocol-reference.md`](protocol-reference.md)). |
| CRC / HV / locked | UPDI NVMCTRL has no native CRC command; `XPRG_CMD_CRC` is **firmware-emulated** read-only (APP/BOOT/FLASH geometry selected by `crcType`, strict unknown type -> FAILED, UPDI data-space reads in chunks <=256 bytes, CRC-16/CCITT-FALSE poly 0x1021/init 0xFFFF/no reflection/xorout 0/check `0x29B1`, response `{0x00, lo, hi}` matching PDI/LUFA order, no NVM command writes). 12 V HV-UPDI activation is supported through the external adapter: `XPRG_PARAM_12V_UPDI_ACTIVATION=1` arms one-shot pulse with `UPDI_HV_PULSE_US` 0x1E (100..1000 us, default 500); shield uses 4053 route to ZIF pin 4 + VPP_CSENSE fault abort, bare uses D39/D40 reset-driver output (high-Z after), both via external R_HV 100 ohm / R_DATA 1 kohm / 5.1 V clamp / 4.7-10 kOhm pull-up adapter; never apply 12 V directly to DATA. Locked parts also support software chip-erase-to-enter unlock; locked ENTER without either option returns `XPRG_ERR_LOCKED`. |
| Power / level safety | External target VDD supply is always required (5 V or 3.3 V as appropriate for the exact part; the Mega never drives target VCC), common ground, external DATA pull-up to target VDD, and a level-safe bidirectional adapter for 3.3 V-class targets because Mega 2560 I/O is 5 V. |

Primary references for UPDI are avrdude git `cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea` (`src/stk500v2.c`, `src/serialupdi.c`, `src/updi_*.c/.h`, `src/jtag3_private.h`) and Microchip UPDI documentation (tinyAVR 2 family data sheet section 31; *AVR Programming Adapter User Guide* section 2.4; AVR-DA/DB/DD, tinyAVR 0/1/2 and megaAVR 0 family data sheets). Host tests: `test/host/fake_updi_target.h`, `test_updi_xprog.cpp`, `test_updi_enter.cpp`, `test_updi_mem.cpp`, `test_updi_erase.cpp`, `test_updi_geometry_crc.cpp` on both frontends.

> **Host tooling note for UPDI:** stock avrdude 8.3 cannot select XPROG over this firmware's serial `STK500_2` identity (same limitation as TPI/PDI), and no dedicated read-only UPDI smoke helper is included yet; UPDI hardware checks currently require a custom/generic STK500v2/XPROG client. Exact protocol/parameters are in [`protocol-reference.md`](protocol-reference.md) and wiring in [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md) / [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md).

---

### debugWIRE family-level support (`src/targets/debugwire.*`)

debugWIRE is reached through XPROG `CMD_XPROG_SETMODE` `XPRG_MODE_DEBUGWIRE = 4`. It is a classic-AVR family-level engine (no per-device table) for parts with the debugWIRE on-chip debug system whose **DWEN fuse is programmed and lock bits are unprogrammed**; avrdude's `PM_debugWIRE` list covers the ATmega48/88/168/328 families, ATtiny13/24/44/84/25/45/85/2313/4313/261/461/861, ATmega16/32/64/128-class parts with debugWIRE, AT90PWM/USB/automotive variants and similar classic AVRs. The host supplies the part-specific flash page size and classic AVR I/O addresses (`XPRG_PARAM_FLPAGESIZE`, `DW_DWDR_ADDR`, `DW_SPMCSR_ADDR`, `DW_EEPROM_REGS`, `DW_SPM_PC` full 16-bit word PC 0..0xFFFF), optional `DW_RAMPZ_ADDR` (`0x14`, 1..0x3F I/O address; `0` default clears/disables for 64 KiB-only parts) and optional post-SPM/EEPROM delays (`DW_SPM_DELAY_MS` 0x15, `DW_EEPROM_DELAY_MS` 0x16, 0..50 ms, default 5). The engine reads the signature via debugWIRE `0xF3`, accesses CPU registers r0–r31, SRAM, flash and EEPROM (byte read/write via EEAR/EECR/EEDR instruction sequences). Flash uses the 16-bit Z byte address space (≤64 KiB) by default; with `DW_RAMPZ_ADDR` configured, ranges above 0xFFFF use `elpm r0,Z+` with RAMPZ reloaded per 64 KiB chunk for reads and RAMPZ-aware SPM page erase/page-buffer-load/page-write (24-bit RAMPZ:Z byte addresses 0..0xFFFFFF; classic debugWIRE parts are ≤256 KiB). Flash page writes accept `1..FLPAGESIZE` bytes within one page (power-of-two `FLPAGESIZE` 2..256): full aligned pages use the direct erase/program path, partial/unaligned writes read-modify-write the existing page through debugWIRE; cross-page requests are rejected before pin activity and split host-side. EEPROM is intentionally byte-at-a-time with the configurable per-byte `DW_EEPROM_DELAY_MS`; classic AVR EEPROM page-write support (page size/buffer/mode bits) is part-specific, debugWIRE exposes only CPU instruction execution, and per-part EEPE ready polling is not wired, so this remains a target/hardware limitation. debugWIRE exposes no command to program fuses, lock bits or user signature and has no chip erase; leave with `LEAVE` (`0x06`, restores RESET/ISP until next power cycle while DWEN remains set), then use ISP/HVSP/HVPP to clear DWEN/fuses or chip erase. Wiring: shield IDC06 RESET logical pin 41 or bare D2/PE4 logical pin 39, external 10–20 kΩ pull-up to target VDD, external target VCC, no RESET capacitor/external reset source. Primary sources: Microchip ATmega48A/PA/88A/PA/168A/PA/328/P datasheet DS40002061B §25 (debugWIRE On-chip Debug System, DWEN fuse, open-drain RESET/dW, pull-up ≥10 kΩ, clock/128, DWDR, programming NVM), classic AVR instruction set/datasheets for ELPM/SPM/RAMPZ, and avrdude git `cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea` `src/pickit5_lut_dw.c`/`src/pickit5.c`. Host tests: `test/host/fake_debugwire_target.h`, `test_debugwire_enter.cpp`, `test_debugwire_mem.cpp`, `test_debugwire_over64k.cpp`, `test_debugwire_partial_page.cpp` on both frontends. Hardware bring-up is pending; stock avrdude has no serial STK500v2 debugWIRE programmer type, so a generic STK500v2/XPROG client is needed.

## 4. Bare Mega 2560 fixture specifics (`bare_atmega64a`)

The bare frontend has direct-wire headers and **never generates target VCC**; every interface requires an external target VDD supply (5.00 V for classic AVR/HVSP/TPI and many UPDI parts; 3.30 V for XMEGA and 3.3 V-class UPDI parts) and a common ground. There is no onboard ZIF/4053/OLED UI and no 12 V current-sense channel; hardware differences are described in [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md), [`hardware/bare_reset_driver.md`](hardware/bare_reset_driver.md) and [`../FRONTENDS.md`](../FRONTENDS.md). All protocol engines run on the bare frontend; adapters are passive wiring that maps target package pins to the fixed fixture signals.

| Interface | Mega pins | Targets | Profile / selection | Power / notes |
|---|---|---|---|---|
| HVPP fixed-signal fixture | DATA0-7 D22-D29, PAGEL D36, XA1 D35, XA0 D34, BS1 D33, BS2 D37, OE D31, WR D32, RDY D30, XTAL1 D38, D39 12 V enable, D40 reset-low sink | **Any HVPP-capable AVR** (`PM_HVPP`): DIP20/28/40 adapter tables in [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md); larger packages (e.g. ATmega64A/64) via external passive adapter | Target-independent fixed-signal fixture profile **10** (`config.h`); host supplies part-specific 32-byte control stack | External target VDD + external +12 V reset-driver supply via all-MOSFET reset driver (Q1 IRF9540N/IRF4905 high-side, Q2/Q3 IRLZ44N driver/sink); target RESET 12 V via D39/D40 non-overlap |
| ISP direct header | **D50-D53** (hardware SPI MISO, MOSI, SCK, RESET) | Classic 5 V AVRs with ISP wired externally (e.g. ATmega328P, ATmega644/1284, ATtiny2313/4313) | Generic ISP engine; no ZIF profile | External target VCC; 5 V logic |
| HVSP direct header | **D44-D49/A8** + `HVPP_Reset` driver | Any HVSP-capable tinyAVR (ATtiny11/12/15/22/13/24/44/84/25/45/85, AT90S2323/2343) wired through a passive adapter | Profiles **12** (default 8-pin wiring preset) / **13** (`-DATMEGAPROG_BARE_HVSP_PACKAGE=13`, 14-pin wiring preset) | External target VCC; shared `HVPP_Reset` 12 V driver path; 16-pulse SCI mode auto-selected when HVSP ENTER `latchCycles >= 16` (ATtiny15) |
| XPROG header | **D41 = CLK, D42 = DATA, D43 = TPI RESET** | TPI: ATtiny4/5/9/10/20/40/102/104. PDI: XMEGA with PDI. UPDI: **D42 DATA only** | Fixed XPROG pins; no adapter profile needed | TPI: external VCC (1.8-5.5 V); PDI/XMEGA: **external 3.3 V** + level-safe adapter (Mega I/O is 5 V); UPDI: external VCC (5 V or 3.3 V per part), external DATA pull-up and level-safe adapter for 3.3 V parts |
| JTAG direct header | **D4 = TCK, D5 = TMS, D6 = TDI, D7 = TDO** | Classic AVR with JTAG (`JTAG_VARIANT=1`: virtual page-register parts with `JTAG_PAGE_MODE=1`, FDBR parts with `JTAG_PAGE_MODE=2`, e.g. ATmega16/32/64/128/1280/2560 and ATmega16U4/32U4/AT90USB); XMEGA with JTAG (`JTAG_VARIANT=2` default); chains of 1..16 devices (`JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS`) | Fixed direct-wire header; `FrontendCaps.hasJtag = true` | External target VCC only (never Mega-driven); classic 5 V direct wiring, XMEGA 3.3 V **external 3.3 V + level-safe adapter** on TCK/TMS/TDI; no 12 V on JTAG pins; configurable `JTAG_HALF_US` 1..50 µs (default 2 µs) |

Bare profile notes:

- Profiles **12** and **13** are the bare direct-header HVSP wiring presets (pin positions for 8-pin and 14-pin DIP families); they are selected at build time and do not restrict supported HVSP parts. Any HVSP part can be wired to the D44-D49/A8 header through a passive adapter matching the chosen preset. The signature entries for these devices remain profiles 4/5 for shield ZIF use.
- Bare HVPP works with any HVPP target because the fixture pins are fixed signals, not package pin positions. The host/avrdude selects the target part (signature, memory, control stack) and a passive adapter maps the package's DATA/control/RDY/XTAL1/RESET/VCC/GND pins to the bare fixture signals.
- Bare ISP/XPROG headers are generic direct-wire interfaces: they do not auto-detect package size and do not use ZIF pin routing; the host still supplies correct device memory/page parameters. UPDI on bare uses D42 DATA only with external target VCC (never Mega-driven), an external pull-up to target VDD, and level-safe wiring for 3.3 V parts; D41/D43 stay inputs.
- ATmega64/64A shares signature `1E 96 02` and profile `0` in `signatureTable` (one name entry for both). It and other large-package HVPP parts use the generic bare HVPP fixture through an external passive adapter; the shield has no 64-pin ZIF socket/profile but supports generic external ISP via IDC06.

---

## 5. Known-signature-only entries (profile 0) — not in ZIF/HVPP/HVSP profiles

These entries are present in `signatureTable[]` (mostly inherited from upstream) for signature lookup/UI identification but have **no package profile** (`pack1 = 0`). They are not in the shield ZIF40/HVPP/HVSP package tables. Classic AVRs in this group with `PM_ISP` are reachable only through generic external ISP wiring (shield IDC06 header or bare D50-D53 header) with external VCC and host-supplied part parameters; that is generic wiring, not a DIP ZIF/fixture profile. For HVPP-capable parts without a DIP ZIF profile (for example 64-pin ATmega64/64A), the bare fixed-signal HVPP fixture accepts any package through a user-supplied passive adapter.

| Device | Signature (1E xx yy) | Profile | Status | Notes |
|---|---|---:|---|---|
| AT90USB82 | `1E 93 82` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| AT90USB162 | `1E 94 82` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| AT90USB646/7 | `1E 96 82` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| AT90USB1286/7 | `1E 97 82` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega161/L | `1E 94 01` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega163/L | `1E 94 02` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega323/L | `1E 95 01` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega406 | `1E 95 07` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega103 | `1E 97 01` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega64/64A | `1E 96 02` | 0 | Supported via generic HVPP fixture (bare) / generic ISP | HVPP + ISP + JTAG in avrdude (`m64`/`m64a`); 64-pin package has no DIP ZIF profile, so use the bare fixed-signal HVPP fixture with an external passive adapter or external ISP wiring (shield IDC06 / bare D50-D53). |
| ATmega128/L | `1E 97 02` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega1281 | `1E 97 04` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega2561 | `1E 98 02` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega169/L/V | `1E 94 05` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega169A | `1E 94 11` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega329/V | `1E 95 03` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega329P | `1E 95 0B` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega649/V | `1E 96 03` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega649P | `1E 96 0B` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega165/V | `1E 94 07` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega165P | `1E 94 10` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega325/V | `1E 95 05` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega325P | `1E 95 0D` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega645/V | `1E 96 05` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega645P | `1E 96 0D` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega640 | `1E 96 08` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega1280 | `1E 97 03` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega2560 | `1E 98 01` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega3290/V | `1E 95 04` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega3290P | `1E 95 0C` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega6490/V | `1E 96 04` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega6490P | `1E 96 0C` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega3250/A | `1E 95 06` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega3250P | `1E 95 0E` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega6450/A | `1E 96 06` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega6450P | `1E 96 0E` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega8U2 | `1E 93 89` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega16U2 | `1E 94 89` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega32U2 | `1E 95 8A` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega16U4 | `1E 94 88` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |
| ATmega32U4 | `1E 95 87` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters. |

Profile-0 breakdown: 48 AVR entries with signature only (of which ATmega64/64A and other HVPP/ISP-capable classic AVRs can use the generic bare HVPP fixture or generic external ISP wiring with host-supplied parameters). Legacy non-AVR AT89/MCS-51 names were removed from the signature table.

Also present in upstream source as **commented-out** (not active in `signatureTable[]`, no package profile): ATtiny43U, ATtiny87, ATtiny167, ATtiny441, ATtiny841, ATtiny828, ATtiny1634. They are not supported.

---

## 6. Protocol facts, host tooling and scope

- **Stock avrdude 8.3 serial XPROG note** — stock avrdude cannot select XPROG over the serial `STK500_2` identity (TPI/PDI/UPDI/JTAG); use the documented custom/generic STK500v2/XPROG host path or the read-only PDI helper.
- **UPDI protocol facts** — the UPDI engine is implemented at family level (see the UPDI subsection in §3 above): native UPDI NVMCTRL has no CRC or section-erase command, so the firmware emulates `XPRG_CMD_CRC` (APP/BOOT/FLASH geometry + CRC-16/CCITT-FALSE over real UPDI data-space reads) and `APP`/`BOOT` section erase (normal per-page UPDI NVM page erases over the host-supplied geometry) using `XPRG_PARAM_UPDI_{APP,BOOT,FLASH}_{BASE,SIZE}` (0x18..0x1D); `CONFIG` erase remains `XPRG_ERR_FAILED` because UPDI has no CONFIG section (TPI-only). 12 V HV-UPDI activation is implemented via `XPRG_PARAM_12V_UPDI_ACTIVATION=1` and `XPRG_PARAM_UPDI_HV_PULSE_US` 0x1E with an external HV-UPDI protection adapter (shield 4053 route to ZIF pin 4 or bare D39/D40 reset-driver output through R_HV/R_DATA/clamp/pull-up; never 12 V directly on DATA). Locked parts use software chip-erase-to-enter (`CHIP_ERASE_TO_ENTER=1`).
- **JTAG architecture notes** — XMEGA JTAG uses the standard XPROG `XPRG_MODE_JTAG` default variant `2` (PDICOM 9-bit frames over the same PDI/NVM engine). Classic AVR JTAG uses vendor variant `1` and selects the flash page mechanism with `JTAG_PAGE_MODE`: `1` (default) = ATmega128-style virtual page registers for ATmega128/64/32/16/162-class parts, `2` = ATmega16U4/32U4/AT90USB-class 8-bit Flash Data Byte Register (one 8-bit DR scan per byte, low/high alternation, immediate Capture-DR read, >=11 TCK cycles between Update-DR states). The host must select the mode matching its target class; neither mode is claimed to work for the other. Both variants support configurable TCK half-period (`JTAG_HALF_US` 1..50 µs, default 2 µs) and multi-device scan chains (`JTAG_CHAIN_LEN` 1..16, `JTAG_CHAIN_POS` from TDO, all other devices BYPASS, target IDCODE extracted at offset `32*pos`).
- **STK600 board management** — socket/routing-card selection, relay rails and programmable target VCC belong to the STK600 board; compatibility parameter stubs are described in `protocol-reference.md`.
- **Signature-only devices without a package profile** — profile-0 AVRs are covered in section 5; classic AVRs with `PM_ISP` use generic external ISP wiring, and HVPP-capable large-package parts use the bare fixed-signal HVPP fixture with a passive adapter. PDI, UPDI and JTAG are family-level (no per-device table).
- **Non-AVR families** — AVR32/SAM etc. have no signature/package entries and are outside the AVR programmer scope.
- **debugWIRE protocol facts** — debugWIRE is implemented on both frontends as XPROG mode `4` (host-tested only; hardware bring-up pending) with signature/ID, CPU registers, SRAM, flash page erase/program/read and EEPROM read/write; it requires the DWEN fuse programmed and lock bits clear, an external 10-20 kOhm pull-up on RESET/dW to target VDD, no RESET capacitor or external reset source, and external target VCC (never driven by the Mega; dW is open-drain and never driven high). debugWIRE has no chip-erase command and cannot program fuses/lockbits directly: `LEAVE` sends `0x06` to restore RESET/ISP until the next power cycle, then fuses can be changed over ISP/HVSP/HVPP. Flash access uses the 16-bit Z address space (<=64 KiB) unless `DW_RAMPZ_ADDR` 0x14 is set to the part's RAMPZ I/O address (1..0x3F), in which case ELPM reads and RAMPZ-aware SPM page erase/program support 24-bit byte addresses up to 0xFFFFFF (0 clears/disables, the 64 KiB-only default). `FLPAGESIZE` must be a power of two 2..256 bytes; page writes accept any `1..FLPAGESIZE` bytes within one page (full aligned pages take the direct path, partial/unaligned writes use debugWIRE read-modify-write, cross-page requests are rejected before activity). `DW_SPM_PC` accepts the full 16-bit word PC 0..0xFFFF. EEPROM remains byte-at-a-time with the configurable `DW_EEPROM_DELAY_MS` (0x16, default 5 ms); classic AVR EEPROM page-write modes are part-specific and EEPE ready polling is not wired, so no universal EEPROM page mode is claimed. The host supplies per-part register addresses and optional SPM/EEPROM delays via the vendor SET_PARAM IDs (`DW_RAMPZ_ADDR` 0x14, `DW_SPM_DELAY_MS` 0x15, `DW_EEPROM_DELAY_MS` 0x16, 0..50 ms, default 5).

## 7. Table inconsistencies and upstream caveats found during verification

- `device_db.cpp` upstream comments/README mislabel some tinyAVRs: ATtiny24/44/84 are 14-pin **HVSP** parts (profile 4, no parallel data bus), and ATtiny85 is an 8-pin **HVSP** part (profile 5); the upstream README lists some of them as HVPP. This document follows the actual package/HV tables.
- Logic Green `LGT8F88P`, `LGT8F168P`, `LGT8F328P` entries duplicate the ATmega88P/168P/328P signatures (`1E 93 0F`, `1E 94 0B`, `1E 95 0F`). `findDevice()` returns the first matching entry, so the UI/name lookup reports the ATmega part; the clone entries are effectively unreachable by signature lookup.
- ATmega64/64A is profile `0` in `signatureTable`; the bare frontend does not need a target-specific package: HVPP ENTER always uses the target-independent fixed-signal fixture (profile 10), so any HVPP part/package works through a passive adapter with a host-supplied control stack.
- The upstream README's "currently supported microprocessors" list included commented-out entries (ATtiny43U, ATtiny87, ATtiny167, ATtiny441, ATtiny841, ATtiny828, ATtiny1634). Those are not active table entries in this fork (avrdude does define them, but this fork has no package profile/table entry for them).
- `packageTable` profiles 8 and 9 (ATtiny102/104) are identification entries; the XPROG engines use fixed adapter logical pins, not the packageTable GND/VCC pins.
- Bare profile numbers 12/13 and bare all-protocol pins (ISP D50–D53, XPROG D41–D43 including UPDI D42, HVSP D44–D49/A8) are implemented in the bare all-protocols frontend and covered by host tests; see [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md). Hardware validation is still pending for all interfaces.

---

## 8. Sources / verification

This matrix is source-verified against primary/authoritative references only (Microchip/Atmel documentation and avrdude git); no third-party programmer implementation is used as authority. Hardware bring-up of this firmware remains pending and is tracked in [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md).

### Primary sources used

| Source | What was used |
|---|---|
| [avrdude git `src/avrdude.conf.in`](https://raw.githubusercontent.com/avrdudes/avrdude/main/src/avrdude.conf.in) (avrdudes/avrdude main, reviewed 2026-12-20) | Part existence, `signature`, `prog_modes` (`PM_ISP`/`PM_HVPP`/`PM_HVSP`/`PM_TPI`/`PM_PDI`), `latchcycles` (`t15 = 16`, all other HVSP parts = 1), `hvsp_controlstack`, `pp_controlstack`, memory/fuse definitions; `LGT8F88P/168P/328P` inherit from `m88`/`m168`/`m328`. |
| [avrdude git `src/stk500v2.c`](https://raw.githubusercontent.com/avrdudes/avrdude/main/src/stk500v2.c) | HVSP ENTER passes `p->latchcycles` in body byte 4 (`stk500hvsp_program_enable`), standard HVSP bit transfer and HVPP control-stack usage; XPROG programmer-type gating for the serial `STK500_2` identity; `stk600_xprog_program_enable()` `XPRG_MODE_JTAG` selection for XMEGA JTAG (`is_xmegajtag(p)`) and the standard `NVMBASE`/`EEPPAGESIZE` XPROG parameter flow. |
| [avrdude git `src/avrftdi.c`](https://raw.githubusercontent.com/avrdudes/avrdude/main/src/avrftdi.c), `src/avrftdi_private.h` | Classic AVR JTAG TAP opcodes (`IDCODE=1`, `PROG_ENABLE=4`, `PROG_COMMANDS=5`, `PROG_PAGELOAD=6`, `PROG_PAGEREAD=7`, `AVR_RESET=0xC`, `BYPASS=0xF`), 15-bit programming command encodings (`avrftdi_jtag_*`) and 8-bit FDBR page byte loops (`avrftdi_jtag_paged_write`/`avrftdi_jtag_paged_read`; lines 1331-1341 note FDBR is not for older ATmega128/64/32/16/162-style parts). |
| [Microchip XMEGA A Manual doc8077](https://ww1.microchip.com/downloads/en/DeviceDoc/doc8077.pdf) / XMEGA AU Manual Atmel-8331 sections 28/29 | XMEGA JTAG 4-bit IR (IDCODE=0x3, PDICOM=0x7), 9-bit PDICOM data register, PDI-over-JTAG frame format (8 data LSB + even parity), BREAK/DELAY/EMPTY characters, TDI/TDO timing, BREAK resynchronization; JTAGEN/JTAGD enable conditions. |
| [ATmega128 datasheet doc2467](https://ww1.microchip.com/downloads/en/DeviceDoc/doc2467.pdf) | "Programming Via the JTAG Interface" Table 130 JTAG programming instruction set (chip erase, flash/EEPROM/fuse/lock/signature/calibration commands, virtual PROG_PAGELOAD/PROG_PAGEREAD registers and first-8-bits latency, entering/leaving programming mode). |
| [ATmega16U4/32U4 datasheet doc7766F](https://ww1.microchip.com/downloads/en/DeviceDoc/7766F.pdf) | §28.9.5 `PROG_PAGELOAD`, §28.9.6 `PROG_PAGEREAD`, §28.9.11 Flash Data Byte Register, §28.9.16/28.9.17 flash programming/reading: 8-bit Flash Data Byte Register scans, Update-DR page load with low/high byte alternation, Capture-DR immediate read, >=11 TCK cycles between Update-DR states (AT90USB-class same scheme). |
| [Microchip AVR068: STK500 Communication Protocol (doc2591)](https://ww1.microchip.com/downloads/en/Appnotes/doc2591.pdf) | STK500v2 framing/commands, ENTER_PROGMODE_HVSP parameters (`synchCycles`, `latchCycles`), ENTER_PROGMODE_PP parameters, `SET_CONTROL_STACK`, read-size/body formats. |
| [ATtiny15L datasheet DS1187H](https://ww1.microchip.com/downloads/en/DeviceDoc/doc1187.pdf) | DIP8 pinout, HVSP use of PB3 (physical pin 2) as SCI, 16 external SCI pulses per internal clock, SDI/SII latch on 8th rising edge, SDO valid after 9th rising edge; Tables 25/26 and Figures 30/31; `PM_ISP | PM_HVSP`. |
| [ATtiny11/12 datasheet DS1006](https://ww1.microchip.com/downloads/en/devicedoc/1006s.pdf), [ATtiny13A DS40002307](https://ww1.microchip.com/downloads/en/DeviceDoc/ATtiny13A-Data-Sheet-DS40002307A.pdf) | DIP8 pinout; ATtiny11 HVSP only (no ISP), ATtiny12/13 ISP + HVSP; fused/reset pin behavior. |
| [ATtiny25/45/85 datasheet DS2586](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-2586-AVR-8-bit-Microcontroller-ATtiny25-ATtiny45-ATtiny85_Datasheet.pdf) | DIP8 pinout (PB0 SDI/pin 5, PB1 SII/pin 6, PB2 SDO/pin 7, PB3 SCI/pin 2, RESET/pin 1); ISP + HVSP; HVSP instruction set. |
| [ATtiny24/44/84 datasheet DS8006/DS7701](https://ww1.microchip.com/downloads/en/DeviceDoc/8006S.pdf) | DIP14 pinout (VCC 1, SCI PB0 pin 2, RESET PB3 pin 4, SDI/SII/SDO on pins 7/8/9, PEN0/1/2 on pins 13/12/11, GND 14); ISP + HVSP; HVSP instruction set. |
| [ATtiny2313 datasheet DS2543](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-2543-AVR-ATtiny2313_Datasheet.pdf), [ATtiny2313A/4313 DS8246](https://ww1.microchip.com/downloads/en/DeviceDoc/doc8246.pdf) | DIP20 pinout and shared HVPP control pins (PAGEL/BS1 pin 8, XA1/BS2 pin 11); ISP + HVPP. |
| [ATtiny26 datasheet DS1477](https://ww1.microchip.com/downloads/en/DeviceDoc/doc1477.pdf), [ATtiny261/461/861 DS2588](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-2588-8-bit-AVR-Microcontrollers-tinyAVR-ATtiny261-ATtiny461-ATtiny861_Datasheet.pdf) | DIP20 pinout and shared HVPP control pins (PAGEL/BS1 pin 4, XA1/BS2 pin 3); ISP + HVPP. |
| [ATmega48A/88A/168A/328/P DS40002061](https://ww1.microchip.com/downloads/en/DeviceDoc/ATmega48A-PA-88A-PA-168A-PA-328-P-DS-DS40002061A.pdf), [ATmega8/L DS2486](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-2486-8-bit-AVR-microcontroller-ATmega8_L_datasheet.pdf) | DIP28 pinout (VCC 7, GND 8/22, RESET 1, XTAL1 9, ISP MOSI/MISO/SCK 17/18/19, HVPP data/control pins); ISP + HVPP. |
| [ATmega16A DS8154](https://ww1.microchip.com/downloads/en/devicedoc/atmel-8154-8-bit-avr-atmega16a_datasheet.pdf), ATmega32 DS2503, [ATmega8535 DS2502](https://ww1.microchip.com/downloads/en/DeviceDoc/doc2502.pdf) | DIP40 profile 6 pinout (VCC 10, GND 11/31, RESET 9, XTAL1 13, ISP MOSI/MISO/SCK 6/7/8; HVPP control/data pins); ISP + HVPP. |
| ATmega164A/PA/324A/PA/644A/PA/1284/P datasheet DS8272 | DIP40 profile 6 compatibility and pinout; ISP + HVPP (+JTAG in avrdude; classic JTAG via XPROG variant 1 when wired to the JTAG header). |
| [ATmega162 DS2513](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-2513-8-bit-AVR-Microntroller-ATmega162_Datasheet.pdf), [ATmega8515 DS2512](https://ww1.microchip.com/downloads/en/DeviceDoc/2512S.pdf) | DIP40 profile 7 pinout (VCC 40, GND 20, RESET 9, XTAL1 19, ISP MOSI/MISO/SCK 6/7/8; HVPP control/data pins); ISP + HVPP. |
| [ATmega64A DS8160](https://ww1.microchip.com/downloads/en/DeviceDoc/Atmel-8160-8-bit-AVR-Microcontroller-ATmega64A-datasheet.pdf) | HVPP entry/timing and fuse/lock byte-select mapping used as reference for the HVPP engine; ISP + HVPP + JTAG in avrdude (`m64`/`m64a`). |
| [AT90S1200 DS0838](https://ww1.microchip.com/downloads/en/DeviceDoc/DOC0838.PDF), [AT90S8515/4414 DS0841](https://ww1.microchip.com/downloads/en/devicedoc/doc0841.pdf), AT90S8535 DS1041 | Legacy AT90S DIP pinouts and ISP/HVPP or ISP/HVSP protocol modes cross-checked with avrdude `prog_modes`. |
| [ATtiny28L/V summary datasheet 1062FS](https://ww1.microchip.com/downloads/en/DeviceDoc/1062S.pdf), Microchip product pages for ATtiny22/ATtiny26 etc. | Cross-check of package pinouts and supported programming interfaces where a legacy PDF is not linked above. |
| avrdude git `cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea` (`src/stk500v2.c`, `src/serialupdi.c`, `src/updi_constants.h`, `src/updi_link.c`, `src/updi_readwrite.c`, `src/updi_nvm_v0.c`..`updi_nvm_v6.c`, `src/jtag3_private.h`), Microchip tinyAVR 2 family data sheet section 31, *AVR Programming Adapter User Guide* section 2.4, AVR-DA/DB/DD / tinyAVR 0/1/2 / megaAVR 0 family datasheets | UPDI XPROG commands/parameters, single-wire 8E2 PHY, SYNCH/ACK/BREAK, key/SIB/lock sequence, NVMCTRL v0/v2..v6 commands and page-size/address rules; UPDI wiring/power safety. |
| [ATmega48A/PA/88A/PA/168A/PA/328/P datasheet DS40002061B](https://ww1.microchip.com/downloads/aemDocuments/documents/MCU08/ProductDocuments/DataSheets/ATmega48A-PA-88A-PA-168A-PA-328-P-DS-DS40002061B.pdf) §25 debugWIRE On-chip Debug System; avrdude git `cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea` `src/pickit5_lut_dw.c`, `src/pickit5.c` (`pickit5_read_dev_id` debugWIRE branch), `src/jtag3.c` (`jtag3_chip_erase_dw`) | debugWIRE physical interface (DWEN fuse, open-drain RESET/dW, pull-up ≥10 kΩ, clock/128, DWDR, NVM programming), BREAK/0x55 sync, 0x06 disable, 0xF3 signature, D0/D1/D2 register commands, C2 mode bytes, SPM/LPM/EEPROM instruction sequences and no-chip-erase/no-fuse protocol properties. |

### Verification notes and corrections

- **ATtiny15L**: the earlier working note that its SCI was "pin 3" was wrong; the DIP8 pinout in DS1187H shows SCI on **PB3 = physical pin 2**. Its HVSP clock requires **16 external SCI pulses per internal clock bit**; SDI/SII are latched on the 8th rising edge and SDO is valid after the 9th rising edge (Tables 25/26, Figures 30/31). The engine implements this when HVSP ENTER `latchCycles >= 16`, matching avrdude `t15` (`latchcycles = 16`).
- **ATtiny11** is HVSP-only (no ISP per DS1006 and avrdude `PM_HVSP`); **ATtiny28** is HVPP-only (no ISP per ATtiny28 datasheet 1062/avrdude `PM_HVPP`).
- **ATmega64/64A** is a 64-pin part with no DIP ZIF profile in this fork; on the bare frontend it uses the generic fixed-signal HVPP fixture with an external passive adapter (no ATmega64A-specific firmware path), while the shield can still program it over generic external ISP via IDC06.
- **Package profile pinouts**: profiles 1–7 in `src/targets/package_db.cpp` were checked against the DIP pinouts in the datasheets above; the bare HVPP adapter tables in [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md) are derived from the same tables. For 20-pin profiles 2 and 3 the shared PAGEL/BS1 and XA1/BS2 pads are driven from the fixture PAGEL (D36) and XA1 (D35) signals only, matching the shield's single-pin connection.

---

## Generation and verification note

Device/signature tables in this document were generated by parsing the active (non-commented) `signatureTable[]` entries in `src/targets/device_db.cpp` (117 entries: 48 profile 0, 21 profile 1, 4 profile 2, 4 profile 3, 3 profile 4, 10 profile 5, 15 profile 6, 4 profile 7, 1 profile 8, 1 profile 9, 6 profile 11) and cross-checked against `packageTable[]` / `HVxPpinsTable[]` in `src/targets/package_db.cpp` (profiles 0–11, plus bare HVSP profiles 12/13) and the engine sources listed at the top. Keep this file in sync whenever a signature entry, package profile or frontend capability changes; a quick sanity check is to compare the device counts and profile table above with those two source files.
