# ATmegaProg (maintained fork)

**Arduino Mega 2560 universal AVR programmer — STK500v2/STK600 XPROG, avrdude-compatible.**

A maintained fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg)
(upstream v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`),
distributed under **GPL-3.0** ([`LICENSE`](LICENSE)). It keeps the stock
Mega 2560 shield firmware and adds a bare direct-wire frontend, full protocol
coverage (ISP, HVPP, HVSP, XPROG/TPI, XPROG/PDI-XMEGA), a portable HAL with
host-side tests, and hardened STK500v2 protocol handling. Third-party
attribution is in [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md); the
historical upstream README is in
[`docs/upstream-README.md`](docs/upstream-README.md).

## What it does

ATmegaProg turns an Arduino Mega 2560 into a serial AVR programmer that speaks
the Atmel STK500v2 / STK600 XPROG protocols over USB serial (115200 baud). It
is designed for avrdude (and other STK500v2/XPROG hosts) and drives targets
through one of two compile-time hardware frontends:

- **`shield`** — the stock ATmegaProg Mega 2560 add-on board: ZIF40 socket,
  4053 high-voltage routing, 12 V generator, IDC06 ISP header, OLED/keys/LEDs,
  target VCC switching, HV fault sense and package auto-detection.
- **`bare_atmega64a`** — a bare Mega 2560 with direct-wire headers and no
  shield: direct-wire HVPP (ATmega64A fixture with external RESET driver),
  ISP header, XPROG header (TPI/PDI) and HVSP headers. **Target VCC is always
  supplied externally; the Mega never drives target VCC on the bare frontend.**

The two frontends share one portable core: STK500v2 transport/parser,
hardened command handlers with length/field validation and bounded polling,
package/device tables, and protocol engines (ISP, HVPP control-stack engine,
HVSP, TPI, PDI/XMEGA NVM).

## Supported protocols and targets

For the complete per-device list, signatures, package profiles, caveats and
not-supported entries see **[`docs/supported-ics.md`](docs/supported-ics.md)**.
Summary:

| Protocol / interface | Target families | `shield` | `bare_atmega64a` | Notes / limitations |
|---|---|---|---|---|
| **ISP** (STK500v2 `0x10`–`0x1D`) | Classic tinyAVR/megaAVR with ISP pins | Yes — ZIF40 bit-bang (package profiles) + IDC06 hardware SPI, switched VCC | Yes — hardware-SPI header **D50–D53** (MISO, MOSI, SCK, RESET) + external VCC | Generic engine; host supplies device memory/page parameters. Extended flash address (`0x4D`), software-SPI limp mode and 166.7 kHz nominal clock. |
| **HVPP** (STK500v2 `0x20`–`0x2D`) | Classic AVR with an HVPP package profile: ATtiny2313/4313, ATtiny26/261/461/861, ATmega48/88/168/328, ATmega16/32/8535, ATmega162/8515; **ATmega64A** on the bare fixture | Yes — ZIF40 profiles 1, 2, 3, 6, 7; 4053 HV routing; 12 V switch; VCC switching; `VPP_CSENSE` fault sense | Yes — fixed **ATmega64A** fixture profile 10 on **D22–D40** with external RESET driver (D39 12 V high-side, D40 low-side sink); external VCC | 32-byte control stack (built-in default or `CMD_SET_CONTROL_STACK`), page-mode flash/EEPROM, fuses, lock bits, signature, OSCCAL, chip erase, bounded RDY polling. Shield has no 64-pin ZIF profile for ATmega64A. |
| **HVSP** (STK500v2 `0x30`–`0x3C`, STK600 aliases `0x3D`/`0x3E`) | 8/14-pin tinyAVRs: ATtiny25/45/85/13 (shield profile 5) and ATtiny24/44/84 (shield profile 4) | Yes — ZIF40 profiles 4 and 5 with 4053 HV routing | Yes — direct headers for **ATtiny25/45/85** (bare profile **12**, default) and **ATtiny24/44/84** (bare profile **13** via `-DATMEGAPROG_BARE_HVSP_PACKAGE=13`), using D44–D49/A8 + `HVPP_Reset` driver; external VCC | Page/word/byte modes and bounded SDO polling. ATtiny15's special SCI mode is not implemented; old 8-pin table entries are legacy/unverified — see [`docs/supported-ics.md`](docs/supported-ics.md). |
| **TPI via XPROG** (`CMD_XPROG_SETMODE` `0x51`, `CMD_XPROG` `0x50`) | Reduced-core tinyAVR: ATtiny4, 5, 9, 10, 20, 40, 102, 104 | Yes — XPROG adapter (logical pins 1 VCC / 2 CLK / 3 DATA / 4 RESET / 40 GND; 5 V VCC acceptable for TPI) | Yes — XPROG header **D41 = CLK, D42 = DATA, D43 = TPI RESET** + external VCC | Bit-bang ~333 kbit/s nominal; enter/leave, chip/section erase, word write/read ≤256 B (write length must be even), NVM polling; no CRC; `SET_PARAM` can relocate NVMCMD/NVMCSR. |
| **PDI / XMEGA via XPROG** (`0x50`/`0x51`) | XMEGA devices with PDI (XMEGA A/B/C/D/E family level; generic engine, no per-device table) | Yes — XPROG adapter pins 2 (CLK), 3 (DATA), 40 (GND); **pin 1 stays high-Z, never drives XMEGA VCC** | Yes — XPROG header D41–D43 + **external 3.3 V** XMEGA VCC + level-safe adapter | Software bit-bang PDI ~500 kHz nominal, no hardware-USART fast path. Generic NVM engine: app/boot flash, EEPROM, fuses, lock bits, user signature, factory-calibration read, erase modes and CRC. Host supplies `NVMBASE`/`EEPPAGESIZE` via `XPROG_SET_PARAM`. Mega I/O is 5 V — use series resistors/level shifting. |
| **UPDI / JTAG / debugWIRE** | — | No | No | Not implemented (no UPDI engine; JTAG mode rejected; debugWIRE unsupported). |

**How to read "supported":**

- **Package profiles** are the pin-level ZIF40/bare-fixture maps in
  `src/targets/package_db.cpp`. A device entry with profile `0` in
  `src/targets/device_db.cpp` is only a signature/name entry and has no ZIF or
  HV profile.
- **Generic headers** (shield IDC06, bare ISP, shield/bare XPROG) are
  device-agnostic protocol interfaces: the host (avrdude or custom STK500v2
  client) supplies memory layout, page size and timing parameters.
- **PDI/XMEGA** is family-level: any XMEGA with PDI and a compatible NVM
  controller, configured on the host; there is no per-device firmware table.
- **Host compatibility:** STK500v2/avrdude for ISP/HVPP/HVSP; XPROG commands
  for TPI and PDI/XMEGA. Exact avrdude invocations (including XPROG/TPI/PDI
  programmer selection, which can depend on the avrdude version) are in
  [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).

**Not supported:** UPDI (tinyAVR 0/1/2-series, megaAVR 0-series, AVR-Dx),
JTAG, debugWIRE, the XMEGA hardware-USART PDI fast path, AT89/MCS-51
programming, and target-VCC generation from the Mega on the bare frontend.

## Frontends

### `shield` (default)

Stock ATmegaProg Mega 2560 shield: ZIF40 (8–40 pin DIP with package-size
auto-detection), 4053 high-voltage routing to ZIF pins 1, 4, 9, 10, 31, IDC06
ISP header, switched target VCC, `VPP_CSENSE` HV fault sense, 100 kHz
clock-out, OLED/keys/status LEDs, and XPROG adapter support for TPI and
PDI/XMEGA. Full protocol set: ISP, HVPP, HVSP (+ STK600 aliases), XPROG/TPI,
XPROG/PDI-XMEGA. See [`FRONTENDS.md`](FRONTENDS.md) and
[`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md).

