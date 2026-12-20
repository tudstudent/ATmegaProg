# Supported ICs, package profiles and target families

This document is the authoritative list of what the firmware tables and protocol engines support, and in what manner. It is derived from the active firmware tables and engines, not from marketing lists:

- `src/targets/device_db.cpp` — active `signatureTable[]` entries (145 total; matches signature bytes 2 and 3, the first byte is implicitly `0x1E` for all AVR entries and is used as printed in avrdude listings).
- `src/targets/package_db.cpp` — `packageTable[]` (package pin map, ISP pins, VCC/GND) and `HVxPpinsTable[]` (HVPP control/data pins or HVSP pins; index-matched by profile number).
- `src/targets/isp.cpp`, `hvpp.cpp`, `hvsp.cpp`, `tpi.cpp`, `pdi.cpp`, `xmega_nvm.cpp`, `updi.cpp`, `updi_nvm.cpp` and `src/protocol/cmd_*.cpp` for engine/command behaviour.

> **Status:** all verification in this fork is host-side (unit tests, fake HAL/targets, simulator, golden vectors, size/symbol gate). No real-chip hardware bring-up has been performed yet. "Supported" means implemented in the firmware tables/engines; it is not a claim of hardware validation. See [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md).

## How support is determined

A device name in `signatureTable` is only an identification/UI label. Actual programming depends on three independent layers:

1. **Package profile** (`packageTable[n]` / `HVxPpinsTable[n]`, number `n`): defines pin numbers, VCC/GND, ISP pins, and either an HVPP control/data bus (`HVxPpinsTable[n].DATA[0] != 0`) or HVSP pins (`DATA` all zero, fields reused as PEN/SCI/SDI/SII/SDO). A signature entry with profile `0` has **no** package profile.
2. **Frontend** (`shield` or bare `bare_atmega64a`): maps logical ZIF/fixture pins to Mega 2560 pins and supplies HV/reset/VCC hooks. The shield exposes ZIF40 + IDC06 + XPROG adapter; the bare frontend exposes direct-wire HVPP, ISP, HVSP and XPROG headers. **Target VCC is always external on the bare frontend.**
3. **Protocol engine**: ISP, HVPP, HVSP (+ STK600 aliases `0x3D`/`0x3E`), XPROG/TPI, XPROG/PDI-XMEGA and XPROG/UPDI. The host (avrdude or a custom STK500v2 client) supplies device parameters (memory sizes, page sizes, timings, control stack, XPROG `NVMBASE`/`EEPPAGESIZE` for PDI; `NVMCMD_ADDRX`/`FLPAGESIZE`/`EEPPAGESIZE` for UPDI).

### Protocol support at a glance

