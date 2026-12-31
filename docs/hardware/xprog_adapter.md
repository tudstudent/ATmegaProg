# XPROG adapter wiring (TPI, PDI/XMEGA, UPDI and debugWIRE)

The firmware exposes the STK500v2 XPROG family (`CMD_XPROG_SETMODE` 0x51,
`CMD_XPROG` 0x50) on **both** frontends; both the TPI engine (reduced-core
tinyAVRs), the PDI/XMEGA engine, the UPDI engine (tinyAVR 0/1/2, megaAVR 0,
AVR-Dx and related parts) and the classic-AVR debugWIRE engine (mode `4`) are
implemented and compiled for shield and bare.

- **Shield** (shield frontend, `shield_stock` / `shield_custom` envs; this
  document): XPROG adapter wired to fixed logical ZIF40 positions
  (`src/frontends/frontend_shield.h` `XPROG_PIN_*`: VCC=1, CLK=2, DATA=3,
  RESET=4, GND=40).
- **Bare Mega 2560** (bare frontend, `bare_mega2560_stock` /
  `bare_mega2560_custom` envs): direct D41/D42/D43 header
  (`src/frontends/frontend_bare.h` `XPROG_PIN_CLK=21`, `XPROG_PIN_DATA=22`,
  `XPROG_PIN_RESET=23`); `XPROG_PIN_VCC=19` / `XPROG_PIN_GND=20` are no-op
  placeholders (external target supply/common GND). **XMEGA PDI on bare
  requires a level-safe adapter (Mega outputs 5 V, XMEGA is 3.3 V)** — see
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md).

Per-protocol wiring diagrams (SVG/PNG/PDF) for TPI (bit-bang and USART3 fast
path), PDI (bit-bang and USART3 fast path), UPDI and debugWIRE are indexed in
[`schematics/README.md`](schematics/README.md).

Capabilities in `FrontendCaps` are `hasTpi = true`, `hasPdi = true`,
`hasUpdi = true`, `hasJtag = true` and `hasDebugWire = true` on both
frontends. Engine sources: `src/targets/tpi.*`, `src/targets/pdi.*`,
`src/targets/xmega_nvm.*`, `src/targets/updi.*`, `src/targets/updi_nvm.*`,
`src/targets/jtag_tap.*`, `src/targets/jtag.*`, `src/targets/classic_jtag.*`,
`src/targets/jtag_bsdl.*`, `src/targets/jtag_ocd.*` and
`src/targets/debugwire.*` (classic AVR JTAG boundary scan/OCD uses the same
JTAG header described in [`jtag_adapter.md`](jtag_adapter.md), not the XPROG
adapter pins).

## Pin mapping

| Logical ZIF pin | Mega port/bit | Signal | TPI | PDI/XMEGA | UPDI |
|---:|---|---|---|---|---|
| 1 | PF1 | target VCC | driven HIGH (shield 5 V) | **never driven** by shield (kept input/high-Z); external 3.3 V supply required | **never driven** (input/high-Z); external target VDD supply required (5 V or 3.3 V per part) |
| 2 | PF2 | XPROG_CLK | TPICLK (output) | PDI_CLK (output; wired to XMEGA RESET/PDI_CLK) | unused (input) |
| 3 | PF3 | XPROG_DATA | TPIDATA, half-duplex with pull-up for reads | PDI_DATA (half-duplex with pull-up for reads; wired to XMEGA RESET/PDI_DATA/TEST) | **UPDI_DATA**, single-wire open-drain half-duplex; external 4.7–10 kΩ pull-up to target VDD required (firmware internal pull-up is on the Mega 5 V rail; use a level-safe adapter for 3.3 V targets) |
| 4 | PF4 | target RESET | driven by TPI entry/leave | unused by PDI (reset is controlled through STCS RESET/PDI registers) | unused (input; UPDI is on the target UPDI/RESET pin via DATA) |
| 40 | PB0 | GND | driven LOW | driven LOW (shared reference) | driven LOW (shared reference) |