### `bare_atmega64a` (direct-wire Mega 2560)

A bare Mega 2560 with direct-wire headers; no ZIF, 4053, OLED or UI, and no
target VCC generation. It supports all protocol families through direct-wire
headers:

| Interface | Mega 2560 pins | Target / profile | Wiring / power |
|---|---|---|---|
| HVPP ATmega64A fixture | DATA0–7 D22–D29, control D30–D37, XTAL1 D38, D39 12 V enable, D40 reset-low sink | ATmega64A, fixed profile 10 | External target VCC (GPP CH2 5 V) + 12 V reset rail (GPP CH1); external RESET driver required |
| ISP direct header | D50–D53 (MISO, MOSI, SCK, RESET) | Generic classic 5 V AVRs with ISP | External target VCC |
| HVSP direct headers | D44–D49 / A8 + `HVPP_Reset` driver | ATtiny25/45/85 (profile 12, default) or ATtiny24/44/84 (profile 13, `-DATMEGAPROG_BARE_HVSP_PACKAGE=13`) | External target VCC; uses the HVPP reset driver |
| XPROG header | D41 = CLK, D42 = DATA, D43 = TPI RESET | TPI tinyAVRs; XMEGA PDI | External target VCC; XMEGA requires external 3.3 V and a level-safe adapter |

