# Bare Mega 2560 all-protocol direct-wire wiring and circuits

**Status: reference design — the ATmega64A ISP wiring (2026-12-25) and the
generic HVPP fixture incl. the optional D3/PE5 Q5/Q4 VCC switch and
alternate-entry path (bench-validated on an ATmega64A example, 2026-12-31) are
bench-validated; other target wiring circuits are not yet bench-validated.**
One bare Mega 2560 R3 has been bench-tested for the custom-bridge fixed 1
Mbaud STK500v2 link and 115200 bootloader upload, restored-stock 115200
link/upload, and full ATmega64A ISP validation (stock COM7, 115200, 64 KiB
flash + 2 KiB EEPROM program/verify/raw readback exact, D13 ~8 MHz clock, ISP
data on PE0 pin 2/PE1 pin 3; evidence:
[`atmega64a_isp_validation.md`](atmega64a_isp_validation.md)). The generic
HVPP alternate-entry path passed Q2.3/Q2.4/Q2.5-HVPP/Q2.10 on both stock
115200 and custom 1 Mbaud profiles (example part: ATmega64A); evidence:
[`atmega64a_hvpp_validation.md`](atmega64a_hvpp_validation.md). See
[`bringup_checklist.md`](bringup_checklist.md) Current bench status. This
document defines and logs the circuits for using the **bare Mega
2560** (`bare_mega2560` frontend) without the stock ZIF/4053 shield to
validate **every protocol engine on real chips**. Build it as
`bare_mega2560_stock` for stock 16U2 firmware (115200) or
`bare_mega2560_custom` for the custom 1 Mbaud full-duplex 16U2 bridge
(fixed 1,000,000 8N1, host line coding ignored, 1 Mbaud non-whitelisted so
it stays in probe mode; use `--baud 1000000` in normal host tools).
Bootloader uploads always stay 115200 + DTR; 2 Mbaud is unsupported; see
[`../../FRONTENDS.md`](../../FRONTENDS.md) for the stock-vs-custom table.

- Any HVPP-capable spare target (e.g. ATmega64A, ATmega328P, ATtiny2313): HVPP via the fixed-signal D22-D40 fixture + reset driver (passive adapter tables in section 1.1)
- ATmega644 (5 V): ISP via direct D50-D53 header
- XMEGA128 (3.3 V): PDI via direct D41/D42 XPROG header + level-safe adapter
- ATtiny25/45/85 or ATtiny24/44/84 (5 V): HVSP via direct D44-D49/A8 header +
  the existing reset-driver output (`HVPP_Reset`)
- Optional ATtiny4/5/9/10/20/40/102/104 (5 V): TPI via the same XPROG header
  D41/D42/D43
- Optional UPDI parts (tinyAVR 0/1/2, megaAVR 0, AVR-Dx, etc.): UPDI via the
  same XPROG header **D42 DATA only** with external target VCC (5 V or 3.3 V
  per part; level-safe adapter for 3.3 V parts) and an external DATA pull-up
- Optional JTAG targets: classic AVR JTAG (5 V) or XMEGA JTAG (3.3 V) via
  the direct **D4 TCK, D5 TMS, D6 TDI, D7 TDO** header with external target
  VCC, a **mandatory 10 kΩ pull-up from TDO to target VDD**, and a level-safe
  adapter for XMEGA (section 3a and [`jtag_adapter.md`](jtag_adapter.md))
- Optional classic AVR with debugWIRE (DWEN fuse programmed, lock bits clear):
  debugWIRE via the dedicated **D2/PE4** direct-wire pin (logical 39) with
  external target VCC and an external 10–20 kΩ pull-up from RESET/dW to target
  VDD (no RESET capacitor or external reset source)
- Optional target-VCC load switch on free pin **D3/PE5** for HVPP/HVSP
  `toggleVtg` (`-DATMEGAPROG_BARE_VCC_SWITCH=1`, section 1.2): gates the
  external target VDD supply, Mega never drives target VCC directly
- Optional programmable AVR068/STK500 clock output on **D13/PB7** (logical
  47, Timer1 OC1C hardware toggle, section 1.3): AVR068 `PARAM_OSC_PSCALE`/
  `PARAM_OSC_CMATCH` control a hardware square wave for user wiring to target
  XTAL1/CLKI (separate from HVPP fixture XTAL1 on D38/PD7; level-safe adapter
  for 3.3 V targets)

All safety rules in
[`bringup_checklist.md`](bringup_checklist.md) apply. Use **spare targets
only**; never connect the original/production chip. Target VCC is **always
from an external target VDD supply** (the Mega never drives target VCC on this
frontend; logical VCC pin 19 is a no-op). The D39/D40 reset driver is
documented separately in
[`bare_reset_driver.md`](bare_reset_driver.md) (SVG/PNG/PDF alongside).
Per-protocol wiring diagrams (SVG/PNG/PDF) for ISP, HVPP, HVSP, TPI, PDI,
PDI USART fast path, UPDI, JTAG and debugWIRE are indexed in
[`schematics/README.md`](schematics/README.md).

## 1. Mega 2560 full pin allocation

The HVPP fixed-signal pins (D22-D40) are listed below. Extended pins are mapped in
`src/frontends/frontend_bare.h`; all extended pins are placed in safe
input/low state by `frontendInit()` and `frontendDisconnect()`.

| Mega pin | AVR port | Logical ID | Signal | Used by | Notes / external circuit |
|---:|---|---:|---|---|---|
| D22..D29 | PA0..PA7 | 1..8 | DATA0..DATA7 | HVPP | Fixed-signal HVPP fixture (any HVPP target via passive adapter) |
| D30 | PC7 | 16 | RDY/BSY | HVPP | Input only |
| D31 | PC6 | 14 | OE | HVPP | Fixed-signal HVPP fixture |
| D32 | PC5 | 15 | WR | HVPP | Fixed-signal HVPP fixture |
| D33 | PC4 | 12 | BS1 | HVPP | Fixed-signal HVPP fixture (unused for 20-pin profiles 2/3) |
| D34 | PC3 | 11 | XA0 | HVPP | Fixed-signal HVPP fixture |
| D35 | PC2 | 10 | XA1 | HVPP | Fixed-signal HVPP fixture |
| D36 | PC1 | 9 | PAGEL | HVPP | Fixed-signal HVPP fixture |
| D37 | PC0 | 13 | BS2 | HVPP | Fixed-signal HVPP fixture (unused for 20-pin profiles 2/3) |
| D38 | PD7 | 17 | XTAL1 (HVPP clock pulses) | HVPP | Fixed-signal HVPP fixture; PD7/T0 is an external clock input, NOT the programmable clock-out (use D13/PB7) |
| D39 | PG2 | — | RESET 12 V switch enable | Reset driver | Active HIGH: Q2 IRLZ44N drives Q1 IRF9540N/IRF4905 high-side P-MOSFET |
| D40 | PG1 | — | RESET-low sink enable | Reset driver | Active HIGH: Q3 IRLZ44N low-side N-MOSFET sink |
| D4 | PG5 | 41 | JTAG_TCK | JTAG | TCK output (classic AVR 5 V direct; XMEGA 3.3 V via level-safe adapter) |
| D5 | PE3 | 42 | JTAG_TMS | JTAG | TMS output |
| D6 | PH3 | 43 | JTAG_TDI | JTAG | TDI output |
| D7 | PH4 | 44 | JTAG_TDO | JTAG | TDO input; target drives via external wiring (high-Z on Mega) |
| D41 | PG0 | 21 | XPROG_CLK | TPI / PDI | TPICLK / PDI_CLK (level shift for XMEGA); unused by UPDI |
| D42 | PL7 | 22 | XPROG_DATA | TPI / PDI / UPDI | TPIDATA / PDI_DATA / UPDI_DATA half-duplex (UPDI single-wire open-drain) |
| D43 | PL6 | 23 | XPROG_RESET | TPI only | TPI target RESET; unused for PDI/UPDI |
| D2 | PE4 | 39 | DEBUGWIRE_DATA | debugWIRE | Dedicated single-wire open-drain dW/RESET; external 10–20 kΩ pull-up to target VDD, external target VCC; released input low at init/disconnect |
| D3 | PE5 | — | VCC_SWITCH_EN (optional) | HVPP/HVSP toggleVtg | Optional external high-side target-VDD load-switch control (build `-DATMEGAPROG_BARE_VCC_SWITCH=1`, see §1.2); default build leaves it untouched; not a logical protocol pin |
| D17 | PH0 | — | DISCHARGE_EN (`frontendDischarge`) | STK600 PARAM_DISCHARGEDELAY | Input/low at init (sink OFF); drives external NPN/MOSFET + 510 Ω TPI-reset pre-discharge shunt (discharge-only while RESET is released; §1.4 and `schematics/discharge_sink.svg`); not a logical protocol pin; same pin on shield |
| D44 | PL5 | 31 | HVSP_SCI | HVSP | Also TPI/PDI uses separate pins |
| D45 | PL4 | 32 | HVSP_SDI | HVSP | Profile 12: PEN0/SDI; profile 13: SDI |
| D46 | PL3 | 33 | HVSP_SII | HVSP | Profile 12: PEN1/SII; profile 13: SII |
| D47 | PL2 | 34 | HVSP_SDO | HVSP | Profile 12: PEN2/SDO; profile 13: SDO |
| D48 | PL1 | 35 | HVSP_PEN0 | HVSP profile 13 | Unused (input) on profile 12 |
| D49 | PL0 | 36 | HVSP_PEN1 | HVSP profile 13 | Unused (input) on profile 12 |
| A8 / D62 | PK0 | 37 | HVSP_PEN2 | HVSP profile 13 | Unused (input) on profile 12 |
| A9 / D63 | PK1 | 38 | HVSP_PEN3 | Reserved | Future/reserved, input |
| D50 | PB3 | 26 | ISP_MISO | ISP | Mega hardware SPI MISO |
| D51 | PB2 | 25 | ISP_MOSI | ISP | Mega hardware SPI MOSI |
| D52 | PB1 | 27 | ISP_SCK | ISP | Mega hardware SPI SCK |
| D53 | PB0 | 24 | ISP_RESET | ISP | Target RESET (active low) |
| D13 | PB7 | 47 | CLOCKOUT | STK500 oscillator | Timer1 OC1C hardware clock output (AVR068 `PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH`); wire to target XTAL1/CLKI; not D38/PD7; 3.3 V level-safe adapter for 3.3 V targets |
| GND | — | 20 | Common ground | all | Hardwired; logical GND 20 no-op |
| — | — | 19 | External target VCC | all | External target VDD supply; logical VCC 19 no-op |

