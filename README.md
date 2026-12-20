# ATmegaProg (maintained fork)

**Turn an Arduino Mega 2560 into a universal AVR programmer — STK500v2 / STK600 XPROG, avrdude-compatible.**

ATmegaProg is a serial AVR programmer for classic AVR tiny/mega microcontrollers, reduced-core tinyAVRs and XMEGA devices, speaking the Atmel STK500v2 and STK600 XPROG protocols over USB serial at 115200 baud (STK500v2/XPROG serial link at 115200; UPDI bit-bang ~100 kbaud nominal, auto-baud via SYNCH). It is designed for avrdude and other STK500v2/XPROG hosts and works with either the stock ATmegaProg Mega 2560 shield or a bare Mega 2560 wired directly to the target. This repository is a maintained fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (upstream v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`), distributed under the same **GNU GPL v3.0** ([`LICENSE`](LICENSE), unchanged).

## What it can do

| Target family | Interfaces | How it is programmed |
|---|---|---|
| Classic AVR tiny/mega (8–40 pin DIP profiles) | **ISP**, **HVPP**, **HVSP** (incl. STK600 enter/leave aliases `0x3D`/`0x3E`) | Shield ZIF40/IDC06 or bare direct-wire headers; HVPP restores chips with disabled reset/ISP fuses |
| Reduced-core tinyAVR (ATtiny4/5/9/10/20/40/102/104) | **TPI** via XPROG (`0x50`/`0x51`) | Shield XPROG adapter or bare XPROG header |
| XMEGA with PDI | **PDI/XMEGA NVM** via XPROG (`0x50`/`0x51`) | Shield XPROG adapter or bare XPROG header; external 3.3 V target supply and level-safe adapter required |
| tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related UPDI devices | **UPDI** via XPROG (`0x50`/`0x51`) | Shield XPROG adapter (DATA pin 3 only) or bare XPROG header (DATA D42 only); external target VCC (5 V or 3.3 V per part, never Mega-driven); use a level-safe adapter for 3.3 V-only parts. **Host-tested only — hardware bring-up pending** |

The firmware also implements the usual STK500v2 general commands (`SIGN_ON`, `GET/SET_PARAMETER`, `LOAD_ADDRESS`, `SET_CONTROL_STACK`), flash/EEPROM/fuse/lock/signature/OSCCAL operations, erase, CRC (XMEGA) and bounded ready/busy polling. The complete per-device list, package profiles and caveats are in [`docs/supported-ics.md`](docs/supported-ics.md); the full command and behavior reference is in [`docs/protocol-reference.md`](docs/protocol-reference.md).

## Hardware options

- **`shield`** — the stock ATmegaProg Mega 2560 add-on board: ZIF40 socket for 8–40 pin DIP packages with package detection, 4053 high-voltage routing, 12 V switch, IDC06 ISP header, switched target VCC, HV fault sense, 100 kHz clock output, OLED/keys/LEDs and XPROG adapter support. All protocols are available: ISP, HVPP, HVSP and XPROG/TPI/PDI/UPDI. See [`FRONTENDS.md`](FRONTENDS.md), [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) and [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).
- **`bare_atmega64a`** — a bare Mega 2560 with direct-wire headers and no ZIF, 4053 or OLED/UI. All protocols are available through direct wiring: HVPP for the ATmega64A fixture on D22–D40 with an external RESET driver, ISP on D50–D53 (hardware SPI MISO/MOSI/SCK/RESET), XPROG TPI/PDI on D41–D43 (CLK/DATA/TPI RESET) and UPDI on D42 (DATA) only, plus HVSP on D44–D49/A8 (ATtiny25/45/85 profile 12 by default, or ATtiny24/44/84 profile 13 with `-DATMEGAPROG_BARE_HVSP_PACKAGE=13`). **Target VCC is always supplied externally and is never driven by the Mega**: provide external/bench power supplies for target VDD (+5 V for classic AVR/TPI/many UPDI parts, +3.3 V for XMEGA and 3.3 V-class UPDI parts) and a +12 V reset-driver rail, with common ground. UPDI drives only the open-drain DATA line and never drives target VCC; add an external pull-up to target VDD and level shifting for 3.3 V targets. See [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md), [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) and [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md).

## What this fork adds over upstream

- **Two compile-time frontends** sharing one portable core: the stock shield and the bare Mega 2560 direct-wire all-protocol frontend (selected with `-DATMEGAPROG_FRONTEND=1|2`), with capability flags and pin/reset/HV hooks.
- **Complete protocol coverage on both frontends**: ISP, HVPP, HVSP (+ STK600 aliases), XPROG/TPI, XPROG/PDI-XMEGA and XPROG/UPDI, replacing the upstream ISP/HVPP/HVSP shield-only base.
- **Hardened STK500v2 implementation**: 275-byte request limit, safe zero-length and bad-checksum handling, 100 ms inter-byte timeout, header resynchronisation, validation before pin activity, bounded polling with exact timeout semantics and programming-mode gating.
- **Maintainable, testable architecture**: modular `src/` layout (`app`, `hal`, `programmer`, `protocol`, `targets`, `frontends`), one static `Session` state object, PORTABLE HAL that also compiles on the host, fake bit-level targets, a host firmware simulator, Python STK500v2 integration/golden-vector tests and a firmware size/symbol gate. See [`docs/architecture.md`](docs/architecture.md) and [`docs/test-plan.md`](docs/test-plan.md).
- **Hardware documentation and tooling**: standalone RESET-driver schematic/BOM, bare all-protocol wiring guide, XPROG adapter safety notes, a bring-up checklist with stop rules, and read-only serial smoke/preflight helpers (`tools/serial_smoke.py`, `tools/xprog_pdi_smoke.py`, `tools/avrdude_preflight.ps1`).
- **Clean attribution**: upstream ATmegaProg, ScratchMonkey (BSD-2-Clause), LUFA AVRISP-MKII (MIT) and avrdude (GPL-2.0, reference only) are documented in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md); the historical upstream README is preserved in [`docs/upstream-README.md`](docs/upstream-README.md).

## Quick start

1. **Pick a frontend and wire it safely.** Use the shield as-is, or wire the bare Mega 2560 according to [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) (including the external RESET driver in [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) and an external/bench target supply plus +12 V reset rail). For XMEGA/PDI, use external 3.3 V target VCC and a level-safe adapter as described in [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md). For UPDI, power the target externally (5 V or 3.3 V as appropriate), wire the target UPDI pin to XPROG DATA (shield logical pin 3 / bare D42) with an external pull-up, use a level-safe adapter for 3.3 V parts, and leave CLK/RESET unconnected; the Mega never drives target VCC and no 12 V HV-UPDI pulse is generated.
2. **Build and flash the firmware** with PlatformIO (Arduino framework, Mega 2560, 115200 baud):

```powershell
pio run -e shield                                        # stock shield + XPROG adapter + OLED UI
pio run -e bare_atmega64a                                # bare Mega 2560 direct-wire all-protocol frontend
pio run -e shield -t upload --upload-port COMx           # flash firmware to the Mega 2560
pio run -e bare_atmega64a -t upload --upload-port COMx
```

The bare HVSP profile defaults to 12 (ATtiny25/45/85); for ATtiny24/44/84 add `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` to the `bare_atmega64a` `build_flags` in `platformio.ini`.

3. **Run the host test suite** (offline; requires MinGW `g++`, GNU `make`, Python 3 stdlib, and PlatformIO for the size gate):

```powershell
.\test\run_host_tests.ps1
```

This builds and runs the C++ host tests for both frontends, the simulator/Python protocol and golden-vector tests, the safe-tool tests and the firmware size/symbol gate. Manual commands and test layers are in [`test/README.md`](test/README.md) and [`docs/test-plan.md`](docs/test-plan.md).

4. **Program a target with avrdude.** Use programmer type `stk500v2` for ISP, `stk500pp` for HVPP and `stk500hvsp` for HVSP on port `COMx` at 115200 baud (examples below assume a wired, externally powered target):

```powershell
avrdude -c stk500v2   -p m328p -P COMx -b 115200 -U flash:w:app.hex:i   # classic AVR over ISP
avrdude -c stk500pp   -p m64a  -P COMx -b 115200 -U signature:r:-:h     # ATmega64A HVPP (bare fixture)
avrdude -c stk500hvsp -p t85   -P COMx -b 115200 -U flash:v:app.hex:i   # 8-pin tiny over HVSP
```

Before connecting real hardware, read [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) for the exact safe preflight commands, expected ATmega64A values, read-only smoke steps and XPROG/TPI/PDI/UPDI flow. The safe helpers are `python tools\serial_smoke.py --port COMx` (read-only protocol smoke), `python tools\xprog_pdi_smoke.py --port COMx --allow-pdi-read` (read-only PDI check) and `powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx` (dry-run by default; `-Execute` runs the read-only ATmega64A preflight on a spare target only).

## Not supported and limitations

- **JTAG** (including XPROG JTAG mode) and **debugWIRE** are not supported; the **XMEGA hardware-USART PDI fast path** is not implemented (PDI is software bit-bang, ~500 kHz nominal).
- **UPDI limitations:** hardware validation is still pending (host-side fake-target/simulator tests only). The engine supports SIB NVM types 0, 2, 3, 4, 5 and 6 (flash, EEPROM, user row, fuses/lockbits, direct DATA and SIB reads), chip/page/EEPROM/userrow erase and software chip-erase-to-enter unlock via the `NVMErase` key. Locked parts return `XPRG_ERR_LOCKED` without that option; UPDI has no NVMCTRL CRC command (`XPRG_CMD_CRC` returns `XPRG_ERR_FAILED`); **12 V HV UPDI activation is not available** (`XPRG_PARAM_12V_UPDI_ACTIVATION=1` returns `XPRG_ERR_ILLEGAL_PARAM`; never apply 12 V to the XPROG DATA pin). Fuse-disabled UPDI needs an external HV-UPDI programmer. UPDI data is single-wire open-drain (~100 kbaud nominal, 8E2) with external target VCC and external pull-up; 3.3 V-class parts require level-safe wiring because Mega I/O is 5 V.
- **STK600-specific board features** (socket/routing-card selection, relay/voltage rails, programmable target VCC levels) are not implemented; the shield uses its fixed 5 V target supply and the bare frontend uses external supplies only.
- The bare frontend has no ZIF/4053/OLED/UI and no HV current-sense feedback, and its HVPP support is fixed to the ATmega64A fixture profile 10; DIP20/28/40 HVPP parts need the shield frontend. XMEGA with PDI requires external 3.3 V target VCC and a level-safe adapter because Mega 2560 I/O is 5 V.
- **Stock avrdude 8.3 cannot select XPROG over the serial `STK500_2` identity** (its XPROG path is tied to USB STK600/AVRISP-MKII/JTAGICE-MKII programmer types); the same limitation applies to UPDI over this firmware. Use [`tools/xprog_pdi_smoke.py`](tools/xprog_pdi_smoke.py) or the documented invocations in [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) for TPI/PDI verification, and a custom STK500v2/XPROG host client (or the host simulator/tests) for UPDI until a read-only UPDI helper is added.
- Some legacy table entries are unverified or need special handling (for example ATtiny15's non-standard HVSP SCI mode); see [`docs/supported-ics.md`](docs/supported-ics.md) for the authoritative list and exclusions.

> **Project status and safety:** all automated verification is host-side only. **No real-chip hardware validation has been performed yet** — hardware bring-up is pending. Use spare/sacrificial targets only, never original or production chips, and stop immediately on an unexpected signature, overcurrent, heating, smoke or repeated timeout. Follow the bench setup, stop rules and sign-off record in [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).

## Documentation

| Document | Contents |
|---|---|
| [`docs/supported-ics.md`](docs/supported-ics.md) | Supported ICs, signatures, package profiles and not-supported list |
| [`docs/protocol-reference.md`](docs/protocol-reference.md) | Detailed STK500v2/XPROG protocol, command and behavior reference |
| [`FRONTENDS.md`](FRONTENDS.md) | Frontend selection, capabilities, wiring, reset sequencing and avrdude usage |
| [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) | Bare Mega 2560 direct-wire wiring for HVPP, ISP, XPROG and HVSP |
| [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) | Bare fixture RESET driver schematic, BOM, netlist and checks |
| [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) | Shield XPROG adapter and TPI/PDI/UPDI level/power safety |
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