The mapping above is the **shield** adapter (TPI, PDI and UPDI share it). For
UPDI only DATA pin 3, GND pin 40 and the external target supply are wired;
CLK (pin 2) and RESET (pin 4) are left unconnected. The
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
* **UPDI:** target VCC must always be supplied externally at the voltage the
  part requires (many tinyAVR 0/1/2 and megaAVR 0 parts are 5 V-capable; AVR-Dx
  and other 3.3 V-class parts require a 3.3 V supply). The UPDI engine forces
  logical VCC to input/high-Z at every ENTER and never drives it; never
  connect target VCC to shield pin 1 in the hope of powering the target. Wire
  the target UPDI pin to XPROG DATA only (shield pin 3 / bare D42), add an
  external 4.7–10 kΩ pull-up to target VDD (the Mega uses open-drain
  signalling: drive low for 0 and release for 1), and use a level-safe adapter
  for 3.3 V targets because Mega 2560 I/O is 5 V only. Firmware caveat: on
  release the engine enables the Mega 2560 internal pull-up
  (`HAL_INPUT_PULLUP`), which pulls toward the Mega 5 V rail; 3.3 V targets
  therefore rely on the level-safe adapter/external pull-up arrangement to
  keep that current away from the target pin. A TXS0108E (or
  equivalent auto-direction level translator, or BSS138 pass-MOSFET array)
  powered from the target 3.3 V rail is a suitable user-supplied wiring
  solution; 3.3 V parts require a level-shifting adapter. `XPRG_PARAM_12V_UPDI_ACTIVATION=1` arms the firmware
  12 V HV-UPDI pulse for the next ENTER; the pulse uses the external
  HV-UPDI protection adapter described below (shield 4053 route to ZIF pin 4
  or bare D39/D40 reset-driver output), never the DATA pin directly. Locked
  UPDI parts are unlocked by the software chip-erase key
  (`CHIP_ERASE_TO_ENTER`), which erases the device; fuse-disabled UPDI parts
  (RSTPINCFG/reset override) use the 12 V HV-UPDI pulse path.
* **Bare frontend:** logical VCC (19) and GND (20) are no-op placeholders, so
  external target VCC must be present before TPI/PDI/UPDI `ENTER` and GND is
  hardwired. TPI direct wiring accepts external 5 V; PDI **requires** a
  level-safe adapter (recommended BSS138 bidirectional shifter for
  PDI_DATA, 3.3 V buffer/divider for PDI_CLK); UPDI requires external target
  VCC (5 V or 3.3 V per part) plus an external DATA pull-up and a level-safe
  adapter for 3.3 V targets, as detailed in
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md).
* Do not insert or remove a target while the adapter VCC pin is driven HIGH.
* TPI `PARAM_DISCHARGEDELAY` (`0xA4`, ms): if the optional external switched
  510 Ω discharge sink is fitted on D17/PH0 (see
  [`schematics/discharge_sink.svg`](schematics/discharge_sink.svg) and
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md) §1.4), the
  firmware releases the RESET drive, asserts D17/PH0 for the programmed time,
  releases it and then drives the new RESET level on each TPI RESET toggle
  (delay 0 bypasses the sink). This is a discharge-only shunt: the 510 Ω
  resistor pre-discharges the reset capacitor while RESET is released and is
  NOT in series with the subsequent push-pull RESET drive, so recharge
  current is not limited (only the discharge phase of AVR069 3.4.10 / AVR079
  11.8 is emulated). Wire it to the TPI reset node only: shield `XPROG_PIN_RESET`
  = ZIF socket pin 4 (PF4, logical 4); bare D43 (logical 23). Never wire it to
  the IDC06 reset (J9 pin 5, ISP/debugWIRE) or to 12 V/`HVPP_Reset`, and never
  connect D17 directly to RESET or 12 V.
* TPI `LEAVE_PROGMODE` sets RESET high (after the optional discharge pulse) and releases DATA/CLK to inputs, but
  leaves VCC and GND as set (AVR068 stop-state parity).
* PDI `LEAVE_PROGMODE` waits briefly for the NVM bus, clears the RESET key
  (`STCS RESET 0x00` + `LDCS RESET` until 0, up to 10 writes for the XMEGA
  silicon retry behaviour), then tristates DATA/CLK/VCC to inputs; GND stays
  driven low. It requires an active PDI session (after `ENTER_PROGMODE`).

## TPI physical layer and timing

* 12-bit frames: start bit LOW, 8 data bits LSB-first, even parity, two stop
  bits HIGH. DATA is half-duplex: output while sending, input with pull-up
  while reading.
* Bit-banged on GPIO with 1 us HAL phase delays by default (roughly 3 us per
  transmitted bit, ~333 kbit/s nominal). The phase delay is runtime-selectable
  with `XPRG_PARAM_TPI_DELAY_US` (0xE4, 1..20 us, default 1). Timing jitter
  scales with interrupt load.
* Optional ATmega2560 USART3 synchronous fast path (`XPRG_PARAM_TPI_USART`
  0xE5 = 1; baud `XPRG_PARAM_TPI_USART_BAUD_KHZ` 0xE6, 50..2000 kHz, default
  1000 kHz = 1 MHz): the TPI 8E2 frame is identical to PDI, so the same
  USART3 synchronous master (UCPOL=1) is used. The 2 MHz upper bound is the
  TPI target AC limit (ATtiny4/5/9/10 DS40002060A Table 17-9, 1/tCLCL max
  2 MHz; repo-cited). Wiring is described in "Optional
  hardware-USART TPI fast path" below and shown in
  `schematics/tpi_usart_fast_path.svg`; the default bit-bang wiring remains
  unchanged when the parameter is 0.