`IDC06_PIN_RESET/MOSI/MISO/SCK` are logical IDs **24/25/26/27** on bare
(D53/PB0, D51/PB2, D50/PB3, D52/PB1). On shield the schematic-wired
IDC06 constants are SCK=41 (PB1/D52), MOSI=42 (PB2/D51), MISO=43 (PB3/D50)
and RESET=44 (PB4/D10 via 4053 U2 Z1 to J9 pin 5).

### Bench power and grounding

- **External target VDD supply**: set per target (5.00 V for classic AVR /
  TPI tiny / HVSP and many UPDI parts; **3.30 V for XMEGA and 3.3 V-class
  UPDI parts**), current limit start **0.10 A**. Common ground with Mega 2560
  and target.
- **External +12 V reset-driver supply**: +12.00 V, current limit start
  **0.10 A**; connect only to the all-MOSFET reset driver described in
  [`bare_reset_driver.md`](bare_reset_driver.md) (Q1 IRF9540N/IRF4905
  high-side P-MOSFET driven by Q2 IRLZ44N; Q3 IRLZ44N low-side sink). Never
  connect the +12 V supply to a Mega GPIO or directly to a target pin.
- Connect **only the target/fixture under test**; disconnect or leave
  unpowered the other fixture headers. The HVPP fixed-signal fixture and the
  HVSP header share the reset driver output (`HVPP_Reset`); select one with
  a jumper/selector or physically disconnect the other target.
- Keep a Bus Pirate v4 or logic analyzer available as an optional independent
  monitor/reference. Do not drive two masters (Bus Pirate and Mega) onto the
  same target ISP/TPI/PDI data/clock lines simultaneously.

### 1.1 HVPP fixed-signal fixture and passive adapter tables

The bare HVPP header is a **target-independent fixed-signal fixture**, not a
target-specific socket. Every HVPP-capable AVR uses the same Mega signals:

| Fixture signal | Logical ID | Mega pin | Direction at Mega | Notes |
|---|---:|---:|---|---|
| DATA0..DATA7 | 1..8 | D22..D29 (PA0..PA7) | I/O | Bidirectional data bus; target drives it when OE is low |
| PAGEL | 9 | D36 (PC1) | Output | Page load |
| XA1 | 10 | D35 (PC2) | Output | XTAL action select 1 |
| XA0 | 11 | D34 (PC3) | Output | XTAL action select 0 |
| BS1 | 12 | D33 (PC4) | Output | Byte select 1 (only for profiles with separate BS1) |
| BS2 | 13 | D37 (PC0) | Output | Byte select 2 (only for profiles with separate BS2) |
| OE | 14 | D31 (PC6) | Output | Output enable, active low |
| WR | 15 | D32 (PC5) | Output | Write pulse, active low |
| RDY/BSY | 16 | D30 (PC7) | Input | Target ready/busy (only input line) |
| XTAL1 | 17 | D38 (PD7) | Output | Clock pulses during address/data/command load and entry (HVPP fixture; not the programmable clock-out) |
| RESET | 18 | `HVPP_Reset` via D39/D40 driver | Reset driver only | 12 V HV/reset node; **never connect to a Mega GPIO** |
| VCC | 19 | external target VDD | External 5.00 V | Level = target; Mega never drives it |
| GND | 20 | common ground | Hardwired | Common with Mega, target and +12 V driver supply |

**Why D13 (ISP/JTAG clock) and D38 (HVPP XTAL1) are different pins:** for
ISP/JTAG, the host starts the AVR068/STK500 programmable clock on
**D13/PB7 = Timer1 OC1C hardware clock output** (`PARAM_OSC_PSCALE`/
`PARAM_OSC_CMATCH`, section 1.3) and the user wires D13 to target
XTAL1/CLKI (bench ~8 MHz for the spare ATmega64A). For HVPP, the fixed
fixture uses **D38/PD7 (logical XTAL1 17)** — PD7/T0 is an external
clock/counter input, not the OC1C output — and firmware pulses it directly
(`toggleXTAL`, setup/high/low/hold ≥1 µs phases; the host-supplied
`latchCycles` count is honored exactly, e.g. 6 for ATmega64A, 5 for ATmega8
family, plus address/data/command load timing). **Disconnect D13→XTAL1 and
D53/RESET before HVPP**; only D38 drives XTAL1 and only the D39/D40 reset
driver drives RESET pin 20.

**HVPP entry pin state, RDY and alternate-entry limitation (generic):**
- `kInit` control-stack pattern (default 0x00 = Prog_enable 0000) is applied
before VCC/HV and DATA0..7 are tri-stated while HV is applied, so an asserted
OE cannot contend with a target-driven data bus; after entry the stack
`kDone` low idle pattern is applied (default XA=11, BS=00, OE/WR high) and
DATA returns to output 0.
- RDY/BSY (D30/PC7) is always an input with no internal pull-up. When no
target is fitted or the target is not armed the pin can float; fit an
external **10 kΩ pulldown RDY→GND** (generic board recommendation) so an
absent/failed entry reliably reads low. Firmware never relies on a floating
RDY for success: a missing RDY times out the 50 ms wait and ENTER returns
`STATUS_CMD_FAILED` with safe cleanup (HV off, reset held low, bus released).
- **Alternate HVPP entry for RSTDISBL or External Crystal/RC fuses
  (DS8160 §31.6.1):** this is a generic fixture/fuse condition, not a
  chip-specific problem: any HVPP-capable AVR whose RESET pin is disabled by
  fuse (`RSTDISBL`) or whose clock fuses select External Crystal/RC so
  qualified XTAL1 entry pulses cannot be applied may not arm with normal
  XTAL1-pulse entry. The default bare fixture has permanent external target
  VCC (`drivesVcc=false`, `hasVccSwitch=false`) and cannot apply VCC and
  +12 V to RESET together. The generic host selector `PARAM_HVPP_ENTRY_ALT`
  (0x2B = 1) is rejected with `STATUS_CMD_FAILED` and no pin activity on this
  build. Workarounds: fit the optional D3/PE5 VCC load switch (§1.2,
  `-DATMEGAPROG_BARE_VCC_SWITCH=1`, active-high default; add
  `-DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1` for an active-low external
  switch) which enables the alternate sequence, or set the target
  `CKSEL=0000` (External Clock) via ISP/JTAG before using normal HVPP entry.
  Alternate entry enforces a generic minimum 10 ms VCC-off delay when the
  host supplies `powerOffDelay=0` (stock avrdude does not send vendor
  parameter `0x2B`; set it once via `CMD_SET_PARAMETER` after reboot), and
  honors `stabDelay` after the >=100 µs VCC/HV wait. The firmware has no
  chip-specific branch: any part/fuse combination uses the same generic
  capability/selector path.

The firmware always ENTERs HVPP using this fixed fixture routing (profile 10
logical placeholders) on bare, setting `currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE`
(10) so virtual routing/socket card IDs report the fixed fixture and no stale
HVSP profile 12/13 remains. The
host supplies the target part and its 32-byte HVPP control stack (avrdude
`stk500pp` sends the part-specific `pp_controlstack` via
`CMD_SET_CONTROL_STACK`; the firmware also has a built-in default stack).
The adapter is purely passive wiring: connect the target package pins listed
below to the fixture signals, add a 100 nF decoupling capacitor at target
VCC/GND, optional 100-330 ohm series resistors on DATA/control lines, and
connect the target RESET pin to the reset-driver output `HVPP_Reset` (never to
D39/D40 directly). Use one target at a time on the shared `HVPP_Reset` node.

> **20-pin shared control pins (profiles 2 and 3):** on ATtiny2313/4313 and
> ATtiny26/261/461/861 the target has one shared PAGEL/BS1 pin and one shared
> XA1/BS2 pin. Connect each shared target pin to the fixture PAGEL (D36) or
> XA1 (D35) signal only, exactly as below; **do not also connect D33 (BS1) or
> D37 (BS2)** to those shared pins. The host control stack handles the shared
> function in the protocol sequence.

#### Profile 1 - DIP28: ATmega48/88/168/328/8, ATtiny28/48/88, AT90S2333/4433, LGT8F clones