| Protocol / interface | Target families | Shield (`shield`) | Bare (`bare_atmega64a`) | Limitations / notes |
|---|---|---|---|---|
| **ISP** (STK500v2 `0x10`–`0x1D`) | Classic tinyAVR/megaAVR with ISP pins | Yes: ZIF40 bit-bang via package profile + IDC06 hardware SPI header; VCC switched by shield | Yes: hardware-SPI direct header **D50–D53** (MISO, MOSI, SCK, RESET) + external VCC | Generic engine; host supplies part parameters. Extended flash address (`0x4D`) supported; software-SPI limp mode; 166.7 kHz nominal bit-bang / SPI clock. |
| **HVPP** (STK500v2 `0x20`–`0x2D`) | Classic AVR with a DIP20/28/40 HVPP profile: ATtiny2313/4313, ATtiny26/261/461/861, ATmega48/88/168/328, ATmega16/32/8535, ATmega162/8515, plus **ATmega64A** on the bare fixture | Yes: profiles 1, 2, 3, 6, 7 in ZIF40 with 4053 HV routing, 12 V switch, VCC switching, `VPP_CSENSE` fault sense | Yes: fixed **ATmega64A** fixture profile 10 on D22–D40 with external RESET driver (D39 12 V high-side / D40 low-side sink); external target VCC | 32-byte control stack (default stack or `CMD_SET_CONTROL_STACK`), page-mode flash/EEPROM, fuses/lock/signature/OSCCAL/erase, bounded RDY polling. Shield has no 64-pin ZIF profile for ATmega64A. |
| **HVSP** (STK500v2 `0x30`–`0x3C` + STK600 aliases `0x3D`/`0x3E`) | 8/14-pin tinyAVRs: ATtiny25/45/85/13 (profile 5) and ATtiny24/44/84 (profile 4); see legacy tiny caveats below | Yes: ZIF40 profiles 4 and 5, HV via 4053 | Yes: direct headers for **ATtiny25/45/85** (bare profile **12**, default) and **ATtiny24/44/84** (bare profile **13** via `-DATMEGAPROG_BARE_HVSP_PACKAGE=13`), using D44–D49/A8 + `HVPP_Reset` driver; external VCC | Page/word/byte modes, bounded SDO polling. ATtiny15 needs a special SCI (pin 3, 16 pulses/clock) not implemented by the generic HVSP engine; old tiny11/12/15/22 entries are legacy/unverified. |
| **TPI via XPROG** (`CMD_XPROG_SETMODE`, `CMD_XPROG`) | Reduced-core tinyAVR: ATtiny4, 5, 9, 10, 20, 40, 102, 104 | Yes: XPROG adapter logical pins 1 VCC / 2 CLK / 3 DATA / 4 RESET / 40 GND (drives 5 V VCC; TPI range 1.8–5.5 V) | Yes: XPROG header **D41 = CLK, D42 = DATA, D43 = TPI RESET** + external VCC | Bit-bang ~333 kbit/s nominal; enter/leave, chip/section erase, word write/read (≤256 B, even write length), NVM polling; no CRC; `SET_PARAM` can relocate NVMCMD/NVMCSR. |
| **PDI / XMEGA via XPROG** (`CMD_XPROG_SETMODE`, `CMD_XPROG`) | XMEGA devices with PDI (XMEGA A/B/C/D/E family level; **no per-device table**) | Yes: XPROG adapter pins 2 (CLK), 3 (DATA), 40 (GND); **pin 1 kept high-Z, never drives XMEGA VCC** | Yes: XPROG header D41–D43 + **external 3.3 V** XMEGA VCC and level-safe adapter | Software bit-bang PDI ~500 kHz nominal; no hardware-USART fast path. Generic NVM engine: app/boot flash, EEPROM, fuses, lockbits, user signature, factory-calibration read; erase modes; CRC. Host supplies `NVMBASE`/`EEPPAGESIZE` via `XPROG_SET_PARAM`. Mega I/O is 5 V: use series resistors/level shifting. |
| **UPDI via XPROG** (`CMD_XPROG_SETMODE`, `CMD_XPROG`) | tinyAVR 0/1/2-series, megaAVR 0-series, AVR-Dx and related UPDI parts (SIB NVM versions 0, 2, 3, 4, 5, 6; family-level, **no per-device table**) | Yes: XPROG adapter **DATA pin 3 only** (+ GND 40); external target VDD supply required (5 V or 3.3 V per part); pin 1 never driven | Yes: XPROG header **D42 DATA only** (+ GND); external target VDD supply required (5 V or 3.3 V per part; level-safe adapter for 3.3 V parts) and external DATA pull-up | Open-drain bit-bang ~100 kbaud nominal (10 µs bit, 8E2, SYNCH 0x55 auto-baud); enter/leave, SIB, flash/EEPROM/userrow/fuse/lock/data read+write, chip/page/EEPROM/userrow erase, locked -> `XPRG_ERR_LOCKED`, chip-erase-key unlock with `CHIP_ERASE_TO_ENTER`; no CRC (`FAILED`), no 12 V HV-UPDI activation (`ILLEGAL_PARAM`), no APP/BOOT section erase; **host-tested only, hardware bring-up pending**. |
| **JTAG / debugWIRE** | AVR with JTAG/debugWIRE | No | No | `CMD_XPROG_SETMODE` rejects JTAG; debugWIRE not implemented. |

---

## 1. Classic AVR devices with package profiles (shield ZIF40; generic ISP header on bare)

The following devices have active signature entries assigned to package profiles 1–7. "Protocols" are those provided by the package profile and its corresponding HV table entry (`HVxPpinsTable`): profiles 1, 2, 3, 6, 7 have a parallel data bus (HVPP); profiles 4 and 5 have HVSP pins and no parallel data bus (HVSP).

### Profile summary