* Entry sequence: drive GND low, VCC low, wait 150 ms, drive RESET/DATA/CLK
  low, RESET high, VCC high, wait 150 ms, RESET low, wait 10 ms, clock 32
  HIGH bits on DATA, write `TPIPCR(0x02) <- 0x07`, read `TPIIR(0x0F)` and
  require `0x80`, send `SKEY 0xE0` + key `FF 88 D8 CD 45 AB 89 12`, then
  poll `TPISR(0x00)` bit 1 (`NVMEN`). Any failure drives RESET high and
  releases DATA/CLK. In USART3 fast-path mode the VCC/GND/RESET sequencing
  is unchanged; `halTpiUsartBegin()` configures USART3 on TXD3/RXD3/XCK3 and
  supplies the 32 high TPIDATA clocks, while the XPROG DATA/CLK pins stay
  inputs.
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
  above the PDI minimum clock (~10 kHz). The half-bit delay is runtime-selectable
  with `XPRG_PARAM_PDI_BIT_US` (0xE1, 1..50 us, default 1 us -> ~500 kHz nominal);
  the enable phases stay 100 us / 20 us with 24 idle clocks. This is the default
  software bit-bang transport; an optional hardware-USART3 fast path
  (default 2 MHz, selectable 50..8000 kHz) is described below.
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

## Optional hardware-USART PDI fast path

The default PDI transport is the software bit-bang on the XPROG adapter pins
(CLK/DATA, ~500 kHz nominal). A synchronous hardware-USART fast path is also
implemented for both frontends over ATmega2560 USART3, selected by vendor XPROG
parameter `XPRG_PARAM_PDI_USART (0xE0) = 1` (default `0` keeps the standard
XPROG adapter wiring unchanged). It runs at 2 MHz by default (8 data bits,
even parity, 2 stop bits, UCPOL=1; 8E2 PDI frames); the baud is selectable
with `XPRG_PARAM_PDI_USART_BAUD_KHZ` (0xE2, 2-byte big-endian kHz, 50..8000 kHz,
default 2000; optional, not a cap: the fast path can be set anywhere in
50..8000 kHz). The firmware sets `UBRR3 = ceil(F_CPU/(2*baud)) - 1` (clamped
to 0..4095, so the actual baud never exceeds the requested value) and scales
the post-config idle delay to `max(20 us, ceil(32e6/baud))` so at least 24
idle clocks are generated at any legal baud. The 8000 kHz upper bound is the
ATmega2560 synchronous-master hardware maximum at 16 MHz (`UBRR=0` gives
`F_CPU/2 = 8 MHz`); 2 MHz is only the conservative default.

| USART3 signal | ATmega2560 pin | Connect to | Notes |
|---|---|---|---|
| TXD3 | PJ1 = Arduino D14 | PDI_DATA through a 220 Ω resistor | Released (input) in RX mode |
| RXD3 | PJ0 = Arduino D15 | PDI_DATA through a second 220 Ω resistor | Receives target responses |
| XCK3 | PJ2 = TQFP-100 pin 65 | PDI_CLK | **Not on the Arduino Mega headers**; requires a solder wire to the ATmega2560 pin (or an equivalent direct connection) |
| GND | board GND | Target GND | Common ground |

- Wire both 220 Ω resistors from D14 and D15 to the single PDI_DATA line
  (AVRISP-MKII XPROG hardware-USART method); XCK3 drives PDI_CLK directly
  through the same level-safe adapter used for the bit-bang pins.
- **Shield pin sharing (Rev2 schematic):** D14/PJ1 is the OK button net
  `KEY_O` (`SW4` to GND) on the shield, and `KEY_OK` in firmware is D14/PJ1;
  D15/PJ0 is free. The fast path drives USART3 TXD3 on D14, so do not press
  the OK button while the fast path is active (it would short TXD3 to GND);
  use the default bit-bang path if the OK key must remain usable. Bare D14/D15
  are free of keys.
- Target VCC remains external (3.3 V for XMEGA; never driven by the Mega);
  Mega 2560 outputs are 5 V, so use level shifting/series protection on
  TXD3/XCK3 and level-safe RX wiring for the 3.3 V target.
- In fast-path mode the firmware leaves all XPROG adapter pins (VCC, CLK,
  DATA, RESET, GND) as inputs and drives PDI only through USART3/XCK3.
  ENTER performs the PDI enable sequence (XCK3 high + DATA low 100 µs, DATA
  high 20 µs, then >=24 idle clocks) and LEAVE tristates TXD3/RXD3/XCK3.