| Target DIP28 pin | Target signal | Connect to fixture |
|---:|---|---|
| 14, 15, 16, 17, 18, 19, 23, 24 | DATA0..DATA7 (PB0..PB5, PC0, PC1) | D22..D29 (logical 1..8) |
| 13 | PAGEL (PD7) | D36 (logical 9) |
| 12 | XA1 (PD6) | D35 (logical 10) |
| 11 | XA0 (PD5) | D34 (logical 11) |
| 6 | BS1 (PD4) | D33 (logical 12) |
| 25 | BS2 (PC2 on ATmega48/88/168/328; PA2 on ATtiny28, same physical pin) | D37 (logical 13) |
| 4 | OE (PD2) | D31 (logical 14) |
| 5 | WR (PD3) | D32 (logical 15) |
| 3 | RDY/BSY (PD1) | D30 (logical 16, input) |
| 9 | XTAL1 (PB6) | D38 (logical 17) |
| 1 | RESET (PC6) | `HVPP_Reset` (reset-driver node) |
| 7 | VCC | External 5.00 V target VDD |
| 20 | Second supply pin: AVCC on ATmega48/88/168/328/8; VCC on ATtiny28 | External 5.00 V target VDD |
| 8, 22 | GND | Common GND |

Notes: ATtiny28 is HVPP-only (it has no ISP); its profile-1 DIP28 HVPP pin
table applies. ATmega8 shares the same DIP28 position mapping.

#### Profile 2 - DIP20: ATtiny2313/4313, AT90S1200/2313

| Target DIP20 pin | Target signal | Connect to fixture |
|---:|---|---|
| 12, 13, 14, 15, 16, 17, 18, 19 | DATA0..DATA7 (PB0..PB7) | D22..D29 (logical 1..8) |
| 8 | PAGEL/BS1 shared (PD4) | D36 (logical 9) **only** (leave D33 unconnected) |
| 11 | XA1/BS2 shared (PD6) | D35 (logical 10) **only** (leave D37 unconnected) |
| 9 | XA0 (PD5) | D34 (logical 11) |
| 6 | OE (PD2) | D31 (logical 14) |
| 7 | WR (PD3) | D32 (logical 15) |
| 3 | RDY/BSY (PD1) | D30 (logical 16, input) |
| 5 | XTAL1 | D38 (logical 17) |
| 1 | RESET | `HVPP_Reset` (reset-driver node) |
| 20 | VCC | External 5.00 V target VDD |
| 10 | GND | Common GND |

#### Profile 3 - DIP20: ATtiny26/261/461/861

| Target DIP20 pin | Target signal | Connect to fixture |
|---:|---|---|
| 20, 19, 18, 17, 14, 13, 12, 11 | DATA0..DATA7 (PA0..PA7) | D22..D29 (logical 1..8) |
| 4 | PAGEL/BS1 shared (PB3) | D36 (logical 9) **only** (leave D33 unconnected) |
| 3 | XA1/BS2 shared (PB2) | D35 (logical 10) **only** (leave D37 unconnected) |
| 2 | XA0 (PB1) | D34 (logical 11) |
| 8 | OE (PB5) | D31 (logical 14) |
| 1 | WR (PB0) | D32 (logical 15) |
| 9 | RDY/BSY (PB6) | D30 (logical 16, input) |
| 7 | XTAL1 (PB4) | D38 (logical 17) |
| 10 | RESET (PB7) | `HVPP_Reset` (reset-driver node) |
| 5 | VCC | External 5.00 V target VDD |
| 15 | AVCC | External 5.00 V target VDD |
| 6, 16 | GND | Common GND |

#### Profile 6 - DIP40: ATmega16/32/8535, ATmega164/324/644/1284, AT90S4434/8535

| Target DIP40 pin | Target signal | Connect to fixture |
|---:|---|---|
| 1..8 | DATA0..DATA7 (PB0..PB7) | D22..D29 (logical 1..8) |
| 21 | PAGEL (PD7) | D36 (logical 9) |
| 20 | XA1 (PD6) | D35 (logical 10) |
| 19 | XA0 (PD5) | D34 (logical 11) |
| 18 | BS1 (PD4) | D33 (logical 12) |
| 40 | BS2 (PA0) | D37 (logical 13) |
| 16 | OE (PD2) | D31 (logical 14) |
| 17 | WR (PD3) | D32 (logical 15) |
| 15 | RDY/BSY (PD1) | D30 (logical 16, input) |
| 13 | XTAL1 | D38 (logical 17) |
| 9 | RESET | `HVPP_Reset` (reset-driver node) |
| 10 | VCC | External 5.00 V target VDD |
| 30 | AVCC | External 5.00 V target VDD |
| 11, 31 | GND | Common GND |

#### Profile 7 - DIP40: ATmega162/8515, AT90S4414/8515

| Target DIP40 pin | Target signal | Connect to fixture |
|---:|---|---|
| 1..8 | DATA0..DATA7 (PB0..PB7) | D22..D29 (logical 1..8) |
| 17 | PAGEL (PD7) | D36 (logical 9) |
| 16 | XA1 (PD6) | D35 (logical 10) |
| 15 | XA0 (PD5) | D34 (logical 11) |
| 14 | BS1 (PD4) | D33 (logical 12) |
| 39 | BS2 (PA0) | D37 (logical 13) |
| 12 | OE (PD2) | D31 (logical 14) |
| 13 | WR (PD3) | D32 (logical 15) |
| 11 | RDY/BSY (PD1) | D30 (logical 16, input) |
| 19 | XTAL1 | D38 (logical 17) |
| 9 | RESET | `HVPP_Reset` (reset-driver node) |
| 40 | VCC | External 5.00 V target VDD |
| 20 | GND | Common GND |

Connect all AVCC pins (if present on the specific part) to external 5.00 V
and add 100 nF decoupling near VCC/AVCC and GND.

#### ATmega64A/64 64-lead (TQFP/MLF) via external wiring

ATmega64A/64 is a 64-lead TQFP/MLF part with no DIP ZIF profile; wire it to
the same fixed fixture signals using the pinout in the ATmega64A datasheet
(DS8160, Figure 6-1 and Table 31-9):

| ATmega64A 64-lead pin | Target signal | Connect to fixture |
|---:|---|---|
| 10, 11, 12, 13, 14, 15, 16, 17 | DATA0..DATA7 (PB0..PB7) | D22..D29 (logical 1..8) |
| 32 | PAGEL (PD7) | D36 (logical 9) |
| 31 | XA1 (PD6) | D35 (logical 10) |
| 30 | XA0 (PD5) | D34 (logical 11) |
| 29 | BS1 (PD4) | D33 (logical 12) |
| 51 | BS2 (PA0) | D37 (logical 13) |
| 27 | OE (PD2) | D31 (logical 14) |
| 28 | WR (PD3) | D32 (logical 15) |
| 26 | RDY/BSY (PD1) | D30 (logical 16, input) |
| 24 | XTAL1 | D38 (logical 17) |
| 20 | RESET | `HVPP_Reset` (reset-driver node) |
| 21, 52 | VCC | External 5.00 V target VDD |
| 64 | AVCC | External 5.00 V target VDD |
| 22, 53, 63 | GND | Common GND |

Leave PEN (pin 1) and unused port pins unconnected for HVPP; place 100 nF
decoupling near the VCC/AVCC pins. The same pin-mapping method applies to
other HVPP-capable packages not listed above: connect each target package pin
to the corresponding fixture signal from the target datasheet and let the
host supply the part-specific control stack.

### 1.2 Optional bare target-VCC load switch (D3/PE5, `toggleVtg` support)

By default the bare fixture leaves target VCC permanently on from the external
target VDD supply (logical VCC 19 is a no-op placeholder). The AVR068
`toggleVtg` field in HVPP/HVSP ENTER can be supported on bare without
conflicting with any protocol pin by fitting an optional external high-side
load switch controlled by **D3 (PE5)**, a free Mega pin not used by HVPP, ISP,
XPROG, HVSP, JTAG or debugWIRE. Compile the bare firmware with
`-DATMEGAPROG_BARE_VCC_SWITCH=1` (PlatformIO `build_flags`: add
`-DATMEGAPROG_BARE_VCC_SWITCH=1` to `bare_mega2560_stock` /
`bare_mega2560_custom`); the default build keeps
`drivesVcc=false`, `hasVccSwitch=false` and leaves D3 untouched.

Reference circuit (all-MOSFET, active-high enable, external supply remains the
only target VDD source):

| Ref | Value / part | Connections / notes |
|---|---|---|
| Q5 | Logic-level N-MOSFET (2N7002, BSS138, IRLZ44N) | Gate ← D3 via R13 1 kΩ; R14 100 kΩ gate pull-down to GND; source → GND; drain → R16 |
| Q4 | Logic-level P-MOSFET (AO3401A, IRLML6402, IRF9540N/IRF4905; VDS ≥ target VDD, VGS ≥ 5 V) | Source → external target VDD (+5 V typical); gate ← R15 10 kΩ to source and ← R16 100 Ω from Q5 drain; drain → switched target VCC |
| R13 | 1 kΩ | D3 series gate resistor for Q5 |
| R14 | 100 kΩ | Q5 gate pull-down (keeps Q5/Q4 off when D3 is Hi-Z) |
| R15 | 10 kΩ | Q4 gate-source pull-up to external target VDD |
| R16 | 100 Ω | Series resistor between Q5 drain and Q4 gate (limits gate discharge current) |
| C1 | 100 nF ceramic | Close to the target VCC/AVCC and GND pins |