| Profile | Package | `packageTable` pins (size, GND, VCC, HVPP/RESET, ISP MOSI/MISO/SCK, XTAL) | Protocols | Shield | Bare |
|---:|---|---|---|---|---|
| 1 | DIP28: ATmega48/88/168/328 family, ATmega8, ATtiny28/48/88, AT90S2333/4433, LGT8F clones | size 28; GND1=8, GND2=22; VCC=7; HVPP=RESET=1; ISP MOSI=17, MISO=18, SCK=19; XTAL=9 | ISP, HVPP | ZIF40 DIP28 socket/offset mapping + 4053 HV | Generic ISP header only; no bare HVPP profile (ATtiny28 note below) |
| 2 | DIP20: ATtiny2313/4313, AT90S1200/2313 | size 20; GND=10; VCC=20; HVPP=RESET=1; ISP MOSI=17, MISO=18, SCK=19; XTAL=5 | ISP, HVPP | ZIF40 DIP20 + 4053 HV | Generic ISP header only |
| 3 | DIP20: ATtiny26/261/461/861 | size 20; GND1=6, GND2=16; VCC=5; HVPP=RESET=10; ISP MOSI=1, MISO=2, SCK=3; XTAL=7 | ISP, HVPP | ZIF40 DIP20 + 4053 HV (pin-multiplexed 20-pin HVPP control/data) | Generic ISP header only |
| 4 | DIP14: ATtiny24/44/84 | size 14; GND=14; VCC=1; HVPP=RESET=4 (HVSP pins instead); ISP MOSI=7, MISO=8, SCK=9; XTAL=2 | ISP, HVSP | ZIF40 DIP14 + 4053 HV | Bare HVSP profile 13 (`-DATMEGAPROG_BARE_HVSP_PACKAGE=13`); generic ISP header |
| 5 | DIP8: ATtiny25/45/85/13 and legacy 8-pin tinies/AT90S2323/2343 | size 8; GND=4; VCC=8; HVPP=RESET=1 (HVSP pins instead); ISP MOSI=5, MISO=6, SCK=7; XTAL=2 | ISP, HVSP | ZIF40 DIP8 + 4053 HV | Bare HVSP profile 12 (default, ATtiny25/45/85); generic ISP header |
| 6 | DIP40: ATmega16/32/8535, ATmega164/324/644/1284, AT90S4434/8535 | size 40; GND1=11, GND2=31; VCC=10; HVPP=RESET=9; ISP MOSI=6, MISO=7, SCK=8; XTAL=13 | ISP, HVPP | ZIF40 DIP40 + 4053 HV | Generic ISP header only |
| 7 | DIP40: ATmega162/8515, AT90S4414/8515 | size 40; GND=20; VCC=40; HVPP=RESET=9; ISP MOSI=6, MISO=7, SCK=8; XTAL=19 | ISP, HVPP | ZIF40 DIP40 + 4053 HV | Generic ISP header only |

> On the bare frontend, ISP is a **generic** direct header (D50–D53 + external VCC); the DIP ZIF package profiles above apply to the shield frontend (and to bare HVSP profiles 12/13 for the two tiny families). Bare HVPP is fixed to the ATmega64A fixture profile 10. See [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md).

### Profile 1 — DIP28 (21 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S2333 | `1E 91 05` | 1 | ISP + HVPP | Legacy AT90 entry assigned profile 1; untested in this fork. |
| AT90S4433 | `1E 92 03` | 1 | ISP + HVPP | Legacy AT90 entry assigned profile 1; untested in this fork. |
| ATtiny28L/V | `1E 91 07` | 1 | ISP + HVPP | Upstream source comment: only HVPP, not yet tested (profile 1 pin table assigned; no ISP). |
| ATtiny48 | `1E 92 09` | 1 | ISP + HVPP | 28-pin tinyAVR assigned the pin-compatible profile 1; upstream comment: not yet tested. |
| ATtiny88 | `1E 93 11` | 1 | ISP + HVPP | 28-pin tinyAVR assigned the pin-compatible profile 1; upstream comment: not yet tested. |
| ATmega8/L/A | `1E 93 07` | 1 | ISP + HVPP | 28-pin mega profile 1; untested in this fork. |
| ATmega48/A | `1E 92 05` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega48P | `1E 92 0A` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega48PB | `1E 92 10` | 1 | ISP + HVPP | 28-pin mega profile 1; untested. |
| ATmega88/A | `1E 93 0A` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega88P | `1E 93 0F` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega88PB | `1E 93 16` | 1 | ISP + HVPP | 28-pin mega profile 1; untested. |
| ATmega168/A | `1E 94 06` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega168P | `1E 94 0B` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega168PB | `1E 94 15` | 1 | ISP + HVPP | 28-pin mega profile 1; untested. |
| ATmega328 | `1E 95 14` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega328P | `1E 95 0F` | 1 | ISP + HVPP | 28-pin mega profile 1. |
| ATmega328PB | `1E 95 16` | 1 | ISP + HVPP | 28-pin mega profile 1; untested. |
| LGT8F88P | `1E 93 0F` | 1 | ISP + HVPP | Logic Green clone entry; shares signature 1E 93 0F with ATmega88P; findDevice() returns the earlier ATmega88P entry; profile 1. |
| LGT8F168P | `1E 94 0B` | 1 | ISP + HVPP | Logic Green clone entry; shares signature 1E 94 0B with ATmega168P; findDevice() returns the earlier ATmega168P entry; profile 1. |
| LGT8F328P | `1E 95 0F` | 1 | ISP + HVPP | Logic Green clone entry; shares signature 1E 95 0F with ATmega328P; findDevice() returns the earlier ATmega328P entry; profile 1. |

### Profile 2 — DIP20 ATtiny2313/4313 and AT90S (4 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S1200/A | `1E 90 01` | 2 | ISP + HVPP | Legacy AT90 entry assigned profile 2; upstream note: chip erase no polling. Untested. |
| AT90S2313 | `1E 91 01` | 2 | ISP + HVPP | Legacy AT90 entry assigned profile 2; untested. |
| ATtiny2313/A | `1E 91 0A` | 2 | ISP + HVPP | 20-pin tiny profile 2; upstream tested ISP/HVPP for ATtiny2313/4313. |
| ATtiny4313 | `1E 92 0D` | 2 | ISP + HVPP | 20-pin tiny profile 2; upstream tested ISP/HVPP. |

