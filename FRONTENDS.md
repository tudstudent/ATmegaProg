# Pluggable frontends (Mega 2560 shield / bare ATmega64A fixture)

Fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (GPL-3.0, upstream
v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`) with two
compile-time pin/hardware frontends sharing the same STK500v2/HVPP engine.

## Frontends

Selected in `src/config.h` or via `-DATMEGAPROG_FRONTEND=<n>`:

| Value | Macro | Target hardware |
|---|---|---|
| `1` | `ATMEGAPROG_FRONTEND_SHIELD` | Stock ATmegaProg Mega 2560 shield: ZIF40, 4053 HV switch, OLED/keys/LEDs. Default; upstream behaviour. |
| `2` | `ATMEGAPROG_FRONTEND_BARE_MEGA2560` | Bare Mega 2560 direct-wired ATmega64A HVPP fixture (Phase B/C rig). No ZIF, no 4053, no OLED. |

### Build

```sh
# stock shield variant
pio run -e shield

# bare Mega 2560 + ATmega64A Phase B/C fixture
pio run -e bare_atmega64a
```

Outputs are in `.pio/build/<env>/firmware.hex` / `firmware.elf`.

The shield frontend also supports XPROG/TPI and XPROG/PDI/XMEGA through the
logical ZIF40 XPROG adapter described in
[`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md); the bare
ATmega64A fixture has no adapter pins and keeps XPROG compiled out.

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
profile index 10 in `src/avr_setup.h`). ISP/HVSP enter commands return
`STATUS_CMD_FAILED`. No 12 V current-sense (`VPP_CSENSE`) feedback exists on
the bare fixture; `frontendHvFault()` returns false.

## Host test / avrdude usage

`avrdude` talks to the bare fixture through the `stk500pp` programmer type:

```sh
# read-only preflight (signature + fuses + lock bits)
avrdude -c stk500pp -p m64a -P COMx -b 115200 -v \
  -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
```

- Supply target VDD from GPP CH2 at 5.00 V before starting avrdude; the bare
  frontend does not switch target VCC.
- GPP CH1 provides the 12 V rail for the external reset switch (Q3/Q4).
- Do not expect ISP or HVSP commands to work on the bare frontend.

## Upstream files

- `LICENSE` - GPL-3.0 from upstream
- `UPSTREAM_README.md` - upstream README
- `src/` - fork of `rocob/ATmegaProg` `src/`

New/modified files:

- `src/config.h`, `src/frontend.h`, `src/frontend_shield.h`, `src/frontend_bare.h`
- `src/zif_io.h` (shared bit-bang SPI only; shield ZIF mapping moved to `frontend_shield.h`)
- `src/avr_setup.h` (added fixture profile index 10; removed shield-only `HV_apply`)
- `src/stk500v2.h` (frontend HV/reset hooks, ATmega64A XTAL entry pulses, bare guards)
- `src/ATmegaProg.ino` (conditional shield UI vs minimal bare loop; frontend init)
- `docs/hardware/bare_reset_driver.*` (standalone bare-fixture RESET driver schematic: D39 12 V high-side + D40 low-side sink)