Behavior with the option enabled: `frontendInit()` drives D3/PE5 output HIGH so
the switch defaults **on** (transparent for ISP/TPI/PDI/UPDI/JTAG and for HVPP/
HVSP entries with `toggleVtg=0`). HVPP `CMD_ENTER_PROGMODE_PP` and HVSP
`CMD_ENTER_PROGMODE_HVSP` with `toggleVtg != 0` drive D3 low (target VCC off),
wait `powerOffDelay` ms when nonzero, then drive D3 high (target VCC on). With
this switch fitted (`hasVccSwitch=true`) HVPP `PARAM_HVPP_ENTRY_ALT=1` also
drives the DS8160 §31.6.1 alternate sequence (D3 low, then D3 high together
with the D39/D40 reset-driver +12 V transition and a ≥100 µs wait; the bare
reset driver keeps its 2 µs non-overlap dead time between D40 sink release
and D39 high). D3 low/input turns Q4 off; D3 high turns Q4 on through Q5; the
Mega never drives target VCC directly and the logical XPROG/TPI/PDI/UPDI/JTAG
VCC placeholder 19
stays a no-op, so 3.3 V protocols remain safe. External target VDD current
limit and 100 nF decoupling still apply. On the shield, the built-in ZIF
`VCC1`/`VCC2` switching (`drivesVcc=true`) is used instead and D3 is not part
of the shield pin map.

Control polarity: the reference Q5/Q4 circuit above is **active-high** (D3
HIGH = target VCC ON). An external active-low switch requires compiling with
`-DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1` as well; that macro only inverts
the D3/PE5 output polarity in `bareVccSwitchWrite()` (`frontendInit()` drives
LOW = ON, OFF = HIGH; no chip-specific behavior) and must not be used with the
active-high Q5/Q4 reference circuit above. Bench validation of the generic
alternate-entry path used an active-low switch with both flags set (example
part: ATmega64A; see [`atmega64a_hvpp_validation.md`](atmega64a_hvpp_validation.md)).

This optional circuit is documented here and in
[`schematics/bare_vcc_switch.svg`](schematics/bare_vcc_switch.svg) (PNG/PDF
alongside); the generic HVPP fixture diagram
[`schematics/hvpp_wiring.svg`](schematics/hvpp_wiring.svg) also shows the
D3/PE5 Q5/Q4 switch block and the ATmega64A 64-lead pin map.

### 1.3 Programmable clock output (D13/PB7, logical 47)

Both frontends provide the AVR068/STK500 programmable clock output on the
dedicated **D13/PB7** pin (logical ID 47). On the bare fixture this is a free
Mega pin not shared with ISP, HVPP, XPROG, HVSP, JTAG, debugWIRE or the VCC
switch. `frontendInit()`/`frontendDisconnect()` preserve an active clock
output on PB7.

- **Hardware:** PB7 alternate function OC1C (ATmega2560 DS 2549Q Table 13-6 /
  §13.3.2). Timer1 runs in CTC mode (`WGM13:12 = 01`, TOP = `OCR1A`) with
  non-PWM `COM1C1:0 = 01` (toggle OC1C on compare match) and `OCR1C = OCR1A`,
  producing a 50% duty square wave with no interrupt load.
- **Formula / parameters:** because `SIGN_ON` reports `STK500_2`, the
  AVR068/STK500 reference is **fsys = 7.3728 MHz** (the same `my.xtal` that
  avrdude `stk500v2` uses): `f_avr068 = 7,372,800 / (ps * (cmatch + 1) * 2)`.
  Raw `PARAM_OSC_PSCALE` (`0x96`, default 1) is masked `& 0x07`: 0 stopped,
  1 /1, 2 /8, 3 /32, 4 /64, 5 /128, 6 /256, 7 /1024; effective 0 stops and
  releases PB7 to input. `PARAM_OSC_CMATCH` (`0x97`, default 80) sets the
  compare value; default 1/80 = 45,511 Hz AVR068. The firmware converts the
  requested divider to the closest ATmega2560 Timer1 divider at F_CPU = 16 MHz
  (`f_hw = 16,000,000 / (2 * ps_hw * (cmatch_hw + 1))`; 16/7.3728 = 625/288;
  default 1/80 -> ps_hw 1, cmatch_hw 175 = 45,455 Hz, -0.12%). SET parameters
  apply live; the clock is off at boot until a host SET.
- **Wiring:** connect **D13/PB7** to the target **XTAL1/CLKI** (common GND).
  This is **not** the HVPP fixture XTAL1 on D38/PD7: PD7/T0 is an external
  clock input used to pulse XTAL1 during HVPP entry/programming and cannot
  generate a hardware clock output. Do not confuse the two pins.
- **Level safety:** Mega outputs are 5 V. For 3.3 V-class targets (XMEGA PDI
  clocking, 3.3 V tinyAVR/megaAVR UPDI parts, etc.) use a 3.3 V level-safe
  adapter/buffer (e.g. 74LVC1T45 or resistor divider + clamp) powered from
  target VDD, or only use the clock output on 5 V targets. Never drive a
  3.3 V XTAL1/CLKI pin directly from a 5 V Mega pin.

### 1.4 Optional reset discharge sink (D17/PH0, `PARAM_DISCHARGEDELAY`)

AVR069 §3.4.10 / AVR079 §11.8 `PARAM_DISCHARGEDELAY` (`0xA4`, ms): "When
the reset is toggled a resistor of 510ohm will be switched in" to limit
reset-capacitor discharge/recharge current; the delay should satisfy
`t > 510 Ω × C_reset`. The reference circuit switches that resistance into
the reset-line path for each toggle. The firmware + external circuit here
implements the **discharge phase only** with a real switched 510 Ω **shunt**
sink on free pin **D17/PH0** (same pin on shield and bare;
`frontendDischarge(bool)` in `src/frontends/`). Because the 510 Ω resistor is
not in series with the subsequent push-pull RESET driver, it limits the
pre-discharge current of the reset capacitor while RESET is released, but it
does **not** limit the recharge current on the following active RESET edge;
the full "higher resistance for each toggle" behaviour is only partially
emulated:

| Ref | Part / value | Connection |
|---|---|---|
| Q1 | 2N3904 / BC547 NPN **or** logic-level N-MOSFET BSS138 / 2N7002 | NPN: base ← R1, collector → R2, emitter → GND; NMOS: gate ← R1, drain → R2, source → GND |
| R1 | 1 kΩ series base (or 100 Ω gate) | D17/PH0 → Q1 base/gate |
| R2 | 510 Ω 0.5 W | Q1 collector/drain → target RESET / TPI RESET line |
| R3 | 100 kΩ pull-down | D17/PH0 → GND (Q1 OFF while D17 is input/Hi-Z) |
| R4 | optional reset capacitor (the C being discharged) | target RESET → GND |

Wiring: D17 → R1 → Q1 base/gate; Q1 emitter/source → GND; Q1 collector/drain →
R2 510 Ω → target **TPI** RESET node (shield: `XPROG_PIN_RESET` = ZIF socket
pin 4/PF4, logical 4, routed via 4053 U3 Z; bare: D43 logical 23; never the
IDC06 reset J9 pin 5, which is the ISP/debugWIRE reset, and never the 12 V
`HVPP_Reset` node).
`frontendInit()`/`frontendDisconnect()` leave D17 input/low (switch off). On
each TPI RESET toggle with `PARAM_DISCHARGEDELAY != 0` the firmware releases the
RESET drive, drives D17 high (glitch-free: latch low, DDR output, then high)
for the programmed milliseconds via `halDelayMs` (pre-discharging the reset
capacitor through 510 Ω), releases D17 (latch low, DDR input; Q1 off), then
drives the new RESET level push-pull (no series resistance in that edge). With
delay 0 the sink is never asserted and no delay is inserted. Schematic:
[`schematics/discharge_sink.svg`](schematics/discharge_sink.svg) (PNG/PDF
alongside). Never connect D17 directly to the target RESET line or to 12 V;
R2 is required.

**Target-voltage / connection sensing limit on bare:** the shield has
`VTG_PIN` (A0/ADC) sensing (`raw / 20` = volts x10, same as `uiShowVTarget()`)
used by `PARAM_STATUS` / `PARAM_STATUS_TGT_CONN` / `CMD_CHECK_TARGET_CONNECTION`.
The bare Mega 2560 has **no VTG ADC divider circuit** wired; firmware therefore
uses a documented deterministic emulation: sensed target voltage = the
host-configured `PARAM_VTARGET_VAL` (volts x10), connection status is
`STATUS_ISP_READY (0x00)` when `PARAM_VTARGET_VAL >= 20` (2.0 V) else
`STATUS_TGT_NOT_DETECTED (0x10)`. This is a board/wiring sensing limit (not a
target/XPROG protocol limit); `PARAM_VTARGET` itself remains the host-commanded
compatibility value. Short-circuit/reverse-insertion sensors are absent on both
frontends and read 0. To add real bare sensing, wire a divider from target
VDD to A0 with a 4.7–10 kΩ/10 kΩ network and implement the read in
`frontendReadVTarget()`.

## 2. ISP direct header (ATmega644 / 5 V classic AVR)

### Header/wiring table