### Profile 3 — DIP20 ATtiny26/261/461/861 (4 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| ATtiny26/L | `1E 91 09` | 3 | ISP + HVPP | 20-pin tiny profile 3; upstream tested ISP/HVPP. |
| ATtiny261/A | `1E 91 0C` | 3 | ISP + HVPP | 20-pin tiny profile 3; untested. |
| ATtiny461/A | `1E 92 08` | 3 | ISP + HVPP | 20-pin tiny profile 3; untested. |
| ATtiny861/A | `1E 93 0D` | 3 | ISP + HVPP | 20-pin tiny profile 3; untested. |

### Profile 4 — DIP14 ATtiny24/44/84, HVSP (3 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| ATtiny24/A/V | `1E 91 0B` | 4 | ISP + HVSP | 14-pin HVSP tiny; shield profile 4; bare profile 13 via -DATMEGAPROG_BARE_HVSP_PACKAGE=13. (Upstream README mislabeled it HVPP.) |
| ATtiny44/A/V | `1E 92 07` | 4 | ISP + HVSP | 14-pin HVSP tiny; shield profile 4; bare profile 13 via -DATMEGAPROG_BARE_HVSP_PACKAGE=13. (Upstream README mislabeled it HVPP.) |
| ATtiny84/A/V | `1E 93 0C` | 4 | ISP + HVSP | 14-pin HVSP tiny; shield profile 4; bare profile 13 via -DATMEGAPROG_BARE_HVSP_PACKAGE=13. |

### Profile 5 — DIP8 ATtiny25/45/85/13 and legacy 8-pin devices, HVSP (10 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S2323 | `1E 91 02` | 5 | ISP + HVSP | Legacy AT90 entry assigned profile 5; untested; verify ISP/HVSP support against the device datasheet. |
| AT90S2343 | `1E 91 03` | 5 | ISP + HVSP | Legacy AT90 entry assigned profile 5; untested; verify ISP/HVSP support against the device datasheet. |
| ATtiny11/L | `1E 90 04` | 5 | ISP + HVSP | Upstream source comment: only HVSP, not yet tested. |
| ATtiny12/L/V | `1E 90 05` | 5 | ISP + HVSP | Legacy small AVR assigned profile 5; untested; verify ISP/HVSP support against the device datasheet. |
| ATtiny15/L | `1E 90 06` | 5 | ISP + HVSP | Profile 5 assigned, but upstream source note says HVSP needs SCI on pin 3 and 16 pulses per SCI clock; the generic HVSP engine does not implement that special case. Treat HVSP as unsupported/unverified. |
| ATtiny13/A | `1E 90 07` | 5 | ISP + HVSP | Small tinyAVR assigned profile 5 (ISP + HVSP); untested in this fork. |
| ATtiny22/L | `1E 91 06` | 5 | ISP + HVSP | Legacy small AVR assigned profile 5; untested; verify ISP/HVSP support against the device datasheet. |
| ATtiny25/V | `1E 91 08` | 5 | ISP + HVSP | 8-pin HVSP tiny; shield profile 5; bare profile 12 (default). |
| ATtiny45/V | `1E 92 06` | 5 | ISP + HVSP | 8-pin HVSP tiny; shield profile 5; bare profile 12 (default). |
| ATtiny85/V | `1E 93 0B` | 5 | ISP + HVSP | 8-pin HVSP tiny; shield profile 5; bare profile 12 (default). (Upstream README mislabeled it HVPP.) |

### Profile 6 — DIP40 ATmega16/32/8535 + ATmega164/324/644/1284 (15 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S4434 | `1E 92 02` | 6 | ISP + HVPP | Legacy AT90 entry assigned profile 6; untested. |
| AT90S8535 | `1E 93 03` | 6 | ISP + HVPP | Legacy AT90 entry assigned profile 6; untested. |
| ATmega16/L/A | `1E 94 03` | 6 | ISP + HVPP | 40-pin mega profile 6; untested in this fork. |
| ATmega32/L/A | `1E 95 02` | 6 | ISP + HVPP | 40-pin mega profile 6; untested in this fork. |
| ATmega8535/L | `1E 93 08` | 6 | ISP + HVPP | 40-pin mega profile 6; untested in this fork. |
| ATmega164P/PA | `1E 94 0A` | 6 | ISP + HVPP | 40-pin mega profile 6; upstream listed as untested. |
| ATmega164A | `1E 94 0F` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |
| ATmega324P | `1E 95 08` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |
| ATmega324A | `1E 95 15` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |
| ATmega324PA | `1E 95 11` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |
| ATmega324PB | `1E 95 17` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |
| ATmega644P/PA | `1E 96 0A` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |
| ATmega644A | `1E 96 09` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |
| ATmega1284P | `1E 97 05` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |
| ATmega1284 | `1E 97 06` | 6 | ISP + HVPP | 40-pin mega profile 6; untested. |