- Protocol facts and timing: Microchip AVR079 XPROG/PDI documentation, XMEGA
  PDI datasheet sections, AVRISP-MKII `XPROGTarget` hardware-USART method and
  ATmega2560 datasheet USART synchronous timing/alternate functions (PD5/PH2/
  PJ2 are XCK1/XCK2/XCK3; only PJ2 is wired as XCK3 here).

## Optional hardware-USART TPI fast path

The default TPI transport is the software bit-bang on the XPROG adapter pins
(~333 kbit/s nominal). An equivalent ATmega2560 USART3 synchronous fast path
is implemented for both frontends, selected by vendor XPROG parameter
`XPRG_PARAM_TPI_USART (0xE5) = 1` (default `0` keeps the standard bit-bang
wiring unchanged), with runtime baud `XPRG_PARAM_TPI_USART_BAUD_KHZ (0xE6,
50..2000 kHz, default 1000 = 1 MHz)`. TPI frames are 8E2 with the same timing
as PDI, so the USART setup is the same 8E2 synchronous master (UCPOL=1). The
2 MHz maximum is the TPI target limit (ATtiny4/5/9/10 DS40002060A Table 17-9);
1 MHz default leaves margin.

| USART3 signal | ATmega2560 pin | Connect to | Notes |
|---|---|---|---|
| TXD3 | PJ1 = Arduino D14 | TPIDATA through a 220 Ω resistor | Released (input) in RX mode |
| RXD3 | PJ0 = Arduino D15 | TPIDATA through a second 220 Ω resistor | Receives target responses |
| XCK3 | PJ2 = TQFP-100 pin 65 | TPICLK | **Not on the Arduino Mega headers**; requires a solder wire to the ATmega2560 pin (or an equivalent direct connection) |
| XPROG RESET | shield ZIF pin 4 (PF4) / bare D43 (PL6) | Target RESET | Still driven by the TPI engine for ENTER/LEAVE |
| XPROG VCC/GND | shield ZIF pin 1 / GND pin 40; bare external 5 V + common GND | Target VCC/GND | TPI needs 5 V for NVM programming; shield drives 5 V on pin 1, bare uses the external target supply |
| XPROG CLK/DATA | shield ZIF pins 2/3, bare D41/D42 | Not connected in this mode | Firmware leaves them inputs/high-Z |

- Wire both 220 Ω resistors from D14 and D15 to the single TPIDATA line and
  keep the external 4.7-10 kΩ TPIDATA pull-up to target VDD; XCK3 drives
  TPICLK. Add 100 nF decoupling at the target.
- **Shield pin sharing (Rev2 schematic):** D14/PJ1 is the OK button net
  `KEY_O` (`SW4` to GND), so do not press OK while the TPI fast path drives
  TXD3; D15/PJ0 is free. Use the default bit-bang path if the OK key must
  remain usable. Bare D14/D15 are free of keys.
- Mega 2560 I/O is 5 V; 5 V TPI tinyAVRs (ATtiny4/5/9/10/20/40/102/104)
  accept this directly. For a TPI target powered below 5 V use a level-safe
  adapter; shield pin 1 must not be used to power a non-5 V target.
- In fast-path mode the TPI engine leaves XPROG DATA/CLK as inputs, performs
  the normal VCC/RESET entry sequencing, configures USART3 and holds TPIDATA
  high for >= 32 TPICLK cycles (>= 16 required), then runs TPIPCR/TPIIR,
  SKEY, NVMEN polling and all memory commands over USART3. LEAVE tristates
  TXD3/RXD3/XCK3, drives RESET high and leaves VCC/GND as set.
- Protocol facts and timing (repo-cited): Microchip ATtiny4/5/9/10 datasheet
  DS40002060A section 15.3 (TPI physical layer/enabling) and Table 17-9
  (TPICLK max 2 MHz), ATmega2560 datasheet USART synchronous master timing, and
  AVRISP-MKII `XPROGTarget_EnableTargetTPI` (same USART3 8E2 method).

## UPDI physical layer and engine

* **Single-wire PHY on DATA:** the UPDI engine (`src/targets/updi.*`) drives
  only XPROG DATA (shield logical pin 3, bare D42). It uses open-drain
  signalling (output low for 0, input pull-up/release for 1) with 8E2 frames
  (start 0, 8 data bits LSB-first, even parity, two stop bits high; 12 bits
  per byte) at a default 10 µs bit time (~100 kbaud), runtime-selectable with
  `XPRG_PARAM_UPDI_BIT_US` (0xE3, 4..100 us). TX bit timing, RX sample timing,
  BREAK length (16 bit times) and the post-stop guard all use the selected bit
  time. UPDI auto-bauds from the `0x55` SYNCH byte; every new instruction is
  preceded by SYNCH. BREAK is at least 12 low bit times (initial entry uses
  16); the 300-baud-style double-BREAK recovery stays fixed at 40 ms low/4 ms
  high pulses separated by 100 ms. ACK is `0x40`; target responses are sampled
  at bit centres with parity/stop checks, a 5 ms bounded start timeout, and a
  half-bit guard after stop 2. CLK/RESET/VCC are inputs for UPDI; VCC is never
  driven.
