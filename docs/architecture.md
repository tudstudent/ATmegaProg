# ATmegaProg fork architecture

This repository is a maintained fork of
[rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (GPL-3.0). It keeps
the stock Mega 2560 shield firmware and adds a bare Mega 2560 direct-wired
all-protocol frontend (target-independent fixed-signal HVPP fixture plus ISP/XPROG/HVSP headers),
protocol hardening, a portable HAL, full host-side tests, XPROG/TPI,
XPROG/PDI-XMEGA, XPROG/UPDI, XPROG/JTAG (classic AVR + XMEGA) and classic-AVR debugWIRE support on both frontends. Automated verification is host-side; one bare Mega 2560 R3 has additionally been bench-tested for the custom-bridge fixed 1 Mbaud STK500v2 link and 115200 bootloader upload, and after restoring stock 16U2 firmware for the stock 115200 link and upload only. Target-chip/protocol hardware bring-up, shield hardware/bench and other boards remain pending (see
[`hardware/bringup_checklist.md`](hardware/bringup_checklist.md)).

## Source layout

```
src/
├── ATmegaProg.ino          Arduino entry shim (calls appInit/appPoll)
├── config.h                frontend selection, bare fixture + HVSP profile constants, baud/SPI clock
├── V2commands.h            STK500v2/AVR068/XPROG/STK600 command & status constants
├── app/
│   ├── app.{h,cpp}         shared app loop and session/UI hooks
│   ├── app_shield.{h,cpp}  shield OLED/keys/LED/heartbeat UI application
│   └── version.h           firmware version constants
├── hal/
│   ├── hal.h               portable HAL boundary (time, port bank, pins, serial, SPI, clock-out)
│   ├── hal_avr.{h,cpp}     AVR/Arduino HAL implementation
│   ├── pgm_compat.h        PROGMEM compatibility for AVR/host
│   ├── ui.h                UI trace / status interface (no-op on bare)
│   └── ui_u8g2.cpp         shield U8g2 UI implementation
├── programmer/
│   └── session.{h,cpp}     one Session object + sessionInitDefaults()
├── protocol/
│   ├── frame.{h,cpp}       STK500v2 response encoder/checksum
│   ├── parser.{h,cpp}      hardened streaming parser (275-byte limit, resync, checksum response)
│   ├── commands.{h,cpp}    command dispatcher (all families on both frontends)
│   ├── respond.h           shared [cmd,status] response helpers
│   ├── cmd_general.cpp     general commands/parameters, LOAD_ADDRESS, control stack
│   ├── cmd_xprog.cpp       shared XPROG 0x50/0x51 wrapper + TPI/PDI/UPDI/JTAG/debugWIRE dispatch
│   ├── cmd_isp.cpp         ISP 0x10-0x1D handlers (shield ZIF40/IDC06 or bare direct IDC06 path)
│   ├── cmd_hvpp.cpp        HVPP 0x20-0x2D handlers
│   └── cmd_hvsp.cpp        HVSP 0x30-0x3C + STK600 aliases 0x3D/0x3E
├── targets/
│   ├── device_db.{h,cpp}   signature lookup table (shield UI/signature detection)
│   ├── prog_device_db.{h,cpp}  generated PROGMEM per-device tables (XMEGA PDI/JTAG 38 rows/50 parts,
│   │                           UPDI 131 rows/140 parts, debugWIRE 54 rows/87 parts) + lookup/getters
│   ├── prog_device_apply.{h,cpp}  bind table row to Session honoring host SET_PARAM override bits
│   ├── package_db.{h,cpp}  package table, DIP offset mapping, setupISP/setupHVxP (bare profiles 12/13)
│   ├── types.h             AVRPackage/AVRDevice/HVPP_Pins/HVSP_Pins
│   ├── hvpp.{h,cpp}        HVPP control-stack engine, bus primitives, ppWaitReady
│   ├── hvsp.{h,cpp}        HVSP doubleTransfer 11-clock PHY + ATtiny15 16-pulse SCI mode, toggleSCI, hvspWaitReady
│   ├── isp.{h,cpp}         ISP SPI/bit-bang/limp-mode engine
│   ├── bitbang_spi.{h,cpp} ZIF40 software SPI driver (shield; shared helper)
│   ├── tpi.{h,cpp}         TPI bit-bang PHY + NVM engine
│   ├── pdi.{h,cpp}         PDI bit-bang PHY + physical enable/disable
│   ├── xmega_nvm.{h,cpp}   PDI/XMEGA NVM command engine + ENTER/LEAVE
│   ├── updi.{h,cpp}        UPDI single-wire open-drain 8E2 PHY + Data Link instructions
│   ├── updi_nvm.{h,cpp}    UPDI SIB/NVMCTRL v0/v2..v6 engine + ENTER/LEAVE/lock/erase
│   ├── jtag_tap.{h,cpp}    IEEE 1149.1 TAP bit-bang PHY (pins, reset, 4-bit/1..32-bit IR scans, DR scans, stream, IDCODE)
│   ├── classic_jtag.{h,cpp} classic AVR JTAG programming engine (15-bit PROG_COMMANDS, page load/read, erase, fuses/lock/signature/OSCCAL)
│   ├── jtag.{h,cpp}        XPROG JTAG dispatch, IDCODE/variant selection, XMEGA PDICOM 9-bit frame transport
│   ├── jtag_bsdl.{h,cpp}   classic AVR IEEE 1149.1 boundary scan (BS_* 0x30..0x34, IDCODE-selected 55-signature/81-part
│   │                       table from tools/classic_jtag_bsdl.json: 54 rows/80 parts with BSR/IR/opcodes,
│   │                       ATmega406 bsBsrBits=0; host BSDL IR/BSR/opcode/part overrides, ATmega406 clean failure,
│   │                       raw IR/DR scans, 1024-bit cap)
│   ├── jtag_ocd.{h,cpp}    classic AVR JTAG OCD debugger (OCD_* 0x40..0x4F, IR 0x08..0x0C, IDCODE table auto-apply of
│   │                       OCDR/SP/SPMCSR (low-I/O OUT or extended-data STS)/RAMPZ/EEPROM/SPM_PC, OCD register/BCR/BSR maps,
│   │                       16-bit word PC/CPU/SREG/SP/SRAM/flash LPM/ELPM+SPM/EEPROM EECR (EEPM modes/page grouping/ready poll), four comparators + range mask,
│   │                       flow/step/software-BREAK causes, raw OCD registers, one-word EXEC_INSTR, clean leave; >64K-word
│   │                       flash parts set SPM_PC=0 and fail flash writes cleanly (repo-cited AVR060 pp. 4–5 16-bit PC;
│   │                       FreeICE IR 0x0A PC read; BCR bit14 recorded by FreeICE as +4/+2 break PC-read offset;
│   │                       not independently re-verified; no 24-bit/EIND OCD extension implemented)
│   └── debugwire.{h,cpp}   classic-AVR debugWIRE open-drain 8N1 PHY/auto-baud + XPROG mode-4 engine
│                           (signature/ID, registers/SRAM, LPM/SPM flash pages, EEPROM EEPM/
│                           ready polling/page grouping, full OCD debug commands DW_*,
│                           software/hardware breakpoint primitives, LEAVE)
└── frontends/
    ├── frontend.h          FrontendCaps + frontend API/hooks
    ├── frontend_shield.{h,cpp}  stock ZIF40/4053/IDC06 shield mapping, HV/clock hooks, XPROG + JTAG pins
    └── frontend_bare.{h,cpp}    bare Mega 2560 all-protocol pin map (HVPP/ISP/XPROG/HVSP/JTAG D4-D7) + D39/D40 reset hooks
```

Note: `targets/bitbang_spi.cpp` is compiled on both frontends (plain logic);
at runtime the ZIF40 `virtualSpi()` path is only selected on shield because
bare ISP always forces the IDC06-style hardware-SPI path.

## HAL boundary and host build

All portable code (`programmer/`, `protocol/`, `targets/`, `frontends/`)
includes only `hal/hal.h`; it never includes Arduino headers. The HAL covers:

- time/delays: `halMillis`, `halDelayMs`, `halDelayUs`;
- raw AVR port bank: `halPortGet/Set`, `halDdrGet/Set`, `halPinGet` (ports A-L);
- Arduino-numbered pins: `halPinMode/DigitalWrite/DigitalRead` and `halAnalogRead(pin)` (shield 4053/LEDs/keys/VCC-sense; VTG_PIN A0 ADC via `frontendReadVTarget()`, bare deterministic `PARAM_VTARGET` emulation with no ADC circuit);
- serial byte stream, hardware SPI, `halClockOutStart(port, bitMask, pscale,
  cmatch)` / `halClockOutStop` programmable AVR068/STK500 clock output (AVR
  Timer1 OC1C hardware toggle on PB7/D13 for both frontends; shield-only
  Timer2 CTC ISR fallback for arbitrary ZIF pins with OCR2A clamped to >= 32
  CPU-cycle period), and the `halCalClockStart/Stop` AVR053 calibration clock
  output (AVR Timer4 CTC ISR, 244 cycles/half period = 32,786.9 Hz on the
  selected MOSI port/bit; Timer4 is free on both frontends). The host fake
  records start/stop port/mask/pscale/cmatch events;
- frontend hooks `frontendDischarge(bool)` (external switched 510 Ω TPI-reset
  pre-discharge shunt on free D17/PH0, discharge-only while RESET is released,
  input/low safe off at `frontendInit()` and released after each
  `PARAM_DISCHARGEDELAY` pulse) and `frontendReadVTarget()`;
- UI/status trace hooks (`hal/ui.h`).

On AVR these map to `hal_avr.*` / `ui_u8g2.cpp`; on the host build
`test/host/host_hal.cpp` implements the same symbols with deterministic
virtual time, a fake port bank, event trace, scripted pin reads and
synchronous pin write/read observers, while `fake_ui_shield.cpp` records UI
calls. See [`../test/README.md`](../test/README.md) for the full host harness
and [`fake-target-spec.md`](fake-target-spec.md) for the target models.

## Frontends and capabilities

`src/config.h` selects one frontend at compile time
(`-DATMEGAPROG_FRONTEND=1` shield default, `=2` bare). `g_frontendCaps`
describes compile-time capabilities:

| Capability | Shield (`shield`) | Bare (`bare_mega2560`) |
|---|---|---|
| `hasIsp`, `hasHvsp`, `hasHvpp` | true, true, true | true, true, true |
| `hasZif`, `hasIdc06` | true, true | false, true (direct D50-D53 header) |
| `drivesVcc`, `hasVccSwitch`, `hasHvFaultSense` | true, false (ZIF VCC pins), true (VPP_CSENSE D2) | false, optional D3/PE5 (`-DATMEGAPROG_BARE_VCC_SWITCH=1`), false |
| `hasUi`, `hasClockOut` | true, true | false, true (D13/PB7 Timer1 OC1C) |
| `hasTpi`, `hasPdi`, `hasUpdi`, `hasJtag`, `hasDebugWire` | true, true, true, true, true | true, true, true, true, true |

- **Shield**: ZIF40 with 4053 HV routing (logical pin -> port/bit mapping in
  `frontend_shield.h`), IDC06 ISP connector, VCC switching, HV fault sense,
  programmable AVR068/STK500 clock-out on dedicated D13/PB7 (logical 47,
  Timer1 OC1C hardware; arbitrary ZIF pins via manual `xtalSetup()` Timer2
  CTC ISR fallback), OLED/keys/status LEDs, and XPROG adapter pins
  (VCC=1, CLK=2, DATA=3, RESET=4, GND=40; see
  [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md)). UPDI uses DATA
  pin 3 only with external target VCC/level-safe wiring and never drives
  logical pin 1. JTAG uses a passive header on ZIF pins 5 TCK/PF5, 6 TMS/PF6,
  7 TDI/PF7, 8 TDO/PK0 (input) and 40 GND; VCC pin 1 is input-only and
  target VCC is external ([`hardware/jtag_adapter.md`](hardware/jtag_adapter.md)).
  Supported command families: general (including STK600 status/cards/AREF/
  clock-conf/reset/table-revision emulation and AVR053 OSCCAL on ISP + classic
  JTAG), ISP (full AVR068/STK600 SCK duration algorithm), HVPP, HVSP
  (incl. STK600 aliases), XPROG/TPI, XPROG/PDI-XMEGA, XPROG/UPDI, XPROG/JTAG
  and XPROG/debugWIRE. debugWIRE uses IDC06 RESET J9 pin 5 (logical pin 44/PB4/D10 via 4053) as a
  single-wire open-drain dW/RESET pin with external 10–20 kΩ pull-up and
  external target VCC (VCC logical pin 1 is forced input). Free pin D17/PH0
  is the optional external switched 510 Ω TPI-reset pre-discharge shunt
  control (`PARAM_DISCHARGEDELAY`; discharge-only, not series resistance).
- **Bare**: direct-wired Mega 2560 all-protocol fixture with the
  target-independent fixed-signal HVPP D22-D40 map (DATA0..7=PA0..7, control
  PC0..6, RDY PC7, XTAL PD7, reset driver D39/D40) plus direct extended pins:
  - ISP D50-D53 (logical 24..27: RESET PB0, SCK PB1, MOSI PB2, MISO PB3)
    using the existing IDC06 hardware-SPI path; bare ISP enter forces
    `targetISP = IDC06`, skips package/setupISP, and leave does not call
    `setupISP(false)`; software-SPI limp mode runs on the same pins;
  - XPROG D41/D42/D43 (logical 21 CLK/PG0, 22 DATA/PL7, 23 RESET/PL6);
    UPDI uses DATA/PL7 (D42) only with external target VCC and level-safe
    wiring for 3.3 V parts; logical VCC=19 and GND=20 are no-op placeholders
    (external supply/common ground);
  - JTAG direct header D4 TCK/PG5, D5 TMS/PE3, D6 TDI/PH3, D7 TDO/PH4
    (bare logical 41..44; unrelated to shield IDC06 logical 44) with external target VCC and no VCC drive; released by
    `frontendInit()`/`frontendDisconnect()` and JTAG LEAVE;
  - debugWIRE dedicated D2/PE4 (logical 39, `DEBUGWIRE_PIN_DATA`), released
    input low by `frontendInit()`/`frontendDisconnect()`/`releaseExtendedPins()`;
    external 10–20 kΩ pull-up to target VDD and external target VCC required;
  - programmable clock output D13/PB7 (logical 47, `BARE_LP_CLOCKOUT`,
    `hasClockOut=true`): AVR068 `PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH` and
    STK600 `PARAM2_CLOCK_CONF` (OCT/DAC mapped to the closest achievable
    setting <= target frequency) drive PB7 via the Timer1 OC1C hardware toggle
    (no Timer2 fallback on bare); wire to target XTAL1/CLKI (3.3 V level-safe
    adapter for 3.3 V parts). `frontendInit()`/`frontendDisconnect()` preserve
    an active PB7 clock and leave D17/PH0 (`frontendDischarge`) input/low;
    bare has no VTG ADC divider: `frontendReadVTarget()` emulates from
    `PARAM_VTARGET_VAL` (documented emulation/sensing limit);
  - HVSP D44-D49 + A8 (logical 31..37) with compile-time wiring preset 12
    (8-pin positions, default) or 13 (14-pin positions) selected by
    `ATMEGAPROG_BARE_HVSP_PACKAGE`; target VCC comes from an external target
    VDD supply (`drivesVcc=false`), reset comes from the all-MOSFET D39/D40
    `HVPP_Reset` driver output (Q1 IRF9540N/IRF4905, Q2/Q3 IRLZ44N). HVPP
    ENTER sets `currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE` (10), so any
    HVPP target/package works through a passive adapter and a host control
    stack while virtual card IDs deterministically report the fixed fixture
    (`RC 0x05` / `SC 0xF1`) and no stale HVSP profile 12/13 is carried over.
    HVSP ENTER with `latchCycles >= 16` selects the ATtiny15L 16-pulse SCI
    clock mode (PB3 = DIP pin 2, 16 SCI pulses per logical HVSP bit).
  - Optional **D3/PE5** external target-VCC load switch
    (`-DATMEGAPROG_BARE_VCC_SWITCH=1`, `hasVccSwitch=true`): the switch gates
    the external target VDD supply and defaults ON after `frontendInit()`;
    HVPP/HVSP ENTER with `toggleVtg != 0` drives it off, waits `powerOffDelay`
    ms and back on. Logical VCC 19 remains a no-op placeholder for
    TPI/PDI/UPDI/JTAG safety; circuit/BOM in
    [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md)
    §1.2 and [`hardware/schematics/bare_vcc_switch.svg`](hardware/schematics/bare_vcc_switch.svg).
  - `frontendInit()`/`frontendDisconnect()` release all extended pins to
    input/low while preserving the reset-driver bits and unrelated port bits.
  Supported command families: general, ISP, HVPP, HVSP (incl. STK600
  aliases), XPROG/TPI, XPROG/PDI-XMEGA, XPROG/UPDI, XPROG/JTAG and XPROG/debugWIRE (mode 4). There is
  no UI, ZIF signature detection or HV fault sense on bare; built-in VCC
  switching is absent by default (fixed target VCC is external, with the
  optional D3/PE5 load switch above).
  Wiring/circuits: [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md).
- **Reset driver**: standalone all-MOSFET bare-fixture schematic/BOM/netlist/
  equations/checks in
  [`hardware/bare_reset_driver.md`](hardware/bare_reset_driver.md): D39
  drives Q2 IRLZ44N which switches Q1 IRF9540N (or IRF4905) P-MOSFET 12 V
  high-side; D40 drives Q3 IRLZ44N low-side sink through R7 1 kΩ / R8 10 kΩ
  with R6 330 Ω 0.5 W overlap limiter (shared by the HVPP fixed-signal fixture
  and HVSP header through a one-target-at-a-time jumper/selector).

## Session state

`Session` (`src/programmer/session.h`) is the single mutable state object
(one static instance in `app.cpp` on AVR; stack instances in host tests):

- STK500v2 parser state: `seqNum`, `msgLength`, `msgCPoint`,
  `msgBuffer[285]`, `msgState`, `msgChecksum`, `msgLastByteMs`;
- `progMode` (`NONE`, `ISP`, `HVPP`, `HVSP`, `JTAG`, `UPDI`, `TPI`, `PDI`, `DEBUGWIRE`);
- `STKP_*` entry/parameter fields and `STKP_address`;
- `PARAM_*` writable/emulated parameters (`PARAM_VTARGET`, `PARAM_VADJUST`,
  `PARAM_OSC_PSCALE/CMATCH`, `PARAM_SCK_DURATION` + STK600 selector,
  `PARAM2_AREF0/1`, `PARAM2_CLOCK_CONF`, `PARAM_RESET`, `PARAM_DISCHARGEDELAY`,
  `PARAM2_RC/EC_ID_TABLE_REV`), `statusLedMask`, `controlStack[32]` +
  `controlStackLoaded`, and legacy `CMD_SET_DEVICE_PARAMETERS` fields:
  `deviceParamsLoaded` plus `deviceCode`, `deviceRevision`, `deviceProgType`,
  `deviceParMode`, `devicePolling`, `deviceSelfTimed`, `deviceLockBytes`,
  `deviceFuseBytes`, `deviceFlashPollVal1/2`, `deviceEepromPollVal1/2`,
  `devicePageSize`, `deviceEepromSize`, `deviceFlashSize` (applied as
  fallbacks/gates/bounds while STK500v2 per-command fields remain
  authoritative; see Session inline helpers); ISP SCK state
  `sckDurationStk600`, `ispSckSoft`, `ispSckQuarterUs`, `ispLimpStep`,
  `ispLimpQuarterUs`;
- shared XPROG state: `xprogMode` (PDI/JTAG/TPI/UPDI/DEBUGWIRE),
  `xprogParamOverrides` (64-bit `XPRG_OVR_*` bitmask set by each accepted
  `XPROG_CMD_SET_PARAM`, including the classic JTAG page/OCD/BSDL bits),
  `xprogDevKind` (`PROG_DEV_KIND_NONE/XMEGA/UPDI/DEBUGWIRE/JTAG`),
  `xprogDevIndex` (selected table row or `0xFFFF`),
  `dwDwdrAltAddr` (alternate DWDR for the ATtiny2313/2313A ambiguous
  signature, 0 = none), `xprogNvmBase`
  (default `0x010001C0`), `xprogEepPageSize` (default 32),
  `xprogNvmCmdReg` (0x33), `xprogNvmCsrReg` (0x32), `xprogFlashPageSize`
  (default 64), `xprogUpdiNvmBase` (default `0x1000`), `xprogUpdiNvmVer`,
  `xprogUpdiFlags`, `xprogJtagVariant` (default 2 = XMEGA, 1 = classic AVR),
  `jtagActiveVariant`, `xprogJtagPageSize` (default 256), `xprogJtagPageMode`,
  `jtagIdcode`, classic JTAG boundary-scan state (`jtagBsIrBits`, `jtagBsPart`,
  `jtagBsOpcodeValid`, `jtagBsOpcode[6]`, `jtagBsBsrBits`, `jtagBsActive`) and
  classic JTAG OCD state (`jtagOcdActive/State/Cause/Pc`,
  `jtagOcdOcdrAddr`, `jtagOcdSregAddr`, `jtagOcdSplAddr`, `jtagOcdSphAddr`,
  `jtagOcdSpmcsrAddr`, `jtagOcdSpmcsrData` extended-data address,
  `jtagOcdRampzAddr`, `jtagOcdEepRegs[4]`, `jtagOcdSpmPc`, delays/EEPROM
  mode/page/timeout, four breakpoint slots/masks), plus compact debugWIRE state
  `dwBitUs`, `dwDwdrAddr`, `dwSpmcsrAddr`, `dwEepRegs[4]`, `dwRampzAddr`
  (0=disabled default), `dwSpmPc` (full 16-bit), `dwSpmDelayMs`,
  `dwEepromDelayMs`, `dwEepPageSize` (default 1), `dwEepMode` (default 0),
  `dwEepReadyTimeoutMs` (default 20), `dwPc`, `dwHwbp`, `dwState` (running/PC
  valid/PC dirty/after-break/HWBP valid/run-HWBP), `dwStopCause`.
- target/package state: `currentMCU`, `currentMCUpackage`, `HVPP`, `HVSP`,
  `ZIF40_PIN_*`, `targetISP`, `signature[3]`, `ispLimpStep`, `STKError`,
  `newClear`, `STKdump`, `viewMode`.

No heap allocation is used in firmware code paths; state stays in the single
Session and PROGMEM tables.

## Build environments and size budgets

PlatformIO (`platformio.ini`) is pinned to the baseline toolchain/deps for
reproducible builds: `platform = atmelavr@5.3.0`,
`framework-arduino-avr@5.4.0`, `toolchain-atmelavr@1.70300.191015` and
`olikraus/U8g2@2.36.18` (shield only). Refresh pins deliberately together with
the size/symbol baselines.

| Env | Frontend | Purpose |
|---|---|---|
| `shield_stock` | `ATMEGAPROG_FRONTEND_SHIELD` | stock Mega 2560 shield + XPROG adapter, U8g2 UI; stock 16U2 profile, 115200 (default) |
| `shield_custom` | `ATMEGAPROG_FRONTEND_SHIELD` | same shield frontend; custom 1 Mbaud 16U2 bridge profile (`-DATMEGAPROG_BAUDRATE=1000000UL`) |
| `bare_mega2560_stock` | `ATMEGAPROG_FRONTEND_BARE_MEGA2560` | bare Mega 2560 direct-wired all-protocol fixture, no UI; stock 16U2 profile, 115200; optional `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` for 14-pin HVSP |
| `bare_mega2560_custom` | `ATMEGAPROG_FRONTEND_BARE_MEGA2560` | same bare frontend; custom 1 Mbaud 16U2 bridge profile (`-DATMEGAPROG_BAUDRATE=1000000UL`) |

`ATMEGAPROG_BAUDRATE` in `src/config.h` defaults to 115200; the `*_custom`
envs add `-DATMEGAPROG_BAUDRATE=1000000UL` (fixed 1,000,000 8N1 full-duplex
custom 16U2 bridge, which ignores host virtual line coding; 1 Mbaud is
non-whitelisted so the bridge stays in probe mode). That 16U2 firmware is
maintained separately outside this repository; its neutral default USB
identity is `ATmega16U2` / `ATmega16U2 USB Bridge`, and build-time profiles
include `USB_PROFILE=atmegaprog` → `ATmegaProg` / `ATmegaProg USB Bridge`
(build-time only). VID/PID remains `2341:0042`, so the host cannot distinguish
stock vs custom 16U2 from USB ID. The compile-time guard rejects 2 Mbaud and
any unsupported rate with `#error`. All envs keep `upload_speed = 115200` for the Mega 2560
bootloader through the 16U2 DTR pass-through; custom envs set
`monitor_speed = 1000000`, `monitor_dtr = 0` and `monitor_rts = 0`. Normal
Python host tools open with DTR/RTS deasserted and default to 115200; custom
usage passes `--baud 1000000` (or `-Baud 1000000` to the preflight helper).

`tools/check_size.py` enforces a +5% tolerance over accepted per-branch
baselines with hard Mega 2560 limits (253,952 B flash / 8,192 B RAM) and
symbol isolation (bare must not contain UI/U8g2/Wire/signature-table/Timer2
symbols; shield must retain UI/signature/Timer2). Both frontends include the
Timer1 OC1C clock-out hardware and the Timer4 calibration clock; bare has no
Timer2 fallback, so Timer2 symbols remain forbidden only there. All protocol
engines (ISP/HVPP/HVSP/TPI/PDI/UPDI/XPROG/JTAG/debugWIRE) are now linked on both frontends; only
truly absent UI/menu symbols stay forbidden on bare. Every baseline update is
explicit and recorded in `BASELINE_HISTORY` in the script. Current sizes after
the EEPROM per-byte and custom-1M RX fixes are:
`shield_stock` 109,714 B/2,445 B RAM, `shield_custom` 109,758 B/2,637 B RAM,
`bare_mega2560_stock` 90,056 B/1,180 B RAM and `bare_mega2560_custom` 90,046
B/1,372 B RAM (+192 B RAM on custom envs for `SERIAL_RX_BUFFER_SIZE=256`;
app poll loops drain all pending UART bytes; custom RAM baselines explicitly
updated; baseline history:
shield 45,940 B/1,902 B RAM and bare 26,246 B/639 B RAM; `feature/pdi-usart-cleanup` removed the legacy AT89 entries and added the optional USART3 PDI fast path, `feature/jtag-xprog` added JTAG, and `feature/debugwire` added debugWIRE; the combined integration baseline is shield 54,916 B/1,921 B RAM and bare 36,010 B/658 B RAM, followed by runtime timing/JTAG updates, `feature/updi-full` (emulated UPDI CRC/section erase), `feature/debugwire-full` (>64 KiB RAMPZ/ELPM+SPM, partial-page read-modify-write, full 16-bit SPM PC), `feature/tpi-usart` and `feature/stk500v2-completeness` (general commands/entry timing, optional bare D3/PE5 VCC load switch); `feature/stk500-clockout` (AVR068/STK500 programmable clock on both frontends: Timer1 OC1C PB7 hardware on both, shield-only Timer2 fallback with clamp, CMD_OSCCAL moved Timer1 -> Timer4) adds +554 B flash / +3 B RAM shield and +280 B flash / +1 B RAM bare over the prior integration actuals (61,656/2,241 and 42,500/980); still within the existing +5% limits, so the baseline is unchanged. `feature/debugwire-ocd-full` adds the full debugWIRE debugger/OCD extension (`DW_*` 0x20–0x2B), software/hardware breakpoint primitives, PC tracking/restoration and EEPROM EEPM/ready-polling/page grouping: actual sizes shield 65,568 B flash / 2,255 B RAM and bare 46,138 B flash / 992 B RAM (+3,358 B flash / +11 B RAM each over the prior clock-out actuals); explicit baseline update to 65,568/2,255 (shield) and 46,138/992 (bare), limits 68,846/2,367 and 48,444/1,041. `feature/full-stk500-protocol` (`integration/complete` `313d5f1`) combines the full debugWIRE OCD/GDB/EEPROM work with the full STK500/STK600 work (full SCK duration algorithm, active legacy device parameters, AVR053 OSCCAL on classic JTAG, STK600 status/card/AREF/CLOCK_CONF/RESET/table-revision emulation and the external switched 510 Ω discharge sink on D17/PH0): combined actual sizes shield 71,104 B flash / 2,342 B RAM and bare 51,470 B flash / 1,035 B RAM (+5,536/+87 shield and +5,332/+43 bare over the debugwire-ocd-full baseline); baseline 71,104/2,342 (shield) and 51,470/1,035 (bare), limits 74,659/2,459 and 54,043/1,086. `feature/jtag-boundary-ocd-full` merged with `integration/complete` adds the full classic AVR IEEE 1149.1 boundary-scan engine (`jtag_bsdl.*`: BS_* 0x30–0x34, host BSDL IR/BSR/opcode/part params, built-in ATmega128 205-bit and ATmega16 141-bit BSR tables, raw IR/DR scans up to 1024 bits) and classic AVR JTAG OCD debugger (`jtag_ocd.*`: OCD_* 0x40–0x4F, IR 0x08–0x0C, PC/CPU/SREG/SP/SRAM/flash/EEPROM access with EEPM modes/page grouping/ready polling, four hardware comparators with PDMSB/PDSB range mask, flow/step/BREAK causes, raw OCD registers, EXEC_INSTR, clean leave), plus XPROG vendor subcommands/SET_PARAM 0x20–0x2C and 0x30–0x33, Session state and the host GDB stub `tools/avr_jtag_gdbstub.py`: combined actual sizes shield 81,354 B flash / 2,428 B RAM and bare 61,800 B flash / 1,165 B RAM; explicit combined baseline update to 81,354/2,428 (shield) and 61,800/1,165 (bare), limits 85,421/2,549 and 64,890/1,223. See the comments in `tools/check_size.py` for the current explicit baseline. `feature/per-device-tables` merged with `integration/complete` @ `adffd66` combines both feature sets and extends the generated PROGMEM tables to classic AVR JTAG programming/OCD/boundary scan (55 signatures / 81 parts from the cited `tools/classic_jtag_bsdl.json` manifest plus `avrdude.conf.in`/`avrintel.c`), with IDCODE auto-apply at ENTER for programming/BS/OCD, host `SET_PARAM` override precedence, extended-data SPMCSR via `STS` for ATmega64/128 and unknown-part fallback: combined actual sizes shield 108,538 B flash (108,136 text + 402 data) / 2,429 B RAM (402 data + 2,027 bss) and bare 88,940 B flash (88,826 text + 114 data) / 1,166 B RAM (114 data + 1,052 bss), +27,184/+1 shield and +27,140/+1 bare over the integration/complete baseline; explicit combined baseline update to 108,538/2,429 (shield) and 88,940/1,166 (bare), limits 113,964/2,550 and 93,387/1,224; bare keeps no Timer2 symbols. `fix/hardware-audit-findings` (stock Rev2 schematic pin/KEY_OK/PF0 fixes and audit doc/tooling updates) updates the shield actual/baseline to 108,574 B flash (108,172 text + 402 data + 2,027 bss) / 2,429 B RAM (limit 114,002/2,550); bare is unchanged at 88,940/1,166 (limit 93,387/1,224). `fix/firmware-audit-findings` merged with `integration/complete` (`b9c3606`) combines the protocol/compliance audit fixes (XMEGA/classic IDCODE order, classic page-mode-1 first-in-chain streaming/rejection, GDB stub EEPROM map/configure-before-ENTER/TCP checksum framing, debugWIRE SREG preservation, TPI reset-driver latch-before-DDR glitch fix, legacy ENTER 0x53 poll and fuseBytes per-index decoding, AVR068 7.3728 MHz clock conversion, SCK duration bounds, bare HVPP profile 10) with the hardware audit fixes: exact combined sizes shield 109,264 B flash (108,846 text + 418 data) / 2,445 B RAM (418 data + 2,027 bss) and bare 89,624 B flash (89,496 text + 128 data) / 1,180 B RAM (128 data + 1,052 bss), +690/+16 shield over the hardware-audit baseline (108,574/2,429) and +684/+14 bare over the per-device-tables baseline (88,940/1,166); explicit combined baseline update to 109,264/2,445 (shield) and 89,624/1,180 (bare), limits 114,727/2,567 and 94,105/1,239; bare keeps no Timer2 symbols. `feature/16u2-1mbaud` splits the two envs into `shield_stock`, `shield_custom`, `bare_mega2560_stock` and `bare_mega2560_custom` with explicit per-env baselines (109,264/2,445, 109,268/2,445, 89,624/1,180 and 89,628/1,180; limits 114,727/2,567, 114,731/2,567, 94,105/1,239 and 94,109/1,239) and no protocol changes.

## Protocol and target support matrix

| Target family | Interface | Frontend | Engine / status |
|---|---|---|---|
| Classic AVR tiny/mega (8/14/20/28/40-pin) | ISP | shield (ZIF40 bit-bang + IDC06 hardware SPI); bare direct D50-D53 IDC06-style header | Implemented; full AVR068 §5.7.10 (1-byte) / AVR079 §11.6 (STK600 16-bit) SCK duration algorithm with hardware divider <= requested (8 MHz..125 kHz) and GPIO software SPI for lower rates (never faster than requested), live SCK reconfiguration on SET, bounded polling, software-SPI limp-mode retries that never speed up; bare always uses IDC06 hardware SPI/software path with external target VCC and no ZIF package setup. |
| Classic AVR mega/tiny with HVPP profile | HVPP | shield ZIF profiles 1/2/3/6/7 + bare target-independent fixed-signal fixture | Implemented; 32-byte control stack (default/uploaded; host supplies part-specific `pp_controlstack`; `kInit` applied during entry, `kDone` post-entry idle), strobe-safe phased/atomic controls with real ≥1 µs DS8160 Table 32-7 timing, exact host `latchCycles`, RSTDELAY before RESET high, failed ENTER returns `STATUS_CMD_FAILED`/clears session, target VCC ≥4.5 V check, generic `PARAM_HVPP_ENTRY_ALT` alternate VCC+12 V entry on VCC-switch frontends (VCC-less bare documented limitation), >64 KiB extended address byte, fuse program address 0..3 (low/high/ext/ext2) and fuse read address 0..2 only (read index 3 rejected instead of aliasing lock), readByte DATA bus cleanup, D39/D40 reset sequencing, fault sense (shield), exact-timeout RDY polling; any HVPP target/package via passive adapter on bare. |
| Classic AVR tiny (HVSP parts) | HVSP + STK600 aliases | shield ZIF; bare direct header wiring presets 12/13 | Implemented; validated handlers, page/word/byte modes, bounded SDO polling, ENTER/LEAVE safety; ATtiny15L 16-pulse SCI mode selected by ENTER `latchCycles >= 16`; bare uses external target VCC and the D39/D40 reset-driver output; any HVSP part via passive adapter. |
| Reduced-core tinyAVR (ATtiny4/5/9/10/20/40/102/104) | TPI via XPROG 0x50/0x51 | shield XPROG adapter; bare D41/D42/D43 | Implemented: bit-bang PHY (default, phase delay 0xE4) and optional ATmega2560 USART3 synchronous fast path (`TPI_USART` 0xE5=1, baud 50..2000 kHz via 0xE6 default 1 MHz; D14/D15+XCK3, RESET still on D43/shield pin 4), enter/leave, chip/section erase, word write, read, NVM polling; signatures/profile 8/9/11; bare VCC/GND placeholders require external VCC before ENTER. |
| XMEGA | PDI via XPROG 0x50/0x51 | shield XPROG adapter; bare D41/D42 level-safe adapter | Implemented: bit-bang PDI PHY, enter/leave with reset-clear retries, NVM read/write page+byte, erase, CRC; built-in 38-signature/50-part table auto-detected at ENTER by signature at `0x01000090` (zero per-device SET_PARAM; host overrides win; unknown signatures fall back); external 3.3 V VCC required, plus level shifting on bare. |
| Classic AVR with JTAG | JTAG via XPROG mode `1` (variant `1`) | shield ZIF JTAG pins 5/6/7/8/40; bare D4/D5/D6/D7 JTAG header | Implemented in full: IEEE 1149.1 TAP bit-bang with runtime `JTAG_HALF_US` (1..50 µs), optional multi-device chain (`JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS`), IDCODE validation, AVR_RESET/PROG_ENABLE 0xA370, 15-bit PROG_COMMANDS, chip erase, flash page load/read via `JTAG_PAGE_MODE=1` virtual page registers (valid only when the target is first-in-chain, `chainPos == chainLen-1`; other positions rejected before pin activity) or `JTAG_PAGE_MODE=2` 8-bit Flash Data Byte Register, EEPROM/fuse/lock/signature/OSCCAL; **boundary scan** (`BS_*` 0x30–0x34: IDCODE/BYPASS/EXTEST/SAMPLE-PRELOAD/AVR_RESET/USERCODE, raw IR/DR scans up to 1024 bits, chain BYPASS); **OCD debugger** (`OCD_*` 0x40–0x4F: halt/continue/step/reset/run-to/wait-stop, 16-bit word PC, CPU/SREG/SP/SRAM/flash/EEPROM debug memory, four hardware comparators with PDMSB/PDSB range-mask exclusion, flow/step/software-BREAK causes, raw OCD registers, one-word EXEC_INSTR, clean leave); host GDB stub `tools/avr_jtag_gdbstub.py`. Built-in 55-signature/81-part classic JTAG table (IDCODE-selected at `ENTER_PROGMODE`, `BS_ENTER` and `OCD_ENTER`) auto-populates page size/mode, EEPROM page size, OCDR/SREG/SP/SPMCSR (low-I/O via `OUT` or extended data via `STS`, e.g. ATmega64/128 0x68)/RAMPZ/EEPROM I/O addresses, SPM PC and — for 54 rows / 80 parts — BSDL BSR/IR/opcodes with zero per-device SET_PARAM; explicit host overrides win, unknown parts keep host parameters; ATmega406 stores `bsBsrBits=0` and needs host BSR length. Genuine limits: raw JTAG OCD 16-bit word PC model (repo-cited AVR060 pp. 4–5; FreeICE measured IR 0x0A PC read; BCR bit14 recorded by FreeICE as the +4/+2 break PC-read offset selector — repo-cited, not independently re-verified — and no 24-bit PC/EIND extension is implemented) so OCD flash writes fail cleanly on >64K-word parts ATmega2560/2561/256RFR2/2564RFR2 (SPM_PC=0), OCDEN fuse + lock bits clear, four comparators with PDMSB/range-mask exclusion, EEPROM byte-wise EECR access with EEPM modes/page grouping/EEPE polling, ATmega406 row stores no BSR (its cited datasheet 2548F §26/§28.7.5 in `tools/classic_jtag_bsdl.json` records no boundary-scan chain/BSDL; repo-cited, not independently re-checked; `BS_ENTER` needs host BSR length), USERCODE opcode and cell-to-pin mapping remain host-supplied/raw scans; external target VCC, 5 V direct wiring. Host-tested only. |
| XMEGA with JTAG | JTAG via XPROG mode `1` (default variant `2`) | same JTAG headers; external 3.3 V + level-safe adapter | Implemented: TAP IDCODE + PDICOM 9-bit frames (8E1 parity, BREAK/DELAY/EMPTY timing) carrying the PDI byte protocol into the shared `xmega_nvm` engine (enter/leave, read/write, erase, CRC) and standard XPROG commands/parameters. IDCODE part bits 27:12 auto-select the shared XMEGA table row (16 JTAG-flagged rows) and populate NVMBASE/EEPPAGESIZE/FLPAGESIZE at ENTER with zero per-device SET_PARAM; host overrides win, unknown Atmel part numbers fall back to host values. Host-tested only. |
| tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related UPDI parts | UPDI via XPROG 0x50/0x51 (mode 3) | shield XPROG DATA pin 3; bare D42 DATA only | Implemented: single-wire open-drain 8E2 PHY on DATA (~100 kbaud nominal default, bit time selectable 4..100 us via `XPRG_PARAM_UPDI_BIT_US=0xE3`), BREAK/double-BREAK, link init, SIB/NVM version detection, key/lock sequence, NVMCTRL v0/v2..v6 flash/EEPROM/user-row/fuse/lock read/write and chip/page/EEPROM/user-row erase; built-in 131-signature/140-part table (85 AVR/47 tinyAVR incl. 9 `*auto`/8 megaAVR) auto-detected at ENTER from SIB NVM version + signature at 0x1100 (v0/v2/v3) or 0x1080 (v4/v5/v6) populates page sizes, NVM base and section geometry with zero per-device SET_PARAM (host overrides win; unknown/SIB-mismatch parts fall back); firmware-emulated CRC (CRC-16/CCITT-FALSE over real UPDI data-space reads) and APP/BOOT section erase (normal per-version NVM page erases) using table-populated or host-supplied geometry `XPRG_PARAM_UPDI_{APP,BOOT,FLASH}_{BASE,SIZE}` 0x18..0x1D; CONFIG erase remains unsupported (no UPDI CONFIG section); 12 V HV-UPDI activation via one-shot `XPRG_PARAM_12V_UPDI_ACTIVATION` 0x07 + `UPDI_HV_PULSE_US` 0x1E (100..1000 us, default 500), shield 4053 route to ZIF pin 4 / VPP_CSENSE fault abort and bare D39/D40 reset-driver high-Z pulse with external R_HV/R_DATA/clamp/pull-up HV-UPDI adapter; external target VCC + external DATA pull-up, level-safe wiring (e.g. TXS0108E) for 3.3 V parts; host-tested only. |
| Classic AVR with debugWIRE | debugWIRE via XPROG 0x50/0x51 (mode 4) | shield IDC06 RESET J9 pin 5 = logical 44/PB4 via 4053; bare dedicated D2/PE4 logical 39 | Complete debugWIRE programming/OCD implementation: single-wire open-drain 8N1 PHY (never drives high), BREAK/0x55 auto-baud at clock/128, signature/ID, CPU registers/SREG/SP/PC, SRAM, flash page erase/program/read via LPM/ELPM+SPM/DWDR (≤64 KiB default; 24-bit RAMPZ:Z up to 0xFFFFFF with `DW_RAMPZ_ADDR` 0x14), partial/unaligned flash page writes via RMW, EEPROM EEPM modes 00/01/10 with EEMPE/EEPE, host page-size grouping, bounded EEPE ready polling (`DW_EEPROM_READY_TIMEOUT_MS` 0xE7; timeout 0 legacy delay) and byte fallback; built-in 54-signature/87-part table auto-detected at ENTER from the `0xF3` signature populates FLPAGESIZE/DWDR/SPMCSR/EEPROM regs/SPM PC/RAMPZ/EEPROM page+mode with zero per-device SET_PARAM (host overrides win; unknown parts keep host values; ATtiny2313/2313A probe DWDR 0x1F/0x27; EEARH=0 skips the high-byte write); debugger extension v1 `XPRG_CMD_DW_*` 0x20–0x2B (status/halt/continue/step/reset/read/write PC/run-to/set/get HWBP/offline exec/wait stop, status record, running gating, timeout/BREAK resync); software BREAK breakpoints in flash (one hardware comparator shared with run-to-cursor and single-step, no multi-comparator hardware breakpoint set; two-word step-over via flash restore/re-step/reinsert); GDB RSP helper `tools/avr_dw_gdbstub.py`; delays remain host/default configured; classic AVR CPU EEPROM has no page buffer over debugWIRE (parallel/SPI/JTAG programming only, primary-source proof in protocol-reference); fuses/lockbits/chip erase require LEAVE 0x06 + ISP/HVSP/HVPP; external 10-20 kOhm pull-up + external target VCC; host-tested only. |
| AVR | JTAG | both frontends | Implemented via XPROG mode `1` (XMEGA default variant `2` with PDICOM 9-bit frames; classic AVR variant `1` with `JTAG_PAGE_MODE=1` ATmega128-style virtual page registers or `JTAG_PAGE_MODE=2` 8-bit Flash Data Byte Register, full IEEE 1149.1 boundary scan 0x30–0x34 and classic AVR JTAG OCD debugger 0x40–0x4F with GDB RSP stub helper, built-in 55-signature/81-part classic JTAG table auto-applied by IDCODE with host override/unknown fallback; multi-device chains and runtime `JTAG_HALF_US` supported); host-tested only. |
| XMEGA PDI | hardware USART fast path | both frontends | **Implemented** (`XPRG_PARAM_PDI_USART=1`): ATmega2560 USART3 synchronous 8E2 (even parity) at 2 MHz default (runtime-selectable 50..8000 kHz via `XPRG_PARAM_PDI_USART_BAUD_KHZ=0xE2`; 8 MHz = F_CPU/2 is the ATmega2560 synchronous-master ceiling at 16 MHz) on D14/D15 + XCK3 (TQFP pin 65), with RX framing/parity/overrun errors mapped to FAILED; default remains software bit-bang (~500 kHz on the XPROG pins, half-bit selectable 1..50 us via `XPRG_PARAM_PDI_BIT_US=0xE1`). The same USART3 transport has a TPI fast path (`TPI_USART` 0xE5 / `TPI_USART_BAUD_KHZ` 0xE6, 50..2000 kHz default 1 MHz; TPI target max 2 MHz). |

## HVPP control stack

`targets/hvpp.cpp` implements the AVR068/avrdude `pp_controlstack` control-stack bus:
8 operation groups (`LOAD_ADDR`, `LOAD_DATA`, `LOAD_CMD`, `DONE`,
`COMMIT_DATA`, `ENABLE_READ`, `PAGE_LOAD`, `INIT`) x 4 byte-select entries
(`LOW`, `HIGH`, `EXT`, `EXT2`) = 32 bytes. Byte layout: bit0 BS2, bit1 unused,
bit2 OE, bit3 WR, bit4 BS1, bit5 XA0, bit6 XA1, bit7 PAGEL (levels, not
inverted). `applyHvppControls()` is strobe-safe and phased: release active
strobes holding BS/XA, update non-strobe fields with strobes inactive, assert
new strobes, each phase settling with a real ≥1 µs delay (AVR `halDelayUs(1)`
uses a real 2 µs minimum). The bare fixture writes all seven controls
atomically to PORTC in one port write per phase; shield/nonstandard maps use
ordered per-pin writes. `CMD_SET_CONTROL_STACK` stores an uploaded 32-byte
stack; if absent, a built-in standard ATmega8/64/ATmega328 default stack is
used. `kInit` is applied during entry before HV (DATA tri-stated), `kDone`
low is the post-entry idle pattern; `toggleXTAL` uses setup/high/low/hold
≥1 µs phases; `readByte` tri-states DATA, waits ≥1 µs access, releases OE
and restores DATA output/idle 0x00. The bare fixture uses an atomic PORTA
byte write fast path when the data pin list is exactly logical 1..8;
shield/nonstandard lists fall back to per-pin `zifWrite`. ATmega64A
fuse/lock mapping is verified in tests (`test_hvpp_program_sequences.cpp`):
write fuse Low BS2=0/BS1=0, High 0/1, Extended 1/0, Ext2 1/1; read fuse Low
0/0, Lock 0/1, Extended 1/0, High 1/1; fuse read address 3 is rejected
(`STATUS_CMD_FAILED`, no pin activity) rather than aliasing the lock selector. ENTER applies
`resetDelayMs` + `resetDelayUs*10` before RESET high/+12 V, honors host
`latchCycles` exactly and rejects target voltage <4.5 V. Failed ENTER (HV
fault or RDY timeout) returns `STATUS_CMD_FAILED`, clears the session and
releases HV/reset/bus. `PARAM_HVPP_ENTRY_ALT` (0x2B) selects generic DS8160
§31.6.1 alternate VCC+12 V entry on `drivesVcc`/`hasVccSwitch` frontends for
any HVPP-capable AVR with `RSTDISBL` or External Crystal/RC clock fuses
(normal XTAL1-pulse entry unavailable); bare default without VCC switching
rejects it with no activity (host workaround: optional D3/PE5 switch or
ISP/JTAG External Clock `CKSEL=0000`). >64 KiB
addresses use `CMD_LOAD_ADDRESS` bit31 and reload the stack EXT address byte
on change; STK600 serial-dialect PP command bytes/responses are identical to
STK500 PP (USB-native STK600 transport is not emulatable).

## Parser / frame hardening

- STK500v2 request body limit is `STK_MAX_REQUEST_BODY = 275` bytes
  (`msgBuffer[285]` capacity; requests >275 dropped while parsing header).
- Bad checksum returns `[ANSWER_CKSUM_ERROR, ANSWER_CKSUM_ERROR]` (0xB0 0xB0)
  with the request sequence and never dispatches.
- Zero-length body returns `[0x00, STATUS_CMD_UNKNOWN]` immediately without
  dispatch or stale-buffer access (`allow_zero_length` in test codec mirrors
  this).
- Header resync: `MESSAGE_START` in place of `TOKEN`/size-high restarts
  parsing; size-low restarts when the combined length would exceed 275; other
  bad tokens/oversized frames drop to idle. Byte-at-a-time parser, 100 ms
  inter-byte timeout (wrap-safe), sequence echo, concatenated frames and
  seeded fuzz/canary coverage are tested.
- Unknown commands return `[cmd, STATUS_CMD_UNKNOWN]` + `STKError = cmd`.
- General command validation before field reads: `SET_PARAMETER` length/type,
  `GET_PARAMETER` unknown -> FAILED, `LOAD_ADDRESS` exact length 5,
  `SET_CONTROL_STACK` exact length 33; `SCK_DURATION` 1-byte/2-byte params.
- Command-family gating: ISP/HVSP/TPI/PDI/JTAG data commands require their
  `progMode`; HVPP data/control commands require `HVPP`; XPROG uses XPROG
  framing `[0x50, subcmd, status, data...]` with `SET_PARAM` shared across
  modes (PDI/JTAG/TPI/UPDI/DEBUGWIRE) and per-mode validation before pin
  activity; UPDI, debugWIRE, classic JTAG boundary-scan (`BS_LEAVE`) and OCD
  (`OCD_LEAVE`) LEAVE are idempotent and pin-silent when no session is active
  (active debugWIRE LEAVE sends 0x06 to restore RESET/ISP; active OCD LEAVE
  clears breakpoints/disables OCDR/resumes the target), while classic JTAG
  programming `LEAVE_PROGMODE` requires an active programming/OCD session and
  BS/OCD sessions are mutually exclusive with `ENTER_PROGMODE` and each other.

## Test architecture

- `make -C test all` compiles the portable core sources with host `g++`
  against the fake HAL/UI, producing `host_tests_{bare,shield,bare_vcc,baud_custom}`
  and `sim_main_{bare,shield}`.
- C++ suites cover frame/parser, session defaults, device/package DBs,
  frontends (bare all-protocol pin map/reset/HV hooks; shield ZIF/4053/HV/
  HVSP/XPROG), general commands (including SET_DEVICE_PARAMETERS storage,
  OSCCAL AVR053 handshake, FIRMWARE_UPGRADE validation and PARAM_DATA),
  HVPP correctness/sequences/control-stack/timing/data-bus/protocol-
  completeness, ISP validation/
  program-read/multi-poll/limp-SCK/entry-leave timing, XPROG wrapper, TPI
  enter/erase/mem/discharge-delay, PDI PHY/mem/erase-CRC, UPDI XPROG/enter/mem/
  erase, JTAG TAP/classic/XMEGA/boundary-scan/OCD, debugWIRE auto-baud/ENTER/
  LEAVE/ID/registers/SRAM/flash/EEPROM/debug-OCD (halt/run/step/PC/HWBP/
  EXEC_INSTR/BREAK)/EEPROM EEPM modes/ready polling/page grouping, per-device
  table integrity/source consistency (`test_prog_device_db.cpp`, 10 tests:
  uniqueness, page powers of two, offsets/ranges, known rows incl. classic
  JTAG extended SPMCSR/FDBR/no-BSDL/>64K-word cases, apply override precedence)
  and auto-config (`test_prog_device_auto.cpp`, 20 tests per frontend:
  PDI/JTAG/UPDI/debugWIRE/classic-JTAG zero-SET_PARAM identity/query,
  all-entry classic OCD/boundary-scan auto-config, operations incl. extended
  SPMCSR/EEPROM/page modes, host overrides, unknown/SIB-mismatch fallback, UPDI
  CRC/section erase from auto geometry, EEARH-absent EEPROM, ATtiny2313/A DWDR
  probe), and HVSP validation/enter-leave/mem/poll. A third focused
  host binary (`host_tests_bare_vcc`) builds the bare frontend with
  `-DATMEGAPROG_BARE_VCC_SWITCH=1` to verify the optional D3/PE5 VCC load
  switch (active-high default, `-DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1`
  selects active-low external switch polarity), HVPP/HVSP `toggleVtg` cycle sequencing and the generic
  alternate HVPP entry via `hasVccSwitch`, and a fourth
  (`host_tests_baud_custom`) builds `test_config_baud.cpp` with
  `-DATMEGAPROG_BAUDRATE=1000000UL` to verify the custom 16U2 baud profile,
  `BAUDRATE` alias and `halSerialBegin(BAUDRATE)` propagation (the normal
  host binaries verify the default 115200 profile).
  The protocol suites run on both frontends (bare exercises the real
  D41-D53/A8-A9, JTAG D4-D7 and debugWIRE D2 pin maps and profiles 12/13 through
  frontend-agnostic fake targets); bare-specific tests cover extended pins,
  IDC06-forced ISP, profile 12/13 setup, HVSP enter/leave/reset sequencing
  and HVSP->HVPP package switching. Fake bit-level targets:
  `fake_tpi_target.h`, `fake_xmega_target.h`, `fake_hvsp_target.h`,
  `fake_updi_target.h`, `fake_jtag_tap.h` (TAP + classic AVR),
  `fake_xmega_jtag_target.h` (XMEGA PDICOM/NVM) and `fake_jtag_ocd_target.h`
  (bit-level boundary register + classic AVR JTAG OCD CPU/comparators/OCD
  registers/flash/EEPROM/SPM); HVPP/ISP use event traces and scripted
  pin/SPI responses. Host tools include GDB RSP stub tests
  (`test_avr_dw_gdbstub.py`, `test_avr_jtag_gdbstub.py`) in addition to the
  serial/XPROG smoke unit tests.
- Python (`test/py`) contains the vendored STK500v2 codec/client, simulator
  integration tests over pipes (`sim_main`), and golden vector schema/
  re-encode + hardened replay against the bare simulator.
- `test/run_host_tests.ps1` builds, runs C++ + Python tests + tools tests
  (serial smoke, SerialTransport DTR/RTS/baud/fixed-at-open-timeout tests, XPROG/PDI read-only smoke
  and device-table checker tests in `tools/test_device_tables.py`), and runs
  `tools/check_size.py --build` (PlatformIO all four stock/custom envs).
  `tools/gen_device_tables.py` regenerates
  `src/targets/prog_device_db.cpp` from the avrdude primary sources;
  `tools/check_device_tables.py` verifies integrity and source consistency.
- Hardware validation is not automated; so far it is on one bare
  Mega 2560 R3: **ATmega64A ISP full end-to-end target validation on both
  stock 16U2 (COM7, 115200) and custom fixed-1 Mbaud 16U2 (COM13, 1,000,000),
  3/3 back-to-back full cycles each** (2026-12-25/26; ISP data on PE0/PE1 pins
  2/3, D13 ~8 MHz clock on XTAL1 pin 24, 64 KiB flash + 2 KiB EEPROM
  program/verify/raw readback exact; initial target fuses `BF/97/FF`, final
  readback `1B/03/FC` after the hung 1M flash write (root cause: stray
  fuse-write ISP opcodes from a bit-shifted SPI stream after a target clock
  glitch) — chip functional; evidence:
  [`hardware/atmega64a_isp_validation.md`](hardware/atmega64a_isp_validation.md)).
  Other target protocols remain pending; see
  [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md) and
  [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md);
  safe serial smoke (`tools/serial_smoke.py`), read-only avrdude preflight
  (`tools/avrdude_preflight.ps1`, a manual-only operator helper requiring
  PowerShell and avrdude, dry-run by default, not part of the automated test
  suite) and read-only XPROG/PDI smoke
  (`tools/xprog_pdi_smoke.py --allow-pdi-read`) are the hardware steps.
