# Pluggable frontends (Mega 2560 shield / bare direct-wire all-protocols)

Fork of [rocob/ATmegaProg](https://github.com/rocob/ATmegaProg) (GPL-3.0, upstream
v1.1.0 / Rev2, commit `83a6e708d27e2e2fac41cca78430c7c0d22ea15e`) with two
compile-time pin/hardware frontends in `src/frontends/` sharing the same
portable STK500v2 core, HAL and protocol engines. See
[`docs/architecture.md`](docs/architecture.md) for the module layout and
[`THIRD_PARTY_NOTICES.md`](THIRD_PARTY_NOTICES.md) for attribution.

**Status:** automated verification is host-side (unit tests, fake targets,
simulator, size/symbol gate) plus bench runs on one bare Mega 2560 R3.
**ATmega64A ISP target validation passed end-to-end on 2026-12-25/26 with
both 16U2 profiles** — signature `1E 96 02`, external 8 MHz clock on
D13/PB7 → XTAL1 pin 24, ISP data on **PE0 (pin 2)/PE1 (pin 3)**, initial
fuses `BF/97/FF`, lock `FC`→`FF`, and **3/3 back-to-back cycles** per profile
of chip erase + 64 KiB flash program/verify/raw readback + 2 KiB EEPROM
program/verify/raw readback with exact SHA-256 matches:
- stock 16U2 (COM7, 115200, `bare_mega2560_stock`): PASS; link smoke 4/4
  runs after host transport fix `33df757`; stock image restored and current;
- custom fixed-1 Mbaud 16U2 (COM13, 1,000,000, `bare_mega2560_custom`):
  PASS; 1 Mbaud `serial_smoke.py` 8/8; requires the custom-1M RX fix
  (UART drain every poll + `SERIAL_RX_BUFFER_SIZE=256` on custom envs only).

