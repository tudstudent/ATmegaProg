# Pluggable frontends (Mega 2560 shield / bare ATmega64A fixture)

Fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (GPL-3.0, upstream
v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`) with two
compile-time pin/hardware frontends in `src/frontends/` sharing the same
portable STK500v2 core, HAL and programming engines. See
[`docs/architecture.md`](docs/architecture.md) for the module layout and
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for attribution.

**Status:** all automated verification is host-side (unit tests, fake
targets, simulator, size/symbol gate). No hardware bring-up has been performed
yet; the manual validation plan is
[`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).

## Frontends

Selected in `src/config.h` or via `-DATMEGAPROG_FRONTEND=<n>`:

| Value | Macro | Target hardware |
|---|---|---|
| `1` | `ATMEGAPROG_FRONTEND_SHIELD` | Stock ATmegaProg Mega 2560 shield: ZIF40, 4053 HV switch, IDC06 ISP, OLED/keys/LEDs. Default; upstream behaviour. |
| `2` | `ATMEGAPROG_FRONTEND_BARE_MEGA2560` | Bare Mega 2560 direct-wired ATmega64A HVPP fixture (Phase B/C rig). No ZIF, no 4053, no OLED. |

| Capability | Shield | Bare ATmega64A fixture |
|---|---|---|
| ISP (ZIF40 bit-bang and IDC06 hardware SPI) | yes | compiled out |
| HVPP | yes | yes |
| HVSP (+ STK600 aliases 0x3D/0x3E) | yes | compiled out |
| XPROG/TPI (reduced-core tinyAVR) | yes, via XPROG adapter | compiled out |
| XPROG/PDI (XMEGA NVM) | yes, via XPROG adapter | compiled out |
| UI / OLED / keys / LEDs | yes | no UI (no-op stubs) |
| Target VCC switching / HV fault sense / clock-out | yes | no (target VDD from external bench supply) |

Not supported on either frontend: UPDI, JTAG, debugWIRE, and the XMEGA PDI
hardware-USART fast path (PDI is software bit-bang). On the bare frontend the
shield-only command families are rejected with `STATUS_CMD_FAILED` (and
`STKError = cmd`) without pin activity.

### Build and test

```sh
# stock shield variant
pio run -e shield

# bare Mega 2560 + ATmega64A Phase B/C fixture
pio run -e bare_atmega64a
```

Outputs are in `.pio/build/<env>/firmware.hex` / `firmware.elf`.

```powershell
# full host suite: C++ + Python sim/golden + tools tests + size/symbol gate
.\test\run_host_tests.ps1
```

See [`test/README.md`](test/README.md) and [`docs/test-plan.md`](docs/test-plan.md)
for the host harness and test layers.

### Shield XPROG adapter (TPI and PDI/XMEGA)

The shield frontend supports TPI and PDI/XMEGA through the logical ZIF40 XPROG
adapter described in
[`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md)
(VCC=1, CLK=2, DATA=3, RESET=4, GND=40). TPI tinyAVRs accept the shield 5 V
VCC; **XMEGA VCC is external 3.3 V and must never be driven by the shield** —
PDI keeps logical pin 1 high-Z, and PDI_CLK/PDI_DATA need series
resistors/level shifting as described in that document. The bare ATmega64A
fixture has no adapter pins and keeps XPROG compiled out.

## Bare fixture wiring (`bare_atmega64a`)

Logical signal mapping (Mega 2560):

| Signal | Mega pin | AVR port |
|---|---|---|
| DATA0..DATA7 | D22..D29 | PA0..PA7 |
| PAGEL | D36 | PC1 |
| XA1 | D35 | PC2 |
| XA0 | D34 | PC3 |
| BS1 | D33 | PC4 |
| BS2 | D37 | PC0 |
| OE | D31 | PC6 |
| WR | D32 | PC5 |
| RDY/BSY | D30 | PC7 (input) |
| XTAL1 (clock out) | D38 | PD7 |
| RESET 12 V switch enable | D39 | PG2, active HIGH (Q3/Q4 2SA1943 high-side) |
| RESET-low sink enable | D40 | PG1, active HIGH (low-side NPN/NFET on HVPP_Reset) |

Target VDD is **not** driven by the Mega in this frontend: the GPP-4323 CH2
5 V rail supplies it (controlled from the host script), and `VCC` writes are
no-ops. GND is common.

### Reset sequencing

The bare frontend requires a low-side sink on `HVPP_Reset` in addition to the
active-high 12 V switch:

- hold RESET low: D39 = 0, D40 = 1
- apply 12 V: D40 = 0, 2 µs dead time, D39 = 1
- remove 12 V/hold reset low: D39 = 0, 2 µs, D40 = 1

The standalone fixture schematic (D39 high-side switch + D40 low-side sink,
BOM, netlist and bring-up checks) is in
[`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md)
([SVG](docs/hardware/bare_reset_driver.svg) /
[PNG](docs/hardware/bare_reset_driver.png) /
[PDF](docs/hardware/bare_reset_driver.pdf)). It is part of this repository and
does not depend on any other rig schematics.