Resources: [`FRONTENDS.md`](FRONTENDS.md),
[`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md)
(direct-wire interface details, added with the bare all-protocols frontend),
[`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md)
(standalone D39/D40 RESET-driver schematic, BOM and checks; also
[SVG](docs/hardware/bare_reset_driver.svg) / [PNG](docs/hardware/bare_reset_driver.png) /
[PDF](docs/hardware/bare_reset_driver.pdf)), and
[`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) (TPI/PDI
wiring, level shifting and safety).

## Build and test

PlatformIO (Arduino framework, Mega 2560, 115200 baud):

```powershell
pio run -e shield            # stock shield + XPROG adapter (U8g2 UI)
pio run -e bare_atmega64a    # bare Mega 2560 direct-wire frontend
```

Outputs are `.pio/build/<env>/firmware.hex` and `firmware.elf`. The bare
HVSP profile defaults to 12 (ATtiny25/45/85). To select profile 13
(ATtiny24/44/84) add the compile flag to the `bare_atmega64a` environment
(or a custom environment), for example in `platformio.ini`:

```ini
[env:bare_atmega64a]
build_flags =
    -DATMEGAPROG_FRONTEND=2
    -DATMEGAPROG_BARE_HVSP_PACKAGE=13
```

Host-side test suite (offline; requires MinGW `g++`, GNU `make`, Python 3
stdlib; PlatformIO for the size gate):

```powershell
.\test\run_host_tests.ps1          # C++ unit tests (bare+shield), simulator/Python, tools tests, size/symbol gate
.\test\run_host_tests.ps1 -NoBuild # reuse existing firmware.elf files
.\test\run_host_tests.ps1 -SkipSize
```

The wrapper builds host test binaries and the firmware simulator from the
same portable core sources with a fake HAL and fake targets, runs Python
STK500v2 integration/golden-vector tests, safe serial-smoke tool tests, and
verifies both PlatformIO builds against flash/RAM and symbol-isolation gates.
See [`test/README.md`](test/README.md) and
[`docs/test-plan.md`](docs/test-plan.md) for layers, manual commands and
coverage.

Safe hardware helpers (no programming commands):

```powershell
python tools\serial_smoke.py --self-test          # in-memory pseudo firmware, no hardware
python tools\serial_smoke.py --port COMx --baud 115200   # read-only protocol smoke
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx          # dry-run
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Execute  # spare ATmega64A only
```

## Documentation

| Document | Contents |
|---|---|
| [`docs/supported-ics.md`](docs/supported-ics.md) | **Authoritative supported-IC / package-profile / protocol matrix**, per-device signatures, caveats and not-supported list. |
| [`FRONTENDS.md`](FRONTENDS.md) | Frontend selection, capabilities, wiring, reset sequencing, avrdude usage. |
| [`docs/architecture.md`](docs/architecture.md) | Source layout, HAL boundary, frontends, protocol/target engines, test architecture, size budgets. |
| [`docs/test-plan.md`](docs/test-plan.md) | Test layers, current results, coverage map, how to run checks. |
| [`docs/fake-target-spec.md`](docs/fake-target-spec.md) | Signal-level fake HVPP/ISP/HVSP/TPI/PDI target models and event trace. |
| [`test/README.md`](test/README.md) | Host harness layout, manual build/run commands, C++/Python tests. |
| [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) | Manual hardware bring-up plan, stop rules, avrdude preflight and smoke order. |
| [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) | Bare Mega 2560 direct-wire wiring for HVPP, ISP, XPROG, HVSP. |
| [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) | Bare fixture RESET driver schematic/BOM/netlist (D39 12 V + D40 sink). |
| [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md) | Shield XPROG adapter wiring for TPI and PDI/XMEGA, level/power caveats. |
| [`docs/upstream-README.md`](docs/upstream-README.md) | Historical upstream ATmegaProg README (credits, background, upstream list). |
| [`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) | Attribution and license notices (upstream ATmegaProg, ScratchMonkey BSD-2, LUFA MIT, avrdude reference). |
| [`README_SK.md`](README_SK.md) | Upstream Slovak README (historical). |