| Mega pin | Logical ID | Signal | Direction at Mega | Target AVR ISP pin |
|---|---:|---|---|---|
| D53 | 24 | ISP_RESET | Output | Target RESET (active low) |
| D51 | 25 | ISP_MOSI | Output | Target MOSI |
| D50 | 26 | ISP_MISO | Input | Target MISO |
| D52 | 27 | ISP_SCK | Output | Target SCK |
| GND | — | GND | Reference | Target GND(s) |
| external | — | target VCC | Not Mega-driven | Target VCC/AVCC (5.00 V from external target VDD supply) |

### ISP series-resistor and back-feed requirement (generic)

For final/reused wiring, fit one **220–330 Ω series resistor** (330 Ω
recommended) in series with every ISP line **D50–D53** between the Mega pin
and the target (D53/RESET, D51/MOSI, D50/MISO, D52/SCK). This limits
clamp-diode back-feed current if a powered target drives or pulls up a line
while the Mega is unpowered, reset, or in its bootloader. D13/clock output
should also use an optional/recommended 220–330 Ω series resistor where
connected to a target clock input.

Do **not** fit pull-down resistors on ISP lines: D50/MISO can be driven by
the target, D51/MOSI and D52/SCK are Mega outputs, and D53/RESET is
active-low. If a RESET bias is fitted it must be a **10 kΩ pull-up to target
VDD** (never a pull-down to GND). Also power down or disconnect target VDD
before unpowering the Mega whenever practical; series resistors limit but do
not eliminate phantom back-feed.

**3.3 V target ISP/SPI level conversion (generic):** if the target runs at
3.3 V, insert a **TXS0108E auto-direction level converter** (or equivalent
level-safe adapter) between the 5 V Mega ISP/SPI signals D50–D53 and the
target: VCCA = target 3.3 V rail, VCCB = Mega 5 V, OE high to VCCA, common
GND, 100 nF at VCCA and VCCB; target-side signals must stay ≤3.3 V (never
>3.6 V). This push-pull JTAG/SPI/ISP use is independent of target family.
**TXS0108E is not applicable to PDI** (see the XPROG/PDI section: PDI_DATA
requires BSS138/2N7002 pass-MOSFET + pull-ups; PDI_CLK uses a divider or
74LVC buffer).

The bare firmware always forces `targetISP = IDC06`, never calls the ZIF
package/setupISP table for ISP, and uses the Mega hardware SPI pins D50-D53
with a separate software bit-bang limp-mode fallback on the same pins.
ISP SCK follows the full AVR068 §5.7.10 1-byte duration algorithm (`0` =
1.8432 MHz requested -> 1 MHz hardware divider, `1` = 460.8 kHz requested ->
250 kHz divider, `2`/`3` and `4..254` = 7.3728 MHz/(24·d+20), default 4 =
63,558 Hz) and the STK600 AVR079 §11.6 2-byte `PARAM2_SCK_DURATION`
(`8 MHz/(d+1)`). Hardware SPI uses the largest ATmega2560 divider <=
requested (8 MHz..125 kHz, never faster); requests below 125 kHz (including
the default 4 = 63.558 kHz) use the GPIO software-SPI path on D50-D53 with
quarter delay rounded up (`ceil(250000/requestedHz)` us), and ZIF40 virtual
SPI uses rounded-up half-period bit-bang on the shield. Limp retries never
run faster than requested. Leave/reset releases D50-D53 to inputs/low without
touching other ports or external VCC.

### ATmega644 DIP40 target wiring (verified against ATmega644 datasheet)

For **ATmega644 / ATmega644V / ATmega644P / ATmega644PA** in 40-pin PDIP
(pinout verified against the ATmega644 datasheet Figure 1-1 and Microchip
device data; double-check the exact part/package marking before wiring):

| ATmega644 DIP40 pin | Pin function | Connect to |
|---:|---|---|
| 9 | RESET (active low) | D53 via optional 100-330 ohm series resistor; optional 10 k pull-up to target 5 V |
| 6 | PB5 / MOSI | D51 via optional 100-330 ohm series resistor |
| 7 | PB6 / MISO | D50 via optional 100-330 ohm series resistor |
| 8 | PB7 / SCK | D52 via optional 100-330 ohm series resistor |
| 10 | VCC | External 5.00 V (target VDD supply) |
| 30 | AVCC | External 5.00 V (target VDD supply); tie to VCC |
| 11 | GND | Common GND |
| 31 | GND | Common GND |
| 32 | AREF | Optional 100 nF to GND (do not drive AREF from 5 V) |
| 12, 13 | XTAL2, XTAL1 | Leave on internal RC (default fuse) or fit target crystal |
| other | PB0-4, PC0-7, PD0-7, PA0-7 | Leave unconnected |

Place a 100 nF ceramic decoupling capacitor close to pins 10 and 30 to GND.
The target must be a spare; never connect a 3.3 V-only part to this 5 V
header without checking its absolute maximum ratings.

### ATmega64A/64 64-lead ISP target wiring (verified on hardware 2026-12-25)

**Important:** ATmega64A/64 uses **PE0/PE1** for programming data, not the
application SPI pins PB2/PB3 (DS8160 §31.9 / Table 31-13). Wiring D51/D50 to
PB2/PB3 (64-lead pins 12/13) fails ISP entry (`initialization failed`), even
with a valid clock. Connect:

| ATmega64A 64-lead pin | Pin function | Connect to |
|---:|---|---|
| 2 | **PE0 / PDI** (programming data in) | D51 (ISP_MOSI) via optional 100–330 Ω series resistor |
| 3 | **PE1 / PDO** (programming data out) | D50 (ISP_MISO) via optional 100–330 Ω series resistor |
| 11 | PB1 / SCK | D52 (ISP_SCK) via optional 100–330 Ω series resistor |
| 20 | RESET (active low) | D53 (ISP_RESET) via optional 100–330 Ω series resistor; optional 10 kΩ pull-up to target 5 V |
| 21, 52 | VCC | External 5.00 V target VDD supply |
| 64 | AVCC | External 5.00 V target VDD supply |
| 22, 53, 63 | GND | Common GND |
| 24 | XTAL1 | Mega D13/PB7 clock output when the fuse clock source needs an external clock (e.g. `CKSEL=1111` crystal mode with no crystal fitted); otherwise leave unconnected for internal RC |

**Clock:** the bench spare has `lfuse = 0xBF` (`CKSEL3:0=1111`, external
crystal/ceramic 3.0–8.0 MHz, no crystal fitted), so ISP requires an external
clock on **XTAL1 pin 24**. Mega D13/PB7 clock output configured through
`PARAM2_CLOCK_CONF = 0xD000` (readback `d000`) measured ~7.98 MHz on the OWON
VDS1022 and supported full flash/EEPROM program/verify/readback at
`-B 500kHz`; see [`atmega64a_isp_validation.md`](atmega64a_isp_validation.md).
Leave PEN (pin 1) unconnected; 100 nF decoupling close to VCC/AVCC.

## 3. XPROG header (TPI, PDI/XMEGA and UPDI)

### Header/wiring table

| Mega pin | Logical ID | Signal | TPI target | PDI/XMEGA target | UPDI target |
|---|---:|---|---|---|---|
| D41 | 21 | XPROG_CLK | TPICLK | PDI_CLK through level shifter | Not used (input) |
| D42 | 22 | XPROG_DATA | TPIDATA (half-duplex) | PDI_DATA through bidirectional level shifter | **UPDI_DATA** single-wire open-drain (external pull-up to target VDD) |
| D43 | 23 | XPROG_RESET | Target RESET | Not used | Not used (input) |
| GND | — | Common ground | Target GND | Target GND | Target GND |
| external | — | VCC | External 5 V target VDD supply | **External 3.3 V target VDD supply only** | External target VDD supply at the part's voltage (5 V or 3.3 V per part) |

Logical `XPROG_PIN_VCC` (19) and `XPROG_PIN_GND` (20) are placeholders and
no-ops in `frontend_bare.h`: firmware never drives target VCC or GND on this
frontend. **Turn on the external target supply before TPI/PDI/UPDI `ENTER`**
(TPI entry only emits its VCC/GND writes as no-ops and waits its normal
150 ms delays). PDI and UPDI entries explicitly keep the VCC placeholder
high-Z and never drive a 5 V pin 1.

### TPI tinyAVR direct wiring (external 5 V)

Supported targets: ATtiny4/5/9/10/20/40/102/104 (ATtiny4/5/9/10 are SOT23-6
or similar; use an adapter/SOIC breakout). TinyAVR TPI supply range is
1.8-5.5 V, so external 5 V is acceptable; verify the exact target datasheet
pin numbers for its package.

| XPROG header signal | Mega pin | Target TPI pin (signal name) |
|---|---|---|
| CLK | D41 | TPICLK |
| DATA | D42 | TPIDATA (bidirectional/half-duplex) |
| RESET | D43 | Target RESET/active-low reset pin |
| GND | GND | Target GND |
| VCC | External 5 V target VDD supply | Target VCC (on before ENTER) |

