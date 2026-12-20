# XPROG adapter wiring (TPI and PDI/XMEGA)

The firmware exposes the STK500v2 XPROG family (`CMD_XPROG_SETMODE` 0x51,
`CMD_XPROG` 0x50) on **both** frontends; both the TPI engine (reduced-core
tinyAVRs) and the PDI/XMEGA engine are implemented and compiled for shield
and bare.

- **Shield** (`shield` env, this document): XPROG adapter wired to fixed
  logical ZIF40 positions (`src/frontends/frontend_shield.h` `XPROG_PIN_*`:
  VCC=1, CLK=2, DATA=3, RESET=4, GND=40).
- **Bare Mega 2560** (`bare_atmega64a` env): direct D41/D42/D43 header
  (`src/frontends/frontend_bare.h` `XPROG_PIN_CLK=21`, `XPROG_PIN_DATA=22`,
  `XPROG_PIN_RESET=23`); `XPROG_PIN_VCC=19` / `XPROG_PIN_GND=20` are no-op
  placeholders (external target supply/common GND). **XMEGA PDI on bare
  requires a level-safe adapter (Mega outputs 5 V, XMEGA is 3.3 V)** — see
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md).

Capabilities in `FrontendCaps` are `hasTpi = true`, `hasPdi = true` on both
frontends. Engine sources: `src/targets/tpi.*`, `src/targets/pdi.*`,
`src/targets/xmega_nvm.*`.

## Pin mapping

| Logical ZIF pin | Mega port/bit | Signal | TPI | PDI/XMEGA |
|---:|---|---|---|---|
| 1 | PF1 | target VCC | driven HIGH (shield 5 V) | **never driven** by shield (kept input/high-Z); external 3.3 V supply required |
| 2 | PF2 | XPROG_CLK | TPICLK (output) | PDI_CLK (output; wired to XMEGA RESET/PDI_CLK) |
| 3 | PF3 | XPROG_DATA | TPIDATA, half-duplex with pull-up for reads | PDI_DATA (half-duplex with pull-up for reads; wired to XMEGA RESET/PDI_DATA/TEST) |
| 4 | PF4 | target RESET | driven by TPI entry/leave | unused by PDI (reset is controlled through STCS RESET/PDI registers) |
| 40 | PB0 | GND | driven LOW | driven LOW (shared reference) |

The mapping above is the **shield** adapter (TPI and PDI share it). The
engines use the frontend `XPROG_PIN_*` logical pins regardless of
`currentMCUpackage`; package table entries are for UI/signature
identification (bare uses direct fixed pins 21/22/23 instead of ZIF pins):

* profiles 8/9: ATtiny102/104 (existing logical adapter pins);
* profile 11: ATtiny4/5/9/10/20/40 (`size=40`, GND1=40, VCC1=1, RESET=4,
  DATA/MISO=3, CLK/SCK=2, MOSI/XTAL=0); bare fixture profile 10 is unchanged.

## Power and level caveats

* **TPI tinyAVRs:** supply range 1.8-5.5 V, so driving pin 1 HIGH at 5 V from
  the shield is acceptable. The adapter GND (pin 40) and target GND must be
  common.
* **PDI XMEGA:** XMEGA VCC is a 3.3 V class supply (3.6 V max). The PDI
  engine never drives logical pin 1: `pdiEnablePhysical` forces it to input
  (high-Z) at the start of every PDI entry, even if a previous TPI session
  had driven it. Power the XMEGA from an external 3.3 V supply and connect
  its VCC there, not to pin 1. Mega 2560 GPIO outputs are 5 V logic: use
  series resistors and/or level shifting on PDI_CLK/PDI_DATA as required for
  the XMEGA inputs.
* **Bare frontend:** logical VCC (19) and GND (20) are no-op placeholders, so
  external target VCC must be present before TPI/PDI `ENTER` and GND is
  hardwired. TPI direct wiring accepts external 5 V; PDI **requires** a
  level-safe adapter (recommended BSS138 bidirectional shifter for
  PDI_DATA, 3.3 V buffer/divider for PDI_CLK) as detailed in
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md).
* Do not insert or remove a target while the adapter VCC pin is driven HIGH.
* TPI `LEAVE_PROGMODE` sets RESET high and releases DATA/CLK to inputs, but
  leaves VCC and GND as set (AVR068 stop-state parity).
