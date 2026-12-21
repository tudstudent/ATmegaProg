# JTAG wiring, pin maps and level safety (classic AVR and XMEGA)

The firmware implements JTAG programming on both frontends through XPROG
mode JTAG (`CMD_XPROG_SETMODE` mode `1`, then the normal `CMD_XPROG` `0x50`
commands; see [`../protocol-reference.md`](../protocol-reference.md)).
The JTAG wiring schematic (SVG/PNG/PDF) is
[`schematics/jtag_wiring.svg`](schematics/jtag_wiring.svg) (renders and
protocol index in [`schematics/README.md`](schematics/README.md)).
JTAG needs four signals plus ground:

| Signal | Direction (programmer) | Notes |
|---|---|---|
| TCK | output | test clock, idles LOW; firmware bit-bang uses a 2 µs half period (~250 kHz) |
| TMS | output | test mode select, idles HIGH; TAP reset = 5 TCK edges with TMS HIGH |
| TDI | output | test data in, LSB first |
| TDO | input | test data out; high-Z input on the Mega, target drives it on falling TCK |
| GND | reference | common ground with the target supply |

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

### Bare Mega 2560 frontend (`bare_atmega64a`)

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

## Level safety: 3.3 V XMEGA vs 5 V classic AVR

The Mega 2560 I/O is 5 V logic.

- **Classic AVR JTAG** (ATmega16/32/64/128/1280/2560 and other 5 V
  JTAG-capable classic parts): direct wiring is acceptable when the target is
  powered at 5 V (or at a voltage within its datasheet limits) and shares
  ground with the Mega. Series resistors (e.g. 33–100 Ω) on TCK/TMS/TDI
  reduce ringing and fault current. The target must have a JTAG-capable
  clock/fuse configuration (JTAGEN programmed; for some parts the JTD bit
  must be clear or RESET pulsed as described in the datasheet).
- **XMEGA JTAG**: XMEGA is a 3.3 V-class device (VCC max 3.6 V) and its TAP
  pins are not 5 V-tolerant. Do **not** wire Mega outputs directly to XMEGA
  TCK/TMS/TDI at 5 V. Use a level-safe adapter: a 3.3 V buffer such as
  74LVC125/74LVC244 powered from the target 3.3 V rail (5 V-tolerant inputs,
  3.3 V outputs), a resistive divider (for example 1 kΩ series + 2 kΩ to
  target GND, giving ~3.3 V from 5 V) plus a Schottky clamp, or a BSS138
  level-shifter stage for each of TCK/TMS/TDI. TDO is driven by the XMEGA at
  3.3 V, which exceeds the Mega's 0.6×VCC ≈ 3.0 V VIH, but a 74AHCT125
  powered from 5 V (TTL input thresholds accept 3.3 V, output 5 V) can be
  used to restore full 5 V noise margin. Power any shifter from the same
  external target supply so no pin is driven above its rail. **Never**
  connect XMEGA VCC to the shield's switched VCC pin or any Mega output;
  **never** connect 12 V to JTAG pins.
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
  adjacent. Optional 10 kΩ pull-ups to target VDD on TMS/TDI are harmless
  but not required (the TAP pins have internal pull-ups on enabled XMEGA
  devices).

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
`XPRG_CMD_JTAG_GET_IDCODE` (`0x10`) while a session is active. Classic AVR
flash page size is configured with `XPRG_PARAM_JTAG_PAGESIZE` (`0x0A`,
default 256 bytes; must be a power of two ≤ 256) and EEPROM page size with
the existing `XPRG_PARAM_EEPPAGESIZE`. See
[`../protocol-reference.md`](../protocol-reference.md) for the full classic
AVR memory-type/address map (`APPL`, `EEPROM`, `FUSE` 0/1/2, `LOCKBITS`,
`FACTORY_CALIBRATION` 0..2 signature and 0x100 OSCCAL) and vendor command
semantics.

Stock avrdude's serial `STK500_2` identity cannot select XPROG (same
existing host-tooling caveat as TPI/PDI/UPDI); XMEGA JTAG uses the standard
XPROG command set and classic AVR JTAG uses the documented vendor
parameters/mapping above. A custom STK500v2/XPROG host client or the host
simulator/tests drive the firmware for both variants. Host-side verification
is complete in the test suite; hardware bring-up on real chips is still
pending per [`bringup_checklist.md`](bringup_checklist.md).

## Primary sources

- IEEE 1149.1 TAP state machine and scan conventions (4-bit IR, LSB first).
- Microchip/Atmel XMEGA A/AU Manual (doc8077 / Atmel-8331) sections
  28 (IEEE 1149.1 JTAG: IR 4-bit, IDCODE 0x3, PDICOM 0x7, 9-bit PDICOM data
  register) and 29 (PDI physical layer / JTAG frames: 8 data bits LSB-first
  + even parity, BREAK 0xBB+P1, DELAY 0xDB+P1, EMPTY 0xEB+P1, TDI/TDO timing,
  BREAK resynchronization), plus XMEGA datasheet JTAGEN/JTAGD notes.
- ATmega128 datasheet (doc2467) "Programming Via the JTAG Interface",
  Table 130 JTAG Programming Instruction Set (chip erase, flash/EEPROM
  write/read, fuse/lock/signature/calibration sequences, PROG_PAGELOAD/
  PROG_PAGEREAD virtual page registers with first 8 read bits ignored).
- avrdude git (`stk500v2.c` `stk600_xprog_program_enable()` XPRG_MODE_JTAG
  selection; `avrftdi.c` `avrftdi_jtag_*`; `avrftdi_private.h` JTAG IR/DR
  opcodes and 15-bit command encodings). Independent implementation; no GPL
  code copied.