Optional 100-330 ohm series resistors on D41/D42/D43 and a 100 nF VCC
decoupling capacitor are recommended. TPI is bit-banged at ~333 kbps nominal
by default (1 us HAL phase delays; selectable 1..20 us with
`XPRG_PARAM_TPI_DELAY_US` 0xE4). An optional ATmega2560 USART3 synchronous
fast path (`XPRG_PARAM_TPI_USART` 0xE5 = 1, baud `XPRG_PARAM_TPI_USART_BAUD_KHZ`
0xE6 50..2000 kHz, default 1000 kHz) uses D14/TXD3 + D15/RXD3 through two
220 ohm resistors to TPIDATA and XCK3 (TQFP-100 pin 65) to TPICLK, while
TPI RESET stays on D43 and target VDD remains external 5 V; the 2 MHz upper
bound is the TPI target limit (ATtiny4/5/9/10 DS40002060A Table 17-9). D41
and D42 stay inputs in fast-path mode. On shield D14/PJ1 is shared with the
OK button net KEY_O (SW4 to GND), so do not press OK while the fast path is
active; D15/PJ0 is free. See [`xprog_adapter.md`](xprog_adapter.md) for the
pin table.

### PDI XMEGA128 wiring (external 3.3 V, **level shifting required**)

**XMEGA outputs are 5 V and XMEGA is a 3.3 V class part (~3.6 V absolute
maximum). Never connect Mega D41/D42 directly to an XMEGA.** Use an external
3.3 V target supply from an external target VDD supply and a level-safe adapter:

- **PDI_DATA (D42, bidirectional half-duplex)**: recommended circuit is a
  2x BSS138 (or equivalent small-signal N-MOSFET) bidirectional MOSFET level
  shifter with 10 kohm pull-ups on both sides:
  - low/target side (3.3 V): 10 kohm pull-up to 3.3 V, MOSFET source;
  - high/Mega side (5 V): 10 kohm pull-up to 5 V, MOSFET drain;
  - MOSFET gate tied to 3.3 V; source/drain orientation per standard
    BSS138 bidirectional shifter.
  This keeps the XMEGA data pin at <= 3.3 V when the Mega drives 5 V and
  lets the XMEGA pull the line low when it transmits, with the Mega input
  threshold still valid. **TXS0108E is not applicable to PDI** (neither
  PDI_DATA nor as the PDI level shifter): its always-on ~4 kΩ smart pull-up
  (while OE is high) and edge accelerators fight the PDI_DATA bus keeper; a
  TXS0108E on PDI_DATA failed (`RSP_FAILED`/timeout) on hardware while direct
  JTAGICE mkII PDI works — see [`xm64_wiring.md`](xm64_wiring.md) §5/§7.
  Use the BSS138/2N7002 pass-MOSFET for PDI_DATA and a divider or 74LVC
  buffer for PDI_CLK.
- **PDI_CLK (D41, Mega output to target)**: use a unidirectional 3.3 V
  buffer/level translator such as a 74LVC1T45 powered from 3.3 V with
  VCCB/VCCA and DIR fixed host->target, or a resistor divider (e.g. 1 kohm
  series from D41, 2 kohm to GND, giving ~3.3 V from 5 V) plus a Schottky
  clamp diode to the 3.3 V rail. Do not rely on a 5 V-tolerant pin unless
  the exact XMEGA part datasheet explicitly specifies it.
- **Power/ground**: target VCC/AVCC from the external 3.3 V target VDD
  supply, target GNDs common with Mega GND; 100 nF decoupling close to the target. Do not connect
  D43/RESET (unused for PDI).
- **Target pins**: connect the level-shifted PDI_CLK to the XMEGA
  RESET/PDI_CLK pin and the bidirectional PDI_DATA to the XMEGA PDI_DATA pin.
  Verify the exact package pin numbers in the target datasheet (the signal
  names are target-package dependent; e.g. XMEGA128A1/A1U TQFP/TQFP100
  packages differ from other packages). The PDI header is typically
  PDI_CLK/PDI_DATA/GND plus VCC (with no external RESET needed because PDI
  controls reset through its registers).
- **Timing**: PDI is software bit-bang at ~500 kHz nominal default (1 us
  half-bit, selectable 1..50 us via `XPRG_PARAM_PDI_BIT_US` 0xE1); level
  shifters are fast enough for this if leads are short. Verify PDI DATA/CLK waveforms on a scope before
  inserting a valuable spare. The 3.3 V target supply must be present before
  PDI `ENTER`.
- **Read-only validation path**: stock avrdude cannot use XPROG over this
  firmware's STK500v2 serial framing (see
  [`bringup_checklist.md`](bringup_checklist.md)); use
  `python tools/xprog_pdi_smoke.py --port COMx --allow-pdi-read` for a
  read-only PDI ENTER + READ_MEM + LEAVE check.

### Optional hardware-USART TPI fast path (D14/D15 + XCK3, TQFP pin 65)

Same USART3 wiring as the PDI fast path below, with TPI target connections:
D14 (TXD3) through 220 ohm -> TPIDATA, D15 (RXD3) through 220 ohm -> TPIDATA,
XCK3 (PJ2, ATmega2560 TQFP-100 pin 65) -> TPICLK, D43 (XPROG RESET) ->
target RESET, common ground, external target VDD at 5 V (TPI NVM requires
5 V). Keep the 4.7-10 kohm TPIDATA pull-up to target VDD. Enable with
`XPRG_PARAM_TPI_USART (0xE5) = 1` before TPI ENTER; default 0 keeps the
D41/D42/D43 bit-bang wiring. Baud is selectable 50..2000 kHz via
`XPRG_PARAM_TPI_USART_BAUD_KHZ` (0xE6), default 1 MHz.

### Optional hardware-USART PDI fast path (D14/D15 + XCK3 TQFP pin 65)

The default bare PDI wiring uses the XPROG header D41 (CLK) / D42 (DATA) with
the software bit-bang transport. For the optional hardware-USART3 fast path
(`XPRG_PARAM_PDI_USART (0xE0) = 1`; baud default 2 MHz, selectable
50..8000 kHz via `XPRG_PARAM_PDI_USART_BAUD_KHZ` 0xE2): connect D14 (TXD3/PJ1) through 220 Ω
and D15 (RXD3/PJ0) through a second 220 Ω resistor to PDI_DATA; connect
XCK3/PJ2 (ATmega2560 TQFP-100 pin 65, not on the Arduino headers) to
PDI_CLK; common GND and external 3.3 V XMEGA VCC as above. Use level-safe
wiring for the 3.3 V target (Mega 2560 outputs are 5 V). In this mode D41/D42
and the rest of the XPROG header stay inputs. See
[`xprog_adapter.md`](xprog_adapter.md) for the full signal table and timing.

### UPDI direct wiring (external target VCC, DATA D42 only)

Supported UPDI families (tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related UPDI
parts whose SIB reports NVM version 0, 2, 3, 4, 5 or 6) are covered by the
built-in 131-signature/140-part table (`src/targets/prog_device_db.cpp`),
auto-applied at ENTER from SIB NVM version + signature with zero per-device
`SET_PARAM`; host parameters remain for unknown parts/overrides. **Status:
host-tested only; hardware bring-up pending.**

| XPROG header signal | Mega pin | Target UPDI pin | Notes |
|---|---|---|---|
| DATA | D42 | UPDI (often shared with RESET) | Single-wire open-drain UPDI; add an external 4.7–10 kΩ pull-up to target VDD; 5.1 V clamp + 1 kOhm series resistor when HV-UPDI is wired |
| GND | GND | Target GND | Common ground |
| VCC | External target VDD supply | Target VCC/AVCC | **Never Mega-driven**; 5 V or 3.3 V per part |
| CLK, RESET | D41, D43 | Not connected | Firmware sets them to inputs for UPDI |

- The UPDI line is open-drain: the Mega drives low for 0 and releases to the
  pull-up for 1; the target drives responses/ACK on the same wire. Use short
  leads and the external 4.7–10 kΩ pull-up to target VDD. Caveat: on release
  the firmware enables the Mega 2560 internal pull-up (`HAL_INPUT_PULLUP`),
  which pulls toward the Mega 5 V rail; for 3.3 V targets use a level-safe
  adapter/external pull-up arrangement that protects the target from that
  internal pull-up.
- UPDI framing defaults to ~100 kbaud (10 us bit time, 8E2), selectable
  4..100 us with `XPRG_PARAM_UPDI_BIT_US` (0xE3); the initial BREAK scales as
  16 bit times, while double-BREAK recovery stays fixed at 40 ms/100 ms.
- **3.3 V-class UPDI parts:** Mega 2560 I/O is 5 V only, so use a
  level-safe adapter (for example a TXS0108E auto-direction level translator
  or a BSS138-style pass-MOSFET shifter with pull-ups to the target 3.3 V
  rail). Use an external 3.3 V target supply; never connect target VCC to
  a Mega pin or to the 5 V shield VCC pin.
- **12 V HV-UPDI activation (external protection adapter; reuses D39/D40 reset driver):**
  `XPRG_PARAM_12V_UPDI_ACTIVATION (0x07) = 1` arms a one-shot 12 V pulse for
  the next UPDI `ENTER` (0 clears, >1 `XPRG_ERR_ILLEGAL_PARAM`);
  `XPRG_PARAM_UPDI_HV_PULSE_US (0x1E)` selects 100..1000 us (2-byte BE,
  default 500). Firmware drives the shared all-MOSFET reset-driver output:
  D40 sink off, 2 us dead time, D39 high-side on for the pulse width, then
  D39 off and D40 stays off (both MOSFETs off -> output high-Z). External
  adapter required: reset-driver output (`HVPP_Reset`) -> **R_HV 100 ohm** ->
  target UPDI/RESET node; **D42** -> **R_DATA 1 kohm** -> same node;
  **5.1 V clamp** (Zener, cathode to D42 side, anode GND); **4.7-10 kohm
  pull-up** from target UPDI node to target VDD. Never connect 12 V
  directly to D42. Target VDD must be present and POR released before ENTER;
  after the pulse tri-states, the normal UPDI BREAK/SYNCH flow follows. See
  [`xprog_adapter.md`](xprog_adapter.md) and
  `schematics/updi_hv_wiring.svg`. A locked UPDI device can still be
  unlocked in software by setting `CHIP_ERASE_TO_ENTER=1` before `ENTER`
  (uses the `NVMErase` key and erases the chip, clearing the lock); a part
  whose UPDI fuse has been disabled uses the 12 V HV-UPDI path above.
