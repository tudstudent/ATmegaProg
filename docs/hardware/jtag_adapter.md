# JTAG wiring, pin maps and level safety (classic AVR and XMEGA)

The firmware implements JTAG on both frontends through XPROG mode JTAG
(`CMD_XPROG_SETMODE` mode `1`, then the normal `CMD_XPROG` `0x50` commands;
see [`../protocol-reference.md`](../protocol-reference.md)):

- **XMEGA (default variant `2`)**: PDICOM 9-bit frames carrying the PDI/NVM
  byte protocol (programming only; XMEGA JTAG does not expose AVR-style OCD).
- **Classic AVR (variant `1`)**: the complete classic AVR JTAG surface:
  `PROG_COMMANDS` programming (both page-mode generations, EEPROM/fuse/lock/
  signature/OSCCAL, chip erase), **IEEE 1149.1 boundary scan** (`BS_*`
  vendor commands `0x30`–`0x34`: IDCODE/BYPASS/EXTEST/SAMPLE-PRELOAD/
  AVR_RESET, raw IR/DR scans up to 1024 bits, multi-device chains), and the
  **complete classic AVR JTAG OCD debugger** (`OCD_*` vendor commands
  `0x40`–`0x4F`: enter/leave, halt/continue/single-step/reset/run-to/
  wait-stop, word PC read/write, CPU registers/SREG/SP/SRAM/data space, flash
  profile-specific IR `0x0A` reads and SPM page write, EEPROM EECR access,
  four hardware comparators with PDMSB/PDSB range-mask mutual exclusion,
  change-of-flow/step/software-BREAK stop causes, raw OCD register access,
  one-word `EXEC_INSTR`), generic over classic OCD revisions 1..4 (rev2
  hardware-validated on ATmega64A, rev1 experimental rev2-like without
  BREAK software breakpoints, rev3/4 OpenMUPP sequences host-model-tested
  only; unknown IDCODE requires an explicit `JTAG_OCD_REVISION` override),
  plus the host GDB RSP stub helper `tools/avr_jtag_gdbstub.py`. A built-in
  PROGMEM table covers all **55 unique signatures / 81 avrdude `PM_JTAG`
  classic parts** (cited sources in `tools/classic_jtag_bsdl.json`): at
  programming/BS/OCD ENTER the IDCODE part number selects the row and
  auto-populates flash page size/mode, EEPROM page size, OCD revision,
  OCDR/SREG/SP/SPMCSR (incl. extended-data address for ATmega64/128, written
  with one-word `LDI r27/r26` + `ST X,r16` in the OCD debug path)/RAMPZ/
  EEPROM I/O addresses, SPM PC and (for the 54 rows / 80 parts that carry
  them) BSR/IR/opcodes with zero per-device `SET_PARAM`;
  explicit host `SET_PARAM` overrides win and unknown/custom parts keep the
  host-supplied path (OCD additionally needs an explicit revision). Of the 55 rows / 81 parts, 54 rows / 80 parts carry
  BSR/IR/opcodes; `USERCODE` remains host-supplied (not defined by the cited
  AVR BSDL/datasheets), ATmega406 stores `bsBsrBits=0` (the cited datasheet
  2548F §26/§28.7.5 in `tools/classic_jtag_bsdl.json` records no
  boundary-scan chain/BSDL; repo-cited, not independently re-checked) and
  needs a host BSR length, and >128 KiB parts
  (ATmega2560/2561/256RFR2/2564RFR2) tabulate `JTAG_SPM_PC=0` so OCD flash
  writes fail cleanly under the 16-bit PC model.

Boundary scan and OCD are separate sessions from classic JTAG programming:
`BS_ENTER` (0x30) and `OCD_ENTER` (0x4E) require `progMode == NONE` and cannot
overlap `ENTER_PROGMODE` or each other; `BS_LEAVE` (0x34) returns the TAP and
pins to idle, and `OCD_LEAVE` (0x4F) / `LEAVE_PROGMODE` clears breakpoints,
releases the CPU to run, resets the TAP and releases pins. All validate
configuration before driving pins and never drive target VCC.
The JTAG wiring schematic (SVG/PNG/PDF) is
[`schematics/jtag_wiring.svg`](schematics/jtag_wiring.svg) (renders and
protocol index in [`schematics/README.md`](schematics/README.md)).
JTAG needs four signals plus ground:

| Signal | Direction (programmer) | Notes |
|---|---|---|
| TCK | output | test clock, idles LOW; firmware bit-bang half period is set by `XPRG_PARAM_JTAG_HALF_US` (1..50 µs, default 2 µs ≈ 250 kHz) |
| TMS | output | test mode select, idles HIGH; TAP reset = 5 TCK edges with TMS HIGH |
| TDI | output | test data in, LSB first |
| TDO | input | test data out; high-Z input on the Mega, **10 kΩ pull-up to target VDD required** (target drives it on falling TCK and tri-states it otherwise) |
| GND | reference | common ground with the target supply |

### TAP bias / pull-up and pull-down requirements

| Signal | Bias to fit | Why |
|---|---|---|
| **TDO** | **10 kΩ pull-up to target VDD (required)** | TDO is tri-stated outside `Shift-IR`/`Shift-DR` and has **no internal pull-up**. The ATmega64A datasheet (DS8160 §14.8.7, §29.3) explicitly says TDO must be connected to a pull-up resistor (or the next device's pulled-up TDI). It also keeps the Mega input from floating and avoids extra current. |
| **TMS** | optional 10 kΩ pull-up to target VDD | Target has an internal pull-up when JTAG is enabled; firmware drives idle HIGH. External pull-up keeps the TAP input HIGH when undriven. |
| **TDI** | optional 10 kΩ pull-up to target VDD | Target has an internal pull-up when JTAG is enabled; firmware drives idle HIGH. External pull-up keeps the input HIGH when undriven. |
| **TCK** | optional 10 kΩ pull-down to GND (recommended board default) | Firmware drives TCK LOW while active; the target has an internal pull-up, so a pull-down keeps TCK LOW and quiet while the Mega pins are Hi-Z/reset. Do **not** fit a pull-up on TCK. |
| **Series** | **220–330 Ω (330 Ω recommended) in series on each of D4–D7** | **Required for final/reused wiring.** Limits clamp-diode back-feed current if a powered target drives a line while the Mega is unpowered/reset/bootloader. Fit the TDO series resistor after the TDO pull-up (target side). |

Values of 1 kΩ–10 kΩ are normally acceptable for bias resistors; 10 kΩ is
the usual default.
On 3.3 V XMEGA targets fit TDO/TMS/TDI biases to the **target 3.3 V rail** (or
through the level-safe adapter), never to 5 V; do not enable a 5 V Mega
internal pull-up on a 3.3 V TDO net. For a multi-device chain only the final
TDO returning to the Mega needs the programmer-side pull-up; each upstream
TDO is pulled up by the next device's TDI.

The TDO pull-up was the missing item in earlier bench wiring: without it the
standalone Mega ATmega64A JTAG path failed IDCODE entry. With a 10 kΩ TDO
pull-up the standalone ATmega64A classic JTAG read/write/boundary-scan run
passed (`atmega64a_jtag_validation.md`).

There is no TRST pin on AVR/XMEGA; TAP reset is done with TMS HIGH for five
TCK cycles. Classic AVR uses the `AVR_RESET` JTAG instruction (not a separate
nSRST wire). Firmware **never drives target VCC** and **never puts 12 V on
any JTAG line**. Supply the target from an external bench supply at its own
voltage and keep the supply current-limited for first bring-up.

## Pin maps

### Shield frontend (`shield`, logical ZIF40 positions)

A passive JTAG adapter is wired to these fixed logical ZIF40 positions
(`src/frontends/frontend_shield.h`, `JTAG_PIN_*`):

| Logical ZIF pin | AVR port/bit | Signal |
|---:|---|---|
| 5 | PF5 | TCK (output) |
| 6 | PF6 | TMS (output) |
| 7 | PF7 | TDI (output) |
| 8 | PK0 | TDO (input) |
| 40 | PB0 | GND (driven LOW) |
| 1 | PF1 | target VCC — forced input/high-Z at every JTAG ENTER; **do not connect target VCC here** |

The existing XPROG adapter (pins 1–4/40 for TPI/PDI/UPDI) is unchanged. For
JTAG use a separate passive JTAG header/adapter on pins 5–8 and 40 (or
documented spare pads wired to the same port pins); do not reuse the XPROG
CLK/DATA lines as JTAG signals. ZIF pins 5–8 are ordinary Mega GPIOs, not
the 4053 high-voltage paths; keep the 12 V HV switch disabled and never
connect a target while HV is applied. The JTAG engine does not call the
4053/HV setup, sets GND low, and leaves every control pin as an input after
`LEAVE_PROGMODE` or failed ENTER.

### Bare Mega 2560 frontend (`bare_mega2560`)

Direct-wire JTAG header on spare digital pins D4–D7
(`src/frontends/frontend_bare.h`, `JTAG_PIN_*`):

| Signal | Arduino pin | AVR port/bit | Logical ID |
|---|---|---:|---:|
| TCK | D4 | PG5 | 41 |
| TMS | D5 | PE3 | 42 |
| TDI | D6 | PH3 | 43 |
| TDO | D7 | PH4 (input) | 44 |
| GND | Mega GND header | — | (hardwired; logical GND 20 is a no-op placeholder) |
| target VCC | external supply only | — | (logical VCC 19 is a no-op placeholder) |

D4–D7 are disjoint from the bare HVPP fixture (D22–D40), reset driver
(D39/D40), XPROG header (D41–D43), HVSP header (D44–D49/A8/A9) and ISP
header (D50–D53), so all interfaces can stay wired. `frontendInit()` and
`frontendDisconnect()` release D4–D7 to inputs/low along with the other
extended pins. Target VCC is always external and never driven by the Mega.

**Classic ATmega64A (64-lead) target-side wiring example (bench-verified):**

| ATmega64A signal | Pin | Mega pin | External passive part |
|---|---:|---|---|
| PF4 / TCK | 57 | D4 / PG5 | optional 10 kΩ pull-down to GND; optional 33–100 Ω series |
| PF5 / TMS | 56 | D5 / PE3 | optional 10 kΩ pull-up to target +5 V; optional 33–100 Ω series |
| PF7 / TDI | 54 | D6 / PH3 | optional 10 kΩ pull-up to target +5 V; optional 33–100 Ω series |
| PF6 / TDO | 55 | D7 / PH4 | **10 kΩ pull-up to target +5 V (required)** |
| RESET | 20 | leave unconnected | internal pull-up; JTAG reset is TMS HIGH for 5 TCK clocks |
| VDD / AVCC | 21, 52, 64 | external +5 V only | common ground on pins 22, 53, 63 |
| XTAL1 | 24 | D13 / PB7 if fuses require external clock | ~8 MHz Timer1 clock; set `PARAM2_CLOCK_CONF=0xD000` once per Mega boot |

Fit R_TDO at the target TDO pin (before any optional series resistor), so
the tri-stated target output and the Mega input are both pulled HIGH when
not shifting. ATmega64A internal pull-ups exist on TCK/TMS/TDI only, not on
TDO; the external TDO pull-up is what makes standalone Mega JTAG work.

## Multi-device JTAG scan chains

For a chain of `N` devices (1..16), daisy-chain the JTAG data path while
sharing TCK, TMS and GND:

```
Mega TDI -> TDI of device N-1 -> ... -> TDO of device N-1
         -> TDI of device N-2 -> ... -> TDO of device 1
         -> TDI of device 0 (closest to TDO) -> TDO of device 0 -> Mega TDO
```

In other words programmer TDI goes to the TDI of the device farthest from
the programmer's TDO, each device's TDO feeds the next device's TDI toward
the programmer, and the last device's TDO returns to Mega TDO. Chain
position is counted **from TDO**: position `0` is the device whose TDO drives
Mega TDO (its data shifts out first); position `N-1` is the device whose TDI
is driven by Mega TDI. Configure the chain before `ENTER_PROGMODE`:

- `XPRG_PARAM_JTAG_CHAIN_LEN` (`0x0B`, default `1`): number of devices `N`
  (1..16; out of range `XPRG_ERR_ILLEGAL_PARAM`).
- `XPRG_PARAM_JTAG_CHAIN_POS` (`0x0C`, default `0`): selected target position
  counted from TDO, `0..N-1`. Keep `pos < len`; setting a length `<=` the
  current position or a position `>=` the current length is rejected with
  `XPRG_ERR_ILLEGAL_PARAM`.

The firmware clocks `4*N` IR bits (target instruction at offset `4*pos`, all
other devices `BYPASS=0xF`), `W+(N-1)` bits for a `W`-bit target DR scan and
`32*N` bits for the post-reset IDCODE read, extracting target data at the
same TDO offset `pos` and validating only the selected target's Atmel
IDCODE. Other chain devices only need standard IEEE 1149.1 BYPASS/IDCODE
behaviour and must be level-compatible with the shared 3 V/5 V signalling
rules below. Chain bypass adds `N-1` clocks per scan; timing and level
safety are otherwise unchanged. See [`../protocol-reference.md`](../protocol-reference.md#jtag--classic-avr-and-xmega-through-xprog-mode-1)
for the exact offset math.

## Level safety: 3.3 V XMEGA vs 5 V classic AVR

The Mega 2560 I/O is 5 V logic.

- **Classic AVR JTAG** (ATmega16/32/64/128/1280/2560 and other 5 V
  JTAG-capable classic parts): direct wiring is acceptable when the target is
  powered at 5 V (or at a voltage within its datasheet limits) and shares
  ground with the Mega. Series resistors (e.g. 33–100 Ω) on TCK/TMS/TDI
  reduce ringing and fault current. The target must have a JTAG-capable
  clock/fuse configuration (JTAGEN programmed; for some parts the JTD bit
  must be clear or RESET pulsed as described in the datasheet).
- **3.3 V-class JTAG targets (any family)**: target I/O is 3.3 V-class and
  not 5 V-tolerant. Do **not** wire Mega outputs directly to TCK/TMS/TDI at
  5 V. **Generic solution: TXS0108E auto-direction level converter** on
  TCK/TMS/TDI/TDO — VCCA = target 3.3 V rail, VCCB = Mega 5 V, OE high to
  VCCA, common GND, 100 nF at VCCA and VCCB; target-side signals ≤3.3 V
  (never >3.6 V), pull TDO up to target 3.3 V side. The same TXS0108E is a
  generic solution for push-pull SPI/ISP lines on 3.3 V targets. **TXS0108E
  is NOT applicable to PDI** (PDI_DATA needs BSS138/2N7002 pass-MOSFET +
  pull-ups; PDI_CLK uses divider/74LVC). Fallback level-safe options: a
  3.3 V buffer such as 74LVC125/74LVC244 powered from the target 3.3 V rail
  (5 V-tolerant inputs, 3.3 V outputs), or a resistive divider (1 kΩ series
  + 2 kΩ to target GND) plus a Schottky clamp, or a BSS138 stage per line.
  TDO driven at 3.3 V exceeds the Mega's 0.6×VCC ≈ 3.0 V VIH, so use the
  TXS0108E TDO channel or a 5 V-powered 74AHCT125 (TTL-compatible input) for
  full 5 V margin. Power any shifter from the same external target supply so
  no pin is driven above its rail. **Never** connect target VCC to the
  shield's switched VCC pin or any Mega output; **never** connect 12 V to
  JTAG pins.
- Before connecting, power the target from an external supply, verify 3.3 V
  (XMEGA) or 5 V (classic AVR) at the target, and check common ground.
  Do not hot-plug the JTAG cable while the Mega is actively driving pins.
  If the target is unpowered, the Mega's driven TMS/TDI/TCK high levels can
  back-feed through protection diodes; use series resistors and enter/leave
  only with the target powered (or keep a single series resistor on each
  line).
- XMEGA JTAG requires Fuse Byte 4 `JTAGEN` programmed and `MCUCR.JTAGD`
  clear (factory default). If JTAG is disabled, use the PDI engine instead
  (PDI is available on all XMEGA parts; JTAG only on JTAG-capable ones).
- Use short wires (preferably ≤ 10–15 cm) for TCK and keep the ground return
  adjacent. **Fit the required 10 kΩ TDO pull-up to target VDD** (see “TAP
  bias” above). Optional 10 kΩ pull-ups to target VDD on TMS/TDI are harmless
  but not required (the TAP pins have internal pull-ups on enabled XMEGA
  devices); an optional 10 kΩ TCK pull-down to GND keeps TCK idle LOW.

## Host interface and mode distinction

`XPRG_MODE_JTAG` (`1`) is accepted by `CMD_XPROG_SETMODE` on both
frontends (`FrontendCaps.hasJtag = true`). The target family is selected with
the documented vendor parameter `XPRG_PARAM_JTAG_VARIANT` (`0x09`, 1 byte):

- `2` (default, XMEGA): XMEGA JTAG via the PDICOM instruction (`IR=0x7`),
  carrying the same PDI controller byte protocol and using the standard
  XPROG commands and `NVMBASE`/`EEPPAGESIZE` parameters. This is the
  STK600 XPROG JTAG behaviour used by avrdude `stk600_xprog_program_enable()`
  when `is_xmegajtag(p)` is true, so a host that selects `XPRG_MODE_JTAG`
  without sending the vendor variant parameter gets XMEGA JTAG.
- `1` (classic AVR): classic AVR JTAG TAP instructions and 15-bit
  `PROG_COMMANDS` programming instructions. Classic AVR hosts must send
  `SET_PARAM` `XPRG_PARAM_JTAG_VARIANT=1` before `ENTER_PROGMODE`.

Both modes verify the 32-bit IDCODE read after TAP reset (LSB = 1 and Atmel
manufacturer ID `0x01F` in bits 11:1); failure returns `XPRG_ERR_FAILED`,
releases the pins and leaves `progMode` NONE. The captured IDCODE and the
active variant are available to the host with the vendor subcommand
`XPRG_CMD_JTAG_GET_IDCODE` (`0x10`) while a session is active. TCK speed
is selected with `XPRG_PARAM_JTAG_HALF_US` (`0x0E`, 1..50 µs, default `2` µs
≈ 250 kHz); every classic/XMEGA TAP operation honors it. Keep the default
unless the target clock is slow (classic AVR requires TCK ≤ target clock/4;
XMEGA has its own TCK low/high limits). Multi-device chains use
`XPRG_PARAM_JTAG_CHAIN_LEN` (`0x0B`) and `XPRG_PARAM_JTAG_CHAIN_POS`
(`0x0C`) as described in the multi-device chain section above.

Classic AVR flash page size is configured with `XPRG_PARAM_JTAG_PAGESIZE`
(`0x0A`, pre-ENTER default 256 bytes; must be a power of two ≤ 256) and
EEPROM page size with `XPRG_PARAM_EEPPAGESIZE`; the built-in classic JTAG
table fills both from avrdude for the detected IDCODE (host values win).
Classic AVR flash page transfer mode is selected with
`XPRG_PARAM_JTAG_PAGE_MODE` (`0x0D`, also table-filled by IDCODE):

- `1`: ATmega16/16A/32/32A/64/64A/128/128A/S128/162 and ATmega324PB
  virtual `PROG_PAGELOAD`/`PROG_PAGEREAD` page registers (continuous scan
  stream, 8-bit read latency). Do not use this mode for FDBR parts.
- `2`: ATmega16U4/32U4/AT90USB/AT90CAN and the remaining tabulated families
  (ATmega164/324/644/1284, ATmega165/169/325/329/645/649, ATmega640/1280/
  2560, ATmega1281/2561, ATmega406, ATmega128RFA1/RFR2) 8-bit Flash Data Byte
  Register (one 8-bit DR scan per byte through Update-DR, low/high byte
  alternation, ≥11 TCK cycles between Update-DR states, immediate Capture-DR
  reads with no 8-bit latency). Do not use this mode for virtual-page-register
  parts; override manually for custom/unknown devices.

See [`../protocol-reference.md`](../protocol-reference.md) for the full
classic AVR memory-type/address map (`APPL`, `EEPROM`, `FUSE` 0/1/2,
`LOCKBITS`, `FACTORY_CALIBRATION` 0..2 signature and 0x100 OSCCAL) and
vendor command semantics.

Stock avrdude's serial `STK500_2` identity cannot select XPROG (same
existing host-tooling caveat as TPI/PDI/UPDI); XMEGA JTAG uses the standard
XPROG command set and classic AVR JTAG uses the documented vendor
parameters/mapping above. A custom STK500v2/XPROG host client or the host
simulator/tests drive the firmware for both variants. Host-side verification
is complete in the test suite; hardware bring-up on real chips is still
pending per [`bringup_checklist.md`](bringup_checklist.md).

## Classic AVR boundary scan

Boundary scan uses the same four JTAG wires and `XPRG_MODE_JTAG`; it is
independent of `ENTER_PROGMODE` and requires `progMode == NONE`. Typical host
flow:

1. `SETMODE` JTAG, `SET_PARAM` `JTAG_VARIANT=1`, optional chain/TCK params.
2. No per-device BSDL `SET_PARAM` is required for the 55 tabulated signatures
   (81 parts; 54 rows / 80 parts carry BSR/IR/opcodes in the table, while
   ATmega406 stores `bsBsrBits=0` and needs a host BSR length): `JTAG_BS_ENTER`
   applies the IDCODE-selected row (BSR length, 4-bit IR, public opcodes;
   sources in `tools/classic_jtag_bsdl.json`).
   Optional host overrides: `JTAG_BSDL_PART` (0 auto via IDCODE, 1 expect
   ATmega128, 2 expect ATmega16), `JTAG_BSDL_BSR_LEN` (0..1024 bits; nonzero
   explicit length wins), `JTAG_BSDL_IR_LEN` (1..32, default 4), and
   `JTAG_BSDL_OPCODE` (class 0 EXTEST, 1 IDCODE, 2 SAMPLE/PRELOAD, 3 BYPASS,
   4 USERCODE, 5 AVR_RESET) for custom devices/USERCODE.
3. `JTAG_BS_ENTER` (0x30) validates configuration, clears any previous table
   selection, resets the TAP, checks the Atmel IDCODE and resolves the
   boundary-register length (host `BSR_LEN` > built-in row > none). Table
   examples: ATmega128 (part `0x9702`) = 205 bits (ATmega128 datasheet
   Table 106), ATmega16 (`0x9403`) = 141, ATmega16U4 (`0x9488`) = 89,
   ATmega324PB (`0x9517`) = 59, ATmega2560 (`0x9801`) = 165, AT90CAN/USB =
   201/89. ATmega406 (`0x9507`) stores `bs_bsr_bits = 0`: the cited ATmega406
   datasheet 2548F §26/§28.7.5 in `tools/classic_jtag_bsdl.json` records no
   boundary-scan chain/BSDL (repo-cited, not independently re-checked), so
   `BS_ENTER` fails cleanly unless the host supplies `JTAG_BSDL_BSR_LEN`;
   unknown/custom IDCODEs likewise need host BSR/opcode values. `USERCODE` is not defined by the cited AVR BSDL/datasheet sources,
   so that class is rejected until the host supplies the opcode; HIGHZ is not
   an AVR instruction (AVR_RESET tri-states pins). `XPRG_CMD_GET_DEVICE`
   (kind `4`) reports the selected row while the boundary session is active.
4. `JTAG_BS_LOAD_IR` (class), then `JTAG_BS_SCAN_DR` (bits 1..1024 + TDI
   bytes LSB-first) or `JTAG_BS_SCAN_IR` (raw IR length scan). Boundary data
   is raw LSB-first bits in the device's boundary-scan order; use the BSDL
   cell map to interpret pins. Multi-device chains use the 4-bit IR/BYPASS
   convention with `JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS`; other devices receive
   BYPASS `0xF` in IR and contribute one bypass bit in DR scans.
5. `JTAG_BS_LEAVE` (0x34) resets the TAP and releases all JTAG pins
   (idempotent/pin-silent if no boundary session is active).

## Classic AVR JTAG OCD debugger

The OCD debugger attaches through the classic private JTAG instructions
(`0x08` Force Break, `0x09` Run, `0x0A` Execute AVR Instruction, `0x0B`
Access OCD Registers, `0x0C` AVR_RESET on the 4-bit IR). Requirements and
host flow:

- **Target preconditions:** classic AVR with JTAG/OCD capability, **OCDEN fuse
  programmed and lock bits clear** (ATmega128 datasheet p. 250: otherwise
  Force Break/OCD are disabled), external target VCC, JTAGEN enabled and JTD
  clear, TCK within the target's JTAG clock limit (default 250 kHz).
- **Host configuration:** `SETMODE` JTAG and `SET_PARAM` `JTAG_VARIANT=1`.
  For the 55 tabulated signatures (81 parts) `OCD_ENTER` applies the
  IDCODE-selected row automatically: `JTAG_OCDR_ADDR` (`idr`: 0x22 on
  ATmega128/64, 0x31 on most others), `JTAG_SREG_ADDR`, `JTAG_SPL_ADDR`,
  `JTAG_SPH_ADDR`, `JTAG_SPMCSR_ADDR` (low-I/O `OUT` address or extended
  data-space address such as 0x68 on ATmega64/128 written with `STS`),
  `JTAG_RAMPZ_ADDR`, `JTAG_EEPROM_REGS`, `JTAG_SPM_PC`, `JTAG_EEPROM_PAGE_SIZE`,
  `JTAG_EEPROM_MODE` and `JTAG_PAGESIZE` — **zero per-device `SET_PARAM`**.
  Explicit host values override table fields (an explicit host
  `JTAG_SPMCSR_ADDR` clears any tabulated extended data address; `SPM_PC`
  must point into a section where SPM can run); unknown/custom parts use the
  pre-enter defaults plus host-supplied parameters. `JTAG_SPM_DELAY_MS`,
  `JTAG_EEPROM_DELAY_MS` and `JTAG_EEPROM_READY_TIMEOUT_MS` remain
  host/default-configured.
- **Attach:** `OCD_ENTER` (0x4E) asserts Force Break, enables OCDR, clears
  BCR/comparator registers, reads BSR and PC, and returns the 4-byte status
  record. `OCD_LEAVE` (0x4F) or `LEAVE_PROGMODE` clears breakpoints, resumes
  the target (Run) and releases the pins; the target is never left stopped in
  debug state.
- **Control:** `OCD_GET_STATUS`, `OCD_HALT`, `OCD_CONTINUE` (flags + wait_ms),
  `OCD_STEP`, `OCD_RESET` (pulses `AVR_RESET` and stops at reset vector),
  `OCD_READ_PC`/`WRITE_PC` (16-bit word PC), `OCD_RUN_TO`, `OCD_WAIT_STOP`,
  `OCD_EXEC_INSTR` (one-word opcodes only), raw `OCD_READ_OCD_REG`/
  `OCD_WRITE_OCD_REG`.
- **Comparators:** `OCD_SET_HWBP`/`OCD_GET_HWBP` expose four slots:
  PSB0/PSB1 (program breakpoints on PSB0/PSB1), PDMSB (X: data read/write/
  access or program) and PDSB (Y: same plus range modes 5..8 with a 16-bit
  mask stored in PDMSB under `BCR.BMASK`). **Genuine limit:** PDMSB is shared
  with the PDSB range mask, so slot 2 cannot be enabled while slot 3 uses a
  range mode and range modes are rejected while slot 2 is enabled. Stop
  causes are decoded from BSR (software BREAK, comparators, step, flow,
  Force Break).
- **Memory:** while stopped, `READ_MEM`/`WRITE_MEM` accept `DATA` (data space,
  ≤256 bytes), `JTAG_REGS` (`0x0B`, r0..r31), `APPL`/`BOOT` (byte-address
  flash through the profile IR `0x0A` read path, SPM page erase/program with
  partial-page read-modify-write and optional RAMPZ; no injected LPM/ELPM)
  and `EEPROM` (byte-wise EECR with EEPM modes, EERE 4-cycle latency and
  EEPE ready polling). CPU context (PC, r0..r31, SREG, SP, RAMPZ and EIND on
  rev3/4) is saved and restored around access using the profile PC write.
  Fuses/lockbits/signature are not available during debug; leave OCD and use
  classic JTAG programming.
- **Limits (genuine):** only OCD revision 2 has firmware hardware evidence
  (ATmega64A bench validation); rev1 is experimental rev2-like without BREAK
  software breakpoints; rev3/4 follow the OpenMUPP hardware-tested
  sequences but are host-model-tested only in this firmware. Rev3/4 wire
  fields are 16/22 bits (PC-11 WDR/EIND/EIJMP writeback, nonzero-field
  flash reads, rev4 regs 4..7, idle 0xC000/step 0xA000 BCR; OpenMUPP issues
  #105 rev3 128 KiB word 0 and #123 last-word PC wrap remain). The vendor
  XPROG PC/status and `JTAG_SPM_PC` API is 16-bit, so for the >64K-word
  flash parts (ATmega2560/2561/256RFR2/2564RFR2) the table sets
  `JTAG_SPM_PC = 0` and OCD flash writes fail cleanly before pin activity,
  while rev4 flash reads use the full 22-bit wire word address without
  aliasing. BCR bit 14 is FreeICE's recorded rev2 break PC-read offset
  selector; OpenMUPP rev3/4 treat bits 15/14 as opaque idle/step upper bits
  with keep mask 0x9FFC. Four comparators with the PDMSB/range-mask
  exclusion; classic AVR CPU EEPROM has no page buffer, so EEPROM is
  byte-programmed via EECR with EEPM modes and EEPE ready polling, while
  `JTAG_EEPROM_PAGE_SIZE` (table-filled from avrdude EEPROM page size, host
  overridable) groups/splits write chunks at the configured page boundaries
  and commits each chunk byte-by-byte (CPU interface has no page register;
  page buffer exists only in parallel/SPI/JTAG programming interfaces). `USERCODE` opcode and cell-to-pin mapping remain
  host-supplied/raw scans; ATmega406 stores `bsBsrBits=0` and needs a host
  `JTAG_BSDL_BSR_LEN` (cited datasheet 2548F §26/§28.7.5 records no
  boundary-scan chain/BSDL; repo-cited, not independently re-checked); all
  other I/O addresses and BSR/IR/opcodes are tabulated for supported parts
  and host-supplied only for unknown/custom devices or explicit overrides.
- **GDB:** `tools/avr_jtag_gdbstub.py --self-test` runs offline; hardware
  mode needs `--allow-debug`, `--port COMx` and optional part parameters for
  the host-side stub's own memory-map decisions (see `--help`; defaults are
  ATmega16/32/64-style I/O addresses, e.g. add `--ocdr 0x22` for ATmega128,
  plus `--flash-size/--flash-page/--spm-pc/...`). The firmware side still
  needs no per-device `SET_PARAM` for tabulated parts because the table is
  applied automatically at `OCD_ENTER`.
  It maps four hardware breakpoint slots, watchpoints on slots 2/3 (kind 1
  only), software `BREAK` breakpoints with two-word step-over, `Ctrl-C`,
  reset and clean detach; connect with `target remote :3333`.

## Primary sources

- IEEE 1149.1 TAP state machine and scan conventions (4-bit IR, LSB first);
  TDO changes only on falling TCK and is tri-stated outside shift states.
- ATmega64A datasheet DS8160 §14.8.7 (“The TDO pin is left floating … must
  therefore be connected to a pull-up resistor”), §18.3.6/Table 18-19
  (internal pull-ups on PF7/TDI, PF5/TMS, PF4/TCK; none on PF6/TDO) and
  §29.3. Hardware validation: [`atmega64a_jtag_validation.md`](atmega64a_jtag_validation.md).
- Microchip/Atmel XMEGA A/AU Manual (doc8077 / Atmel-8331) sections
  28 (IEEE 1149.1 JTAG: IR 4-bit, IDCODE 0x3, PDICOM 0x7, 9-bit PDICOM data
  register) and 29 (PDI physical layer / JTAG frames: 8 data bits LSB-first
  + even parity, BREAK 0xBB+P1, DELAY 0xDB+P1, EMPTY 0xEB+P1, TDI/TDO timing,
  BREAK resynchronization), plus XMEGA datasheet JTAGEN/JTAGD notes.
- ATmega128 datasheet (doc2467) "Programming Via the JTAG Interface",
  Table 130 JTAG Programming Instruction Set (chip erase, flash/EEPROM
  write/read, fuse/lock/signature/calibration sequences, PROG_PAGELOAD/
  PROG_PAGEREAD virtual page registers with first 8 read bits ignored).
- ATmega16U4/32U4 datasheet (doc7766F) §28.9.5 `PROG_PAGELOAD`,
  §28.9.6 `PROG_PAGEREAD`, §28.9.11 "Flash Data Byte Register" and
  §28.9.16/28.9.17 (8-bit Flash Data Byte Register, low/high alternation,
  Capture-DR immediate read, Update-DR page load, 11 TCK cycles between
  Update-DR states); AT90USB-class parts use the same scheme.
- Classic AVR boundary scan/OCD primary sources: ATmega128 datasheet (doc2467)
  §"JTAG Interface and On-chip Debug System" (OCD instructions/OCDR/OCDEN and
  lock bits p. 250, comparators pp. 249–250, boundary instructions pp. 254–255,
  boundary-scan order Table 106 pp. 265–271 = 205 cells); ATmega16/ATmega32/
  ATmega64A datasheets §"JTAG Interface and On-chip Debug System"; AVR060
  "JTAG ICE Communication Protocol" (2524B-AVR-12/03) pp. 4, 14–15 (16-bit
  PC, comparator roles/range mask, data read/write/access/program modes);
  FreeICE "AVR-OCD-Documentation" (2003) + JOSMA/JTAGICE traces
  (`Results-030401`: IR 0x08/0x09/0x0A/0x0B/0x0C, 21-bit OCD register write,
  raw AVR-Studio 5-bit read-latch/16-bit traces — not emitted by this
  firmware — `0xFFFF0000` PC read, OCDR readback, control bit 15) and FreeICE
  JAM `scanlen = 141` for ATmega16; Cornell ATmega644 JTAG Debugger (16-bit
  rev3 execute claim conflicts with OpenMUPP); OpenMUPP
  `docs/avr-jtag-ocd.md` + `src/avr/AvrJtagOcd.h`/`AvrJtagDebug.h` (rev3/4
  hardware-tested 32/38-bit IR 0x0A, 22-bit rev4 field, regs 4..7,
  nonzero-field flash reads/word-0 alias, OCDR second-scan/reg-D caveat,
  PC-11 WDR/EIND/EIJMP + five-instruction writeback, idle/step BCR, BREAK
  and flash-write sequences; open issues #105/#123; OpenOCD has no classic
  AVR JTAG OCD implementation and is not a source); PyAvrOCD
  `jtag1backend.py` measured BSR bits (X=bit2, Y=bit3, PSB0=bit5, step=bit7)
  and `MKI_PARTS` 16-bit-PC scope (ATmega2560 excluded); AVR
  instruction set/datasheets for SPM/OUT/IN/LD/ST/EIJMP and SPMCSR/EEPROM
  semantics; IEEE 1149.1 for TAP/boundary scan. Only OCD revision 2 has
  firmware hardware evidence (ATmega64A); rev1/3/4 are host-model-tested.
- avrdude git (`stk500v2.c` `stk600_xprog_program_enable()` XPRG_MODE_JTAG
  selection; `avrftdi.c` `avrftdi_jtag_*` and
  `avrftdi_jtag_paged_write`/`avrftdi_jtag_paged_read` 8-bit FDBR byte
  loops, with lines 1331-1341 noting the FDBR sequence is not for older
  ATmega128/64/32/16/162-style parts; `avrftdi_private.h` JTAG IR/DR
  opcodes and 15-bit command encodings). Independent implementation; no GPL
  code copied.