* **ENTER/LEAVE:** ENTER drives GND low, keeps VCC/CLK/RESET input, releases
  DATA high; if `12V_UPDI_ACTIVATION` was armed it pulses the external HV path
  for `UPDI_HV_PULSE_US` (see below), waits 1 ms, then sends BREAK, runs link init (`STCS CTRLB <- 0x08`,
  `STCS CTRLA <- 0x80`, `LDCS STATUSA != 0`, with double-BREAK fallback),
  reads the 32-byte SIB to select NVMCTRL v0/v2/v3/v4/v5/v6 (and 16/24-bit
  datalink), checks `ASI_SYS_STATUS.LOCKSTATUS`, optionally unlocks a locked
  part with the `NVMErase` chip-erase key when `CHIP_ERASE_TO_ENTER=1`, and
  enters NVM programming with the `NVMProg ` key and reset pulse. LEAVE
  pulses reset (`ASI_RESET_REQ 0x59` then 0), writes `CTRLB <- 0x0C`
  (UPDIDIS|CCDETDIS), releases all pins and clears the session. Failure
  cleanup returns pins to safe inputs.
* **XPROG mapping:** `SETMODE` accepts `XPRG_MODE_UPDI = 3`; `SET_PARAM`
  supports `FLPAGESIZE` (0x05), `NVMCMD_ADDRX` (0x06), `EEPPAGESIZE` (0x02),
  `CHIP_ERASE_TO_ENTER` (0x08), `UPDI_BIT_US` (0xE3), the six UPDI section
  geometry parameters `UPDI_APP_BASE`/`UPDI_APP_SIZE` (0x18/0x19),
  `UPDI_BOOT_BASE`/`UPDI_BOOT_SIZE` (0x1A/0x1B),
  `UPDI_FLASH_BASE`/`UPDI_FLASH_SIZE` (0x1C/0x1D) (4-byte BE, body length 7,
  default 0 = unset, stored verbatim and validated at use),
  `12V_UPDI_ACTIVATION` (0x07, 0/1 one-shot HV pulse flag) and
  `UPDI_HV_PULSE_US` (0x1E, 2-byte BE, 100..1000 us, default 500); `READ_MEM` handles
  `DATA` and `SIB`; `WRITE_MEM` handles `DATA`, flash `APPL`/`BOOT`, `EEPROM`,
  `FUSE`, `LOCKBITS` and `USERSIG`; `ERASE` handles chip, flash pages, EEPROM,
  EEPROM pages, user row and firmware-emulated `APP`/`BOOT` section erase
  (geometry validated before pin activity, request address ignored, normal
  per-version NVM page erases in ascending order stopping on first error);
  `CONFIG` erase remains `XPRG_ERR_FAILED` (no UPDI CONFIG section). Native
  UPDI NVMCTRL has no CRC command; `CRC` is firmware-emulated read-only over
  real UPDI data-space reads for `APP`/`BOOT`/`FLASH` geometry with
  CRC-16/CCITT-FALSE (poly 0x1021, init 0xFFFF, xorout 0) and returns
  `{0x00, lo, hi}` in PDI/LUFA order; unknown CRC types and invalid/unset
  geometry fail with no pin activity. Locked parts return
  `XPRG_ERR_LOCKED`. See [`../protocol-reference.md`](../protocol-reference.md)
  for the exact opcode/command tables and SIB NVM version matrix.
* **Hardware validation status:** UPDI is covered by host-side bit-level tests
  (`test/host/fake_updi_target.h`, `test_updi_*.cpp`) on both frontends; real
  chip bring-up is still pending. Stock avrdude 8.3 cannot select XPROG over
  the firmware's serial `STK500_2` identity (the same limitation as TPI/PDI),
  and `tools/xprog_pdi_smoke.py` is PDI-only; no dedicated UPDI read-only
  smoke helper is included yet, so hardware checks require a custom/generic
  STK500v2/XPROG client. Use the host simulator/tests and
  [`../protocol-reference.md`](../protocol-reference.md) for the exact frame
  sequence.

## 12 V HV-UPDI activation (external pulse/protection adapter required)

Microchip's UPDI 12 V override (e.g. tinyAVR 1-series DS section 34.3.2.2)
enables UPDI on a RESET/UPDI pin whose reset/GPIO function would otherwise
prevent UPDI, by applying a 12 V pulse to that pin. Primary-source sequence and
limits:

- Target VDD must be present and the Power-on Reset (POR) must be released
  before the 12 V pulse is applied. Resetting the device before the sequence
  is recommended. The firmware cannot sense target POR on the UPDI line; wait
  for target power-up/POR release before issuing `ENTER_PROGMODE`.