- **Read-only validation path:** stock avrdude 8.3 cannot select XPROG over
  this firmware's serial `STK500_2` identity (same limitation as TPI/PDI), and
  `tools/xprog_pdi_smoke.py` is PDI-only. There is no dedicated read-only UPDI
  smoke helper yet (debugWIRE and classic JTAG have GDB stub helpers); UPDI
  hardware checks require a custom/generic STK500v2/XPROG client (or the host
  simulator/tests). Exact UPDI commands/parameters are in
  [`../protocol-reference.md`](../protocol-reference.md).

### JTAG direct header (D4-D7 + TDO pull-up; external target VCC only)

| Mega pin | Logical ID | Signal | Direction | Notes |
|---|---:|---|---|---|
| D4 | 41 | JTAG_TCK | Mega output | Test clock (idle low; bit-bang half-period `JTAG_HALF_US` 1..50 µs, default 2 µs ≈ 250 kHz) |
| D5 | 42 | JTAG_TMS | Mega output | Test mode select (idle high; 5+ clocks HIGH = TAP reset) |
| D6 | 43 | JTAG_TDI | Mega output | Test data in, LSB first |
| D7 | 44 | JTAG_TDO | Mega input | Test data out sampled at rising TCK; **10 kΩ pull-up to target VDD required** |
| GND | — | common ground | reference | Hardwired; logical GND placeholder 20 no-op |

#### JTAG pull-up / pull-down wiring (required reading)

JTAG is **not** just four bare wires when the programmer may be unplugged,
reset or Hi-Z. Fit these passive parts at the target end of the header:

| Ref / net | Value | Connect between | Requirement / reason |
|---|---:|---|---|
| **R_TDO** | **10 kΩ** | **Target TDO / Mega D7 ↔ target VDD** | **Required.** The target TDO output is tri-stated outside `Shift-IR` / `Shift-DR` and has **no internal pull-up**. Classic AVR datasheets require TDO to be connected to a pull-up resistor (or the next device's pulled-up TDI). Without it TDO floats (Mega D7 reads low) and standalone Mega JTAG IDCODE entry fails; it also avoids floating-input current. Place the resistor at the target TDO pin **before the series resistor**. For XMEGA, pull up to the **3.3 V** target rail (or the level-shifter output side), never 5 V. |
| **R_SER** | **220–330 Ω (330 Ω recommended)** | One in series on each of D4, D5, D6, D7 between Mega pin and target/level-shifter | **Required for final/reused wiring.** Limits clamp-diode back-feed current if the powered target drives a line while the Mega is unpowered/reset/bootloader. Fit the TDO series resistor after R_TDO (target side). |
| R_TMS | optional 10 kΩ | Target TMS (pin 56) / Mega D5 ↔ target VDD | Target has an internal pull-up on TMS when JTAG is enabled (DS8160 Table 18-19); firmware drives it idle HIGH. External pull-up keeps TMS HIGH while Mega pins are Hi-Z. |
| R_TDI | optional 10 kΩ | Target TDI (pin 54) / Mega D6 ↔ target VDD | Target has an internal pull-up on TDI when JTAG is enabled; firmware drives it idle HIGH. External pull-up keeps TDI HIGH while Mega pins are Hi-Z. |
| R_TCK | optional 10 kΩ | Target TCK (pin 57) / Mega D4 ↔ **GND** | **Pull-down, not pull-up.** Target has an internal pull-up on TCK (DS8160 Table 18-19), so the clock floats HIGH when the Mega is Hi-Z; a pull-down holds TCK LOW/quiet while the Mega is in reset/bootloader. Firmware drives TCK LOW while active. Do **not** fit a pull-up on TCK. |

Values 1 kΩ–10 kΩ are acceptable; 10 kΩ is the default. Do not fit
pull-downs on TDO/TMS/TDI or a pull-up on TCK. On a daisy chain, R_TDO is
needed only on the final TDO returning to the Mega; each upstream TDO is
pulled up by the next device's TDI pull-up. If the target is unpowered, the
R_TDO pull-up rail is also unpowered and no current flows into the target.

**3.3 V target JTAG level conversion (generic):** for any 3.3 V target
family, a **TXS0108E auto-direction level converter** is a generic 5 V↔3.3 V
solution on push-pull JTAG lines D4–D7 (TCK/TMS/TDI/TDO): VCCA = target
3.3 V rail, VCCB = Mega 5 V, OE high to VCCA, common GND, 100 nF at VCCA and
VCCB; pull TDO up to the target 3.3 V side, never 5 V; target-side signals
must stay ≤3.3 V (never >3.6 V). The same converter is suitable for push-pull
SPI/ISP lines on 3.3 V targets. **TXS0108E is not applicable to PDI** (use
BSS138/2N7002 for PDI_DATA and a divider/74LVC buffer for PDI_CLK).

Concrete ATmega64A (64-lead package) wiring as bench-verified:

| ATmega64A signal | Pin | Mega pin | Passive part |
|---|---:|---|---|
| PF4 / TCK | 57 | D4 / PG5 | optional 10 kΩ pull-down to GND; optional 33–100 Ω series |
| PF5 / TMS | 56 | D5 / PE3 | optional 10 kΩ pull-up to target +5 V; optional 33–100 Ω series |
| PF7 / TDI | 54 | D6 / PH3 | optional 10 kΩ pull-up to target +5 V; optional 33–100 Ω series |
| PF6 / TDO | 55 | D7 / PH4 | **10 kΩ pull-up to target +5 V (required)** |
| RESET | 20 | not connected | internal pull-up; JTAG reset uses TMS HIGH for 5 TCK clocks |
| VDD / AVCC | 21, 52, 64 | external +5 V supply | never driven by Mega |
| GND | 22, 53, 63 | Mega GND header | common ground |
| XTAL1 | 24 | D13 / PB7 (if fuses require external clock) | ~8 MHz Timer1 clock; `PARAM2_CLOCK_CONF=0xD000` once per Mega boot |

External target VCC is never driven by the Mega (logical VCC placeholder 19
no-op). Classic 5 V AVR JTAG can be wired directly with optional 33–100 Ω
series resistors on TCK/TMS/TDI. **XMEGA is 3.3 V: do not connect 5 V Mega
outputs directly to its TCK/TMS/TDI pins** — use a 3.3 V buffer/level shifter
powered from the external 3.3 V target supply (and level-shift TDO back as
well); pull TDO up to the 3.3 V side, not 5 V. Never apply 12 V to JTAG pins.
The same D4–D7 header carries classic AVR programming, IEEE 1149.1 boundary
scan (`BS_*` 0x30–0x34) and the classic AVR JTAG OCD debugger (`OCD_*`
0x40–0x4F; requires OCDEN fuse programmed, lock bits clear and external
target VCC; the host GDB stub helper `tools/avr_jtag_gdbstub.py` can be used
for source-level debugging). The
built-in classic JTAG table (55 unique signatures / 81 avrdude `PM_JTAG` parts;
54 rows / 80 parts carry BSR/IR/opcodes cited in `tools/classic_jtag_bsdl.json`)
auto-applies at
programming/BS/OCD ENTER from IDCODE, populating page size/mode, EEPROM page
size, OCDR/SREG/SP/SPMCSR (incl. extended-data `STS` for ATmega64/128)/RAMPZ/
EEPROM I/O addresses, SPM PC and (for the 54 rows / 80 parts that carry them)
BSR/IR/opcodes with zero per-device `SET_PARAM`; host overrides win and
unknown/custom parts keep host-supplied
parameters. ATmega406 stores `bsBsrBits=0` (the cited datasheet 2548F
§26/§28.7.5 in `tools/classic_jtag_bsdl.json` records no boundary-scan
chain/BSDL; repo-cited, not independently re-checked; `BS_ENTER` needs a host
BSR length), USERCODE/cell-to-pin mapping is host-supplied, and >128 KiB parts
(ATmega2560/2561/256RFR2/2564RFR2) fail OCD flash writes cleanly under the
16-bit PC model. Details, wiring rules, limits and host interface are in
[`jtag_adapter.md`](jtag_adapter.md).

### debugWIRE direct wiring (D2/PE4, external pull-up + external target VCC)

**Status: host-tested only; hardware bring-up pending.** Uses the dedicated
logical pin 39 = D2/PE4 (not shared with ISP D50-D53, XPROG D41-D43 or HVSP
D44-D49/A8), selected with XPROG `XPRG_MODE_DEBUGWIRE = 4`.

| Signal | Mega pin | Target debugWIRE pin | Notes |
|---|---|---|---|
| DEBUGWIRE_DATA | D2 (PE4, logical 39) | RESET/dW | Single-wire open-drain 8N1; add external **10–20 kΩ pull-up to target VDD**; remove RESET capacitor; disconnect external reset sources |
| GND | GND | Target GND | Common ground |
| VCC | External target VDD supply | Target VCC/AVCC | **Never Mega-driven**; 5 V or 3.3 V per part; the debugWIRE engine uses no internal pull-up on D2 so it is level-safe for 3.3 V targets |

- The target must have the **DWEN fuse programmed and lock bits clear**; the
  target clock (CKSEL) runs and debugWIRE auto-bauds from the BREAK/`0x55`
  response at target clock/128. The Mega only sinks D2 low or releases it to
  input; it never drives D2 high, never drives VCC, and keeps other protocol
  pins released.
- `LEAVE` sends `0x06` to restore RESET/ISP (the DWEN fuse remains programmed
  until cleared over ISP and the part power-cycled). The engine implements the
  complete classic debugWIRE programming and debugger/OCD surface: signature/ID,
  registers/SRAM/flash/EEPROM, debug commands `DW_*` 0x20–0x2B (halt/run/step/
  reset/PC/HWBP/offline instruction/WAIT_STOP), software BREAK breakpoints via
  flash, one hardware comparator shared with run-to-cursor and single-step
  (no multi-comparator hardware breakpoint set), and EEPROM EEPM modes/page grouping/EEPE ready
  polling (`DW_EEPROM_PAGE_SIZE` 0x17, `DW_EEPROM_MODE` 0x1F,
  `DW_EEPROM_READY_TIMEOUT_MS` 0xE7); classic AVR CPU EEPROM has no page buffer
  (parallel/SPI/JTAG programming only) and debugWIRE has no fuse/lock/user-
  signature/chip-erase commands. Flash access uses the 16-bit Z byte space
  (≤64 KiB) by default, extended to 24-bit RAMPZ:Z when `DW_RAMPZ_ADDR` (0x14)
  is configured; page writes accept any `1..FLPAGESIZE` bytes within one page
  (full aligned pages direct, partial/unaligned writes via debugWIRE read-
  modify-write, `FLPAGESIZE` ≤256 bytes). The built-in 54-signature/87-part
  debugWIRE table auto-populates `FLPAGESIZE`, DWDR/SPMCSR/EEPROM regs, SPM PC,
  RAMPZ and EEPROM page/mode at ENTER with zero per-device `SET_PARAM` (host
  overrides win; unknown parts keep host-supplied register addresses/SPM
  PC/delays; delays remain host/default configured). Host tests:
  `test/host/fake_debugwire_target.h`, `test_debugwire_*.cpp`; GDB stub helper
  `tools/avr_dw_gdbstub.py`. Stock
  avrdude has no serial STK500v2 debugWIRE programmer type; use a custom/generic
  STK500v2/XPROG client or the GDB stub. Exact protocol/parameters are in
  [`../protocol-reference.md`](../protocol-reference.md).

## 4. HVSP direct header (wiring presets 12 / 13)

The bare firmware uses direct-header wiring presets instead of a ZIF socket.
HVSP `ENTER` automatically selects the compile-time preset:

- **Profile 12 (default wiring preset, `ATMEGAPROG_BARE_HVSP_PACKAGE=12`)**:
  8-pin DIP pin positions (ATtiny25/45/85, ATtiny11/12/15/13/22 and
  compatible 8-pin HVSP parts).
- **Profile 13 (`-DATMEGAPROG_BARE_HVSP_PACKAGE=13` build flag)**: 14-pin
  DIP pin positions (ATtiny24/44/84 and compatible 14-pin HVSP parts). Add
  the flag to the PlatformIO `bare_mega2560_stock` / `bare_mega2560_custom`
  `build_flags` (or Arduino compiler flags), rebuild and flash firmware. No
  runtime package command is
  needed.

These are pin-position presets, not target restrictions: any HVSP-capable
part can be wired to the D44-D49/A8 header through a passive adapter matching
the chosen preset. Also note `HVPP_Reset` is the same 12 V/sink reset node
used by HVPP; select only one target on it at a time.

All HVSP pins use the same shared serial pins: D44 = SCI (logical 31),
D45 = SDI (32), D46 = SII (33), D47 = SDO (34). Target VCC is external
5.00 V from the external target VDD supply; target GND is common; **target
RESET must be connected to the existing D39/D40 reset-driver output
`HVPP_Reset`**, never to a Mega GPIO. The same all-MOSFET all-protocol
reset driver (Q1 IRF9540N/IRF4905 high-side driven by Q2 IRLZ44N, Q3
IRLZ44N low-side sink) provides HVSP 12 V/sink reset with the non-overlapping
2 µs dead-time sequence used by HVPP.

### Profile 12: 8-pin DIP/SOIC preset (ATtiny25/45/85; also ATtiny15L/12/11/13/22 pinout)

| Target DIP pin | Target signal | Connect to |
|---:|---|---|
| 1 | PB5 / RESET | `HVPP_Reset` reset-driver output (D39/D40 node) |
| 2 | PB3 / XTAL1 / CLKI = SCI | D44 (logical 31) |
| 3 | PB4 / XTAL2 | Leave unconnected (external clock not needed) |
| 4 | GND | Common GND |
| 5 | PB0 / MOSI / PEN0 / SDI | D45 (logical 32) |
| 6 | PB1 / MISO / PEN1 / SII | D46 (logical 33) |
| 7 | PB2 / SCK / PEN2 / SDO | D47 (logical 34) |
| 8 | VCC | External 5.00 V (target VDD supply) |

Profile 12 HVSP row (`PEN3,PEN2,PEN1,PEN0,SCI,SDI,SII,SDO`) is
`{ 0, 34, 33, 32, 31, 32, 33, 34 }`; D48/D49/A8/A9 remain inputs and are not
used. PEN0/1/2 share the SDI/SII/SDO pins; firmware drives them low during
ENTER and releases PEN2/SDO to inputs after HV is applied. **ATtiny15L** uses
this same 8-pin header pinout: SCI is PB3 = physical pin 2 (D44), SDI is PB0
pin 5 (D45), SII is PB1 pin 6 (D46), SDO is PB2 pin 7 (D47). The host
(avrdude `-c stk500hvsp -p t15`) sends `latchCycles = 16` in HVSP ENTER;
the firmware then emits 16 SCI pulses per internal clock bit with the ATtiny15
latch/output timing from datasheet DS1187H (Tables 25/26, Figures 30/31).

### Profile 13: 14-pin DIP/SOIC preset (ATtiny24/44/84)

| Target DIP pin | Target signal | Connect to |
|---:|---|---|
| 1 | VCC | External 5.00 V (target VDD supply) |
| 2 | PB0 / XTAL1 / CLKI = SCI | D44 (logical 31) |
| 3 | PB1 / XTAL2 | Leave unconnected |
| 4 | PB3 / RESET | `HVPP_Reset` reset-driver output (D39/D40 node) |
| 5 | PB2 / SCK | Leave unconnected |
| 6 | PA7 | Leave unconnected |
| 7 | PA6 / MOSI = SDI | D45 (logical 32) |
| 8 | PA5 / MISO = SII | D46 (logical 33) |
| 9 | PA4 / USCK = SDO | D47 (logical 34) |
| 10 | PA3 | Leave unconnected |
| 11 | PA2 = PEN2 | A8 / D62 (logical 37, PK0) |
| 12 | PA1 = PEN1 | D49 (logical 36, PL0) |
| 13 | PA0 = PEN0 | D48 (logical 35, PL1) |
| 14 | GND | Common GND |

Profile 13 HVSP row is `{ 0, 37, 36, 35, 31, 32, 33, 34 }`; PEN3/A9 is
reserved and stays input. The pinout is source-verified against the
ATtiny24/44/84 datasheet (DS8006/DS7701); confirm the physical package
marking before inserting a spare.

### Reset selection and decoupling

Use a 100 nF decoupling capacitor at target VCC/GND. Because the HVPP
fixed-signal fixture and the HVSP header share the `HVPP_Reset` net, fit a
selector jumper/header (or keep only one target attached) so the reset
driver is connected to exactly one target RESET at a time. Scoping D39, D40
and the `HVPP_Reset` node is mandatory before HVSP entry; see the reset
driver document and bring-up checklist.

## 5. One-target-at-a-time and stop rules

- All interfaces share common GND and the single Mega 2560. Connect only the
  spare target for the interface being tested, or keep all other targets
  unpowered/disconnected; never leave multiple targets driven on shared
  pins (especially D44-D47 for HVSP/TPI/PDI/XPROG and the shared reset
  driver output).
- Target VCC is always from an external target VDD supply and must be set to
  the right voltage: **5.00 V** for classic AVR/HVPP/HVSP/tiny TPI;
  **3.30 V + level-safe adapter** for XMEGA PDI. Never apply 5 V to an
  XMEGA.
- Never connect `HVPP_Reset` (12 V/sink node) to a Mega GPIO; only D39/D40
  drive the reset circuit, and the target RESET pin connects only to the
  reset-driver output through the selector jumper.
- Follow the S / S* / A stop rules in
  [`bringup_checklist.md`](bringup_checklist.md): stop the step (S), stop
  all and remove power (S*) on unexpected identity/current/heat/HV fault,
  and abort/escalate (A) for any safety hazard or risk to the original chip.
- Target-chip hardware testing is still pending; record all scope/avrdude/serial results
  on the checklist sign-off table.