### Profile 7 — DIP40 ATmega162/8515 (4 devices)

| Device | Signature (1E xx yy) | Profile | Protocols (profile/frontend) | Notes |
|---|---|---:|---|---|
| AT90S4414 | `1E 92 01` | 7 | ISP + HVPP | Legacy AT90 entry assigned profile 7; untested. |
| AT90S8515 | `1E 93 01` | 7 | ISP + HVPP | Legacy AT90 entry assigned profile 7; untested. |
| ATmega162/V | `1E 94 04` | 7 | ISP + HVPP | 40-pin mega profile 7 (different VCC/GND pinout from profile 6); untested. |
| ATmega8515/L | `1E 93 06` | 7 | ISP + HVPP | 40-pin mega profile 7 (different VCC/GND pinout from profile 6); untested. |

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

TPI engine constraints: max 256 bytes per `READ_MEM`/`WRITE_MEM`, `WRITE_MEM` requires an even length, no CRC command (`XPRG_CMD_CRC` returns `XPRG_ERR_FAILED`), bounded NVMEN/NVMCSR polling and response start-bit scan. See `src/targets/tpi.cpp` and [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md).

---

## 3. XMEGA via PDI/XPROG (family-level, no per-device table)

XMEGA devices are programmed through the generic PDI/XPROG engine (`src/targets/pdi.cpp`, `src/targets/xmega_nvm.cpp`, `src/protocol/cmd_xprog.cpp`). There is **no per-device table**: the host device configuration supplies the memory map/addresses, and the firmware receives XPROG parameters via `XPROG_CMD_SET_PARAM`:

- `NVMBASE` (4-byte, default `0x010001C0`)
- `EEPPAGESIZE` (2-byte, default `32`)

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
- PDI is software bit-banged at ~500 kHz nominal (1 µs half-bit); the XMEGA hardware-USART PDI fast path is **not** implemented. No JTAG support.

> **Host tooling note:** avrdude's `stk500v2`/XPROG device-programmer selection and exact invocations for TPI/PDI are documented in [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md) and [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md); stock avrdude XPROG programmer selection can be version-dependent, so verify the invocation for your avrdude build.

---

### UPDI family-level support (`src/targets/updi.*`, `updi_nvm.*`)

UPDI is reached through the XPROG protocol (`CMD_XPROG_SETMODE` `XPRG_MODE_UPDI = 3`, then `CMD_XPROG`). It is a **family-level engine with no per-device table**: the host supplies absolute memory-map addresses and page sizes (`FLPAGESIZE` 0x05, `EEPPAGESIZE` 0x02, `NVMCMD_ADDRX` 0x06); the firmware detects the NVMCTRL generation from the target's 32-byte SIB (NVM field at bytes 8..10, version character after `':'`: `'0'`, `'2'`, `'3'`, `'4'`, `'5'`, `'6'`; `'0'` uses the 16-bit datalink, `'2'`..`'6'` use 24-bit addressing). Family coverage is therefore: **tinyAVR 0/1/2-series, megaAVR 0-series, AVR-Dx (DA/DB/DD and related AVR8X UPDI devices)**, and any other UPDI part reporting one of those SIB NVM versions. It is not an individually validated device list and signed-off hardware bring-up is still pending.

| Operation / area | Implementation |
|---|---|
| Physical / Data Link | Single-wire half-duplex open-drain UPDI on XPROG DATA (shield logical pin 3 / bare D42); 8E2 frames, SYNCH `0x55`, ACK `0x40`, BREAK >= 12 low bits / double-BREAK recovery, ~100 kbaud nominal (10 µs bit), 5 ms bounded RX timeout, parity/stop checks; VCC/CLK/RESET never driven for UPDI. |
| Enter / leave | ENTER: pins safe + BREAK + link init (`STCS CTRLB=0x08`, `CTRLA=0x80`, `LDCS STATUSA != 0`, double-BREAK fallback), SIB read, lock check, optional `NVMErase` chip-erase unlock when `CHIP_ERASE_TO_ENTER=1`, then `NVMProg ` key + reset pulse and bounded unlock/NVMPROG polling. LEAVE: reset pulse, `CTRLB=0x0C` (UPDIDIS|CCDETDIS), pins released; idempotent/pin-silent when inactive. |
| Read / write | `READ_MEM` supports `DATA (0)` direct data-space and `SIB (8)`; `WRITE_MEM` supports `DATA`, flash `APPL`/`BOOT` (even length, <= `FLPAGESIZE`, >256-byte pages handled as 256-byte chunks), `EEPROM`, `FUSE`, `LOCKBITS` and `USERSIG` (user row); XPROG `READ_MEM`/`WRITE_MEM` max 256 bytes per transfer. |
| Erase | `CHIP`, `APP_PAGE`, `BOOT_PAGE`, `EEPROM`, `EEPROM_PAGE`, `USERSIG`; UPDI has no section erase so `APP`, `BOOT`, `CONFIG` and unknown erase types return `XPRG_ERR_FAILED`. NVMCTRL command differences for v0/v2/v3/v4/v5/v6 follow avrdude/Microchip primary references (see [`protocol-reference.md`](protocol-reference.md)). |
| CRC / HV / locked | UPDI NVMCTRL has no CRC command -> `XPRG_CMD_CRC` returns `XPRG_ERR_FAILED`. 12 V HV-UPDI activation is not wired to the XPROG header -> `XPRG_PARAM_12V_UPDI_ACTIVATION=1` returns `XPRG_ERR_ILLEGAL_PARAM`; never apply 12 V to DATA, use software chip-erase-to-enter unlock for locked parts. Locked ENTER without that option returns `XPRG_ERR_LOCKED`. |
| Power / level safety | External target VDD supply is always required (5 V or 3.3 V as appropriate for the exact part; the Mega never drives target VCC), common ground, external DATA pull-up to target VDD, and a level-safe bidirectional adapter for 3.3 V-class targets because Mega 2560 I/O is 5 V. |

