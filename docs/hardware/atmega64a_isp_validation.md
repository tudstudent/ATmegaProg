# ATmega64A ISP bench validation (bare Mega 2560, stock 16U2, 2026-12-25)

**Status: PASS** for the ATmega64A ISP path on the bare Mega 2560 with the
stock 16U2 bridge at 115200 baud. This is real target-level evidence, not a
host-simulator result. HVPP, classic AVR JTAG, TPI, UPDI, HVSP, debugWIRE and
the XMEGA PDI/JTAG paths remain separately tracked (see
[`../../TARGET_TEST_PLAN.md`](../../TARGET_TEST_PLAN.md) and
[`../../PROGRAMMER_QUALIFICATION_CHECKLIST.md`](../../PROGRAMMER_QUALIFICATION_CHECKLIST.md)).

## Bench setup

- **Programmer:** bare Arduino Mega 2560 R3 (no shield), stock 16U2 firmware
  restored, `bare_mega2560_stock` built from this branch (PIO upload at
  115200 + DTR, m2560 signature `0x1e9801`, fuses read-only `E:FD H:D8 L:FF`).
  Normal sessions on **COM7 at 115200**.
- **Target:** spare ATmega64A, external **5.00 V** target VDD (pins 21 and 52
  VCC, pin 64 AVCC), common GND (pins 22, 53, 63), 100 nF decoupling.
- **Clock:** ATmega64A `lfuse = 0xBF` (`CKSEL3:0 = 1111`, external
  crystal/ceramic resonator 3.0–8.0 MHz; no crystal fitted on the socket).
  The target therefore needs an external clock on **XTAL1 pin 24**.
  Mega **D13/PB7** (Timer1 OC1C clock output, configured through
  `PARAM2_CLOCK_CONF = 0xD000`, readback `d000`) was wired to pin 24.
  OWON VDS1022 CH1 measurement (vendored driver copied to TEMP, ChipWhisperer
  venv): clean square wave, median period ~125.25 ns = **~7.98 MHz** at
  100 MS/s, 25 MS/s and triggered; 0–5.64 V p-p, ~2.57 V mean (~46 % duty).
  8 MHz is sufficient for ISP at the tested SCK rates.

## ISP pin mapping correction (ATmega64A-specific)

ATmega64A datasheet DS8160 §31.9 / Table 31-13: the programming interface
does **not** use the application SPI pins PB2/PB3 for data. It uses:

| Mega bare ISP signal | ATmega64A signal | ATmega64A 64-lead pin |
|---|---|---:|
| D51 MOSI (5 V) | **PE0 / PDI** (programming data in) | **2** |
| D50 MISO (5 V) | **PE1 / PDO** (programming data out) | **3** |
| D52 SCK | PB1 / SCK | 11 |
| D53 RESET | RESET | 20 |
| D13 clock output | XTAL1 (external clock) | 24 |

Wiring MOSI/MISO to PB2/PB3 (pins 12/13) produces `initialization failed
(rc = -1)` with no `0x53` echo even when the target clock is present. Moving
the data wires to PE0/PE1 fixed ISP entry immediately.

## Read-only identity / fuse evidence

`avrdude -c stk500v2 -p m64a -P COM7 -b 115200 -B 125kHz -v -U ...` (and
`-B 125kHz` at `-B 500kHz` for the fast path):

| Item | Value | Notes |
|---|---|---|
| Signature | `1E 96 02` | `ATmega64, ATmega64A` |
| lfuse | `0xBF` | `CKSEL3:0=1111` ext crystal/ceramic 3–8 MHz; BOD enabled |
| hfuse | `0x97` | `SPIEN=0` (ISP enabled), `JTAGEN=0` (JTAG enabled), `EESAVE=0` (EEPROM preserved on chip erase), `CKOPT=1`, `OCDEN=1`, `BOOTRST=1` |
| efuse | `0xFF` | |
| lock (original) | `0xFC` | LB1/LB2 programmed (strongest code protection) |
| calibration | `a4 a3 9f a1` | read-only |
| prodsig | 24 bytes read | read-only |

## Full end-to-end ISP protocol evidence

Test images (deterministic, generated outside the repo; raw binary):
- flash: 65,536 B, SHA-256 `421b7ebf5e693d0e103be8c22bfd8accb095b963fa961362329ca01581684214`
- EEPROM: 2,048 B, SHA-256 `0b0921c6312137eb7f7f195930fac7de4e648f368ce6ddd22b09590078d3d748`