- Recommended pulse duration is **100 us to 1 ms**, then tri-state the line.
  `XPRG_PARAM_UPDI_HV_PULSE_US` (0x1E, 2-byte BE, 100..1000, default 500 us)
  selects it.
- The rising edge resets UPDI; after tri-stating, UPDI remains in reset until
  the programmer drives the RESET/UPDI line low. That releases UPDI reset and
  starts the normal enable sequence (line low/TUPDI release, then SYNCH).
- When enabled by 12 V, only a POR restores the default RESET pin setting;
  `UPDIDIS` in CTRLB resets UPDI but leaves the pin in UPDI configuration.

Firmware protocol:

1. `SET_PARAM 12V_UPDI_ACTIVATION (0x07) = 1` arms a **one-shot** pulse flag
   (`0` clears it, other values `XPRG_ERR_ILLEGAL_PARAM`; wrong length
   `XPRG_ERR_FAILED`).
2. `ENTER_PROGMODE` consumes the flag, pulses the frontend HV path for
   `UPDI_HV_PULSE_US`, checks the shield `VPP_CSENSE` fault input, releases the
   pulse path to high-Z/12 V off and waits 1 ms before the normal UPDI BREAK /
   link initialization / SIB / NVMProg flow. A shield fault aborts with
   `XPRG_ERR_FAILED` and leaves UPDI pins safe with no UPDI frames sent.
3. `LEAVE_PROGMODE` and failure cleanup release the HV path and clear the
   one-shot/USED flags. A second ENTER without re-arming performs no pulse.

### Shield wiring (ZIF pin 4 4053 route + adapter)

The stock shield's 4053/12 V switch cannot route HV to ZIF pin 3 (UPDI DATA);
it supports logical pins 1, 4, 9, 10, 31 and 41. ZIF **pin 4** is the XPROG
RESET logical pin (`XPROG_PIN_RESET`, PF4), so the firmware routes the 12 V
pulse there via `HV_apply(4)` and uses `VPP_CSENSE` (D2) for fault abort.
Keep UPDI DATA on ZIF pin 3. Build the external HV-UPDI protection adapter:

```
shield ZIF pin 4 (HV_PULSE) --[ R_HV 100 ohm ]--+-- target UPDI/RESET pin
shield ZIF pin 3 (UPDI_DATA) --[ R_DATA 1 kohm ]-+-- (same node)
                                               |
                              D_Z 5.1 V clamp  |  (cathode to line, anode GND)
                              R_PU 4.7-10 kohm |  to target VDD
```

- With R_HV = 100 ohm, R_DATA = 1 kohm and a 5.1 V clamp at the pin-3 side,
  the target node sits near 11.4 V during the 12 V pulse while the Mega
  pin-3 side is clamped to about 5.1 V. Never connect 12 V directly to pin 3
  or to the Mega DATA pin.
- Connect the 4.7-10 kohm pull-up from the target UPDI line to target VDD
  (5 V for 5 V parts; for 3.3 V-class parts use a level-safe adapter and a
  clamp appropriate to the target). Keep leads short and decouple target VDD.
- Shield logical VCC pin 1 stays high-Z/input for UPDI (external target VDD
  required). Select the target's UPDI pin wiring on the adapter; the normal
  UPDI schematic (`updi_wiring.svg`) covers non-HV sessions. The HV-UPDI
  schematic is `updi_hv_wiring.svg`/`.png`/`.pdf`.

### Bare wiring (shared D39/D40 reset driver)

Bare reuses the existing all-MOSFET `HVPP_Reset` driver output (D39 = 12 V
high-side enable, D40 = reset-low sink enable; see
[`bare_reset_driver.md`](bare_reset_driver.md)). During the HV-UPDI pulse the
firmware sets D40 = 0 (sink off), waits 2 us, sets D39 = 1 (12 V on) for the
pulse width, then D39 = 0 and leaves D40 = 0 so both Q1 and Q3 are off and
the driver output is high-Z (pulled to target VDD by R5/external pull-up).
After LEAVE/cleanup both D39 and D40 remain off (high-Z). Connect:

```
D39/D40 reset-driver output (HVPP_Reset) --[ R_HV 100 ohm ]--+-- target UPDI/RESET
D42 (XPROG DATA)                         --[ R_DATA 1 kohm ]--+-- (same node)
                                                              |
                                             D_Z 5.1 V clamp  |  (at D42 side)
                                             R_PU 4.7-10 kohm |  to target VDD
```

