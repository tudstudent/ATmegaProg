# ATmega64A classic JTAG bench validation (bare Mega 2560, stock 16U2, 2026-12-26)

**Status: PASS** for classic AVR JTAG programming and boundary scan on the
spare ATmega64A using the bare Mega 2560 direct header, **standalone** (JTAGICE
mkII disconnected; no `VID_03EB` USB device present during the run), once a
**10 kΩ pull-up from TDO (ATmega64A pin 55) to target VDD (+5 V)** was fitted.

This is real target-level evidence, not a host-simulator result. XMEGA JTAG,
multi-device chains, classic JTAG OCD, the shield frontend and other target
parts remain separately tracked and are not claimed by this validation.

## Pull-up finding (wiring correction)

The ATmega64A has internal pull-ups on **TDI (PF7), TMS (PF5) and TCK (PF4)**
when `JTAGEN` is enabled, but **TDO (PF6) has no internal pull-up** and is
tri-stated outside `Shift-IR` / `Shift-DR`. The ATmega64A datasheet
(DS8160 §14.8.7 and §29.3) explicitly requires TDO to be connected to a
pull-up resistor (or the next device's pulled-up TDI).

Without that pull-up the Mega-only JTAG path failed IDCODE entry with TDO
floating; a parallel JTAGICE mkII session could still work. With a 10 kΩ
TDO→target VDD pull-up and the JTAGICE disconnected, the full read-only,
write/verify and boundary-scan runs below passed. The wiring documentation
now requires this pull-up (`jtag_adapter.md`,
`bare_all_protocols_wiring.md`, `schematics/jtag_wiring.*`).

## Bench setup

- **Programmer:** bare Arduino Mega 2560 R3 (no shield), stock 16U2 at
  115200 (`COM7`), firmware `bare_mega2560_stock` (90,056 B).
- **Target:** spare ATmega64A at external **5 V** VDD, common GND, RESET
  unconnected, fuses **lfuse `0xBF`, hfuse `0x97`, efuse `0xFF`, lock
  `0xFF`**.
- **Clock:** Mega **D13/PB7** clock output (Timer1 OC1C, configured with
  `PARAM2_CLOCK_CONF=0xD000` once per Mega boot) → ATmega64A **XTAL1 pin 24**
  (~8 MHz).
- **JTAG wiring:** Mega **D4/PG5 → pin 57 TCK**, **D5/PE3 → pin 56 TMS**,
  **D6/PH3 → pin 54 TDI**, **D7/PH4 → pin 55 TDO**, **Mega GND → target
  GND**, plus **10 kΩ TDO (pin 55 / D7) → target VDD (+5 V)**.
- **JTAGICE:** disconnected (verified no USB `VID_03EB` device present).

## Results

Read-only run:

- `ENTER_PROGMODE` (classic JTAG) PASS, `LEAVE_PROGMODE` PASS.
- `GET_IDCODE = 0x5960203F` (revision `5`, part `0x9602`, Atmel
  manufacturer `0x01F`, LSB 1).
- `GET_DEVICE` → kind `4`, index `41`, name `ATmega64`.
- Signature via JTAG factory calibration: `1E 96 02`.
- Fuses via JTAG: `lfuse=0xBF hfuse=0x97 efuse=0xFF`; lock `0xFF`.
- Full flash readback 65,536 B exact, SHA-256
  `421b7ebf5e693d0e103be8c22bfd8accb095b963fa961362329ca01581684214`.
- Full EEPROM readback 2,048 B exact, SHA-256
  `0b0921c6312137eb7f7f195930fac7de4e648f368ce6ddd22b09590078d3d748`.
- Boundary scan: `BS_ENTER` PASS; `BS_LOAD_IR` IDCODE + `BS_SCAN_DR` 32-bit
  IDCODE `0x5960203F` matches; `BS_LOAD_IR` SAMPLE/PRELOAD + `BS_SCAN_DR`
  205-bit SAMPLE captured 26 bytes
  `004002200000000000000080d080000000244992350044000101`; `BS_LEAVE` PASS.

Write/verify run:

- Chip erase PASS.
- Flash write 65,536 B / 256 pages PASS (49.28 s), readback exact.
- EEPROM write 2,048 B PASS (21.07 s), readback exact.
- Signature, fuses (`BF/97/FF`) and lock (`FF`) unchanged after the write
  run; `LEAVE_PROGMODE` status 0.
- No fuse or lock write was performed in the JTAG validation.

## Logs

Bench scripts and logs are in the session temp directory (not committed):

- `C:\Users\jschl\AppData\Local\Temp\opencode\m64a_e2e\jtag_readonly_tdo_pullup_20261226.log`
- `C:\Users\jschl\AppData\Local\Temp\opencode\m64a_e2e\jtag_write_tdo_pullup_20261226.log`

## Not yet validated / limitations

- Only one ATmega64A spare and one bare Mega 2560 board were used.
- XMEGA JTAG, multi-device scan chains, classic JTAG OCD/debugger, other
  classic AVR JTAG parts and the shield frontend are not covered by this
  validation.
- The ATmega64A test flash/EEPROM contain deterministic test images; fuses
  remain restored to `BF/97/FF` and lock `0xFF`.