This matches the ATmega64A HVPP entry sequence added to the shared engine:
VCC present -> RESET low -> >= 6 XTAL1 pulses with Prog_enable = 0000 ->
apply 12 V.

The bare frontend supports **HVPP only** (target fixture = ATmega64A, package
profile index 10 in `src/targets/package_db.cpp`). ISP/HVSP/XPROG enter
commands return `STATUS_CMD_FAILED`. No 12 V current-sense (`VPP_CSENSE`)
feedback exists on the bare fixture; `frontendHvFault()` returns false.

## Host test / avrdude usage

`avrdude` talks to the bare fixture through the `stk500pp` programmer type.
Use the read-only preflight wrapper (dry-run by default, prints the exact
command and warnings; `-Execute` runs it on a **spare target only**):

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Execute
```

Equivalent command:

```sh
# read-only preflight (signature + fuses + lock bits)
avrdude -c stk500pp -p m64a -P COMx -b 115200 -v \
  -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
```

- Supply target VDD from GPP CH2 at 5.00 V before starting avrdude; the bare
  frontend does not switch target VCC.
- GPP CH1 provides the 12 V rail for the external reset driver.
- Expected values on the spare ATmega64A: signature `1e9602`, hfuse `97`,
  lock `FC`.
- Never connect the original chip; follow
  [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).
- Do not expect ISP or HVSP commands to work on the bare frontend.

Before avrdude, run the safe protocol-only smoke suite (no programming, entry,
erase or fuse commands are ever sent):

```powershell
python tools\serial_smoke.py --port COMx --baud 115200
python tools\serial_smoke.py --self-test   # in-memory pseudo firmware, no hardware
```

## Repository layout

- `LICENSE` - GPL-3.0 from upstream (unchanged)
- `README.md` - fork overview + upstream README
- `README_SK.md` - upstream Slovak README
- `THIRD_PARTY_NOTICES.md` - upstream fork notice, ScratchMonkey BSD-2,
  LUFA MIT, avrdude GPL-2.0 reference-only
- `src/` - portable core under `app/`, `hal/`, `programmer/`, `protocol/`,
  `targets/`, `frontends/`; `config.h`, `V2commands.h`; `ATmegaProg.ino`
- `docs/architecture.md`, `docs/test-plan.md`, `docs/fake-target-spec.md`
- `docs/hardware/xprog_adapter.md` - XPROG adapter wiring/safety
- `docs/hardware/bare_reset_driver.*` - standalone bare-fixture RESET driver
  schematic (D39 12 V high-side + D40 low-side sink; md/svg/png/pdf)
- `docs/hardware/bringup_checklist.md` - manual hardware validation plan
- `test/` - host C++ tests, simulator, Python client/integration/golden vector
  tests, fake targets; see [`test/README.md`](test/README.md)
- `tools/` - `check_size.py`, `serial_smoke.py`, `test_serial_smoke.py`,
  `avrdude_preflight.ps1`