* PDI `LEAVE_PROGMODE` waits briefly for the NVM bus, clears the RESET key
  (`STCS RESET 0x00` + `LDCS RESET` until 0, up to 10 writes for the XMEGA
  silicon retry behaviour), then tristates DATA/CLK/VCC to inputs; GND stays
  driven low. It requires an active PDI session (after `ENTER_PROGMODE`).

## TPI physical layer and timing

* 12-bit frames: start bit LOW, 8 data bits LSB-first, even parity, two stop
  bits HIGH. DATA is half-duplex: output while sending, input with pull-up
  while reading.
* Bit-banged on GPIO with 1 us HAL phase delays (roughly 3 us per transmitted
  bit, ~333 kbit/s nominal). Slow but functional; timing jitter scales with
  interrupt load. No hardware-USART fast path is implemented.
* Entry sequence: drive GND low, VCC low, wait 150 ms, drive RESET/DATA/CLK
  low, RESET high, VCC high, wait 150 ms, RESET low, wait 10 ms, clock 32
  HIGH bits on DATA, write `TPIPCR(0x02) <- 0x07`, read `TPIIR(0x0F)` and
  require `0x80`, send `SKEY 0xE0` + key `FF 88 D8 CD 45 AB 89 12`, then
  poll `TPISR(0x00)` bit 1 (`NVMEN`). Any failure drives RESET high and
  releases DATA/CLK.
* TPI bounds: `NVMEN` poll 100 `TPISR` reads, `NVMCSR` busy poll (bit 7) 200
  reads, response start-bit scan 256 clock slots. Exhausted polls and missing
  responses return `XPRG_ERR_TIMEOUT`; parity/stop framing errors and bad
  identity return `XPRG_ERR_FAILED`.
* TPI limits: `READ_MEM` and `WRITE_MEM` accept at most 256 bytes;
  `WRITE_MEM` requires an even length. TPI has no CRC command
  (`XPRG_CMD_CRC` returns `XPRG_ERR_FAILED`). NVMCMD/NVMCSR I/O addresses
  default to 0x33/0x32 and can be changed with `XPRG_CMD_SET_PARAM`.

## PDI/XMEGA physical layer and NVM engine

* 12-bit PDI DATA frames: start bit LOW, 8 data bits LSB-first, even parity,
  two stop bits HIGH; IDLE is 12 high bits. Clock idles low; data changes on
  the falling PDI_CLK edge and is sampled on the rising edge. Half-bit delay
  is 1 us (`halDelayUs(1)`), giving ~2 us per bit (~500 kHz nominal), well
  above the PDI minimum clock (~10 kHz). This is a software bit-bang; no
  hardware USART fast path is implemented.
* Half-duplex DATA: output during TX, input pull-up during RX. `pdiSendByte`
  emits one leading IDLE high bit before every TX frame, guaranteeing at
  least one idle bit for RX->TX turnaround. Response reads scan up to 256
  clock slots for the low start bit (covering the target guard bits), then
  validate parity and both stop bits. Missing start -> `XPRG_ERR_TIMEOUT`;
  parity/stop error -> `XPRG_ERR_FAILED`. Multi-byte repeat responses stream
  back-to-back after a single guard.
* Enable sequence: GND low, VCC input; DATA/CLK outputs with CLK high and
  DATA low for 100 us (disables /RESET); DATA high for 20 us; two IDLE frames
  (24 clocks with DATA high, >= 16 required); DATA input pull-up RX. Then
  `STCS RESET(0x01) <- 0x59`, `STCS CTRL(0x02) <- 0x02` (guard time 32 bits,
  default 128), `KEY(0xE0)` + 8 key bytes `FF 88 D8 CD 45 AB 89 12`, and a
  bounded `LDCS STATUS(0x00)` poll for bit 1 (`NVMEN`). Polls use a 50 ms
  `halMillis()` deadline plus a 2000-attempt hard cap; exhausted/missing
  responses return `XPRG_ERR_TIMEOUT`, framing errors `XPRG_ERR_FAILED`.
  Failure releases the reset key (`STCS RESET 0x00`), tristates pins and
  clears `progMode`.