Two firmware defects found/fixed on this bench: non-paged EEPROM per-byte
termination (`7c46f58`) and custom-1M 266-byte page-frame RX overflow. Final
target fuse readback after the hung 1M flash write is `1B/03/FC` (both
profiles; root cause identified as stray fuse-write ISP opcodes from a
bit-shifted SPI stream after a target clock glitch; chip remains functional
with external clock; see
[`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md)
for the full evidence and root-cause note). **HVPP, HVSP, TPI, XMEGA
PDI/JTAG, UPDI, classic JTAG, debugWIRE target programming, shield
hardware/bench and other boards remain unvalidated.** XM64: direct JTAGICE
mkII PDI works (`Vtarget 3.3 V`, signature `1E 97 42`); ATmegaProg-driven
XM64 PDI is pending a BSS138/2N7002 PDI_DATA shifter (TXS0108E is not
applicable to PDI — use BSS138/2N7002 for PDI_DATA and divider/74LVC for
PDI_CLK; see [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md)).
The manual validation plan is
[`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).
Circuits and netlists for the bare all-protocols setup are in
[`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md).

## Frontends

Selected in `src/config.h` or via `-DATMEGAPROG_FRONTEND=<n>`:

| Value | Macro | Target hardware |
|---|---|---|
| `1` | `ATMEGAPROG_FRONTEND_SHIELD` | Stock ATmegaProg Mega 2560 shield: ZIF40, 4053 HV switch, IDC06 ISP, OLED/keys/LEDs. Default; upstream behaviour. |
| `2` | `ATMEGAPROG_FRONTEND_BARE_MEGA2560` | Bare Mega 2560 direct-wired all-protocol frontend: target-independent fixed-signal HVPP fixture D22-D40 + direct ISP/XPROG/HVSP headers with user-supplied passive adapters and external reset driver (no onboard ZIF/4053/OLED). |

| Capability | Shield | Bare direct-wire |
|---|---|---|
| ISP | ZIF40 bit-bang or IDC06 hardware SPI | direct D50-D53 header (hardware SPI + software limp fallback) |
| HVPP | yes (ZIF package profiles 1/2/3/6/7) | yes (target-independent fixed-signal fixture D22-D40 + D39/D40 reset driver; any HVPP target via passive adapter and host control stack) |
| HVSP (+ STK600 aliases 0x3D/0x3E) | yes (ZIF packages 4/5) | yes (direct header D44-D49/A8 + reset driver; wiring presets 12/13; any HVSP part via passive adapter, including ATtiny15L 16-pulse SCI mode) |
| XPROG/TPI (reduced-core tinyAVR) | yes via ZIF XPROG adapter (bit-bang default; optional USART3 fast path on D14/D15 + XCK3, RESET stays on ZIF pin 4; shield D14/PJ1 is shared with OK key SW4 - do not press OK during fast path) | yes via D41/D42/D43 header (bit-bang default; optional USART3 fast path on D14/D15 + XCK3, RESET stays on D43; D14/D15 free), external VCC |
| XPROG/PDI (XMEGA NVM) | yes via ZIF XPROG adapter (software bit-bang default; optional USART3 fast path 50..8000 kHz on D14/D15 + XCK3 TQFP pin 65; shield D14/PJ1 shared with OK key SW4 - do not press OK during fast path) | yes via D41/D42 + external 3.3 V + level-safe adapter (software bit-bang default; same optional USART3 fast path on D14/D15 + XCK3 TQFP pin 65; D14/D15 free) |
| XPROG/UPDI (tinyAVR 0/1/2, megaAVR 0, AVR-Dx and related) | yes via ZIF XPROG adapter DATA pin 3 + external target VCC; 12 V HV-UPDI pulse via 4053 route to ZIF pin 4 and external protection adapter | yes via D42 DATA + external target VCC; 12 V HV-UPDI pulse reuses D39/D40 reset-driver output with external protection adapter; external DATA pull-up; level-safe adapter (e.g. TXS0108E) for 3.3 V parts |
| XPROG/JTAG (classic AVR variant 1, XMEGA default variant 2) | yes via passive JTAG header on ZIF pins 5/6/7/8 = TCK/TMS/TDI/TDO, GND=40; VCC pin 1 input-only, external target VCC | yes via direct D4/D5/D6/D7 = TCK/TMS/TDI/TDO header; external target VCC only |
| XPROG/debugWIRE (classic AVR with DWEN fuse programmed) | yes via IDC06 connector RESET J9 pin 5 (logical pin 44/PB4 via 4053 U2 Z1) as open-drain dW/RESET, external target VCC | yes via dedicated D2/PE4 logical pin 39, external target VCC |
| UI / OLED / keys / LEDs | yes | no UI (no-op stubs) |
| Target VCC switching | yes (ZIF VCC pins, `drivesVcc`) | no by default (external target VDD supply); optional external high-side load switch on free D3/PE5 (`-DATMEGAPROG_BARE_VCC_SWITCH=1`, `hasVccSwitch`) honors HVPP/HVSP `toggleVtg`/`powerOffDelay` and enables generic HVPP alternate entry (`PARAM_HVPP_ENTRY_ALT=1`, DS8160 §31.6.1) for any part with `RSTDISBL` or External Crystal/RC clock fuses, without the Mega driving VCC directly |
| Bare aux circuits (`+12 V` reset/HV-UPDI, VCC switch) | n/a | user-supplied external circuits per `docs/hardware/schematics/` (`bare_reset_driver`, `bare_vcc_switch`, `updi_hv_wiring`); Mega never drives target VCC or 3.3 V logic |
| HV fault sense (`VPP_CSENSE`) | yes | no (fault sense always false) |
| Programmable clock-out (AVR068 `PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH`, STK600 `PARAM2_CLOCK_CONF`) | yes — dedicated D13/PB7 (logical 47) Timer1 OC1C hardware square wave; arbitrary ZIF pins via manual `xtalSetup()` Timer2 ISR fallback | yes — dedicated D13/PB7 (logical 47) Timer1 OC1C hardware square wave; wire to target XTAL1/CLKI |
| ISP SCK duration (`PARAM_SCK_DURATION` AVR068 0..254 / `PARAM2_SCK_DURATION` STK600 16-bit) | yes — ATmega2560 hardware divider <= requested (8 MHz..125 kHz) on IDC06, GPIO software SPI down to ~4 kHz / lower, ZIF virtual SPI bit-bang, live SET update | yes — same hardware divider <= requested on D50-D53 direct header, GPIO software SPI for slower rates, live SET update |
| AVR053 `CMD_OSCCAL` calibration | yes — ISP MOSI/MISO and classic AVR JTAG TDI/TDO paths, Timer4 C-clock, 8-toggle / low-fail / timeout handshake, cleanup | yes — same ISP and classic AVR JTAG paths on the direct headers |
| STK600 status/board-management emulation | yes — shield VTG_PIN ADC target voltage/connection status, virtual card IDs/periphery/table revisions, validated AREF0/1, CLOCK_CONF mapped to D13/PB7, PARAM_RESET, CHECK_TARGET_CONNECTION, LOAD_RC/EC_ID_TABLE | yes — same protocol emulation with documented deterministic `PARAM_VTARGET` emulation for connection status (no VTG ADC circuit wired on bare) |
| `PARAM_DISCHARGEDELAY` 510 Ω reset discharge sink (D17/PH0) | yes — external NPN/MOSFET + 510 Ω discharge-only shunt on D17/PH0, switched for the programmed ms while TPI RESET is released before driving the new level (not series resistance on the push-pull recharge edge) | yes — same D17/PH0 control and external circuit |

UPDI, JTAG and debugWIRE are implemented on both frontends. All have
built-in PROGMEM per-device tables (shared XMEGA PDI/JTAG table: 38 unique
signatures / 50 avrdude parts; UPDI: 131 / 140 parts; debugWIRE: 54 / 87
parts; classic AVR JTAG programming/boundary-scan/OCD: 55 unique signatures /
81 parts, using the cited `tools/classic_jtag_bsdl.json` manifest). At
`ENTER_PROGMODE` (and for classic JTAG also at `BS_ENTER`/`OCD_ENTER`) the
firmware reads the part identity (PDI signature, JTAG IDCODE part number,
UPDI SIB NVM version + signature, debugWIRE `0xF3` signature), selects the
table row and populates Session parameters with zero per-device `SET_PARAM`
calls. Explicit host `SET_PARAM` values override table fields, and
unknown/new parts or UPDI SIB-version mismatches keep the legacy host-supplied
fallback. `XPRG_CMD_GET_DEVICE` (`0x11`) returns the selected row (kind `4` for
classic JTAG, also while a boundary-scan session is active). UPDI is host-tested only (hardware bring-up
pending); native UPDI NVMCTRL has no CRC/section-erase instruction, so CRC and
APP/BOOT section erase are firmware-emulated over real UPDI reads/page erases
using table-populated section geometry (0x18..0x1D; host-supplied for unknown
parts or overrides), and CONFIG erase is not applicable to UPDI (TPI-only). 12 V
HV-UPDI activation is implemented via the one-shot
`XPRG_PARAM_12V_UPDI_ACTIVATION` (0x07) flag and `UPDI_HV_PULSE_US` (0x1E,
100..1000 us, default 500): shield routes the built-in 12 V switch through the
4053 to ZIF logical pin 4 (`XPROG_PIN_RESET`) with `VPP_CSENSE` fault abort;
bare reuses the shared D39/D40 all-MOSFET reset-driver output (sink off, pulse,
high-Z release). Both need the external HV-UPDI protection adapter (R_HV 100
ohm, R_DATA 1 kohm, 5.1 V clamp, 4.7-10 kohm pull-up); never apply 12 V
directly to the UPDI DATA pin. Locked parts also support software
chip-erase-to-enter unlock. 3.3 V-class targets need a user-supplied level-safe
adapter powered from target VDD because Mega 2560 I/O is 5 V only (for
push-pull JTAG/SPI/ISP lines a TXS0108E auto-direction converter is a generic
5 V↔3.3 V solution for any target; it is not applicable to PDI — PDI uses
BSS138/2N7002 for DATA and divider/74LVC for CLK). JTAG is supported for XMEGA (default variant 2, PDICOM/9-bit
frames carrying the PDI byte protocol) and classic AVR (variant 1 with the
built-in 55-signature/81-part table auto-selecting virtual page registers or
FDBR page mode, OCD register map and BSR/IR/opcodes for 54 rows / 80 parts;
ATmega406 stores no BSR and needs a host BSR length); see
[`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md). debugWIRE is
implemented as XPROG mode 4 (host-tested only) with the complete debugWIRE
programming/OCD surface: signature/ID, CPU registers/SREG/SP/PC, SRAM, flash
page erase/program/read (RMW partial pages, >64 KiB RAMPZ/ELPM), EEPROM EEPM
modes/ready polling/page grouping, and debugger control (halt/continue/step/
reset, PC read/write, offline instruction, one hardware comparator shared with
run-to-cursor/single-step and no multi-comparator hardware breakpoint set,
software BREAK breakpoints via flash, WAIT_STOP) through the `DW_*` vendor extension
(v1), plus the host GDB RSP stub `tools/avr_dw_gdbstub.py`. It requires the
DWEN fuse programmed and lock bits clear, an external 10-20 kOhm pull-up on
the target RESET/dW pin to target VDD with no capacitor or external reset
source, and external target VCC (the firmware never drives VCC and never
drives the dW pin high). Its protocol has no direct fuse/lock/user-signature/
chip-erase commands, so `LEAVE` sends `0x06` to restore RESET/ISP (the DWEN
fuse remains programmed until cleared over ISP and the target power-cycled).
Genuine classic-AVR limits: one hardware comparator shared with run-to-cursor
and single-step, with no multi-comparator hardware breakpoint set (user
breakpoints are flash BREAK opcodes), and no CPU-accessible EEPROM page
buffer (EEPROM page programming is a parallel/SPI/JTAG programming-interface
feature). Classic AVR JTAG is implemented in full on both frontends: classic
programming (`PROG_COMMANDS`, both page modes, chains; page-mode-1 virtual
page-register streaming only when the AVR is first in the chain closest to
TDI, `chainPos == chainLen-1`, otherwise rejected before activity per
ATmega128 doc2467 pp. 306–307), IEEE 1149.1 boundary
scan (`BS_*` 0x30–0x34: IDCODE/BYPASS/EXTEST/SAMPLE-PRELOAD/AVR_RESET plus
host USERCODE/BSDL overrides for custom parts, built-in 55-signature/81-part
table lookups with raw IR/DR scans and chains; 54 rows / 80 parts carry
BSR/IR/opcodes, ATmega406 stores no BSR and needs a host BSR length) and the classic
AVR JTAG OCD debugger (`OCD_*` 0x40–0x4F: halt/continue/step/reset/run-to/
wait-stop, word PC, CPU/SREG/SP/SRAM/flash/EEPROM access, four hardware
comparators with PDMSB/PDSB range-mask mutual exclusion, flow/step/BREAK
causes, raw OCD registers, one-word EXEC_INSTR, clean leave) with host GDB RSP
stub `tools/avr_jtag_gdbstub.py`. At programming/BS/OCD ENTER the IDCODE
selects the classic table row and fills page size/mode, EEPROM page size,
OCDR/SREG/SP/SPMCSR (incl. extended-data `STS` on ATmega64/128)/RAMPZ/EEPROM
I/O addresses, SPM PC and (for the 54 rows / 80 parts that carry them)
BSR/IR/opcodes with zero per-device `SET_PARAM`;
host overrides win and unknown/custom parts keep the host-supplied path.
Genuine classic-JTAG limits (raw JTAG OCD 16-bit word PC model per repo-cited
AVR060 pp. 4–5 / FreeICE measured IR 0x0A PC read; BCR bit14 recorded by
FreeICE as the +4/+2 break-PC read offset selector — repo-cited, not
independently re-verified — and no 24-bit PC/EIND extension is implemented;
>64K-word parts like ATmega2560 set SPM_PC=0 and fail OCD flash writes
cleanly, OCDEN fuse + lock bits clear, four comparators with range/PDMSB
exclusion, byte-wise EEPROM, USERCODE/cell-to-pin mapping host-supplied, and
ATmega406 stores no BSR and needs a host BSR length) are documented in
`README.md` and `docs/hardware/jtag_adapter.md`.
Hardware/electrical requirements for the direct-wire
setups:

- Classic AVR ISP/HVPP/HVSP targets require **external target VCC** on bare
  (5 V for classic AVR/HVSP parts; XMEGA is 3.3 V only). The bare `VCC`/`GND`
  logical pins 19/20 are no-op placeholders; real GND is hardwired. An optional
  D3/PE5-controlled external high-side load switch
  (`-DATMEGAPROG_BARE_VCC_SWITCH=1`, see
  [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md)
  §1.2) only gates that external supply for HVPP/HVSP `toggleVtg` and generic
  HVPP alternate entry (`PARAM_HVPP_ENTRY_ALT=1`) when a part's `RSTDISBL` or
  External Crystal/RC clock fuses prevent qualified XTAL1 entry pulses; the
  Mega never drives target VCC.
- UPDI requires an external target VCC supply (5 V or 3.3 V per part), an
  external pull-up on the single-wire DATA line to target VDD, and level-safe
  wiring for 3.3 V-class parts because Mega I/O is 5 V.
- debugWIRE uses a single-wire open-drain RESET/dW line with an external
  10–20 kΩ pull-up to target VDD (no capacitor, no external reset source) and
  external target VCC. On shield it is the IDC06 connector RESET J9 pin 5
  (logical pin 44/PB4/D10 through 4053 U2 Z1 RST->RSTH); on bare it is the dedicated D2/PE4 logical pin 39. The engine uses
  open-drain signalling only (drive low / release input, no internal pull-up)
  and never drives VCC, so it is level-safe for 3.3 V targets with an external
  pull-up to the target rail. Do not connect ISP/HVSP/XPROG adapters to the
  same target simultaneously; LEAVE releases the debugWIRE pin before another
  engine is used.
- XMEGA PDI on bare requires an external 3.3 V target supply and a level-safe
  adapter on PDI_CLK/PDI_DATA because Mega outputs 5 V and XMEGA is a 3.3 V part.
  The optional hardware-USART PDI fast path uses USART3 TXD3=D14 and RXD3=D15
  (each through 220 Ω to PDI_DATA) plus XCK3=PJ2 (ATmega2560 TQFP-100 pin 65,
  not on Arduino headers) to PDI_CLK; on shield D14/PJ1 is the OK key net
  KEY_O (SW4 to GND) and must not be pressed during the fast path (D15 free),
  bare D14/D15 are free of keys; enable it with XPROG vendor parameter
  `PDI_USART (0xE0) = 1` (default 0 = bit-bang on the XPROG header; bit-bang
  half-bit delay `PDI_BIT_US` 0xE1 and USART baud
  `PDI_USART_BAUD_KHZ` 0xE2 are runtime-selectable, defaults 1 us / 2000 kHz).
- JTAG on either frontend requires external target VCC (never driven by the
  Mega; shield JTAG VCC pin 1 is forced input/high-Z) and common ground.
  Classic 5 V AVR JTAG can be wired directly; 3.3 V XMEGA JTAG needs a
  level-safe adapter on TCK/TMS/TDI (Mega I/O is 5 V) and the target's
  JTAGEN fuse programmed/MCUCR.JTAGD clear. Never apply 12 V to any JTAG
  pin. See [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md).
  PDI wiring: [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md)
  and [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md).
- The bare headers expose the same protocol functionality as the shield on
  fixed Mega pins; the user adds the passive package adapters and reset driver
  described in [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) and [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md).

### Build and test

Four PlatformIO envs pair each frontend with a 16U2 USB-serial profile:

```sh
# shield frontend (ZIF40/4053/OLED): stock 16U2 (115200, default) or custom 1 Mbaud
pio run -e shield_stock
pio run -e shield_custom

# bare_mega2560 frontend (no-socket all-protocols fixture): stock 16U2 or custom 1 Mbaud
pio run -e bare_mega2560_stock
pio run -e bare_mega2560_custom
# optional 14-pin HVSP profile 13 (ATtiny24/44/84): add
# -DATMEGAPROG_BARE_HVSP_PACKAGE=13 to the bare_mega2560_* build_flags
# optional D3/PE5 external target-VDD load switch (toggleVtg): add
# -DATMEGAPROG_BARE_VCC_SWITCH=1 to the bare_mega2560_* build_flags

# uploads always use the 115200 Mega bootloader through 16U2 DTR pass-through:
pio run -e shield_stock -t upload --upload-port COMx
pio run -e bare_mega2560_stock -t upload --upload-port COMx
# serial monitor: stock env uses 115200; custom env uses 1,000,000 with DTR/RTS off
pio device monitor -e shield_stock
pio device monitor -e shield_custom
```

Outputs are in `.pio/build/<env>/firmware.hex` / `firmware.elf`.

**16U2 baud profiles (stock vs custom):**

| 16U2 firmware | Envs | Normal host baud | Notes |
|---|---|---|---|
| Stock Mega 2560 16U2 | `shield_stock`, `bare_mega2560_stock` | 115200 | Default; `upload_speed = 115200`, monitor 115200. |
| Custom 1 Mbaud full-duplex 16U2 bridge | `shield_custom`, `bare_mega2560_custom` | 1,000,000 | Fixed 1,000,000 8N1 full duplex; ignores host virtual line coding; 1 Mbaud is non-whitelisted so the bridge stays in probe mode. Monitor 1,000,000 with `monitor_dtr = 0`/`monitor_rts = 0`. Custom 16U2 firmware is maintained outside this repository; its neutral default USB identity is `ATmega16U2` / `ATmega16U2 USB Bridge`, with build-time profiles such as `USB_PROFILE=atmegaprog` → `ATmegaProg` / `ATmegaProg USB Bridge` (no runtime selection). VID/PID remains `2341:0042`, so the host cannot distinguish stock vs custom from USB ID. |

`ATMEGAPROG_BAUDRATE` in `src/config.h` defaults to 115200; custom envs pass
`-DATMEGAPROG_BAUDRATE=1000000UL`. Only 115200 and 1000000 are accepted;
2 Mbaud and other values fail compilation with `#error`. The serial profile
changes only the host link rate (protocol behavior is unchanged).
`upload_speed` stays 115200 in every env because bootloader uploads use
PlatformIO/`avrdude -c wiring -b 115200` through the 16U2 DTR pass-through.
Normal Python host tools open with DTR/RTS deasserted before open and default
to 115200; pass `--baud 1000000` (or `-Baud 1000000` to the preflight helper)
for `*_custom` builds. Automated tests cover both profiles host-side; on the
bench, one bare Mega 2560 R3 with the custom 1 Mbaud bridge (prior state, COM13)
validated the fixed 1 Mbaud link (three read-only smoke runs) and the 115200
bootloader upload path (two uploads); after restoring stock 16U2 firmware
(current state, COM7) it validated the stock 115200 link (four smoke runs after
host transport fix `33df757`) and stock upload path (two uploads). No target
chip was connected, so target-chip/protocol validation is pending, and the
custom 1 Mbaud smoke should be rerun with the fixed host transport when the
custom bridge is restored.

```powershell
# full host suite: C++ + Python sim/golden + tools tests + size/symbol gate
.\test\run_host_tests.ps1
```

See [`test/README.md`](test/README.md) and [`docs/test-plan.md`](docs/test-plan.md)
for the host harness and test layers.

## Shield fixture

- ZIF40 socket with 4053 HV routing, IDC06 ISP connector, VCC switching,
  `VPP_CSENSE` fault sense, programmable AVR068/STK500 clock-out on dedicated
  D13/PB7 (logical 47; Timer1 OC1C hardware toggle; AVR068/STK500_2
  fsys=7.3728 MHz formula converted to the closest 16 MHz Timer1 divider,
  default 1/80 = 45,511 Hz target / 45,455 Hz actual, live-controlled by
  `PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH`; effective pscale 0 stops/releases;
  manual `xtalSetup(p)` on other ZIF pins uses the Timer2 CTC ISR fallback
  with OCR2A clamped to 8 bits and for ≥32-cycle period),
  OLED/keys/status LEDs.
- XPROG/TPI, PDI/XMEGA and UPDI via the logical ZIF40 XPROG adapter described
  in [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md)
  (VCC=1, CLK=2, DATA=3, RESET=4, GND=40; TPI tinyAVRs accept shield 5 V
  VCC; XMEGA VCC is external 3.3 V and must never be driven by the shield;
  UPDI uses DATA=3 only with external target VCC and an external pull-up,
  keeping logical VCC=1 input/high-Z and CLK/RESET unused).
- JTAG via a passive header on logical ZIF pins 5 TCK (PF5), 6 TMS (PF6),
  7 TDI (PF7), 8 TDO (PK0, input) and 40 GND; logical VCC pin 1 is forced
  input/high-Z and target VCC is external. See
  [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md).
- debugWIRE via the IDC06 connector RESET line (J9 pin 5, logical pin 44/PB4/D10 via 4053) as a
  single-wire open-drain dW/RESET pin: external 10–20 kΩ pull-up to target
  VDD, external target VCC, common ground, no capacitor/external reset source;
  the engine sets XPROG VCC logical pin 1 to input/high-Z and never drives
  any pin high.
- Shield VTG_PIN (A0) ADC target-voltage sense (`raw / 20` = volts x10, same
  as `uiShowVTarget()`) feeds STK600 `PARAM_STATUS_TGT_CONN`,
  `CMD_CHECK_TARGET_CONNECTION` and the `PARAM_STATUS` VTG-error bit; free
  pin D17/PH0 is the external switched 510 Ω TPI-reset pre-discharge shunt
  control (`PARAM_DISCHARGEDELAY`, input/low safe off; discharge-only while
  RESET is released, not series resistance on the push-pull recharge edge).
- Programmable clock-out pin D13/PB7 (logical 47) is the same physical pin as
  the bare frontend: wire it to the target XTAL1/CLKI for clocked ISP/HV
  experiments; use a 3.3 V level-safe adapter for 3.3 V targets. The
  `CMD_OSCCAL` calibration clock runs on Timer4 on both frontends (ISP path
  MOSI/MISO or classic AVR JTAG path TDI/TDO).
- Shield ISP (ZIF40 virtual SPI or IDC06 hardware SPI) and bare ISP use the
  full AVR068/STK600 SCK duration algorithms: largest ATmega2560 hardware
  divider <= requested (8 MHz..125 kHz) or GPIO software-SPI rounded-up quarter
  delays for lower rates; `SET_PARAMETER` during an active ISP session
  reconfigures the SCK path live. Legacy `CMD_SET_DEVICE_PARAMETERS` 0x04
  fields act as fallbacks/gates/bounds when loaded (not stored-only). Note:
  ATmega64A/64 ISP programming data uses **PE0/PDI (pin 2, MOSI)** and
  **PE1/PDO (pin 3, MISO)**, not PB2/PB3 pins 12/13; non-paged EEPROM writes
  (avrdude mode 0x84) apply AVR068 termination after **each byte** because
  each byte starts an EEPROM programming cycle. Real ATmega64A ISP validation
  is recorded in [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md).
- Shield VTG_PIN (A0) ADC target-voltage sense (`raw / 20` = volts x10, same
  as `uiShowVTarget()`) feeds `PARAM_STATUS_TGT_CONN`,
  `CMD_CHECK_TARGET_CONNECTION` and the `PARAM_STATUS` VTG-error bit.
- External PARAM_DISCHARGEDELAY 510 Ω TPI reset-line pre-discharge shunt control on
  free pin **D17/PH0** (input/low safe off at init/disconnect; external
  NPN/MOSFET + 510 Ω circuit in `docs/hardware/schematics/discharge_sink.svg`;
  see `docs/hardware/bare_all_protocols_wiring.md` §1.4).

## Bare direct-wire fixture (`bare_mega2560`)

### HVPP fixed-signal pin map (target-independent)

| Signal | Mega pin | AVR port | Logical ID |
|---|---|---|---|
| DATA0..DATA7 | D22..D29 | PA0..PA7 | 1..8 |
| PAGEL | D36 | PC1 | 9 |
| XA1 | D35 | PC2 | 10 |
| XA0 | D34 | PC3 | 11 |
| BS1 | D33 | PC4 | 12 |
| BS2 | D37 | PC0 | 13 |
| OE | D31 | PC6 | 14 |
| WR | D32 | PC5 | 15 |
| RDY/BSY | D30 | PC7 (input) | 16 |
| XTAL1 (HVPP clock pulses) | D38 | PD7 | 17 |
| RESET placeholder (external reset driver) | — | — | 18 |
| VCC placeholder (external target VDD supply) | — | — | 19 |
| GND placeholder (hardwired) | — | — | 20 |
| RESET 12 V switch enable | D39 | PG2, active HIGH (Q2 gate → Q1 IRF9540N P-MOSFET high-side, R2 10 kΩ pull-up) | — |
| RESET-low sink enable | D40 | PG1, active HIGH (Q3 IRLZ44N N-MOSFET low-side sink via R7 1 kΩ / R8 10 kΩ pulldown) | — |

Target VDD is **not** driven by the Mega in this frontend: an **external
target VDD supply** (5.00 V for classic AVR/HVSP/TPI and many UPDI parts;
3.30 V for XMEGA and 3.3 V-class UPDI parts) supplies it, and `VCC` writes are
no-ops. GND is common.

### Extended bare pins (all protocols)

Defined in `src/frontends/frontend_bare.h`; `frontendInit()` /
`frontendDisconnect()` put all extended pins in safe input/low state and
preserve unrelated port bits and the D39/D40 reset-driver state.

| Logical ID | Mega pin | AVR port | Signal / use |
|---:|---|---|---|
| 21 | D41 | PG0 | XPROG_CLK (TPICLK / PDI_CLK; unused by UPDI) |
| 22 | D42 | PL7 | XPROG_DATA (TPIDATA / PDI_DATA / UPDI DATA, half-duplex) |
| 23 | D43 | PL6 | XPROG_RESET (TPI target RESET; unused for PDI/UPDI) |
| 24 | D53 | PB0 | `IDC06_PIN_RESET` (bare direct-wire ISP target RESET) |
| 25 | D51 | PB2 | `IDC06_PIN_MOSI` (hardware SPI MOSI) |
| 26 | D50 | PB3 | `IDC06_PIN_MISO` (hardware SPI MISO) |
| 27 | D52 | PB1 | `IDC06_PIN_SCK` (hardware SPI SCK) |
| 31 | D44 | PL5 | HVSP_SCI |
| 32 | D45 | PL4 | HVSP_SDI (PEN0/SDI on profile 12) |
| 33 | D46 | PL3 | HVSP_SII (PEN1/SII on profile 12) |
| 34 | D47 | PL2 | HVSP_SDO (PEN2/SDO on profile 12) |
| 35 | D48 | PL1 | HVSP_PEN0 (profile 13) |
| 36 | D49 | PL0 | HVSP_PEN1 (profile 13) |
| 37 | A8 / D62 | PK0 | HVSP_PEN2 (profile 13) |
| 38 | A9 / D63 | PK1 | HVSP_PEN3 (reserved/future) |
| 41 | D4 | PG5 | JTAG TCK (direct-wire JTAG header) |
| 42 | D5 | PE3 | JTAG TMS |
| 43 | D6 | PH3 | JTAG TDI |
| 44 | D7 | PH4 | JTAG TDO (input) |
| 39 | D2 | PE4 | DEBUGWIRE dW/RESET (single-wire open-drain, dedicated) |
| 47 | D13 | PB7 | CLOCKOUT: programmable AVR068/STK500 clock output (Timer1 OC1C hardware toggle; `PARAM2_CLOCK_CONF` also drives this pin); wire to target XTAL1/CLKI; 3.3 V level-safe adapter needed for 3.3 V targets |
| — | D17 | PH0 | `DISCHARGE_EN` (`frontendDischarge`): input/low safe off; external switched 510 Ω TPI-reset pre-discharge shunt for `PARAM_DISCHARGEDELAY` (discharge-only; not series resistance in the push-pull reset path), not a logical protocol pin |

Shield IDC06 connector J9 (stock Rev2 schematic) vs logical IDs:
J9 pin 1 MISO = PB3/D50 = logical 43 (`IDC06_PIN_MISO`), pin 3 SCK =
PB1/D52 = logical 41 (`IDC06_PIN_SCK`), pin 4 MOSI = PB2/D51 = logical 42
(`IDC06_PIN_MOSI`), pin 5 RSTH = 4053 U2 Z output fed from RST net PB4/D10 =
logical 44 (`IDC06_PIN_RESET`), pin 2 VTG = J10-selected +3V3/+5V, pin 6 GND.
Shield keys (SW2/SW3/SW4): `KEY_UP`=D12/PB6, `KEY_DOWN`=D11/PB5,
`KEY_OK`=D14/PJ1 (KEY_O net; shared with USART3 TXD3). D10/PB4 is the 4053
RST net, not a key.

XPROG adapter macros on bare: `XPROG_PIN_VCC=19`, `XPROG_PIN_CLK=21`,
`XPROG_PIN_DATA=22`, `XPROG_PIN_RESET=23`, `XPROG_PIN_GND=20` (UPDI uses only
DATA 22/D42; VCC/GND are no-op placeholders; external supply required).
Shield keeps its own 1/2/3/4/40 macros unchanged and JTAG 5/6/7/8/40 macros.
The optional PDI hardware-USART fast path is selected by XPROG SET_PARAM
`PDI_USART (0xE0)=1` (with selectable baud `PDI_USART_BAUD_KHZ` 0xE2,
50..8000 kHz, default 2 MHz) and uses USART3 pins D14/D15 plus XCK3 (ATmega2560 TQFP
pin 65) on either frontend; all XPROG header pins are inputs in that mode.
On shield D14/PJ1 is shared with the OK button (KEY_O/SW4 to GND) and
`KEY_OK` is D14/PJ1; do not press OK while either USART fast path is active.
JTAG macros on bare: `JTAG_PIN_TCK=41/D4`, `JTAG_PIN_TMS=42/D5`,
`JTAG_PIN_TDI=43/D6`, `JTAG_PIN_TDO=44/D7`; `JTAG_PIN_VCC`/`JTAG_PIN_GND`
reuse the no-op placeholders 19/20 (external target VCC, hardwired ground).
Shield keeps its own 1/2/3/4/40 macros unchanged. The debugWIRE pin macro
`DEBUGWIRE_PIN_DATA` is logical 39 (dedicated D2/PE4) on bare and logical 44
(`IDC06_PIN_RESET` = PB4/D10 via 4053 to IDC06 pin 5) on shield; `frontendInit()`/`frontendDisconnect()`/
`releaseExtendedPins()` keep D2/PE4 released input low. The bare clock output
is logical 47 (D13/PB7, `BARE_LP_CLOCKOUT`, `hasClockOut=true`): the
AVR068/STK500 oscillator (`PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH`, STK500_2
fsys=7.3728 MHz reference converted to the closest 16 MHz Timer1 divider)
drives D13/PB7 with the Timer1 OC1C hardware toggle (same pin as the shield;
no Timer2 fallback or Timer2 symbols on bare). Wire D13 to the target XTAL1/CLKI with a
3.3 V level-safe adapter for 3.3 V parts; it is distinct from the HVPP fixture
XTAL1 on D38/PD7 (T0 external clock input). `frontendInit()`/
`frontendDisconnect()` preserve an active clock output on PB7 and leave
D17/PH0 (`DISCHARGE_EN`, `frontendDischarge`) input/low for the external
switched 510 Ω TPI-reset pre-discharge shunt (`PARAM_DISCHARGEDELAY`, discharge-only, see
[`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md)
§1.4 and `docs/hardware/schematics/discharge_sink.svg`). Bare has no VTG ADC
divider wired: `PARAM_STATUS_TGT_CONN`/`CMD_CHECK_TARGET_CONNECTION` use the
documented deterministic `PARAM_VTARGET_VAL` emulation (>= 2.0 V = ready).

### ISP on bare

`handleEnterProgmodeIsp` always selects `targetISP = IDC06` on bare (no ZIF
package setup and no package/power-pin table changes); hardware SPI uses
D50-D53 with the ATmega2560 divider <= the requested AVR068/STK600 SCK rate
(8 MHz..125 kHz), reset is D53/PB0, and slower SCK rates / software-SPI limp
mode bit-bang the same four IDC06 logical pins. LEAVE releases those pins as
inputs/low and ends hardware SPI without calling `setupISP`. External target VCC is required;
ATmega644 DIP40 wiring and expected signature are in
[`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md)
and [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).

### HVSP on bare

Two bare-specific direct-header wiring presets are appended for the bare
build only (shield indices 0..11 and shield sizes are unchanged). They define
where the fixture pins are expected; any HVSP-capable part can be wired to
those header pins with a passive adapter:

- **Profile 12 (default wiring preset)** — 8-pin DIP families (ATtiny25/45/85,
  ATtiny11/12/15/13/22 and compatible 8-pin parts):
  `HVxP` row `{PEN3,PEN2,PEN1,PEN0,SCI,SDI,SII,SDO} = {0,34,33,32,31,32,33,34}`.
  D44 SCI, D45 PEN0/SDI, D46 PEN1/SII, D47 PEN2/SDO; D48/D49/A8/A9 unused;
  target DIP1 RESET→`HVPP_Reset`, DIP4 GND, DIP8 VCC external.
- **Profile 13** — 14-pin DIP families (ATtiny24/44/84): row
  `{0,37,36,35,31,32,33,34}`. D44 SCI, D45 SDI, D46 SII, D47 SDO,
  D48 PEN0, D49 PEN1, A8 PEN2; RESET DIP4→`HVPP_Reset`, VCC DIP1 external,
  GND DIP14.

Compile-time macro in `src/config.h`:
`#ifndef ATMEGAPROG_BARE_HVSP_PACKAGE` / `#define ATMEGAPROG_BARE_HVSP_PACKAGE 12`.
Override with `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` (add to the PlatformIO
`bare_mega2560_stock` / `bare_mega2560_custom` `build_flags` or Arduino
compiler flags) and rebuild.
`handleEnterProgmodeHvsp` sets `currentMCUpackage = ATMEGAPROG_BARE_HVSP_PACKAGE`
on bare before setup and programs `latchCycles` from the ENTER body; a value
`>= 16` selects the ATtiny15L 16-pulse SCI clock mode (SCI is PB3 = physical
pin 2 on DIP8, 16 SCI pulses per internal clock bit). HVPP ENTER uses the
target-independent fixed-signal fixture profile (`ATMEGAPROG_BARE_HVPP_PROFILE`
= 10) and sets `currentMCUpackage = 10`, so virtual routing/socket card IDs
report the fixed fixture (`RC 0x05` / `SC 0xF1`) and switching HVSP→HVPP in one
session never leaves a stale HVSP profile 12/13. Target
VCC is from an external target VDD supply (the `drivesVcc=false` path skips
VCC toggling); target RESET must be jumpered to the existing `HVPP_Reset`
reset-driver output. Only one reset-driver target at a time.

### Reset sequencing

The bare frontend requires a low-side sink on `HVPP_Reset` in addition to the
active-high 12 V switch:

- hold RESET low: D39 = 0, D40 = 1
- apply 12 V: D40 = 0, 2 µs dead time, D39 = 1
- remove 12 V/hold reset low: D39 = 0, 2 µs, D40 = 1

The standalone all-MOSFET fixture schematic (Q1 IRF9540N/IRF4905 high-side
P-MOSFET driven by Q2 IRLZ44N from D39, Q3 IRLZ44N low-side sink from D40;
BOM, netlist, equations and bring-up checks) is in
[`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md)
([SVG](docs/hardware/bare_reset_driver.svg) /
[PNG](docs/hardware/bare_reset_driver.png) /
[PDF](docs/hardware/bare_reset_driver.pdf)). It is part of this repository and
does not depend on any other rig schematics.

This matches the classic HVPP (DS8160 §31.6.1 and equivalent classic-AVR
datasheets) and ATtiny HVSP entry sequence: VCC present -> RESET low ->
(HVPP: >= 6 XTAL1 pulses with Prog_enable = 0000; HVSP: SCI sync pulses) ->
apply 12 V. For any HVPP-capable AVR whose `RSTDISBL` fuse disables RESET or
whose clock fuses select External Crystal/RC (no qualified XTAL1 entry
pulses), use the generic alternate-entry path: fit the optional D3/PE5 VCC
switch and set `PARAM_HVPP_ENTRY_ALT=1` to apply VCC and +12 V RESET together,
or reprogram the target to External Clock (`CKSEL=0000`) via ISP/JTAG first.
No 12 V current-sense (`VPP_CSENSE`) feedback exists on
the bare fixture; `frontendHvFault()` returns false. Never connect
`HVPP_Reset` to a Mega GPIO; select only one target fixture at a time.

## Host test / avrdude usage

`avrdude` talks to the bare frontend through the standard STK500v2-style
programmer types sharing the framed serial protocol:

- HVPP (any HVPP-capable part wired through a passive adapter): `-c stk500pp -p <part>`, e.g. `-p m64a`, `-p m328p`, `-p t2313` (read-only preflight wrapper below defaults to a spare ATmega64A).
- ISP 5 V AVR (e.g. ATmega644): `-c stk500v2 -p m644`.
- HVSP tiny (direct header preset 12/13 wiring): `-c stk500hvsp -p t85` / `-p t84`; ATtiny15L uses `-p t15` (16-pulse SCI mode selected automatically from the host's HVSP ENTER `latchCycles`).

```powershell
# Read-only HVPP preflight (manual-only operator helper requiring PowerShell
# and avrdude; not part of the automated test suite; dry-run by default;
# -Execute runs it on a spare; add -Baud 1000000 for *_custom firmware):
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx
powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Baud 1000000 -Execute

# Safe read-only serial smoke (no programming/entry/erase commands):
# stock 16U2 uses --baud 115200 (default); *_custom firmware uses --baud 1000000
python tools\serial_smoke.py --port COMx --baud 115200
python tools\serial_smoke.py --port COMx --baud 1000000
python tools\serial_smoke.py --self-test

# Read-only XMEGA PDI smoke (explicit opt-in; no erase/write commands):
# add --baud 1000000 for *_custom firmware; all serial opens keep DTR/RTS off
python tools\xprog_pdi_smoke.py --port COMx --allow-pdi-read
```

For normal avrdude sessions use `-b 115200` with `*_stock` firmware or
`-b 1000000` with `*_custom` firmware; bootloader uploads stay
`avrdude -c wiring -b 115200` (115200 + DTR).

- Supply target VDD from the external target VDD supply (5.00 V
  classic/TPI/HVSP and many UPDI parts; **3.30 V XMEGA** and 3.3 V-class UPDI
  parts) before starting; the bare frontend does not switch target VCC. UPDI
  also needs an external DATA pull-up to target VDD.
- Use a separate external +12 V reset-driver supply for the reset driver only.
- Expected values on the spare ATmega64A: signature `1e9602`, hfuse `97`,
  lock `FC`; ATmega644 expected signature `1e9609`; ATtiny85 `1e930b`,
  ATtiny84 `1e930c`.
- Never connect the original chip; follow
  [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md).
- **JTAG** is driven through XPROG mode `1` with a STK500v2/XPROG client:
  XMEGA uses the default variant `2` and PDICOM over the JTAG header; its
  IDCODE part number selects the built-in XMEGA table row and auto-populates
  `NVMBASE`/`EEPPAGESIZE`/`FLPAGESIZE` (host `SET_PARAM` overrides win;
  unknown part numbers keep host-supplied values). Classic AVR sets
  `XPRG_PARAM_JTAG_VARIANT=1`; its IDCODE selects the built-in classic table
  row at programming/BS/OCD ENTER and auto-populates page size/mode, EEPROM
  page size, OCDR/SREG/SP/SPMCSR/RAMPZ/EEPROM I/O addresses, SPM PC and
  BSR/IR/opcodes for the 54 rows / 80 parts that carry them with zero
  per-device `SET_PARAM` (host overrides win; unknown
  parts keep host-supplied values). It then uses the documented
  `APPL`/`EEPROM`/`FUSE`/`LOCKBITS`/`FACTORY_CALIBRATION` mapping and exposes
  boundary scan (`0x30`–`0x34`, BSDL overrides `0x30`–`0x33`) and the full OCD
  debugger (`0x40`–`0x4F`, OCD/SPM/EEPROM/RAMPZ I/O params `0x20`–`0x2C`,
  debug `READ_MEM`/`WRITE_MEM`); the GDB stub is
  `tools/avr_jtag_gdbstub.py`. Wiring, level safety and limits are in
  [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md).
- **debugWIRE** uses XPROG mode `4` (`XPRG_MODE_DEBUGWIRE`). The `0xF3`
  signature at ENTER selects the built-in debugWIRE table row and
  auto-populates `FLPAGESIZE`, `DW_DWDR_ADDR`/`DW_SPMCSR_ADDR`/
  `DW_EEPROM_REGS`/`DW_SPM_PC`/`DW_RAMPZ_ADDR`, `DW_EEPROM_PAGE_SIZE` and
  `DW_EEPROM_MODE` with zero per-device `SET_PARAM` calls; explicit host
  values (including `DW_EEPROM_READY_TIMEOUT_MS` and the SPM/EEPROM delays)
  override table defaults, and unknown parts keep host-supplied values
  (ATtiny2313 vs ATtiny2313A are disambiguated by probing DWDR `0x1F`/`0x27`).
  The `DW_*` debugger commands 0x20–0x2B are unchanged; the GDB stub is
  `tools/avr_dw_gdbstub.py`. See
  [`docs/protocol-reference.md`](docs/protocol-reference.md)
  and the wiring notes in
  [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md)
  / [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md).
- **Test counts:** see `docs/test-plan.md` / `test/README.md` for the current
  host test/size gate after the EEPROM per-byte and custom-1M RX fixes (C++
  **363** bare / **359** shield including
  `isp_program_eeprom_nonpaged_terminates_each_byte`, 3 bare VCC switch, 1
  focused custom-1 Mbaud baud-profile test, 31 Python tests, 63 tools
  tests). Firmware sizes after the generic revision-aware JTAG OCD fixes:
  `shield_stock` 116,028 B flash / 2,606 B RAM; `shield_custom`
  115,964 B / 2,798 B; `bare_mega2560_stock` 96,316 B / 1,341 B;
  `bare_mega2560_custom` 96,306 B / 1,533 B (+192 B RAM
  on custom envs for `SERIAL_RX_BUFFER_SIZE=256`). Bench validation is on
  one bare Mega 2560 R3: **ATmega64A ISP passed full end-to-end validation
  on both stock 16U2 (COM7, 115200) and custom fixed-1 Mbaud 16U2 (COM13,
  1,000,000), 3/3 back-to-back full cycles each** (signature `1E 96 02`,
  erase + 64 KiB flash and 2 KiB EEPROM program/verify/raw readback exact,
  D13 ~8 MHz clock on XTAL1 pin 24, ISP data PE0 pin 2/PE1 pin 3; see
  [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md)).
  Initial fuses were `BF/97/FF`; final target readback after the later hung
  1M flash write is `1B/03/FC` (root cause: stray fuse-write ISP opcodes from
  a bit-shifted SPI stream after a target clock glitch; see validation doc). HVPP, classic JTAG,
  TPI/UPDI/HVSP/debugWIRE, XMEGA PDI/JTAG (blocked on a BSS138/2N7002
  PDI_DATA shifter for ATmegaProg; direct mkII PDI works), shield
  hardware/bench and a second board remain unvalidated/pending.
- **Stock avrdude 8.3 cannot use XPROG/PDI/TPI/UPDI/JTAG/debugWIRE over the
  serial STK500_2 identity** (`stk500v2_getsync` maps `"STK500_2"` to
  `PGMTYPE_STK500`; `stk500v2_use_xprog()` only enables XPROG for
  `PGMTYPE_STK600`/`PGMTYPE_AVRISP_MKII`/`PGMTYPE_JTAGICE_MKII`, which are USB
  programmer types, and stock avrdude has no serial STK500v2 debugWIRE
  programmer type). Generic upstream support for STK600 protocol over serial STK500v2 framing
  is proposed in [avrdudes/avrdude PR #2260](https://github.com/avrdudes/avrdude/pull/2260)
  (pending, not yet merged). Use the Python read-only `tools/xprog_pdi_smoke.py`
  path for PDI; UPDI/JTAG hardware checks need a custom STK500v2/XPROG client;
  classic AVR JTAG also has the GDB RSP stub helper `tools/avr_jtag_gdbstub.py`
  for OCD debugging, and debugWIRE has the full GDB RSP stub helper
  `tools/avr_dw_gdbstub.py`
  (`--self-test` offline, `--port/--tcp/--allow-debug` for hardware). Details
  and the source references are in
  [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md)
  and [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md).

## Repository layout

- `LICENSE` - GPL-3.0 from upstream (unchanged)
- `README.md` - fork overview + upstream README
- `README_SK.md` - upstream Slovak README
- `THIRD_PARTY_NOTICES.md` - upstream fork notice, ScratchMonkey BSD-2,
  LUFA MIT, avrdude GPL-2.0 reference-only
- `src/` - portable core under `app/`, `hal/`, `programmer/`, `protocol/`,
  `targets/`, `frontends/`; `config.h`, `V2commands.h`; `ATmegaProg.ino`
- `docs/architecture.md`, `docs/test-plan.md`, `docs/fake-target-spec.md`
- `docs/hardware/xprog_adapter.md` - shield XPROG adapter wiring/safety
- `docs/hardware/jtag_adapter.md` - JTAG pin maps (shield ZIF 5-8/40, bare
  D4-D7), classic AVR/XMEGA wiring, level safety, host variant selection,
  boundary scan/OCD usage and limits
- `docs/hardware/bare_all_protocols_wiring.md` - bare all-protocol pin map,
  ISP/XPROG/HVSP circuits, level-shifting and safety
- `docs/hardware/bare_reset_driver.*` - standalone bare-fixture RESET driver
  schematic (D39 12 V high-side + D40 low-side sink; md/svg/png/pdf)
- `docs/hardware/bringup_checklist.md` - manual bare-only hardware validation
  matrix, stop rules and sign-off
- `test/` - host C++ tests, simulator, Python client/integration/golden vector
  tests, fake targets; see [`test/README.md`](test/README.md)
- `tools/` - `check_size.py`, `gen_device_tables.py`,
  `check_device_tables.py`, `test_device_tables.py`,
  `classic_jtag_bsdl.json` (cited classic JTAG BSDL/datasheet manifest),
  `serial_smoke.py`, `test_serial_smoke.py`, `xprog_pdi_smoke.py`,
  `test_xprog_pdi_smoke.py`, `avr_dw_gdbstub.py`, `test_avr_dw_gdbstub.py`,
  `avr_jtag_gdbstub.py`, `test_avr_jtag_gdbstub.py`,
  `avrdude_preflight.ps1` (manual-only operator helper requiring PowerShell
  and avrdude; dry-run by default; not part of the automated test suite)