Primary references for UPDI are avrdude git `cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea` (`src/stk500v2.c`, `src/serialupdi.c`, `src/updi_*.c/.h`, `src/jtag3_private.h`) and Microchip UPDI documentation (tinyAVR 2 family data sheet section 31; *AVR Programming Adapter User Guide* section 2.4; AVR-DA/DB/DD, tinyAVR 0/1/2 and megaAVR 0 family data sheets). Host tests: `test/host/fake_updi_target.h`, `test_updi_xprog.cpp`, `test_updi_enter.cpp`, `test_updi_mem.cpp`, `test_updi_erase.cpp` on both frontends.

> **Host tooling note for UPDI:** stock avrdude 8.3 cannot select XPROG over this firmware's serial `STK500_2` identity (same limitation as TPI/PDI), and no dedicated read-only UPDI smoke helper is included yet; UPDI hardware checks currently require a custom/generic STK500v2/XPROG client. Exact protocol/parameters are in [`protocol-reference.md`](protocol-reference.md) and wiring in [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md) / [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md).

## 4. Bare Mega 2560 fixture specifics (`bare_atmega64a`)

The bare frontend has no ZIF40, no 4053, no OLED and **never generates target VCC**; every interface requires an external target VDD supply (5.00 V for classic AVR/HVSP/TPI and many UPDI parts; 3.30 V for XMEGA and 3.3 V-class UPDI parts) and a common ground. See [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md), [`hardware/bare_reset_driver.md`](hardware/bare_reset_driver.md) and [`../FRONTENDS.md`](../FRONTENDS.md).

| Interface | Mega pins | Targets | Profile / selection | Power / notes |
|---|---|---|---|---|
| HVPP (ATmega64A fixture) | DATA0–7 D22–D29, PAGEL D36, XA1 D35, XA0 D34, BS1 D33, BS2 D37, OE D31, WR D32, RDY D30, XTAL1 D38, D39 12 V enable, D40 reset-low sink | **ATmega64A** only | Fixed fixture profile **10** (`config.h`) | External target VDD + external +12 V reset-driver supply via all-MOSFET reset driver (Q1 IRF9540N/IRF4905 high-side, Q2/Q3 IRLZ44N driver/sink); target RESET 12 V via D39/D40 non-overlap; no current-sense feedback |
| ISP direct header | **D50–D53** (hardware SPI MISO, MOSI, SCK, RESET) | Classic 5 V AVRs with ISP wired externally (e.g. ATmega328P, ATmega644/1284, ATtiny2313/4313, etc.) | Generic ISP engine; no ZIF profile | External target VCC; 5 V logic |
| HVSP direct headers | **D44–D49/A8** + `HVPP_Reset` driver | **ATtiny25/45/85** (profile **12**, default) or **ATtiny24/44/84** (profile **13**, build with `-DATMEGAPROG_BARE_HVSP_PACKAGE=13`) | Profile 12 default; profile 13 compile flag | External target VCC; shared `HVPP_Reset` 12 V driver path |
| XPROG header | **D41 = CLK, D42 = DATA, D43 = TPI RESET** | TPI: ATtiny4/5/9/10/20/40/102/104. PDI: XMEGA with PDI. UPDI: **D42 DATA only** | Fixed XPROG pins; no adapter profile needed | TPI: external VCC (1.8–5.5 V); PDI/XMEGA: **external 3.3 V** + level-safe adapter (Mega is 5 V); UPDI: external VCC (5 V or 3.3 V per part), external DATA pull-up and level-safe adapter for 3.3 V parts |

