# ATmegaProg (maintained fork)

**Turn an Arduino Mega 2560 into a universal AVR programmer — STK500v2 / STK600 XPROG, avrdude-compatible.**

ATmegaProg is a serial AVR programmer for classic AVR tiny/mega microcontrollers, reduced-core tinyAVRs and XMEGA devices, speaking the Atmel STK500v2 and STK600 XPROG protocols over USB serial at 115200 baud. It is designed for avrdude and other STK500v2/XPROG hosts and works with either the stock ATmegaProg Mega 2560 shield or a bare Mega 2560 wired directly to the target. This repository is a maintained fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (upstream v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`), distributed under the same **GNU GPL v3.0** ([`LICENSE`](LICENSE), unchanged).

## What it can do

| Target family | Interfaces | How it is programmed |
|---|---|---|
| Classic AVR tiny/mega/AT90 | **ISP**, **HVPP**, **HVSP** (incl. STK600 enter/leave aliases `0x3D`/`0x3E`), **JTAG** via XPROG mode `1` (variant `1`) | Shield ZIF40/IDC06 or bare direct-wire headers with passive adapters; HVPP restores chips with disabled reset/ISP fuses; HVSP includes the ATtiny15L 16-pulse SCI clock mode; JTAG uses the direct-wire JTAG header (shield ZIF pins 5–8/40, bare D4–D7) and exposes flash/EEPROM/fuse/lock/signature/OSCCAL read-write over `CMD_XPROG` |
| Reduced-core tinyAVR (ATtiny4/5/9/10/20/40/102/104) | **TPI** via XPROG (`0x50`/`0x51`) | Shield XPROG adapter or bare XPROG header |
| XMEGA with PDI | **PDI/XMEGA NVM** via XPROG (`0x50`/`0x51`) | Shield XPROG adapter or bare XPROG header (software bit-bang); optional hardware-USART3 PDI fast path via `XPRG_PARAM_PDI_USART` on D14/D15 plus XCK3 (see XPROG adapter doc); external 3.3 V target supply and level-safe adapter required |
| XMEGA and classic AVR with JTAG | **JTAG** via XPROG (`0x50`/`0x51`, mode `1`) | Shield JTAG header ZIF pins 5-8/40 or bare D4-D7; external target VCC; level-safe adapter for 3.3 V XMEGA; XMEGA is default variant `2` (PDICOM), classic AVR sets vendor `XPRG_PARAM_JTAG_VARIANT=1` and page size |
| UPDI (tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related parts) | **UPDI** via XPROG (`0x50`/`0x51`, mode `3`) | Shield XPROG adapter DATA pin 3 or bare D42 only; single-wire open-drain with external target VCC and external DATA pull-up; 3.3 V-class parts need level-safe wiring |
| Classic AVR with debugWIRE (DWEN fuse programmed, lock bits clear) | **debugWIRE** via XPROG (`0x50`/`0x51`, mode `4`) | Single-wire open-drain RESET/dW pin (shield IDC06 RESET logical 41, bare D2/PE4 logical 39) with external 10–20 kΩ pull-up to target VDD and external target VCC; BREAK/0x55 auto-baud at target clock/128, signature/ID, registers, SRAM, flash page programming/readback and EEPROM read/write; must be left with `LEAVE` (`0x06`) before ISP/fuse access |

The firmware also implements the usual STK500v2 general commands (`SIGN_ON`, `GET/SET_PARAMETER`, `LOAD_ADDRESS`, `SET_CONTROL_STACK`), flash/EEPROM/fuse/lock/signature/OSCCAL operations, erase, CRC (XMEGA) and bounded ready/busy polling. The complete per-device list, package profiles and caveats are in [`docs/supported-ics.md`](docs/supported-ics.md); the full command and behavior reference is in [`docs/protocol-reference.md`](docs/protocol-reference.md).

## Hardware options

- **`shield`** — the stock ATmegaProg Mega 2560 add-on board: ZIF40 socket for 8–40 pin DIP packages with package detection, 4053 high-voltage routing, 12 V switch, IDC06 ISP header, switched target VCC, HV fault sense, 100 kHz clock output, OLED/keys/LEDs and XPROG adapter support. All protocols are available: ISP, HVPP, HVSP and XPROG/TPI/PDI/UPDI/JTAG/debugWIRE. JTAG uses a passive header on logical ZIF pins 5-8 (TCK/TMS/TDI/TDO) and 40 (GND), with target VCC input-only/external; debugWIRE uses the IDC06 RESET line (logical pin 41) as single-wire open-drain dW with an external 10-20 kΩ pull-up to target VDD. See [`FRONTENDS.md`](FRONTENDS.md), [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) and [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).
- **`bare_atmega64a`** — a bare Mega 2560 with direct-wire headers (the environment name is kept for compatibility; it is not tied to one target). All protocols are available through the direct headers plus user-supplied passive adapters and the external RESET driver: HVPP uses a target-independent fixed-signal fixture on D22–D40 (DATA0–7, PAGEL, XA1, XA0, BS1, BS2, OE, WR, RDY, XTAL1) for **any HVPP-capable AVR**, with the target package wired to those signals through a passive adapter and the host supplying the part-specific control stack; ISP uses D50–D53 (hardware SPI MISO/MOSI/SCK/RESET); XPROG TPI/PDI uses D41–D43 (CLK/DATA/TPI RESET) and UPDI uses DATA D42 only; and HVSP uses D44–D49/A8 plus the `HVPP_Reset` driver, with profile 12 as the default 8-pin direct-header wiring preset and profile 13 as the 14-pin preset selected by `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` (any HVSP part can be wired to the chosen preset through an adapter). The optional hardware-USART3 PDI fast path uses D14 (TXD3), D15 (RXD3) with two 220 Ω resistors to PDI_DATA and XCK3 (ATmega2560 TQFP pin 65) to PDI_CLK. DIP20/28/40 adapter tables and the direct-header wiring are in [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md). **Target VCC is always supplied externally and is never driven by the Mega**: provide external/bench power supplies for target VDD (+5 V for classic AVR/TPI and many UPDI parts, +3.3 V for XMEGA and 3.3 V-class UPDI parts) and a +12 V reset-driver rail, with common ground. UPDI needs an external DATA pull-up to target VDD; PDI and UPDI on 3.3 V parts need level-safe wiring because the Mega 2560 I/O is 5 V; see [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) and [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md) (debugWIRE wiring is in `docs/hardware/xprog_adapter.md` and `docs/hardware/bare_all_protocols_wiring.md`).

**Hardware differences, not missing protocol support:** the stock shield has a built-in ZIF40 socket, 4053 HV routing, switched VCC, HV fault sense and OLED/keys UI. The bare Mega 2560 exposes the same protocol engines on direct-wire headers; the user adds the passive package adapters, the external RESET driver and external target/12 V supplies shown in the wiring schematics. STK600 board-management facilities (socket/routing-card selection, relay rails, programmable VCC) belong to the STK600 hardware and are not emulated; the STK500v2/XPROG compatibility parameter stubs are documented in [`docs/protocol-reference.md`](docs/protocol-reference.md). Every supported family, source-verified protocol mode and package profile (with primary-source citations) is in [`docs/supported-ics.md`](docs/supported-ics.md).


## What this fork adds over upstream

- **Two compile-time frontends** sharing one portable core: the stock shield and the bare Mega 2560 direct-wire all-protocol frontend (selected with `-DATMEGAPROG_FRONTEND=1|2`), with capability flags and pin/reset/HV hooks.
- **Complete protocol coverage on both frontends**: ISP, HVPP, HVSP (+ STK600 aliases), XPROG/TPI, XPROG/PDI-XMEGA, XPROG/UPDI, XPROG/JTAG (classic AVR and XMEGA) and XPROG/debugWIRE, replacing the upstream ISP/HVPP/HVSP shield-only base.
- **Hardened STK500v2 implementation**: 275-byte request limit, safe zero-length and bad-checksum handling, 100 ms inter-byte timeout, header resynchronisation, validation before pin activity, bounded polling with exact timeout semantics and programming-mode gating.
- **Maintainable, testable architecture**: modular `src/` layout (`app`, `hal`, `programmer`, `protocol`, `targets`, `frontends`), one static `Session` state object, PORTABLE HAL that also compiles on the host, fake bit-level targets, a host firmware simulator, Python STK500v2 integration/golden-vector tests and a firmware size/symbol gate. See [`docs/architecture.md`](docs/architecture.md) and [`docs/test-plan.md`](docs/test-plan.md).
- **Hardware documentation and tooling**: per-protocol wiring schematics for every protocol (editable SVG + PNG/PDF), standalone RESET-driver schematic/BOM, bare all-protocol wiring guide, XPROG adapter safety notes, a bring-up checklist with stop rules, and read-only serial smoke/preflight helpers (`tools/serial_smoke.py`, `tools/xprog_pdi_smoke.py`, `tools/avrdude_preflight.ps1`).
- **Clean attribution**: upstream ATmegaProg, ScratchMonkey (BSD-2-Clause), LUFA AVRISP-MKII (MIT) and avrdude (GPL-2.0, reference only) are documented in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md); the historical upstream README is preserved in [`docs/upstream-README.md`](docs/upstream-README.md).

## Quick start

1. **Pick a frontend and wire it safely.** Use the shield as-is, or wire the bare Mega 2560 according to [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) (including the external RESET driver in [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) and an external/bench target supply plus +12 V reset rail). Per-protocol wiring diagrams (SVG/PNG/PDF) are indexed in [`docs/hardware/schematics/README.md`](docs/hardware/schematics/README.md). For XMEGA/PDI, use external 3.3 V target VCC and a level-safe adapter as described in [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md).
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

For **JTAG**, select `CMD_XPROG_SETMODE` mode `1` and drive the JTAG header with a STK500v2/XPROG host client: XMEGA is the default XPROG JTAG target (`XPRG_PARAM_JTAG_VARIANT=2`), while classic AVR JTAG hosts set `XPRG_PARAM_JTAG_VARIANT=1` (and `XPRG_PARAM_JTAG_PAGESIZE` when the flash page is not 256 bytes). Both families use the standard XPROG `ENTER`/`LEAVE`/`ERASE`/`READ_MEM`/`WRITE_MEM`/`CRC`/`SET_PARAM` commands; XMEGA needs `NVMBASE`/`EEPPAGESIZE`, classic AVR uses the documented memory-type/address map in [`docs/protocol-reference.md`](docs/protocol-reference.md). Wiring and 3.3 V/5 V level-safety rules are in [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md). The host simulator and tests cover the complete JTAG protocol; hardware bring-up is pending.

Before connecting real hardware, read [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) for the exact safe preflight commands, example target values, read-only smoke steps and XPROG/TPI/PDI flow. The safe helpers are `python tools\serial_smoke.py --port COMx` (read-only protocol smoke), `python tools\xprog_pdi_smoke.py --port COMx --allow-pdi-read` (read-only PDI check) and `powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx` (dry-run by default; `-Execute` runs the read-only ATmega64A preflight on a spare target only).

## Stock avrdude host note

- **Stock avrdude 8.3 cannot select XPROG over the serial `STK500_2` identity** (its XPROG path is tied to USB STK600/AVRISP-MKII/JTAGICE-MKII programmer types); this applies to TPI, PDI, UPDI, JTAG and debugWIRE. Use [`tools/xprog_pdi_smoke.py`](tools/xprog_pdi_smoke.py) or the documented invocations in [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) for TPI/PDI verification; UPDI, JTAG and debugWIRE hardware checks need a custom STK500v2/XPROG host client (the host simulator and tests cover the protocols; no dedicated read-only UPDI/JTAG/debugWIRE helper is included yet).

## True limitations and shortcuts

The full build implements the protocols above, but these are the real shortcuts and remaining gaps rather than hardware differences or host-tool issues:

- **PDI fast path is speed-capped and pin-constrained.** The optional ATmega2560 USART3 fast path is fixed at **2 MHz**, with no runtime speed parameter; XMEGA/AVR PDI hardware supports higher clock rates (Atmel-ICE supports up to 7.5 MHz), and USART3 can go higher at 16 MHz, so 2 MHz is a conservative implementation choice, not the full PDI speed range. It also needs a wire to XCK3 (ATmega2560 TQFP-100 pin 65), which is not on the Arduino Mega headers. The default bit-bang PDI path is fixed at ~500 kHz. The PDI command engine itself is complete (`ENTER`/`LEAVE`/`ERASE`/`READ_MEM`/`WRITE_MEM`/`CRC`/`SET_PARAM`); the USART fast path was verified only with byte-level host tests and needs real-chip timing verification.
- **UPDI is fixed at ~100 kbaud** (10 us bit time, no runtime baud selection) and has real protocol/hardware scope limits: NVMCTRL has no CRC command and no APP/BOOT/CONFIG section erase in hardware; **12 V HV-UPDI activation is not implemented** (`XPRG_PARAM_12V_UPDI_ACTIVATION=1` is rejected), so fuse-disabled UPDI parts need a separate external HV-UPDI programmer and an external HV pulse adapter is not provided. The UPDI command engine is family-level and requires the host to supply page sizes/NVM base and device addresses.
- **JTAG is fixed at ~250 kHz TCK** (2 us half period) with no speed selection or multi-device chain support. Classic AVR JTAG implements the ATmega128-style virtual `PROG_PAGELOAD`/`PROG_PAGEREAD` page registers; classic parts using the newer 8-bit Flash Data Byte Register page sequence (for example ATmega16U4/32U4-class) are not handled by that page engine and need ISP. XMEGA JTAG has no per-device table (host supplies `NVMBASE`/`EEPPAGESIZE`).
- **debugWIRE is programming-only and partly derived.** It implements ENTER/LEAVE, signature/ID, CPU registers, SRAM, flash and EEPROM programming, but no debugger functions (run/step/breakpoints/GDB), no fuse/lock/user-signature/chip-erase commands (debugWIRE itself has none; leave with `0x06` then use ISP/HVSP/HVPP), flash access only in the 16-bit Z space (<=64 KiB), full page-aligned flash writes only (2..256 bytes), EEPROM byte-at-a-time with fixed 5 ms delays, and fixed 5 ms SPM delays. The host must supply per-part `DW_DWDR_ADDR`/`DW_SPMCSR_ADDR`/`DW_EEPROM_REGS`/`DW_SPM_PC` and page size; 8N1 framing and some C2/DWDR details are derived from avrdude's generated LUT plus the datasheet (documented in `docs/protocol-reference.md`), not a complete public wire specification. It is also programming-only and host-tested only.
- **Some STK500v2 timing fields are stored but not acted on.** HVPP `progModeDelay` and `toggleVtg`, HVSP `stabDelay`/`cmdexeDelay`/`toggleVtg`, and `PARAM_DISCHARGEDELAY` (TPI/PDI) are parsed/stored only; PDI uses a fixed 32-bit guard time. The firmware uses conservative fixed delays instead. This is acceptable for parts whose minima are below those fixed delays, but it is not full parameter-level timing compliance for every possible target.
- **TPI is bit-banged only** (~333 kbit/s nominal) with no hardware-USART fast path. **HVPP** uses a built-in default control stack unless the host uploads a part-specific `pp_controlstack`; without it some parts may not enter programming.
- **Three general STK500v2 commands are not implemented:** `CMD_SET_DEVICE_PARAMETERS` (`0x04`), `CMD_OSCCAL` (`0x05`) and `CMD_FIRMWARE_UPGRADE` (`0x07`) return `STATUS_CMD_UNKNOWN`.
- **Family-level protocols rely on host parameters.** PDI/XMEGA, UPDI, XMEGA JTAG and debugWIRE have no per-device tables; the host supplies memory maps, page sizes, `NVMBASE`, I/O register addresses and SPM PC, as appropriate. This is intentional XPROG design, but incorrect host parameters can fail at runtime.
- **No real-chip hardware validation has been done yet.** All protocol behavior is verified against host fakes, golden vectors, simulator tests and size/symbol gates only. Electrical timing, level shifters, pull-ups, 12 V sequencing and the PDI USART fast path still need bench validation.
- **Hardware/tooling constraints (not firmware shortcuts):** external target VCC always on bare, external 3.3 V + level-safe wiring for XMEGA/3.3 V parts, external pull-up for UPDI/debugWIRE, user-supplied passive HVPP/HVSP adapters and reset driver, STK600 board-management facilities not emulated, and stock avrdude cannot select XPROG over serial `STK500_2`.

> **Project status and safety:** all automated verification is host-side only. **No real-chip hardware validation has been performed yet** — hardware bring-up is pending. Use spare/sacrificial targets only, never original or production chips, and stop immediately on an unexpected signature, overcurrent, heating, smoke or repeated timeout. Follow the bench setup, stop rules and sign-off record in [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).

## Documentation

| Document | Contents |
|---|---|
| [`docs/supported-ics.md`](docs/supported-ics.md) | Supported ICs, signatures, package profiles and not-supported list |
| [`docs/protocol-reference.md`](docs/protocol-reference.md) | Detailed STK500v2/XPROG protocol, command and behavior reference |
| [`FRONTENDS.md`](FRONTENDS.md) | Frontend selection, capabilities, wiring, reset sequencing and avrdude usage |
| [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) | Bare Mega 2560 direct-wire wiring for HVPP, ISP, XPROG and HVSP |
| [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) | Bare fixture RESET driver schematic, BOM, netlist and checks |
| [`docs/hardware/schematics/README.md`](docs/hardware/schematics/README.md) | Per-protocol wiring schematics (SVG/PNG/PDF) for ISP, HVPP, HVSP, TPI, PDI, PDI USART fast path, UPDI, JTAG and debugWIRE |
| [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) | Shield XPROG adapter and TPI/PDI/UPDI level/power safety |
| [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md) | JTAG header pin maps, classic AVR/XMEGA wiring, 3.3 V level safety and host mode distinction |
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