| Step | Command summary | Result |
|---|---|---|
| Chip erase | `avrdude ... -e` (then read lock/flash/EEPROM) | exit 0; lock `0xFF`; flash reads empty (all `0xFF`); EEPROM preserved (EESAVE) |
| Flash program/verify/readback | `-U flash:w:test_flash.bin:r -U flash:v:test_flash.bin:r`; raw readback compare | exit 0; avrdude wrote + verified 65,536 B twice (write 18.88 s, verify 17.82 s each); readback 65,536 B SHA-256 identical |
| EEPROM program/verify/readback | `-U eeprom:w:test_eeprom.bin:r -U eeprom:v:test_eeprom.bin:r`; raw readback compare | exit 0; 2,048 B verified twice; readback 2,048 B SHA-256 identical |
| Chip erase (second) | `-e`; read lock/flash/EEPROM | exit 0; lock `0xFF`; flash empty; EEPROM test pattern preserved |
| Fuse no-op write | `-U lfuse:w:0xBF:m -U hfuse:w:0x97:m -U efuse:w:0xFF:m` | exit 0; each reported `1 byte written, 1 verified`; final readback unchanged `BF/97/FF`, lock `FF` |
| Slow-path read | `-B 125kHz` read signature, fuses, lock, 2,048 B EEPROM | exit 0; values match, EEPROM readback identical (6.29 s read) |

Both `-B 500kHz` (hardware SPI path) and `-B 125kHz` (software SPI read path)
were exercised on this target. `-B 500kHz` selects the hardware SPI divider
path; avrdude reports 2.0 µs bit clock (firmware reported 2.2 µs / 250 kHz).
The full 64 KiB flash program/verify/readback and 2 KiB EEPROM
program/verify/readback were run at `-B 500kHz`; the `-B 125kHz` run covered
read-only signature/fuses/lock and the full EEPROM read. No fuse values were
changed (only same-value no-op writes), and no lock bits were written; the
original lock `0xFC` was cleared by chip erase and is left at `0xFF` with the
test images programmed for further bench use.

## Firmware defect found and fixed during this validation

The first EEPROM write attempt (2,048 B at `-B 500kHz`) failed verification:
only the **first byte of each 8-byte avrdude EEPROM chunk** was programmed
(255 bytes changed instead of 2,048). Root cause: avrdude uses non-paged
EEPROM byte mode (`mode = 0x84`: value polling, bit0=0) with 8 data bytes per
`CMD_PROGRAM_EEPROM_ISP`; each `cmd1` byte write starts a complete ATmega64A
EEPROM programming cycle (tWD_EEPROM / data polling). The firmware sent all 8
bytes back-to-back and polled only once after the last byte, so bytes written
while EEPE was busy were ignored by the target.

Fix in `src/protocol/cmd_isp.cpp`: non-paged EEPROM byte writes now apply the
AVR068 termination (timed delay / value polling / RDY-BSY, including the
data==poll-value delay fallback) **after each byte** at that byte's address;
paged EEPROM/flash and flash word writes keep their existing per-page
termination. Added host regression tests
`isp_program_eeprom_nonpaged_terminates_each_byte` in
`test/host/test_isp_program_read.cpp` (per-byte poll order, data==poll delay
ordering, timeout aborts before next byte). After flashing the fixed firmware,
the full EEPROM write/verify/readback passed as recorded above.

## Not yet validated / limitations

- HVPP, classic AVR JTAG, TPI, UPDI, HVSP and debugWIRE target programming
  remain unvalidated on real hardware; no shield hardware was tested; only one
  Mega 2560 board and one ATmega64A were used.
- XMEGA/Barion XM64 ATmegaProg PDI is **blocked pending a BSS138/2N7002
  PDI_DATA shifter**: direct JTAGICE mkII PDI works (`Vtarget 3.3 V`,
  signature `1E 97 42`), while an ATmegaProg run with a TXS0108E on PDI_DATA
  failed (`RSP_FAILED`/timeout) even at 3.3 V/3.3 V and after OE/channel
  checks. See [`xm64_wiring.md`](xm64_wiring.md).
- The custom fixed-1 Mbaud 16U2 bridge path (COM13) still needs its post-host
  transport-fix rerun when the custom bridge is restored; this validation ran
  with the stock 16U2 (115200) only.
- AVRDUDE PR #2260 XMEGA with/without-PR comparison example still requires the
  XM64 PDI shifter above; no PR merge/push was performed.