Bare profile notes:

- Package profiles **12** (ATtiny25/45/85) and **13** (ATtiny24/44/84) are the bare direct-wire HVSP profiles; profile 12 is the default and profile 13 is selected at build time. The signature entries for these devices remain profiles 5 and 4 for shield ZIF use.
- Bare HVPP supports only the fixed ATmega64A fixture profile 10; other HVPP-capable packages (DIP20/28/40) require the shield ZIF40 frontend.
- Bare ISP/XPROG headers are generic direct-wire interfaces: they do not auto-detect package size and do not use ZIF pin routing; the host still must supply correct device memory/page parameters. UPDI on bare uses D42 DATA only with external target VCC (never Mega-driven) and an external pull-up; D41/D43 are unused.
- ATmega64/64A has one signature entry `1E 96 02` and profile `0` in `signatureTable` (it shares the signature with ATmega64). The bare frontend sets the fixed fixture profile 10 at boot; the shield has no 64-pin profile.

---

## 5. Known-signature-only entries (profile 0) — not in ZIF/HVPP/HVSP profiles

These entries are present in `signatureTable[]` (mostly inherited from upstream) for signature lookup/UI identification but have **no package profile** (`pack1 = 0`). They are not available in the shield ZIF40/HVPP/HVSP package tables. For classic AVRs with an ISP interface, generic ISP commands can in principle be used only by wiring the chip externally to the shield IDC06 header or the bare ISP direct header with suitable external VCC and host part parameters — that is generic external wiring, not a tested ZIF/fixture profile, and is marked untested.