The reset driver already has R4 = 100 ohm in series with the 12 V switch;
adding the external R_HV 100 ohm makes the total HV series resistance about
200 ohm, still giving a target-node pulse near 11.5 V with the 1 kohm/clamp
branch. D42 is clamped to ~5.1 V from the 12 V pulse; never connect 12 V
directly to D42. Bare target VDD remains external (5 V or 3.3 V per part) and
common ground is required. Target VCC is never driven by the Mega.

### 3.3 V targets — level-shifting wiring

The ATmega2560 is a 5 V device and its GPIO cannot directly drive 3.3 V-only
inputs. Use a **TXS0108E** (auto-direction level translator) or equivalent level-safe
adapter powered from the target 3.3 V rail, or a BSS138/74LVC1T45-based
open-drain-compatible circuit, between the Mega UPDI DATA/clamp side and the
target UPDI pin. Ensure the 12 V pulse branch is still designed for the
target's 12 V-override input and that the clamp/translator protects every
Mega and target pin. For **push-pull JTAG and SPI/ISP lines on any 3.3 V
target**, TXS0108E is a generic 5 V↔3.3 V solution; **TXS0108E is NOT
applicable to PDI** (PDI_DATA requires BSS138/2N7002 pass-MOSFET + pull-ups;
PDI_CLK uses a divider or 74LVC buffer). Hardware testing of the HV pulse and
level-shifter wiring is still pending.

## debugWIRE direct-wire pin and wiring

debugWIRE is an on-chip debug interface on AVR silicon; this firmware implements the complete classic debugWIRE programming and debugger/OCD surface (`DW_*` 0x20–0x2B halt/run/step/reset/PC/HWBP/EXEC_INSTR/WAIT_STOP, software BREAK flash breakpoints, one comparator, EEPROM EEPM modes/ready polling/page grouping) plus the host GDB stub `tools/avr_dw_gdbstub.py`. It uses a separate dedicated single-wire pin, not one of the XPROG adapter pins: **shield** uses the IDC06 connector RESET line (J9 pin 5, logical ID 44/PB4 via 4053 U2 Z1; `DEBUGWIRE_PIN_DATA = IDC06_PIN_RESET`); **bare** uses D2/PE4 (logical ID 39, `DEBUGWIRE_PIN_DATA = BARE_LP_DEBUGWIRE`). `frontendInit()`/`frontendDisconnect()`/`releaseExtendedPins()` leave the bare debugWIRE pin released input low. The engine only touches this pin in `XPRG_MODE_DEBUGWIRE` (plus forcing `XPROG_PIN_VCC` input/high-Z) and releases it on `LEAVE`; ISP/HVSP/XPROG/HVPP are not active at the same time and must not be wired to the same target simultaneously.

Wiring checklist for a spare classic AVR with the DWEN fuse programmed and lock bits clear (Microchip ATmega48A/PA/88A/PA/168A/PA/328/P datasheet DS40002061B §25.3):

- Connect target RESET/dW to shield IDC06 RESET (J9 pin 5, logical 44/PB4 via 4053) or bare D2 (logical 39); connect target GND and Mega GND common; supply target VDD externally at the part's voltage (3.3 V or 5 V). The Mega never drives target VCC in debugWIRE mode. On shield also keep target VCC off the shield’s switched supply or verify it is not driven (IDC06 pin 2 VTG is selected by J10 between +3V3 and +5V, not firmware-switched: set/isolate accordingly for 3.3 V parts); the debugWIRE engine forces `XPROG_PIN_VCC` input.
- Add an external **10–20 kΩ pull-up from RESET/dW to target VDD** (datasheet requires ≥10 kΩ; the internal pull-up is not relied on and the firmware uses no internal pull-up so it is safe for 3.3 V targets). Do **not** fit a reset capacitor and disconnect external reset sources/drivers; never tie RESET directly to VCC. The line is open-drain: the Mega only sinks low or releases input.
- The target clock must be running from the CKSEL fuse selection; default debugWIRE baud is target clock/128 and the engine auto-bauds from the BREAK/`0x55` response (supports bit times ~4–200 µs; 16 MHz = 8 µs, 8 MHz = 16 µs, 1 MHz = 128 µs).
- Post-SPM delays (page erase, page write, RWW enable) default to 5 ms and are selectable with `XPRG_PARAM_DW_SPM_DELAY_MS` (0x15, 0..50 ms). EEPROM uses `DW_EEPROM_DELAY_MS` (0x16, default 5 ms) as the initial settle/poll interval, `DW_EEPROM_MODE` (0x1F, EEPM 00 atomic / 01 erase-only / 10 write-only), `DW_EEPROM_PAGE_SIZE` (0x17, default 1 = byte fallback) and `DW_EEPROM_READY_TIMEOUT_MS` (0xE7, default 20 ms, 0 = legacy delay-only); EEPE ready is polled via `IN r0,EECR` with bounded timeout. Classic AVR CPU EEPROM has no page-buffer/commit hardware (the page buffer belongs to the parallel/SPI/JTAG programming interfaces); the engine implements EEPM byte stages and page grouping honestly.
- `LEAVE` sends `0x06`, which disables debugWIRE and restores RESET/ISP until the next power cycle while the DWEN fuse remains programmed; use ISP (or HVPP/HVSP) after `LEAVE` to clear the DWEN fuse, then power-cycle to stay out of debugWIRE. debugWIRE's protocol has no fuse/lock/user-signature/chip-erase commands (use ISP/HVSP/HVPP after `LEAVE` for those).