* NVM controller access uses PDI instructions: 4-byte LSB-first addresses,
  `STS(4,1)`/`LDS(4,1)`, pointer direct (`ST 4-byte` 0x6B), indirect LD
  (0x20/0x24), REPEAT (0xA0) and indirect PI ST (0x64). Default NVM register
  base is `0x010001C0` and default EEPROM page size is 32; both are driven by
  `XPRG_CMD_SET_PARAM` (`NVMBASE`, `EEPPAGESIZE`). NVM register STATUS busy
  bit 7 is polled with the same 50 ms + attempt bound (-> `XPRG_ERR_TIMEOUT`).
* PDI command mapping:
  - `READ_MEM`: max 256 bytes (response body <= 259). Zero length returns OK
    with no PDI frames; length 1 uses `LDS(4,1)`; length > 1 uses `STS CMD <-
    READNVM(0x43)`, ST pointer direct, `REPEAT(len-1)`, `LD indirect PI` and
    streams data bytes.
  - `WRITE_MEM`: max 256 bytes, no even-length restriction. APPL (0x24),
    BOOT (0x2C) and USERSIG (0x1A) pages use flash buffer load/erase
    (`0x23`/`0x26`) plus page write; EEPROM uses `ERASEEPROMPAGEBUFF(0x36)`,
    `LOADEEPROMPAGEBUFF(0x33)` and `ERASEWRITEEEPROMPAGE(0x35)`; writeMode
    bit0 (ERASE) erases the page buffer, bit1 (WRITE) commits the page. FUSE
    (`WRITEFUSE 0x4C`) and LOCKBITS (`WRITELOCK 0x08`) are single-byte NVM
    writes and reject zero length. FACTORY_CALIBRATION and unknown memory
    types return `XPRG_ERR_FAILED` without activity.
  - `ERASE`: CHIP `0x40`, APP `0x20`, BOOT `0x68`, EEPROM `0x30` (special
    page-buffer-tag + `EEPPAGESIZE` zero-fill sequence), APP_PAGE `0x22`,
    BOOT_PAGE `0x2A`, EEPROM_PAGE `0x32`, USERSIG `0x18`; CONFIG and unknown
    types return `XPRG_ERR_FAILED`.
  - `CRC`: APP `0x38`, BOOT `0x39`, FLASH/other `0x78`; reads DAT0..DAT2 via
    pointer direct + `REPEAT(2)` + `LD indirect PI` and responds with the 3
    CRC bytes in LUFA order: DAT2 (`crc >> 16`), then low16 little-endian
    (DAT0, DAT1). Malformed frames return `XPRG_ERR_FAILED`; framing/busy
    errors return `FAILED`/`TIMEOUT` with no data bytes.
  - `ENTER`/`LEAVE`/`ERASE`/`WRITE_MEM`/`READ_MEM`/`CRC` on PDI require
    `xprogMode == PDI`; data/control commands and LEAVE require an active PDI
    session (`progMode == STK_PROGMODE_PDI`, set by ENTER and cleared by
    LEAVE/failed ENTER). XPROG errors do not modify `STKError`.

## Frontend scope

* **Shield** (`shield` env): `hasTpi = true`, `hasPdi = true`; XPROG/TPI and
  PDI/XMEGA commands are handled through the ZIF adapter pins 1/2/3/4/40
  described above.
* **Bare Mega 2560** (`bare_atmega64a` env): `hasTpi = true`, `hasPdi = true`;
  XPROG/TPI and PDI/XMEGA commands are handled through direct D41 (CLK/PG0),
  D42 (DATA/PL7), D43 (TPI RESET/PL6); VCC/GND logical pins 19/20 are no-op
  placeholders (external target supply, hardwired GND). TPI tinyAVRs accept
  external 5 V; XMEGA PDI requires external 3.3 V plus level shifting on
  PDI_CLK/PDI_DATA (see
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md)). Stock
  avrdude 8.3 cannot use XPROG over the serial STK500_2 identity; use
  `tools/xprog_pdi_smoke.py --allow-pdi-read` for read-only PDI validation
  (see [`bringup_checklist.md`](bringup_checklist.md)).

## References

Protocol facts are verified against Microchip/Atmel primary documentation:
AVR068 (STK500 communication protocol), AVR079/STK600 XPROG protocol
documentation, and the Microchip/Atmel XMEGA PDI/NVM datasheets and PDI
application documentation, cross-checked with avrdude git
(`src/avrdude.conf.in`, `src/stk500v2.c`) where relevant. The
implementations are independent HAL bit-bang/command engines; third-party
attribution and notices are in [`../../THIRD_PARTY_NOTICES.md`](../../THIRD_PARTY_NOTICES.md).