| Device | Signature (1E xx yy) | Profile | Status | Notes |
|---|---|---:|---|---|
| AT89S51 | `1E 51 06` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C51RC | `1E 51 07` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89S52 | `1E 52 06` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C55WD | `1E 55 06` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LS51 | `1E 61 06` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LS52 | `1E 62 06` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LS53 | `1E 63 00` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89S53 | `1E 53 00` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89S8252 | `1E 72 00` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89S8253 | `1E 73 00` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C51 | `1E 51 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C51-5 | `1E 51 05` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C52 | `1E 52 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C52-5 | `1E 52 05` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C55 | `1E 55 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C55-5 | `1E 55 05` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LV51 | `1E 61 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LV52 | `1E 62 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LV55 | `1E 65 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP51 | `1E 54 05` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP52 | `1E 54 06` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP3240 | `1E 32 FC` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP6440 | `1E 64 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP213 | `1E 27 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP214 | `1E 28 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP216 | `1E 29 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C1051 | `1E 11 00` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C2051 | `1E 21 00` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89C4051 | `1E 41 00` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89S2051 | `1E 23 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89S4051 | `1E 43 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP2052 | `1E 25 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP4052 | `1E 45 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP428 | `1E 40 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT89LP828 | `1E 42 FF` | 0 | Not supported | Legacy MCS-51/AT89 name entry; no AT89 protocol engine or package profile. |
| AT90USB82 | `1E 93 82` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| AT90USB162 | `1E 94 82` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| AT90USB646/7 | `1E 96 82` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| AT90USB1286/7 | `1E 97 82` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega161/L | `1E 94 01` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega163/L | `1E 94 02` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega323/L | `1E 95 01` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega406 | `1E 95 07` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega103 | `1E 97 01` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega64/64A | `1E 96 02` | 0 | Supported on bare HVPP fixture | Bare frontend fixed profile 10 (ATmega64A HVPP). Profile 0 in signatureTable; no shield ZIF profile; generic shield ISP only via externally wired IDC06. |
| ATmega128/L | `1E 97 02` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega1281 | `1E 97 04` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega2561 | `1E 98 02` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega169/L/V | `1E 94 05` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega169A | `1E 94 11` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega329/V | `1E 95 03` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega329P | `1E 95 0B` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega649/V | `1E 96 03` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega649P | `1E 96 0B` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega165/V | `1E 94 07` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega165P | `1E 94 10` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega325/V | `1E 95 05` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega325P | `1E 95 0D` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega645/V | `1E 96 05` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega645P | `1E 96 0D` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega640 | `1E 96 08` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega1280 | `1E 97 03` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega2560 | `1E 98 01` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega3290/V | `1E 95 04` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega3290P | `1E 95 0C` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega6490/V | `1E 96 04` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega6490P | `1E 96 0C` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega3250/A | `1E 95 06` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega3250P | `1E 95 0E` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega6450/A | `1E 96 06` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega6450P | `1E 96 0E` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega8U2 | `1E 93 89` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega16U2 | `1E 94 89` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega32U2 | `1E 95 8A` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega16U4 | `1E 94 88` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |
| ATmega32U4 | `1E 95 87` | 0 | Signature only / no profile | No ZIF/HVPP/HVSP profile. Generic classic AVR ISP only via externally wired IDC06 (shield) or bare ISP direct header, with host-supplied part parameters; untested. |

Profile-0 breakdown: 35 legacy AT89/MCS-51 name entries (no AT89 engine or profile, not supported), 41 AVR entries with signature only (of which ATmega64/64A is supported via the fixed bare HVPP fixture profile 10).

Also present in upstream source as **commented-out** (not active in `signatureTable[]`, no package profile): ATtiny43U, ATtiny87, ATtiny167, ATtiny441, ATtiny841, ATtiny828, ATtiny1634. They are not supported.

---

## 6. Not supported

- **JTAG** — not implemented (AVR JTAG / AVR32 JTAG constants exist only for protocol completeness; `CMD_XPROG_SETMODE` rejects JTAG).
- **debugWIRE** — not implemented.
- **XMEGA hardware-USART PDI fast path** — PDI is software bit-bang only (~500 kHz nominal).
- **AT89 / MCS-51 programming** — legacy signature names only (no AT89 protocol engine or package profile).
- **ATtiny15 HVSP special SCI mode** — profile 5 is assigned but the generic engine does not implement ATtiny15's 16-pulses-per-SCI-clock requirement on pin 3; treat as unsupported/unverified.
- **Target VCC generation on the bare frontend** — all bare interfaces need external target VCC; the Mega never drives target VCC there.
- **Bare HVPP for packages other than the fixed ATmega64A fixture profile** — DIP20/28/40 HVPP devices require the shield frontend.
- **Shield ZIF/HVPP profile for 64-pin ATmega64A** — ATmega64A is supported on the bare fixture; on the shield only generic external ISP wiring exists.
- **Signature-only devices without a package profile** — no ZIF/HVPP/HVSP support. Large TQFP/QFN parts (ATmega2560, ATmega32U4, AT90USB, and TQFP/QFN variants of parts whose DIP version has a profile, e.g. ATmega1284) need external wiring to IDC06/bare ISP header for generic ISP and are not in the DIP ZIF profiles; they are not supported via HVPP/HVSP. (DIP variants that do have a profile are listed in section 1.)
- **Devices absent from the tables** — any AVR family not listed above (AVR32/SAM, etc.) is not supported by the signature/package tables. UPDI families (AVR-Dx, tinyAVR 0/1/2, megaAVR 0, etc.) are supported at **family level** through the UPDI engine above without per-device signature/profile entries; device-specific page sizes/NVM base/addresses must be supplied by the host. JTAG/debugWIRE and UPDI-specific limitations are listed in the UPDI section above.

---

## 7. Table inconsistencies and upstream caveats found during verification

- `device_db.cpp` upstream comments/README mislabel some tinyAVRs: ATtiny24/44/84 are 14-pin **HVSP** parts (profile 4, no parallel data bus), and ATtiny85 is an 8-pin **HVSP** part (profile 5); the upstream README lists some of them as HVPP. This document follows the actual package/HV tables.
- Logic Green `LGT8F88P`, `LGT8F168P`, `LGT8F328P` entries duplicate the ATmega88P/168P/328P signatures (`1E 93 0F`, `1E 94 0B`, `1E 95 0F`). `findDevice()` returns the first matching entry, so the UI/name lookup reports the ATmega part; the clone entries are effectively unreachable by signature lookup.
- ATmega64/64A is profile `0` in `signatureTable`; it works on the bare fixture only because the bare frontend forces package profile 10 at boot.
- The upstream README's "currently supported microprocessors" list mixed tested/untested parts and included commented-out entries (ATtiny43U, ATtiny87, ATtiny167, ATtiny441, ATtiny841, ATtiny828, ATtiny1634). Those are not active table entries in this fork.
- `packageTable` profiles 8 and 9 (ATtiny102/104) are identification entries; the XPROG engines use fixed adapter logical pins, not the packageTable GND/VCC pins.
- Bare profile numbers 12/13 and bare all-protocol pins (ISP D50–D53, XPROG D41–D43 including UPDI D42, HVSP D44–D49/A8) are implemented in the bare all-protocols frontend and covered by host tests; see [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md). Hardware validation is still pending for all interfaces.

---

## Generation and verification note

Device/signature tables in this document were generated by parsing the active (non-commented) `signatureTable[]` entries in `src/targets/device_db.cpp` (145 entries: 76 profile 0, 21 profile 1, 4 profile 2, 4 profile 3, 3 profile 4, 10 profile 5, 15 profile 6, 4 profile 7, 1 profile 8, 1 profile 9, 6 profile 11) and cross-checked against `packageTable[]` / `HVxPpinsTable[]` in `src/targets/package_db.cpp` (profiles 0–11, plus bare HVSP profiles 12/13) and the engine sources listed at the top. Keep this file in sync whenever a signature entry, package profile or frontend capability changes; a quick sanity check is to compare the device counts and profile table above with those two source files.
