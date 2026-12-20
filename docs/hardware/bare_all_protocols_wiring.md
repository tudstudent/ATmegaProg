# Bare Mega 2560 all-protocol direct-wire wiring and circuits

**Status: reference design only — no hardware bring-up has been performed
yet.** This document defines and logs the circuits for using the **bare Mega
2560** (`bare_atmega64a` frontend) without the stock ZIF/4053 shield to
validate **every protocol engine on real chips**:

- ATmega64A spare: HVPP (existing D22-D40 fixture + reset driver)
- ATmega644 (5 V): ISP via direct D50-D53 header
- XMEGA128 (3.3 V): PDI via direct D41/D42 XPROG header + level-safe adapter
- ATtiny25/45/85 or ATtiny24/44/84 (5 V): HVSP via direct D44-D49/A8 header +
  the existing reset-driver output (`HVPP_Reset`)
- Optional ATtiny4/5/9/10/20/40/102/104 (5 V): TPI via the same XPROG header
  D41/D42/D43
- Optional UPDI parts (tinyAVR 0/1/2, megaAVR 0, AVR-Dx, etc.): UPDI via the
  same XPROG header **D42 DATA only** with external target VCC (5 V or 3.3 V
  per part; level-safe adapter for 3.3 V parts) and an external DATA pull-up

All safety rules in
[`bringup_checklist.md`](bringup_checklist.md) apply. Use **spare targets
only**; never connect the original/production chip. Target VCC is **always
from an external target VDD supply** (the Mega never drives target VCC on this
frontend; logical VCC pin 19 is a no-op). The D39/D40 reset driver is
documented separately in
[`bare_reset_driver.md`](bare_reset_driver.md) (SVG/PNG/PDF alongside).

## 1. Mega 2560 full pin allocation

All existing HVPP pins (D22-D40) are unchanged. Extended pins are mapped in
`src/frontends/frontend_bare.h`; all extended pins are placed in safe
input/low state by `frontendInit()` and `frontendDisconnect()`.

| Mega pin | AVR port | Logical ID | Signal | Used by | Notes / external circuit |
|---:|---|---:|---|---|---|
| D22..D29 | PA0..PA7 | 1..8 | DATA0..DATA7 | HVPP | Existing ATmega64A fixture |
| D30 | PC7 | 16 | RDY/BSY | HVPP | Input only |
| D31 | PC6 | 14 | OE | HVPP | Existing fixture |
| D32 | PC5 | 15 | WR | HVPP | Existing fixture |
| D33 | PC4 | 12 | BS1 | HVPP | Existing fixture |
| D34 | PC3 | 11 | XA0 | HVPP | Existing fixture |
| D35 | PC2 | 10 | XA1 | HVPP | Existing fixture |
| D36 | PC1 | 9 | PAGEL | HVPP | Existing fixture |
| D37 | PC0 | 13 | BS2 | HVPP | Existing fixture |
| D38 | PD7 | 17 | XTAL1 (clock out) | HVPP | Existing fixture |
| D39 | PG2 | — | RESET 12 V switch enable | Reset driver | Active HIGH: Q2 IRLZ44N drives Q1 IRF9540N/IRF4905 high-side P-MOSFET |
| D40 | PG1 | — | RESET-low sink enable | Reset driver | Active HIGH: Q3 IRLZ44N low-side N-MOSFET sink |
| D41 | PG0 | 21 | XPROG_CLK | TPI / PDI | TPICLK / PDI_CLK (level shift for XMEGA); unused by UPDI |
| D42 | PL7 | 22 | XPROG_DATA | TPI / PDI / UPDI | TPIDATA / PDI_DATA / UPDI_DATA half-duplex (UPDI single-wire open-drain) |
| D43 | PL6 | 23 | XPROG_RESET | TPI only | TPI target RESET; unused for PDI/UPDI |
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
| GND | — | 20 | Common ground | all | Hardwired; logical GND 20 no-op |
| — | — | 19 | External target VCC | all | External target VDD supply; logical VCC 19 no-op |

`IDC06_PIN_RESET/MOSI/MISO/SCK` are logical IDs **24/25/26/27** on bare; the
shield's existing IDC06 constants are unchanged.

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
  unpowered the other fixture headers. The ATmega64A HVPP fixture and the
  HVSP header share the reset driver output (`HVPP_Reset`); select one with
  a jumper/selector or physically disconnect the other target.
- Keep a Bus Pirate v4 or logic analyzer available as an optional independent
  monitor/reference. Do not drive two masters (Bus Pirate and Mega) onto the
  same target ISP/TPI/PDI data/clock lines simultaneously.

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

The bare firmware always forces `targetISP = IDC06`, never calls the ZIF
package/setupISP table for ISP, and uses the Mega hardware SPI pins D50-D53
with a separate software bit-bang limp-mode fallback on the same pins.
Default SCK is 125 kHz (`PARAM_SCK_DURATION`: 0 = 2 MHz, 1 = 500 kHz, other
= 125 kHz). Leave/reset releases D50-D53 to inputs/low without touching
other ports or external VCC.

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
(1 us HAL phase delays).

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
  threshold still valid.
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
- **Timing**: PDI is software bit-bang at ~500 kHz nominal (1 us half-bit,
  2 us per bit) with a 1 us setup; level shifters are fast enough for this
  if leads are short. Verify PDI DATA/CLK waveforms on a scope before
  inserting a valuable spare. The 3.3 V target supply must be present before
  PDI `ENTER`.
