# ATmegaProg (maintained fork)

**Turn an Arduino Mega 2560 into a universal AVR programmer — STK500v2 / STK600 XPROG, avrdude-compatible.**

ATmegaProg is a serial AVR programmer for classic AVR tiny/mega microcontrollers, reduced-core tinyAVRs and XMEGA devices, speaking the Atmel STK500v2 and STK600 XPROG protocols over USB serial at 115200 baud. It is designed for avrdude and other STK500v2/XPROG hosts and works with either the stock ATmegaProg Mega 2560 shield or a bare Mega 2560 wired directly to the target. This repository is a maintained fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (upstream v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`), distributed under the same **GNU GPL v3.0** ([`LICENSE`](LICENSE), unchanged).

## What it can do

| Target family | Interfaces | How it is programmed |
|---|---|---|
| Classic AVR tiny/mega/AT90 | **ISP**, **HVPP**, **HVSP** (incl. STK600 enter/leave aliases `0x3D`/`0x3E`) | Shield ZIF40/IDC06 or bare direct-wire headers with passive adapters; HVPP restores chips with disabled reset/ISP fuses; HVSP includes the ATtiny15L 16-pulse SCI clock mode |
| Reduced-core tinyAVR (ATtiny4/5/9/10/20/40/102/104) | **TPI** via XPROG (`0x50`/`0x51`) | Shield XPROG adapter or bare XPROG header |
| XMEGA with PDI | **PDI/XMEGA NVM** via XPROG (`0x50`/`0x51`) | Shield XPROG adapter or bare XPROG header; external 3.3 V target supply and level-safe adapter required |
| UPDI (tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related parts) | **UPDI** via XPROG (`0x50`/`0x51`, mode `3`) | Shield XPROG adapter DATA pin 3 or bare D42 only; single-wire open-drain with external target VCC and external DATA pull-up; 3.3 V-class parts need level-safe wiring |
| Classic AVR with debugWIRE (DWEN fuse programmed, lock bits clear) | **debugWIRE** via XPROG (`0x50`/`0x51`, mode `4`) | Single-wire open-drain RESET/dW pin (shield IDC06 RESET logical 41, bare D2/PE4 logical 39) with external 10–20 kΩ pull-up to target VDD and external target VCC; BREAK/0x55 auto-baud at target clock/128, signature/ID, registers, SRAM, flash page programming/readback and EEPROM read/write; must be left with `LEAVE` (`0x06`) before ISP/fuse access |

The firmware also implements the usual STK500v2 general commands (`SIGN_ON`, `GET/SET_PARAMETER`, `LOAD_ADDRESS`, `SET_CONTROL_STACK`), flash/EEPROM/fuse/lock/signature/OSCCAL operations, erase, CRC (XMEGA) and bounded ready/busy polling. The complete per-device list, package profiles and caveats are in [`docs/supported-ics.md`](docs/supported-ics.md); the full command and behavior reference is in [`docs/protocol-reference.md`](docs/protocol-reference.md).

## Hardware options

- **`shield`** — the stock ATmegaProg Mega 2560 add-on board: ZIF40 socket for 8–40 pin DIP packages with package detection, 4053 high-voltage routing, 12 V switch, IDC06 ISP header, switched target VCC, HV fault sense, 100 kHz clock output, OLED/keys/LEDs and XPROG adapter support. All protocols are available: ISP, HVPP, HVSP, XPROG/TPI/PDI/UPDI and debugWIRE. debugWIRE uses the IDC06 connector RESET line (logical 41) as a single-wire open-drain dW pin with an external 10–20 kΩ pull-up to target VDD and external target VCC; it never drives the pin high and releases it on LEAVE. See [`FRONTENDS.md`](FRONTENDS.md), [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) and [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).
- **`bare_atmega64a`** — a bare Mega 2560 with direct-wire headers (the environment name is kept for compatibility; it is not tied to one target). All protocols are available through the direct headers plus user-supplied passive adapters and the external RESET driver: HVPP uses a target-independent fixed-signal fixture on D22–D40 (DATA0–7, PAGEL, XA1, XA0, BS1, BS2, OE, WR, RDY, XTAL1) for **any HVPP-capable AVR**, with the target package wired to those signals through a passive adapter and the host supplying the part-specific control stack; ISP uses D50–D53 (hardware SPI MISO/MOSI/SCK/RESET); XPROG TPI/PDI uses D41–D43 (CLK/DATA/TPI RESET) and UPDI uses DATA D42 only; debugWIRE uses the dedicated D2/PE4 direct-wire pin (logical 39) with an external 10–20 kΩ pull-up to target VDD; and HVSP uses D44–D49/A8 plus the `HVPP_Reset` driver, with profile 12 as the default 8-pin direct-header wiring preset and profile 13 as the 14-pin preset selected by `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` (any HVSP part can be wired to the chosen preset through an adapter). DIP20/28/40 adapter tables and the direct-header wiring are in [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md). **Target VCC is always supplied externally and is never driven by the Mega**: provide external/bench power supplies for target VDD (+5 V for classic AVR/TPI and many UPDI parts, +3.3 V for XMEGA and 3.3 V-class UPDI parts) and a +12 V reset-driver rail, with common ground. UPDI needs an external DATA pull-up to target VDD; debugWIRE needs an external 10–20 kΩ pull-up on the dW/RESET pin and external target VCC; PDI and UPDI on 3.3 V parts need level-safe wiring because the Mega 2560 I/O is 5 V; see [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md).

## What this fork adds over upstream

- **Two compile-time frontends** sharing one portable core: the stock shield and the bare Mega 2560 direct-wire all-protocol frontend (selected with `-DATMEGAPROG_FRONTEND=1|2`), with capability flags and pin/reset/HV hooks.
- **Complete protocol coverage on both frontends**: ISP, HVPP, HVSP (+ STK600 aliases), XPROG/TPI, XPROG/PDI-XMEGA, XPROG/UPDI and classic-AVR debugWIRE (XPROG mode `4`), replacing the upstream ISP/HVPP/HVSP shield-only base.
- **Hardened STK500v2 implementation**: 275-byte request limit, safe zero-length and bad-checksum handling, 100 ms inter-byte timeout, header resynchronisation, validation before pin activity, bounded polling with exact timeout semantics and programming-mode gating.
- **Maintainable, testable architecture**: modular `src/` layout (`app`, `hal`, `programmer`, `protocol`, `targets`, `frontends`), one static `Session` state object, PORTABLE HAL that also compiles on the host, fake bit-level targets, a host firmware simulator, Python STK500v2 integration/golden-vector tests and a firmware size/symbol gate. See [`docs/architecture.md`](docs/architecture.md) and [`docs/test-plan.md`](docs/test-plan.md).
- **Hardware documentation and tooling**: standalone RESET-driver schematic/BOM, bare all-protocol wiring guide, XPROG adapter safety notes, a bring-up checklist with stop rules, and read-only serial smoke/preflight helpers (`tools/serial_smoke.py`, `tools/xprog_pdi_smoke.py`, `tools/avrdude_preflight.ps1`).
- **Clean attribution**: upstream ATmegaProg, ScratchMonkey (BSD-2-Clause), LUFA AVRISP-MKII (MIT) and avrdude (GPL-2.0, reference only) are documented in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md); the historical upstream README is preserved in [`docs/upstream-README.md`](docs/upstream-README.md).

## Quick start

1. **Pick a frontend and wire it safely.** Use the shield as-is, or wire the bare Mega 2560 according to [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) (including the external RESET driver in [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) and an external/bench target supply plus +12 V reset rail). For XMEGA/PDI, use external 3.3 V target VCC and a level-safe adapter as described in [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md).
2. **Build and flash the firmware** with PlatformIO (Arduino framework, Mega 2560, 115200 baud):

```powershell
pio run -e shield                                        # stock shield + XPROG adapter + OLED UI
pio run -e bare_atmega64a                                # bare Mega 2560 direct-wire all-protocol frontend
pio run -e shield -t upload --upload-port COMx           # flash firmware to the Mega 2560
pio run -e bare_atmega64a -t upload --upload-port COMx
```

The bare HVSP header defaults to the 8-pin wiring preset (profile 12); for the 14-pin wiring preset add `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` to the `bare_atmega64a` `build_flags` in `platformio.ini`. The presets define fixture pin positions only; any HVSP-capable part (including ATtiny15L with its 16-pulse SCI mode selected by the host ENTER `latchCycles` value) can be wired to the header with a passive adapter.

3. **Run the host test suite** (offline; requires MinGW `g++`, GNU `make`, Python 3 stdlib, and PlatformIO for the size gate):

```powershell
.\test\run_host_tests.ps1
```

This builds and runs the C++ host tests for both frontends, the simulator/Python protocol and golden-vector tests, the safe-tool tests and the firmware size/symbol gate. Manual commands and test layers are in [`test/README.md`](test/README.md) and [`docs/test-plan.md`](docs/test-plan.md).

4. **Program a target with avrdude.** Use programmer type `stk500v2` for ISP, `stk500pp` for HVPP and `stk500hvsp` for HVSP on port `COMx` at 115200 baud (examples below assume a wired, externally powered target):

```powershell
avrdude -c stk500v2   -p m328p -P COMx -b 115200 -U flash:w:app.hex:i   # classic AVR over ISP
avrdude -c stk500pp   -p m328p -P COMx -b 115200 -U signature:r:-:h     # any HVPP part over the bare fixed-signal fixture (adapter required)
avrdude -c stk500hvsp -p t85   -P COMx -b 115200 -U flash:v:app.hex:i   # HVSP tiny (ATtiny15L: -p t15, 16-pulse SCI mode)
```

Before connecting real hardware, read [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) for the exact safe preflight commands, example target values, read-only smoke steps and XPROG/TPI/PDI flow. The safe helpers are `python tools\serial_smoke.py --port COMx` (read-only protocol smoke), `python tools\xprog_pdi_smoke.py --port COMx --allow-pdi-read` (read-only PDI check) and `powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx` (dry-run by default; `-Execute` runs the read-only ATmega64A preflight on a spare target only).

## Unsupported features and hardware notes

- **debugWIRE engine scope and notes:** implemented at family level on both frontends as XPROG mode `4` using the dedicated single-wire open-drain dW/RESET pin (shield IDC06 RESET logical 41, bare D2/PE4 logical 39). It speaks 8N1 open-drain serial (drive low or release input, never drive high; no internal pull-up), auto-bauds from the target's `0x55` response to a BREAK at target clock/128, reads the signature/ID (`0xF3`), CPU registers r0–r31, SRAM, flash via LPM/SPM and EEPROM via instruction sequences, and supports flash page erase/program/read and byte-wise EEPROM read/write. The host must supply the per-part register addresses and page size (`FLPAGESIZE`, `DW_DWDR_ADDR`, `DW_SPMCSR_ADDR`, `DW_EEPROM_REGS`, `DW_SPM_PC`); flash is limited to the 16-bit Z flash byte space (≤64 KiB) and page sizes ≤256 bytes. debugWIRE itself is a hardware programming protocol restriction: it cannot directly program fuses, lock bits or user signature (use `LEAVE`, then ISP/HVSP/HVPP; on the DWEN-programmed part `LEAVE` sends `0x06` which restores RESET/ISP until the next power cycle while DWEN stays programmed — clear DWEN via ISP and power-cycle to stay in normal mode), has no chip-erase command, and requires an external 10–20 kΩ pull-up on dW/RESET (capacitors/external reset must be removed) plus external target VCC; the engine is host-tested only and hardware bring-up is pending.
- **JTAG** (including XPROG JTAG mode) is not supported; the **XMEGA hardware-USART PDI fast path** is not implemented (PDI is software bit-bang, ~500 kHz nominal).
- **UPDI engine scope and notes:** implemented at family level for SIB NVM versions 0 and 2–6 (flash, EEPROM, user row, fuses/lockbits, direct DATA/SIB reads, chip/page/EEPROM/user-row erase and software chip-erase-to-enter unlock). There is no NVMCTRL CRC (`XPRG_CMD_CRC` returns FAILED), no APP/BOOT section erase, and no 12 V HV-UPDI activation (`XPRG_PARAM_12V_UPDI_ACTIVATION=1` returns `XPRG_ERR_ILLEGAL_PARAM`; never apply 12 V to the XPROG DATA pin; a fuse-disabled UPDI part needs an external HV-UPDI programmer). UPDI is host-tested only so far; hardware bring-up is pending.
- **STK600-specific board features** (socket/routing-card selection, relay/voltage rails, programmable target VCC levels) are not implemented; the shield uses its fixed 5 V target supply and the bare frontend uses external supplies only.
- **AT89/MCS-51** names appear in the legacy signature table for identification only; there is no AT89 programming engine or package profile (avrdude's `89S51`/`89S52` entries are MCS-51, not AVR).
- **Stock avrdude 8.3 cannot select XPROG over the serial `STK500_2` identity** (its XPROG path is tied to USB STK600/AVRISP-MKII/JTAGICE-MKII programmer types); this applies to TPI, PDI, UPDI and debugWIRE. Stock avrdude also has no serial STK500v2 debugWIRE programmer type (its debugWIRE support is via USB JTAGICE3/Dragon), so debugWIRE requires the documented XPROG vendor extension and a custom/generic STK500v2/XPROG client. Use [`tools/xprog_pdi_smoke.py`](tools/xprog_pdi_smoke.py) or the documented invocations in [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) for TPI/PDI verification; UPDI and debugWIRE hardware checks need a custom STK500v2/XPROG host client (the host simulator and tests cover the protocols; no dedicated read-only UPDI/debugWIRE helper is included yet).
- **Hardware differences, not missing protocol support:** the stock shield has a built-in ZIF40 socket, 4053 HV routing, switched VCC, HV fault sense and OLED/keys UI. The bare Mega 2560 exposes the same protocol engines on direct-wire headers; the user adds the passive package adapters, the external RESET driver and external target/12 V supplies shown in the wiring schematics. XMEGA PDI on bare requires an external 3.3 V target supply and a level-safe adapter because Mega 2560 I/O is 5 V. Every supported family, source-verified protocol mode, package profile and exclusion (with primary-source citations) is in [`docs/supported-ics.md`](docs/supported-ics.md).

> **Project status and safety:** all automated verification is host-side only. **No real-chip hardware validation has been performed yet** — hardware bring-up is pending. Use spare/sacrificial targets only, never original or production chips, and stop immediately on an unexpected signature, overcurrent, heating, smoke or repeated timeout. Follow the bench setup, stop rules and sign-off record in [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).

## Documentation

| Document | Contents |
|---|---|
| [`docs/supported-ics.md`](docs/supported-ics.md) | Supported ICs, signatures, package profiles and not-supported list |
| [`docs/protocol-reference.md`](docs/protocol-reference.md) | Detailed STK500v2/XPROG protocol, command and behavior reference |
| [`FRONTENDS.md`](FRONTENDS.md) | Frontend selection, capabilities, wiring, reset sequencing and avrdude usage |
| [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) | Bare Mega 2560 direct-wire wiring for HVPP, ISP, XPROG and HVSP |
| [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) | Bare fixture RESET driver schematic, BOM, netlist and checks |
| [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) | Shield XPROG adapter and TPI/PDI level/power safety |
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