DebugWIRE host protocol (XPROG mode 4, vendor `SET_PARAM` IDs, memory types and verified/derived source breakdown) is in [`../protocol-reference.md`](../protocol-reference.md). Host tests use `test/host/fake_debugwire_target.h` and `test_debugwire_*.cpp`; the GDB stub helper is `tools/avr_dw_gdbstub.py`. Stock avrdude has no serial STK500v2 debugWIRE programmer type, so hardware checks need a custom/generic STK500v2/XPROG client or the GDB stub. Hardware bring-up is pending.

## Frontend scope

* **Shield** (`shield_stock` / `shield_custom` envs): `hasTpi = true`, `hasPdi = true`, `hasUpdi = true`,
  `hasDebugWire = true`; XPROG/TPI, PDI/XMEGA and UPDI commands are handled
  through the ZIF adapter pins described above (UPDI uses pin 3 DATA only,
  external VCC, never drives pin 1); debugWIRE uses the IDC06 RESET J9 pin 5
  (logical 44/PB4/D10 via 4053) with external pull-up/target VCC and never drives VCC or the dW pin
  high.
* **Bare Mega 2560** (`bare_mega2560_stock` / `bare_mega2560_custom` envs): `hasTpi = true`, `hasPdi = true`,
  `hasUpdi = true`, `hasDebugWire = true`; XPROG/TPI, PDI/XMEGA and UPDI
  commands are handled through direct D41 (CLK/PG0), D42 (DATA/PL7), D43 (TPI
  RESET/PL6); UPDI uses D42 only, D41/D43 stay inputs; debugWIRE uses the
  dedicated D2/PE4 logical pin 39 with external 10–20 kΩ pull-up and external
  target VCC. VCC/GND logical pins 19/20 are no-op placeholders (external
  target supply, hardwired GND). TPI tinyAVRs accept external 5 V; XMEGA PDI
  requires external 3.3 V plus level shifting on PDI_CLK/PDI_DATA; UPDI
  requires external target VCC (5 V or 3.3 V per part) plus an external DATA
  pull-up and level shifting for 3.3 V parts (see
  [`bare_all_protocols_wiring.md`](bare_all_protocols_wiring.md)). Stock
  avrdude 8.3 cannot use XPROG over the serial STK500_2 identity
  (TPI/PDI/UPDI/debugWIRE); use `tools/xprog_pdi_smoke.py --allow-pdi-read`
  for read-only PDI validation (see
  [`bringup_checklist.md`](bringup_checklist.md)); no UPDI smoke helper is
  included yet, while debugWIRE has the full GDB RSP stub
  `tools/avr_dw_gdbstub.py` (`--self-test` offline; `--port/--tcp/--allow-debug`).

## References

Protocol facts are verified against Microchip/Atmel primary documentation:
AVR068 (STK500 communication protocol), AVR079/STK600 XPROG protocol
documentation, and the Microchip/Atmel XMEGA PDI/NVM datasheets and PDI
application documentation, cross-checked with avrdude git
(`src/avrdude.conf.in`, `src/stk500v2.c`) where relevant. UPDI facts are
verified against primary sources only: avrdude git
`cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea` (`src/stk500v2.c`,
`src/serialupdi.c`, `src/updi_constants.h`, `src/updi_link.c`,
`src/updi_readwrite.c`, `src/updi_nvm_v0.c`..`updi_nvm_v6.c`,
`src/jtag3_private.h`) and Microchip UPDI documentation (tinyAVR 2 family
data sheet section 31 and *AVR Programming Adapter User Guide* section 2.4,
plus AVR-DA/DB/DD, tinyAVR 0/1/2 and megaAVR 0 datasheets). debugWIRE facts
are verified against the Microchip ATmega48A/PA/88A/PA/168A/PA/328/P
datasheet DS40002061B section 25 and avrdude git
`cd9a696bde5cefac6a64f1e8f47edfd5ec6506ea` (`src/pickit5_lut_dw.c`,
`src/pickit5.c` debugWIRE ID branch, `src/jtag3.c` no-chip-erase note). The
implementations are independent HAL bit-bang/command engines; third-party
attribution and notices are in [`../../THIRD_PARTY_NOTICES.md`](../../THIRD_PARTY_NOTICES.md).