## Verification status and safety

> **No real-chip hardware validation has been performed yet.**
> All automated verification is host-side: C++ unit tests against a fake HAL
> and bit-level fake targets, a firmware simulator driven over pipes, Python
> STK500v2/golden-vector tests, serial-smoke tool tests, and firmware
> size/symbol gates. "Supported" in the tables means implemented in firmware
> and covered by host tests where applicable, not validated on silicon.

Before connecting hardware, read
[`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).

- **Spare/sacrifice targets only.** Never connect an original, production or
  irreplaceable chip or any board with unknown wiring. Stop at the first
  unexpected signature, overcurrent, heating, smoke or repeated timeout.
- **High voltage (12 V) on RESET** in HVPP/HVSP and bare reset driver; verify
  the reset driver, rails and non-overlap (D39/D40) with a scope before
  inserting a target. Use current-limited bench supplies.
- **External target VCC on the bare frontend** (and **external 3.3 V** for
  XMEGA PDI on either frontend). Never let the Mega or shield 5 V VCC pin
  feed an XMEGA. Use level-safe wiring on the 5 V Mega I/O for 3.3 V targets.
- Bare boot/idle state: 12 V off, RESET-low sink on (D39 = 0, D40 = 1).
  Shield boot state: HV off (`HVxP_ON_12V` = HIGH). Power down before
  rewiring.

## Repository layout

```
src/
  ATmegaProg.ino         Arduino setup()/loop() shim
  config.h, V2commands.h frontend selection/constants, protocol constants
  app/                   app loop, shield UI state machine, version
  hal/                   portable HAL (time, ports, pins, serial, SPI, clock, UI)
  programmer/            Session state/defaults
  protocol/              STK500v2 frame, hardened parser, dispatcher, command handlers
  targets/               device/package tables, ISP, HVPP, HVSP, TPI, PDI/XMEGA engines
  frontends/             frontend_shield (ZIF40/4053/IDC06/XPROG) and frontend_bare (direct wire)
test/                    host C++ unit tests, simulator, Python client/golden tests, fake targets
tools/                   check_size.py, serial_smoke.py, avrdude_preflight.ps1
docs/                    supported-ics, architecture, test-plan, fake-target spec, hardware/*
images/                  upstream board/schematic images
FRONTENDS.md, README.md, README_SK.md, THIRD_PARTY_NOTICES.md, LICENSE, platformio.ini
```

## License and credits

This fork is distributed under the **GNU General Public License v3.0**
([`LICENSE`](LICENSE), unchanged from upstream). It is derived from
[rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (upstream v1.1.0 /
Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`); original copyright
and credits belong to the upstream authors and contributors.

Additional credits and license notices are in
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md):

- **ScratchMonkey 2.0** (Matthias Neeracher, BSD-2-Clause) — protocol/behavior
  reference for TPI, HVPP control stack, ISP bit-bang/limp mode and STK600
  command parity; independent implementations in this fork.
- **LUFA AVRISP-MKII** (Dean Camera, MIT) — XPROG/TPI/PDI/XMEGA protocol
  reference; independent implementations.
- **avrdude** (GPL-2.0) — host behavior/payload reference only; not bundled
  or linked.
- **U8g2** — Arduino display library dependency of the shield build (fetched
  by PlatformIO, not vendored).

The historical upstream README text (features, 4053 example, upstream device
list, donations) is preserved in
[`docs/upstream-README.md`](docs/upstream-README.md).