- **Read-only validation path**: stock avrdude cannot use XPROG over this
  firmware's STK500v2 serial framing (see
  [`bringup_checklist.md`](bringup_checklist.md)); use
  `python tools/xprog_pdi_smoke.py --port COMx --allow-pdi-read` for a
  read-only PDI ENTER + READ_MEM + LEAVE check.

### UPDI direct wiring (external target VCC, DATA D42 only)

Supported UPDI families are handled at family level (no per-device table):
tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related UPDI parts whose SIB reports NVM
version 0, 2, 3, 4, 5 or 6. **Status: host-tested only; hardware bring-up
pending.**

| XPROG header signal | Mega pin | Target UPDI pin | Notes |
|---|---|---|---|
| DATA | D42 | UPDI (often shared with RESET) | Single-wire open-drain UPDI; add an external pull-up (e.g. 4.7 kΩ) to target VDD |
| GND | GND | Target GND | Common ground |
| VCC | External target VDD supply | Target VCC/AVCC | **Never Mega-driven**; 5 V or 3.3 V per part |
| CLK, RESET | D41, D43 | Not connected | Firmware sets them to inputs for UPDI |

- The UPDI line is open-drain: the Mega drives low for 0 and releases to the
  pull-up for 1; the target drives responses/ACK on the same wire. Use short
  leads and the external pull-up to target VDD.
- **3.3 V-class UPDI parts:** Mega 2560 I/O is 5 V, so use a level-safe
  bidirectional adapter (for example a BSS138-style pass-MOSFET shifter with
  pull-ups to the target 3.3 V rail, or an equivalent open-drain-compatible
  shifter). Use an external 3.3 V target supply; never connect target VCC to
  a Mega pin or to the 5 V shield VCC pin.
- **No 12 V HV-UPDI activation:** `XPRG_PARAM_12V_UPDI_ACTIVATION=1` is
  rejected with `XPRG_ERR_ILLEGAL_PARAM`; never connect the +12 V reset rail
  or a 12 V supply to D42 or the target UPDI pin. A locked UPDI device can be
  unlocked in software by setting `CHIP_ERASE_TO_ENTER=1` before `ENTER`
  (uses the `NVMErase` key and erases the chip, clearing the lock); a part
  whose UPDI fuse has been disabled needs a separate HV-UPDI programmer.
- **Read-only validation path:** stock avrdude 8.3 cannot select XPROG over
  this firmware's serial `STK500_2` identity (same limitation as TPI/PDI), and
  `tools/xprog_pdi_smoke.py` is PDI-only. There is no dedicated read-only UPDI
  smoke helper yet; hardware checks require a custom/generic STK500v2/XPROG
  client (or the host simulator/tests). Exact UPDI commands/parameters are in
  [`../protocol-reference.md`](../protocol-reference.md).

## 4. HVSP direct header (profile 12 / 13)

The bare firmware has no ZIF package selection. HVSP `ENTER` automatically
selects the compile-time profile:

- **Profile 12 (default, `ATMEGAPROG_BARE_HVSP_PACKAGE=12`)**: 8-pin
  ATtiny25/45/85.
- **Profile 13 (`-DATMEGAPROG_BARE_HVSP_PACKAGE=13` build flag)**: 14-pin
  ATtiny24/44/84. Add the flag to the PlatformIO `bare_atmega64a`
  `build_flags` (or Arduino compiler flags), rebuild and flash firmware.
  No runtime package command is needed.

All HVSP pins use the same shared serial pins: D44 = SCI (logical 31),
D45 = SDI (32), D46 = SII (33), D47 = SDO (34). Target VCC is external
5.00 V from the external target VDD supply; target GND is common; **target
RESET must be connected to the existing D39/D40 reset-driver output
`HVPP_Reset`**, never to a Mega GPIO. The same all-MOSFET all-protocol
reset driver (Q1 IRF9540N/IRF4905 high-side driven by Q2 IRLZ44N, Q3
IRLZ44N low-side sink) provides HVSP 12 V/sink reset with the non-overlapping
2 µs dead-time sequence used by HVPP.

### Profile 12: ATtiny25/45/85 in 8-pin DIP/SOIC (verify package marking)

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
ENTER and releases PEN2/SDO to inputs after HV is applied.

### Profile 13: ATtiny24/44/84 in 14-pin DIP/SOIC (verify package marking)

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
reserved and stays input. Verify the exact target datasheet pinout for the
package variant before inserting a spare.

### Reset selection and decoupling

Use a 100 nF decoupling capacitor at target VCC/GND. Because the HVPP
ATmega64A fixture and the HVSP header share the `HVPP_Reset` net, fit a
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
  the right voltage: **5.00 V** for ATmega64A/ATmega644/classic AVR/HVSP/tiny TPI;
  **3.30 V + level-safe adapter** for XMEGA PDI. Never apply 5 V to an
  XMEGA.
- Never connect `HVPP_Reset` (12 V/sink node) to a Mega GPIO; only D39/D40
  drive the reset circuit, and the target RESET pin connects only to the
  reset-driver output through the selector jumper.
- Follow the S / S* / A stop rules in
  [`bringup_checklist.md`](bringup_checklist.md): stop the step (S), stop
  all and remove power (S*) on unexpected identity/current/heat/HV fault,
  and abort/escalate (A) for any safety hazard or risk to the original chip.
- Hardware testing is still pending; record all scope/avrdude/serial results
  on the checklist sign-off table.
