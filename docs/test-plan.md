# Test plan and verification status (implemented state)

This is the condensed, current test plan for the fork. All code-level
branches are implemented (parser/general hardening, HVPP, ISP, HVSP,
XPROG/TPI, PDI-XMEGA, UPDI, debugWIRE, frontends, bare all-protocols enablement, size gate).
Shield hardware validation and most target-chip hardware bring-up are still
pending. One bare Mega 2560 R3 has been bench-tested for the custom-bridge
fixed 1 Mbaud STK500v2 link and 115200 bootloader upload, the restored-stock
115200 link/upload, and **ATmega64A ISP full end-to-end validation
(2026-12-25, stock COM7 115200, signature `1E 96 02`, fuses `BF/97/FF`,
64 KiB flash + 2 KiB EEPROM program/verify/readback exact, D13 ~8 MHz clock,
ISP data PE0 pin 2/PE1 pin 3)**; evidence:
[`hardware/atmega64a_isp_validation.md`](hardware/atmega64a_isp_validation.md).
See [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md) and
[`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md).

Companion references: [`architecture.md`](architecture.md),
[`fake-target-spec.md`](fake-target-spec.md),
[`hardware/xprog_adapter.md`](hardware/xprog_adapter.md),
[`hardware/bare_reset_driver.md`](hardware/bare_reset_driver.md), and the
host harness documentation in [`../test/README.md`](../test/README.md).

## Test layers

| Layer | What it exercises | Location |
|---|---|---|
| **PY** | STK500v2 codec/client, golden vector schema/re-encode and hardened replay against the bare simulator, shared protocol helpers | `test/py/` |
| **UNIT** | Portable firmware core compiled with host `g++ -std=c++11` against a fake HAL and fake UI; virtual time and pin/port event traces; both frontends (all protocol suites run on shield and bare) | `test/host/` |
| **SIM** | `sim_main_{bare,shield}` driven over stdin/stdout pipes by `stk500v2.py` | `test/py/test_sim_integration.py` |
| **TOOLS** | Safe serial smoke, serial-transport DTR/RTS/baud/fixed-at-open-timeout tests, read-only XPROG/PDI smoke against in-memory pseudo firmware (no hardware), debugWIRE and classic AVR JTAG GDB helpers, and per-device table checker/generator consistency (offline vendored avrdude snapshot) | `tools/test_serial_smoke.py`, `tools/test_serial_transport.py`, `tools/test_xprog_pdi_smoke.py`, `tools/test_avr_dw_gdbstub.py`, `tools/test_avr_jtag_gdbstub.py`, `tools/test_device_tables.py`, `tools/check_device_tables.py` |
| **SIZE** | PlatformIO AVR builds for all four envs (`shield_stock`, `shield_custom`, `bare_mega2560_stock`, `bare_mega2560_custom`), `avr-size` budgets and `avr-nm` symbol isolation | `tools/check_size.py` |
| **HW** | Scope/rig/avrdude/Python validation on spare hardware (manual; on one bare Mega 2560 R3 only the custom-bridge fixed 1 Mbaud link + 115200 bootloader upload and the restored-stock 115200 link + upload have been run; target-chip/protocol validation not yet run) | `docs/hardware/bringup_checklist.md`, `tools/` |

Everything in PY/UNIT/SIM/TOOLS/SIZE is deterministic and offline. Unit
timing assertions use the fake HAL virtual clock, never wall clock.

## How to run

```powershell
# One-command full wrapper (builds host + all four firmware envs, runs C++,
# Python simulator/golden tests, tools tests and the size/symbol gate):
.\test\run_host_tests.ps1
.\test\run_host_tests.ps1 -NoBuild      # reuse .pio/build/.../firmware.elf
.\test\run_host_tests.ps1 -SkipSize     # skip PlatformIO/size gate

# Manual steps:
make -C test all
make -C test check                      # host_tests_{bare,shield,bare_vcc,baud_custom}
python -m unittest discover -s test/py -p "test_*.py" -v
python -m unittest discover -s tools -p "test_*.py" -v
python tools/gen_device_tables.py --check    # generated table up to date vs avrdude sources
python tools/check_device_tables.py          # integrity/uniqueness/range/source-consistency gates
python tools/check_size.py --build      # pio run -e shield_stock -e shield_custom -e bare_mega2560_stock -e bare_mega2560_custom

# Safe hardware smoke, in-memory self-tests, read-only PDI smoke, and the
# manual-only avrdude preflight (not part of the automated suite).
# Stock 16U2 uses baud 115200 (default); *_custom 1 Mbaud bridge uses 1000000.
# Python tools open serial with DTR/RTS deasserted before open.
python tools/serial_smoke.py --self-test
python tools/serial_smoke.py --list
python tools/serial_smoke.py --port COM5 --baud 115200
python tools/serial_smoke.py --port COM5 --baud 1000000
python tools/xprog_pdi_smoke.py --self-test
python tools/xprog_pdi_smoke.py --port COM5 --allow-pdi-read
python tools/xprog_pdi_smoke.py --port COM5 --baud 1000000 --allow-pdi-read
powershell -NoProfile -ExecutionPolicy Bypass -File tools/avrdude_preflight.ps1 -Port COM5
powershell -NoProfile -ExecutionPolicy Bypass -File tools/avrdude_preflight.ps1 -Port COM5 -Baud 1000000 -Execute
```

**USB-serial (16U2) stock vs custom:** `*_stock` envs
(`shield_stock` default, `bare_mega2560_stock`) target stock 16U2 firmware at
115200; `*_custom` envs (`shield_custom`, `bare_mega2560_custom`) pass
`-DATMEGAPROG_BAUDRATE=1000000UL` for the custom 1 Mbaud full-duplex 16U2
bridge (fixed 1,000,000 8N1, host line coding ignored, 1 Mbaud non-whitelisted
so it stays in probe mode). The separately maintained 16U2 firmware uses a
neutral default USB identity `ATmega16U2` / `ATmega16U2 USB Bridge`; build-time
profiles include `USB_PROFILE=atmegaprog` → `ATmegaProg` /
`ATmegaProg USB Bridge` (build-time only). VID/PID remains `2341:0042` for
both, so the host must not rely on USB ID to distinguish stock vs custom.
Unsupported rates including 2 Mbaud fail compile with `#error`. Bootloader
uploads stay 115200 + DTR through PlatformIO or
`avrdude -c wiring -b 115200` (`upload_speed = 115200` in every env); normal
host tools keep DTR/RTS low before open and use `--baud 115200` or
`--baud 1000000` (`-Baud 1000000` for the preflight helper). Both profiles
are host-tested; on the bench, one bare Mega 2560 R3 with the installed custom
1 Mbaud bridge validated the fixed 1 Mbaud link (`serial_smoke.py --baud
1000000`, 3/3 runs, 8/8 checks each) and the 115200 bootloader upload path
(`bare_mega2560_custom`, two uploads, m2560 signature `0x1e9801`, 89,628 bytes
written + read-back verified, fuses read-only `E:FD H:D8 L:FF`, no fuse/EEPROM
writes). After restoring stock 16U2 firmware (COM7, candidate `33df757`),
`bare_mega2560_stock` uploaded twice (89,624 bytes written + read-back
verified, fuses read-only `E:FD H:D8 L:FF`) and unmodified
`serial_smoke.py --port COM7 --baud 115200` passed 4/4 runs (8/8 checks each)
after the host transport fix stopped the per-call `serial.timeout` assignment
(Windows/pyserial `SetCommState` during receive); the custom 1 Mbaud smoke
should be rerun with the fixed host transport when the custom bridge is
restored. Shield hardware/bench, a second board and all target-chip/protocol
validation remain pending.

`tools/serial_smoke.py` is strictly read-only protocol smoke: SIGN_ON,
GET_PARAMETER identity/params, SET_PARAMETER (writes back the current
`SCK_DURATION` value), LOAD_ADDRESS 0, and malformed frames (bad checksum,
zero-length body, bad header timeout, unknown command) with parser recovery.
It never sends ISP/HVPP/HVSP/TPI/PDI/UPDI/XPROG entry, erase, fuse/lock or
program commands. There is no dedicated read-only UPDI smoke helper yet; stock
avrdude 8.3 cannot select XPROG over the serial STK500_2 identity, so UPDI
hardware validation currently requires a custom/generic STK500v2/XPROG client
(and is pending). debugWIRE has the full GDB RSP stub helper
`tools/avr_dw_gdbstub.py` (`--self-test` offline; hardware `--port/--tcp/
--allow-debug`). `tools/avrdude_preflight.ps1` is a **manual-only operator
helper** (requires PowerShell and avrdude on PATH; not part of the automated
test suite): it prints the read-only `stk500pp` signature/fuse/lock preflight by
default, with `-Execute` runs it, and warns that it is for a
**spare target only**. `tools/xprog_pdi_smoke.py` requires explicit
`--allow-pdi-read` for hardware and only sends SIGN_ON, XPROG_SETMODE(PDI),
XPROG ENTER_PROGMODE, read-only READ_MEM and XPROG LEAVE_PROGMODE (no
erase/write/program commands exist in the tool).

## Current automated results

- **C++ host tests:** bare **363 tests, 0 failed**; shield **359 tests, 0
  failed** (`host_tests_bare`, `host_tests_shield`, including
  `isp_program_eeprom_nonpaged_terminates_each_byte` for per-byte non-paged
  EEPROM termination; the app-level UART drain/custom RX ring fix is
  compile/size-gate and hardware-bench verified); plus **3 tests, 0 failed**
  in the focused `host_tests_bare_vcc` binary compiled with
  `-DATMEGAPROG_BARE_VCC_SWITCH=1` (optional D3/PE5 VCC load switch and
  HVPP/HVSP `toggleVtg`) and **1 test, 0 failed** in the focused
  `host_tests_baud_custom` binary compiled with
  `-DATMEGAPROG_BAUDRATE=1000000UL` (custom 1 Mbaud profile selection, the
  `BAUDRATE` alias and `halSerialBegin(BAUDRATE)` propagation). The added
  per-frontend test `config_baud_profile_selection_and_alias` checks the
  default stock 115200 profile, the alias and `halSerialBegin(BAUDRATE)`;
  unsupported values such as `2000000` are rejected by the `#error` guard in
  `src/config.h` (compile-tested). Bare/shield run all ISP, TPI, PDI, UPDI, JTAG,
  debugWIRE, XPROG-wrapper and HVSP memory/poll/validation suites on their
  real frontend pin maps, plus bare-specific pin/ISP/HVSP and ATtiny15L tests.
  The oscillator/clock-out additions add one dedicated general-command test
  per frontend (live PSCALE/CMATCH start/update/stop, raw masking, malformed
  no-activity), two shield frontend tests (`frontendClockOutSet` + manual
  `xtalSetup` configured values/masking/switching) and two bare frontend
  tests (D13/PB7 mapping + HAL control, init/disconnect preservation).
  The STK500v2 completeness suite (`test_stk500v2_completeness.cpp`) covers
  SET_DEVICE_PARAMETERS, ISP OSCCAL, FIRMWARE_UPGRADE, PARAM_DATA, ISP
  entry/leave timing and TPI switched-sink discharge delay plus one shield-only
  ZIF40 OSCCAL pin-path test; the full-stk500 branch adds
  `test_legacy_device_params.cpp` (5 tests), `test_osccal_jtag.cpp` (3 tests)
  and `test_stk600_status.cpp` (3 tests + 1 shield-only VTG/PF0 IDC06
  regression) per frontend, plus expanded SCK
  duration/live-update tests in `test_isp_limp_sck.cpp` and discharge/VTG
  frontend tests. UPDI contributes 30 tests per frontend, JTAG 33 (20
  programming/chain/XMEGA + 4 boundary scan + 9 OCD debugger, including the
  four revision-profile cases: rev1 experimental/no-BREAK + extended SPMCSR,
  rev2 cycles/PC bias/EERE latency, rev3 OpenMUPP PC/flash/BCR/reset, rev4
  38-bit regs4..7/22-bit flash/PC wrap), debugWIRE 23
  (15 programming/memory + 5 debugger/OCD + 3 EEPROM modes/ready/page), PDI
  USART 5, TPI USART 5 and the XPROG timing-parameter suite 7 per frontend.
  The per-device tables add 10 tests in `test_prog_device_db.cpp`
  (counts/names, signature and JTAG-part uniqueness, page powers of two,
  offset/range invariants, source-matched known rows incl. classic JTAG
  extended SPMCSR/FDBR/no-BSDL/>64K-word cases, apply override precedence) and
  20 tests in `test_prog_device_auto.cpp` per frontend (XMEGA PDI default
  identity/`GET_DEVICE`/README ops, PDI overrides/unknown, JTAG all-row
  identity/ops/IDCODE revision/overrides/unknown, UPDI family representatives +
  all-entry fake resolution, small-part ops/auto CRC/section erase, overrides +
  SIB-version mismatch fallback, unknown signature fallback, debugWIRE all-row
  identity, ATmega328P flash/EEPROM, ATtiny13 EEARH-absent EEPROM,
  ATtiny2313/2313A DWDR probe, debugWIRE overrides/unknown, classic JTAG
  all-entry OCD+boundary-scan auto-config, representative OCD flash/EEPROM/
  extended-SPMCSR/debug ops, host overrides/unknown fallback, classic
  programming auto mode1/FDBR) = 30 added tests per frontend over the
  integration/complete 322/316 baseline (352/346 combined before the firmware audit
  fixes; hardware audit adds shield-only Rev2 pin-map and VTG/PF0 IDC06 tests).
  The firmware audit fixes add 5 tests per frontend (classic mode-1
  first-in-chain rejection, clear-before-write XMEGA chain IDCODE rejection,
  JTAG OCD EEPROM EEPM modes/busy ready polling/timeout, debugWIRE SREG
  preservation across flash writes, TPI reset-driver latch-before-DDR glitch
  replay and AVR068 7.3728 MHz clock conversion; the GDB stub cases live in
  the tools tests); the hardware audit adds 2 shield-only tests (Rev2
  IDC06/KEY_OK/debugWIRE pin map and VTG/PF0 during/after shield IDC06 ISP)
  = 358 bare / 354 shield before the EEPROM per-byte fix; +1 per frontend
  (`isp_program_eeprom_nonpaged_terminates_each_byte`) = 359 bare / 355 shield;
  revision-aware OCD profiles + strict fake coverage add 4 tests per frontend
  = 363 bare / 359 shield.
- **Python simulator/golden-vector tests:** **31 tests, 0 failed** (26 in
  `test/py/test_sim_integration.py` + 5 in `test/py/test_golden_vectors.py`).
- **Tools unit tests:** **63 tests, 0 failed** (8 `test_serial_smoke.py` +
  11 `test_serial_transport.py` for the shared `SerialTransport` DTR/RTS
  deassert-before-open ordering, optional control-line state, baud propagation
  (115200 stock / 1,000,000 custom) with the read timeout fixed at open and
  never reassigned after open (Windows/pyserial `SetCommState` regression),
  per-call receive timeout semantics (immediate data, mid-wait arrival,
  deadline timeout, zero timeout, `max_bytes` cap, repeated calls, stale
  `in_waiting` race), byte forwarding and failed-open
  cleanup + 9 `test_xprog_pdi_smoke.py` + 14 `test_avr_dw_gdbstub.py` + 14
  `test_avr_jtag_gdbstub.py` for the debugWIRE and classic AVR JTAG GDB RSP
  stub/XPROG clients over fake targets and pseudo firmware + 7
  `test_device_tables.py` for the table generator/checker/snapshot: offline
  vendored avrdude snapshot by default, invalid `AVRDUDE_SRC` falls back,
  regex parse of generated C++, uniqueness/integrity/source consistency,
  classic JTAG `ocdrev` distribution/validation and conflict handling,
  alias handling and the BSDL literal XMEGA/classic IDCODE
  cross-check; `python tools/check_device_tables.py` itself passes with 38 XMEGA /
  50 parts, 131 UPDI / 140 parts, 54 debugWIRE / 87 parts and 55 classic JTAG /
  81 parts).
- **Golden vectors:** `test/py/golden_vectors.json` (82 vectors: 67 baseline,
  15 hardened; all valid frames decode/re-encode exactly). Hardened
  deterministic response vectors replay against the bare simulator in an
  active HVPP session; three vectors whose original proposal predates the final
  decisions have dedicated final-behavior exceptions:
  `PARSE-ZERO-HARDENED` (final parser replies `[00 C9]` immediately instead of
  dropping), `GEN-XPROG-SETMODE-HARDENED` (final bare firmware now enables
  XPROG: SETMODE TPI returns `STATUS_CMD_OK` instead of `STATUS_CMD_UNKNOWN`)
  and `GEN-GETPARAM-UNKNOWN-HARDENED` (parameter 0xAA is now implemented
  `PARAM_SW_MAJOR_PERIPHERY2`, returning OK + SWMAJOR=2; 0xCF still returns
  FAILED). Baseline vectors document baseline behavior and are schema/re-encode
  checked, not replayed against hardened firmware.
- **Firmware size/symbol gate:** all four envs pass after the generic
  revision-aware JTAG OCD implementation:
  `shield_stock` **116,028 B flash / 2,606 B RAM** (baseline 116,028 / 2,606,
  limit 121,829 / 2,736; 115,456 text + 572 data + 2,034 bss);
  `shield_custom` **115,964 B flash / 2,798 B RAM** (baseline 115,964 / 2,798,
  limit 121,762 / 2,937; 115,392 text + 572 data + 2,226 bss);
  `bare_mega2560_stock` **96,316 B flash / 1,341 B RAM** (baseline 96,316 /
  1,341, limit 101,131 / 1,408; 96,034 text + 282 data + 1,059 bss);
  `bare_mega2560_custom` **96,306 B flash / 1,533 B RAM** (baseline 96,306 /
  1,533, limit 101,121 / 1,609; 96,024 text + 282 data + 1,251 bss). Flash/RAM
  growth is the generated `ocdRev` metadata + revision-aware classic JTAG OCD
  profiles rev1..4; custom envs also add
  `-DSERIAL_RX_BUFFER_SIZE=256` (+192 B RAM) to hold 266-byte 1 Mbaud
  STK500v2 page frames; all four baselines explicitly updated in
  `tools/check_size.py`; bare still has no Timer2 symbols. Over the
  integration/complete combined baseline (81,354/2,428 and 61,800/1,165) the
  stock sizes are +27,910/+17 shield and +27,824/+15 bare; over the
  hardware-audit shield baseline (108,574/2,429) they are +690/+16, and over
  per-device-tables (108,538/2,429 and 88,940/1,166) +726/+16 shield and
  +684/+14 bare. The combined tree includes the
  STK500v2 general-command/entry-timing code, full debugWIRE debugger/OCD
  extension + GDB stub + >64 KiB/partial-page/EEPROM modes-ready support,
  classic AVR JTAG boundary scan + OCD debugger + GDB stub, optional TPI USART3
  fast path, UPDI CRC/section-erase emulation, 12 V HV-UPDI pulse support, the
  STK500 programmable clock-out (Timer1 OC1C on both frontends, shield Timer2
  fallback, Timer4 calibration clock), the full-stk500 additions (full
  AVR068/STK600 ISP SCK duration selection, active legacy
  CMD_SET_DEVICE_PARAMETERS fallbacks/gates/bounds, AVR053 CMD_OSCCAL on
  classic AVR JTAG TDI/TDO, STK600 status/cards/AREF/CLOCK_CONF/RESET/
  table-revision emulation and the external switched 510 Ω PARAM_DISCHARGEDELAY
  TPI-reset pre-discharge shunt on D17/PH0, discharge-only) and the generated per-device tables (XMEGA PDI/JTAG 38
  rows/50 parts, UPDI 131 rows/140 parts, debugWIRE 54 rows/87 parts, classic
  AVR JTAG 55 rows/81 parts using the cited `tools/classic_jtag_bsdl.json`
  manifest) with ENTER-time identity reads/apply (programming, boundary scan
  and OCD) and GET_DEVICE kind 1–4. Explicit combined baseline update is
  documented with exact numbers in `BASELINE_HISTORY` in
  `tools/check_size.py`. All PlatformIO size/symbol checks pass (bare has no
  Timer2 symbols; shield keeps its Timer2 ISR; tables are const/PROGMEM read
  through `pgm_read_*` and do not introduce the legacy `signatureTable`
  symbol on bare).
- **Hardware:** manual bench validation is on one bare Mega 2560 R3:
  **ATmega64A ISP full end-to-end PASS on both stock 16U2 (COM7, 115200) and
  custom fixed-1 Mbaud 16U2 (COM13, 1,000,000), 3/3 back-to-back full cycles
  each** (2026-12-25/26: signature `1E 96 02`, initial fuses `BF/97/FF`,
  lock `FC`→`FF`, chip erase, 64 KiB flash and 2 KiB EEPROM
  program/verify/raw readback exact, D13 ~8 MHz clock on XTAL1 pin 24, ISP
  data PE0 pin 2/PE1 pin 3; stock also `-B 125kHz` read path; custom 1 Mbaud
  `serial_smoke.py` 8/8). Initial stock/custom link/upload history remains in
  the build logs; **firmware defects fixed on this bench:** EEPROM non-paged
  per-byte termination and custom-1M RX overflow on 266-byte page frames.
  Final target fuse readback after the hung 1M flash write is `1B/03/FC` via
  both profiles (chip functional; root cause: stray fuse-write ISP opcodes
  from a bit-shifted SPI stream after a target clock glitch); evidence
  [`hardware/atmega64a_isp_validation.md`](hardware/atmega64a_isp_validation.md).
  Other target protocols (ATmega64A HVPP/classic JTAG, XMEGA PDI/JTAG, etc.)
  have not been target-validated.

## Coverage map (implemented tests)

### Parser / frame / general

- `test_frame.cpp`, `test_parser.cpp`, `test/py/test_sim_integration.py`:
  checksum formula, sequence echo/wrap, body sizes up to 275, oversized
  rejection/resync, zero-length `[00 C9]` response without dispatch, bad
  checksum `[B0 B0]` response, bad token/header drop, 100 ms inter-byte
  timeout boundary, concatenated/garbage input, seeded fuzz + canaries.
- `test_commands_baseline.cpp`, `test_commands_general.cpp`,
  `test_stk500v2_completeness.cpp`, session/device/package/frontend tests:
  SIGN_ON, GET/SET_PARAMETER (`SCK_DURATION` 1-byte and 2-byte 0xC0,
  `DISCHARGEDELAY`, `PARAM_DATA` live HVPP bus read, `PARAM_OSC_PSCALE`/
  `PARAM_OSC_CMATCH` live clock-out start/update/stop with raw-value GET and
  `& 0x07` hardware masking, malformed SETs never touch the clock, unknown ->
  FAILED, truncated no partial writes), LOAD_ADDRESS exact length,
  SET_CONTROL_STACK
  exact 33 bytes, status LED vendor param 0x2A, signature lookups, package
  offsets, capability flags and pin mappings. `CMD_SET_DEVICE_PARAMETERS`
  (`0x04`) exact 21-byte round-trip/storage and malformed length no-mutation;
  `CMD_OSCCAL` (`0x05`) AVR053 success/timeout/MISO-low/malformed/conflict and
  active-ISP transition with clock start/stop port/mask and safe pin cleanup;
  `CMD_FIRMWARE_UPGRADE` (`0x07`) exact 11-byte body/magic validation and
  deliberate `STATUS_CMD_FAILED` with no side effects (ATmegaProg is not an
  Atmel STK500/STK600/AVRISP programmer and has no Atmel-compatible upgrade
  mode; firmware updates use the Arduino Mega 2560 bootloader via PlatformIO
  or `avrdude -c wiring`); ISP entry `stabDelay`/`cmdexeDelay`/`byteDelay` (normal + retry) and
  LEAVE pre/post delays; TPI `PARAM_DISCHARGEDELAY` reset-toggle timing; all on
  both frontends. Optional bare D3/PE5 VCC switch and `toggleVtg` are covered
  by the focused `host_tests_bare_vcc` build. XPROG wrapper/general tests run
  on both frontends; bare SETMODE TPI/PDI/UPDI accepted, invalid modes FAILED.
- `test_legacy_device_params.cpp`: legacy `0x04` fields actually influence
  behavior: `progType`/`parMode` gate ISP/HVSP/HVPP entry with no activity,
  ENTER pollValue/pollIndex fallback + polling enable, flash/EEPROM poll value
  fallbacks and per-command authority, `selfTimed`/`polling` termination
  fallback, flash/eeprom/page bounds and fuse/lock byte-count bounds on
  ISP/HVPP/HVSP.
- `test_stk600_status.cpp`: virtual routing/socket/expansion card IDs and
  periphery versions per package profile, `BOARD_ID_STATUS`, default/loaded
  RC/EC table revisions + malformed table rejection, shield VTG/PF0 during and
  after an IDC06 ISP session (PF0 stays input low, status/VTG remain live),
  `PARAM_STATUS` /
  `PARAM_STATUS_TGT_CONN` / `CMD_CHECK_TARGET_CONNECTION` using shield
  VTG_PIN ADC (and bare `PARAM_VTARGET` emulation), `PARAM_VTARGET` busy
  rejection, `PARAM2_AREF0/1` bounds, `PARAM2_CLOCK_CONF` D13/PB7 mapping,
  `PARAM_RESET` idle drive/ignore-in-progmode, `PARAM_TOPCARD_DETECT`.
- `test_osccal_jtag.cpp`: AVR053 `CMD_OSCCAL` on classic AVR JTAG: clean TAP
  leave, TDI Timer4 C-clock port/mask, TDO pull-up + 8-transition handshake,
  timeout (32 ms) and TDO-low failure, pin/clock cleanup, XMEGA JTAG and
  HVPP/HVSP/TPI/PDI/UPDI/debugWIRE rejection without pin activity.
- `test_isp_limp_sck.cpp`: full AVR068/STK600 SCK duration formula/divider/
  quarter rounding checks, hardware divider <= requested, ZIF40 virtual pulse
  width, default duration 4 low-speed software path, low-speed GPIO SCK,
  live SET hardware<->software reconfigure, limp retries never faster than
  requested; `test_frontend_bare.cpp` / `test_frontend_shield.cpp` verify D17
  discharge init/low glitch-free on/off/release and VTG ADC/emulated reads.
- `test_stk500v2_completeness.cpp`: TPI `PARAM_DISCHARGEDELAY` now verifies
  switched 510 Ω pre-discharge shunt assert -> DelayMs -> release -> RESET write ordering on
  ENTER/LEAVE, delay-0 bypass and control pin cleanup (in addition to AVR053
  ISP OSCCAL and existing completeness tests).

### HVPP (`test_hvpp_*`)

- `test_hvpp_correctness.cpp`: PP-mode gating, validation before activity,
  pollTimeout 0 no-poll, exact-timeout RDY polling, chip erase, malformed
  bodies; bare ENTER uses the target-independent fixed-signal fixture without
  overwriting `currentMCUpackage` (tested with packages 0/1/2 and an uploaded
  part-specific control stack), shield keeps no-package TOUT; RDY-low ENTER
  failure returns `STATUS_CMD_FAILED`, leaves `progMode = NONE` and rejects
  later PP commands (HVPP-01).
- `test_hvpp_program_sequences.cpp`: flash/EEPROM sequencing, page cache,
  command/load/page-load/commit traces, HVPP flash word/byte mode (ATtiny28
  mode 0xC0: high-address reload per 256-word boundary, per-byte WR pulses
  with BS low/high, timeout cleanup), fuse/lock mapping and BS restore.
  **Verified ATmega64A fuse mapping:** write Low BS2=0/BS1=0, High 0/1,
  Extended 1/0, Ext2 index 3 = 1/1 (HVPP-08; other indices rejected); read
  Low 0/0, Lock 0/1, Extended 1/0, High 1/1, Ext2 index 3 = 0/1; lock write
  BS2=0/BS1=0.
- `test_hvpp_control_stack.cpp`: default stack fallback, uploaded stack
  override, 8 ops x 4 byte-select mapping, strobe-safe/phased primitives,
  stack traces, plus the generic bare HVPP test (any HVPP part package +
  uploaded control stack); default/uploaded `kInit`/`kDone` entry behavior
  (HVPP-04), readByte DATA bus output/idle cleanup (HVPP-09).
- `test_hvpp_timing.cpp`: ENTER/LEAVE timing, VCC power-off/stab delays,
  `toggleVtg` (off only when nonzero; switch on bare optional build),
  `progModeDelay` after RDY-ready entry, resetDelayMs + resetDelayUs*10 before
  RESET high/+12 V (HVPP-02), exact host latchCycles (HVPP-03), 50 ms RDY
  timeout + safe failed-entry cleanup, LEAVE `stabDelay` + `resetDelay`,
  delta/dead-time, XTAL pulses, read page caching; bare vs shield.
- `test_hvpp_data_bus.cpp`: bare PA0..7 atomic fast path and fallbacks.
- `test_hvpp_protocol_completeness.cpp` (HVPP-01..11): failed ENTER
  status/session/cleanup, resetDelay ordering, latchCycles {0,1,5,6,255},
  kInit/kDone stack bytes, bare atomic control write vs shield ordered
  fallback, DS8160 Table 32-7 timing minima/maxima for XTAL/PAGEL/WR/OE and
  custom commit BS bits, `PARAM_HVPP_ENTRY_ALT` capability/alternate sequence
  (shield drivesVcc; bare default rejects with no activity), >64 KiB
  extended address byte flash/EEPROM load/reload and <=64 KiB unchanged,
  fuse ext2 program selector / fuse read index 3 rejection + legacy fuseBytes bound, readByte bus
  cleanup, entry DATA tri-state/RDY input/no-contention/non-overlap,
  STK600 serial-dialect parameter/command coverage and identical PP
  response/event parity vs stk500pp, HV target voltage >=4.5 V gate.
  `test_frontend_bare_vcc.cpp` adds the successful alternate entry via the
  optional D3/PE5 `hasVccSwitch` path.
- Bare reset driver schematic/BOM/netlist: `docs/hardware/bare_reset_driver.*`;
  host frontend tests assert D39/D40 non-overlap and 2 µs dead time. ATmega64A
  HVPP full bench validation PASSED 2026-12-30/31 (Q2.3/Q2.4/Q2.5-HVPP/Q2.10;
  see [`hardware/atmega64a_hvpp_validation.md`](hardware/atmega64a_hvpp_validation.md)).

### ISP (`test_isp_*`, both frontends)

- `test_isp_validation.cpp`: shared mode gating and ENTER/body/field
  validation on both frontends; bare-specific tests verify D50-D53 direct
  IDC06-style hardware SPI, forced `targetISP=IDC06`, no `setupISP` package
  calls regardless of session package, reset on D53/PB0, PB0-PB3 pin modes,
  and clean LEAVE release of only those pins; bare test for all commands
  outside ISP mode still gated without activity. `test_stk500v2_completeness.cpp`
  additionally verifies ENTER `stabDelay`/`cmdexeDelay`/`byteDelay` ordering
  (normal and multi-loop sync) and LEAVE pre/post delay timing, plus invalid
  chip-erase pollMethod rejection, on both frontends.
- `test_isp_program_read.cpp`: extended address, flash word pairs, page
  commits/mode bits, EEPROM bytes, value/RDY polls, read memory bounds (runs
  on both frontends, exercising bare hardware SPI path).
- `test_isp_multi_poll.cpp`: chip erase delay/poll, fuse/lock/signature/
  OSCCAL pollIndex, SPI_MULTI bounded rxStart/extra-zero-clock semantics,
  LEAVE, UI signature helper tests (runs on both frontends).
- `test_isp_limp_sck.cpp`: full AVR068/STK600 SCK duration formula/divider/
  quarter rounding checks, hardware divider <= requested, ZIF40 virtual pulse
  width, default duration 4 low-speed software path, low-speed GPIO SCK, live
  SET hardware<->software reconfigure, limp retries never faster than
  requested; IDC06 software-SPI limp retries/state on both frontends using
  their IDC06 logical pins; ZIF40 bit-bang pulse width and ZIF limp path stay
  shield-only (bare has no ZIF target).
- `test_py/test_sim_integration.py`: bare ISP enter/leave on the direct
  header and mode gating; shield IDC06 enter/leave unchanged; sets SCK
  duration 0 for hardware-capable SPI simulation.

### HVSP (`test_hvsp_*`, both frontends)

- `test_hvsp_validation.cpp`: HVSP gating, ENTER validation, malformed/
  truncated/out-of-range validation on both frontends; shield keeps
  no-package TOUT; bare auto-selects the compile-time direct-header wiring
  preset (12/13) and enters/leaves successfully.
- `test_hvsp_enter_leave.cpp`: shield tests (toggleVtg VCC powerOffDelay/
  syncCycles/reset delays, stabDelay/cmdexeDelay timing, fault cleanup, LEAVE
  safe idle + optional delays, STK600 aliases 0x3D/0x3E, SDO input setup)
  plus bare tests for auto profile selection, external-VCC no-op placeholders
  (board/fixture configuration without optional switch control), D39/D40 reset-driver
  sequencing (2 µs dead time, non-overlap), safe LEAVE release and HVSP->HVPP
  switching using the generic fixed-signal fixture without overwriting
  `currentMCUpackage`.
- `test_hvsp_mem.cpp`: chip erase, flash page/word program and page-cache
  read, EEPROM page/byte program/read, fuse/lock/signature/OSCCAL, 272-byte
  read limit, zero-length reads; runs on both shield package 4 and bare
  profile 12/13 through frontend-agnostic fake target pins.
- `test_hvsp_poll.cpp`: ready immediate, busy->ready, exact timeout,
  pollTimeout 0 skip/eraseTime delay, per-word/per-byte polls, bit order and
  transfer framing; runs on both frontends.
- `test_hvsp_attiny15.cpp`: ATtiny15L 16-pulse SCI mode selection from HVSP
  ENTER `latchCycles >= 16`, 16 sync pulses per logical cycle, 176 SCI pulses
  per 11-bit transfer, inputs latched on the 8th rising edge and SDO sampled
  after the 9th rising edge via the multi-pulse fake target, signature/flash/
  EEPROM operation in 16-pulse mode, and standard 11-pulse mode regression.
- Fake target: `test/host/fake_hvsp_target.h` (11-clock decode plus
  configurable 16-pulse SCI mode, SDO response timing, page buffers, busy poll
  injection; shield pins 2/7/34/35 or bare pins 31/32/33/34 via
  `frontendLogicalPin`).

### XPROG wrapper / TPI / PDI-XMEGA / UPDI (both frontends)

- `test_xprog_wrapper.cpp`: SETMODE PDI/JTAG/TPI/UPDI accept, unknown/missing
  mode reject; XPROG framing `[0x50, subcmd, status, data...]`; unknown/
  malformed behavior; shared SET_PARAM exact lengths/values (`FLPAGESIZE`,
  NVMCMD_ADDRX, JTAG_VARIANT/JTAG_PAGESIZE and legacy id 0x05); runs on both
  frontends. `test_xprog_timing_params.cpp` covers the vendor runtime timing
  parameters (`PDI_BIT_US` 0xE1, `PDI_USART_BAUD_KHZ` 0xE2, `UPDI_BIT_US`
  0xE3, `TPI_DELAY_US` 0xE4, `DW_SPM_DELAY_MS` 0x15, `DW_EEPROM_DELAY_MS`
  0x16): defaults, exact body-length and range validation, and virtual-time
  delay effects through the fake PDI/TPI/UPDI/debugWIRE targets (including
  BREAK scaling and zero-delay skipping).
- Additional JTAG chain/page-mode/half-us SET_PARAM validation is covered in the JTAG suites; runs on both frontends.
- `test_tpi_enter/erase/mem.cpp`: enable sequence/timing/key/identity
  failures/NVMEN timeout/LEAVE; erase pointer/NVMCMD/poll/config-section;
  word write/read, limits, malformed, PHY parity/stop/timeout. Bare tests
  assert VCC/GND placeholders are unmapped/no-op and D41/D42/D43 mapping
  works end-to-end with `fake_tpi_target.h`; shield tests remain unchanged.
  `test_stk500v2_completeness.cpp` verifies the switched 510 Ω discharge-only shunt
  `PARAM_DISCHARGEDELAY` sink assertion/delay/release ordering before the new
  RESET level on TPI LEAVE and both TPI ENTER reset toggles (preset before
  ENTER), delay-0 bypass and control pin cleanup on both frontends;
  `test_tpi_enter.cpp` additionally replays the entry event trace to assert
  `tpiWriteReset` latches PORT before enabling DDR and never produces an
  active-low glitch after the sink releases.
- `test_pdi_phy/mem/erase_crc.cpp`: enable timing/VCC safety/key/NVMEN; PHY
  errors/LEAVE reset-clear retries/tristate/gating; LDS/repeat reads,
  flash/EEPROM/usersig/fuse/lock writes, 256-byte limits; erase types,
  EEPROM page-size sequence; CRC mapping/byte order/errors/stuck-busy
  timeout; NVMBASE parameter. Bare tests run the same end-to-end flows on
  D41/D42 with the fake XMEGA target (updated to observe separate CLK/DATA
  ports) and verify VCC is never driven; shield tests remain unchanged.
- `test_tpi_usart.cpp`: optional hardware-USART3 TPI fast path
  (`XPRG_PARAM_TPI_USART=1`); SET_PARAM validation/default off and runtime
  baud `XPRG_PARAM_TPI_USART_BAUD_KHZ` 0xE6 (default 1000 kHz / 500/1000/2000/
  50 kHz reaching `halTpiUsartBegin(baudHz)`), SETMODE TPI + ENTER/READ_MEM/
  WRITE_MEM/LEAVE through a byte-level fake USART TPI responder, unchanged
  VCC/RESET entry timing, XPROG DATA/CLK pins left inputs (never driven),
  VCC never driven on bare, timeout cleanup and hardware RX
  framing/parity/overrun error mapping to `XPRG_ERR_FAILED`; runs on both
  frontends.
- `test_pdi_usart.cpp`: optional hardware-USART3 PDI fast path
  (`XPRG_PARAM_PDI_USART=1`); vendor SET_PARAM validation/default off and
  runtime baud `XPRG_PARAM_PDI_USART_BAUD_KHZ` 0xE2 (default 2 MHz /
  500/1000/4000/50/8000 kHz reaching `halPdiUsartBegin(baudHz)`), SETMODE
  PDI + ENTER/READ_MEM (LDS and REPEAT/LD_PI)/LEAVE through a byte-level fake
  USART PDI responder, VCC never driven, XPROG header pins left inputs, RX/TX
  direction switch, timeout cleanup on RX drop and hardware RX
  framing/parity/overrun error mapping to `XPRG_ERR_FAILED`; runs on both
  frontends.
- **UPDI HV (`test_updi_hv.cpp`, both frontends):** `XPRG_PARAM_12V_UPDI_ACTIVATION`
  one-shot flag and `XPRG_PARAM_UPDI_HV_PULSE_US` (0x1E, 100..1000 us, default
  500) validation/no-activity; armed ENTER pulse on shield (SELA/SELB/SELC route
  to logical pin 4, D9 active-low 12 V pulse width, VPP_CSENSE fault abort) and
  bare (D40 sink off, 2 us dead time, D39 12 V pulse, high-Z release, no
  overlap), normal UPDI BREAK/link/SIB/key flow after the pulse, one-shot
  consumption on a second ENTER, LEAVE HV release (shield 12 V off; bare
  D39/D40 off/high-Z) and no target VCC drive.
- **UPDI (`test_updi_xprog/enter/mem/erase/geometry_crc.cpp`, both frontends):**
  `test_updi_xprog.cpp` covers `hasUpdi`, SETMODE UPDI acceptance/unknown
  rejection (JTAG is covered by the JTAG suites), UPDI SET_PARAM storage/
  one-shot chip-erase flag and 12 V activation flag/arming, HV pulse-width parameter, active
  gating, malformed requests and CRC rejection with unset geometry/no pin
  activity.
  `test_updi_enter.cpp` covers open-drain 8E2 ENTER/LEAVE timing, initial
  BREAK and double-BREAK fallback (including framing-error recovery), SIB
  read/version detection, NVMProg key/reset flow, no VCC drive/pin safety,
  TIMEOUT/key failure paths, locked -> `XPRG_ERR_LOCKED`, chip-erase-key
  unlock and blocked/invalid key failures. `test_updi_mem.cpp` covers DATA
  reads/writes (16/24-bit bounds), SIB slices, flash/EEPROM/userrow/fuse/lock
  writes, page-size/mem-type validation, ACK/data parity/stop/drop errors,
  busy polling/status error/timeout, and >256-byte flash pages chunked in
  256-byte `WRITE_MEM` transfers (clear only on first chunk, commit only on
  last). `test_updi_erase.cpp` covers the NVMCTRL v0/v2/v3/v4/v5/v6 command
  matrix for flash/EEPROM/userrow/fuse, all supported erase types,
  unset-geometry APP/BOOT and CONFIG/unknown rejection, invalid page sizes,
  busy/status errors and CRC geometry-unset failure. `test_updi_geometry_crc.cpp`
  (8 tests per frontend) covers the six UPDI section geometry parameters
  (`0x18..0x1D` defaults/exact length 7/storage/no partial mutation), CRC
  geometry validation (inactive session, unset/zero/overflow/wrapping/
  out-of-datalink geometry for 16-bit v0 and 24-bit v3, unknown types,
  malformed lengths — all FAILED with no pin activity), CRC-16/CCITT-FALSE
  correctness against an independent implementation with the standard
  `"123456789"` -> `0x29B1` check, known response byte order `{0x00, lo, hi}`,
  short and >256-byte multi-chunk non-page-aligned APP/BOOT/FLASH regions,
  read-only/no-NVM-write checks, CRC busy/status/parity/stop/drop error
  propagation with session staying active, APP/BOOT section erase emulation
  over NVM v0/v2/v3/v4/v5/v6 (exact page counts/address order/isolation of
  neighboring pages and other section, host address ignored, per-version
  command logs), geometry/alignment/page-size/datalink validation with no pin
  activity, CONFIG/unknown erase rejection, stop-on-first-error (status error
  after first page + stuck busy), and 512-byte AVR-Dx page erase. All suites
  run on shield and bare through the frontend-agnostic XPROG pin helpers;
  `fake_updi_target.h` asserts VCC is never driven, checks D41/D43 stay
  unused, and records flash page-erase addresses for order assertions.
- **JTAG (`test_jtag_tap_classic.cpp`, `test_jtag_chain.cpp`,
  `test_jtag_xmega.cpp`, both frontends):** capability/SETMODE/vendor
  SET_PARAM validation including `JTAG_CHAIN_LEN`/`JTAG_CHAIN_POS` range and
  pos<len invariant, `JTAG_PAGE_MODE` 1/2 and `JTAG_HALF_US` 1..50 with exact
  body lengths and no-activity rejection; direct TAP reset/IDCODE/default-IR/
  IR scan/BYPASS delay/DR scan checks and recorded HAL delay values for 1/2/
  5/7/50 µs half-periods on classic and XMEGA paths; classic AVR ENTER
  (AVR_RESET/PROG_ENABLE 0xA370)/LEAVE, bad-IDCODE failure, chip erase,
  flash page load/write/read/verify in mode 1 (256-byte page, partial slice,
  non-default 64-byte page) and mode 2 FDBR (one 8-bit scan per byte, low/high
  Update-DR alternation, 13 TCK cycles between Update-DRs, immediate
  Capture-DR reads, odd start offsets/unaligned lengths scanning from page
  base, 0xFF padding of short pages, non-default 64-byte page, busy-forever
  timeout), EEPROM page split/write/read, fuse low/high/ext write/read, lock
  write/read, signature/OSCCAL reads and read-only rejection, bounded
  busy-forever timeout, malformed/range/write-mode gating with no pin
  activity, GET_IDCODE, pin/VCC safety; multi-device `FakeJtagChain` tests
  for N=2 and N=3 at every target position verify 32*N reset IDCODE
  extraction at 32*pos (other devices' non-Atmel IDs ignored and not
  rejected), 4*N IR scans placing target instruction at 4*pos and BYPASS=0xF
  elsewhere, W+(N-1) DR scans with target input/output at offset pos for
  16-bit PROG_ENABLE, 1-bit AVR_RESET and 15-bit PROG_COMMANDS/fuse reads,
  target-vs-filler IDCODE validation, classic mode-1 streaming only with the
  target first-in-chain (`pos == N-1`; other positions rejected before pin
  activity) and mode-2 FDBR flash/fuse access through chains, and XMEGA
  9-bit PDICOM frames
  (ENTER/write/read/CRC, full app page on N=3) through chains with filler
  BYPASS devices receiving no PDICOM frames; XMEGA JTAG ENTER/LEAVE, IDCODE,
  PDICOM frame/parity/BREAK count, custom `NVMBASE`/`EEPPAGESIZE`, chip and
  page erase, flash/EEPROM/usersig/fuse/lock write+read, CRC byte order,
  malformed/gating with no frames, DELAY retries, excessive DELAY timeout,
  dropped/EMPTY response failure, rejected-key NVMEN timeout and pin/VCC
  safety; dedicated JTAG pin-map/safety contract test asserts shield ZIF
  5/6/7/8/40 and bare D4-D7 pin mappings, input release and VCC never driven.
- **Classic AVR JTAG boundary scan and OCD (`test_jtag_boundary.cpp`,
  `test_jtag_ocd.cpp`, both frontends, bit-level `fake_jtag_ocd_target.h`):**
  boundary scan covers IDCODE/BYPASS/SAMPLE-PRELOAD/EXTEST/AVR_RESET, built-in
  table BSR resolution for all tabulated parts (e.g. ATmega128 205-bit,
  ATmega16 141-bit, ATmega16U4 89-bit, ATmega324PB 59-bit, ATmega406 clean
  no-BSDL failure), host-supplied IR/BSR lengths/opcodes/USERCODE overrides,
  raw IR and DR scans, multi-device chain positions,
  SET_PARAM validation, malformed/no-activity rejection, non-Atmel/mismatched
  IDCODE pin release and idempotent LEAVE. OCD is covered across all four
  revision profiles (rev1 experimental/no-BREAK + extended SPMCSR; rev2
  hardware-validated profile with exact RTI cycles, PC bias, step BCR,
  direct flash reads and EERE latency; rev3 OpenMUPP 32-bit IR 0x0A,
  PC-11/WDR/EIND/EIJMP writeback, word-0 alias, 0xC000 idle/0xA000 step BCR,
  reset-break 0xC298/BREAK stop and 16-bit-field limits; rev4 38-bit IR
  0x0A, regs 4..7 high bytes, 22-bit PC wrap, full 22-bit flash reads without
  aliasing, OpenMUPP reset clearing regs 6/7), plus enter/status/PC read/
  write, JTAG_REGS and DATA space context preservation (incl. EIND rev3/4),
  one-word EXEC_INSTR, STEP/HALT/CONTINUE/WAIT_STOP/RUN_TO/RESET, four
  comparators as program and data breakpoints incl. read/write/access,
  one-shot reg0 and PDMSB/PDSB range-mask mutual exclusion, change-of-flow/
  step/software-BREAK causes, raw OCD register access (strict 21-bit
  two-scan reads/writes), flash page write/read (full, partial RMW),
  EEPROM EECR access with EEPM modes 0/1/2, page grouping, EEPE busy ready
  polling and poll timeout (stuck-busy returns `XPRG_ERR_TIMEOUT`, timeout 0
  skips polling), unknown-IDCODE requiring explicit revision override,
  clean LEAVE/resume, combined boundary→OCD sequential use, variant/IDCODE/
  malformed gating and debug memory validation; the strict fake records
  wrong scan widths/layouts/5-bit latches as protocol errors (tests assert
  zero).
  `tools/avr_jtag_gdbstub.py --self-test` plus `test_avr_jtag_gdbstub.py`
  cover GDB packets, four hardware slots, watchpoints, software BREAK
  step-over, PC/SP/SREG, reset/detach/Ctrl-C and XPROG framing.
- **debugWIRE (`test_debugwire_enter.cpp`, `test_debugwire_mem.cpp`,
  `test_debugwire_over64k.cpp`, `test_debugwire_partial_page.cpp`,
  `test_debugwire_debug.cpp`, `test_debugwire_eeprom.cpp`, both frontends):** `test_debugwire_enter.cpp` covers `hasDebugWire` and pin
  maps (shield IDC06 RESET J9 pin 5 = logical 44/PB4 via 4053, bare dedicated D2/PE4 logical 39 and
  safe release), `XPRG_MODE_DEBUGWIRE=4` acceptance/JTAG/unknown rejection,
  the debugWIRE `SET_PARAM` registers and delay parameters (storage, lengths,
  illegal I/O addresses/delays, no mutation/no pin activity, full 16-bit SPM
  PC 0x8000/0xFFFF/0x0000 accepted), ENTER auto-baud BREAK/0x55 at
  8/16/128 µs bit times, open-drain never-drive-high and VCC-never-driven
  checks, LEAVE `0x06` disable plus two-stage DWEN power-cycle behavior,
  idempotent pin-silent LEAVE, pre-ENTER data gating/malformed validation,
  never-respond timeout, wrong-sync failure, held-low collision, stop-bit
  framing failure and dropped-response timeout. `test_debugwire_mem.cpp`
  covers signature/ID `0xF3` slicing and bit corruption, CPU register
  r0–r31 read/write via `C2 05`/`C2 01`, SRAM read/write via `C2 00`/`C2 04`,
  flash page erase/program/readback via SPM/LPM/DWDR (APPL and BOOT types,
  page-size/cross-page/range validation), EEPROM byte read/write with
  EEAR/EECR/EEDR and EEMPE/EEPE handshake, unsupported fuse/lock/usersig/
  erase/CRC paths with no pin activity, and parameter-clear rejection.
  `test_debugwire_over64k.cpp` covers `DW_RAMPZ_ADDR` 0x14 defaults,
  exact-length/range validation (0 clears; 1..0x3F accepted; >0x3F
  `ILLEGAL_PARAM`), rejection of >64 KiB flash without RAMPZ before pin
  activity, ELPM/read at high addresses and across 0x10000/0x20000 boundaries
  with RAMPZ reloads, low-64 KiB LPM fast path, 24-bit address bounds
  (0xFFFFFF accepted, 0x1000000/overflow rejected), 16-bit DATA/EEPROM
  bounds, RAMPZ-aware SPM page erase/program at high pages, boundary and top
  pages, low-page RAMPZ=0 reload, and full 16-bit SPM PC (`0xFFFF`) on D0.
  `test_debugwire_partial_page.cpp` covers partial/unaligned flash page
  writes via read-modify-write at even/odd offsets and lengths across
  beginning/middle/end of page, neighbor preservation, full-page RMW read
  counts (16 LPM instructions), full aligned page fast path skipping
  readback, `DW_SPM_DELAY_MS=0` partial write with no delay calls, cross-page/
  len>pageSize/len=0 rejection with no activity, power-of-two `FLPAGESIZE`
  2..256 validation (0/1/3/6/258 rejected; 2-byte full and 32-byte partial
  accepted), missing/invalid DW_* config rejection before activity, >64 KiB
  partial pages with ELPM/SPM, low boundary page LPM and RAMPZ=0 isolation,
  and readback failure aborting before erase/program. `test_debugwire_debug.cpp`
  covers the full debugger/OCD extension v1: GET_STATUS/READ_PC/WRITE_PC
  (F0 PC+1 correction, D0 write, dirty-PC restore via D0), STEP/RESET,
  offline D2+0x23 EXEC_INSTR (NOP/RJMP advance PC; BREAK/two-word rejected),
  software BREAK detection/step-over via flash restore/re-step/reinsert,
  hardware comparator SET/GET_HWBP + CONTINUE/RUN_TO cause HWBP, WAIT_STOP
  running timeout/stopped, HALT (running/stopped idempotent), LEAVE while
  running, running-state gating of memory/PC/step/commands, malformed-length
  vs illegal-flag/wait validation with no pin activity, and register/SREG/SP/
  SRAM access with architectural PC preservation. `test_debugwire_eeprom.cpp`
  covers EEPROM_PAGE_SIZE 0x17 / EEPROM_MODE 0x1F / EEPROM_READY_TIMEOUT_MS
  0xE7 defaults/exact lengths/ranges/no-activity, EEPM 00 atomic / 01
  erase-only / 10 write-only behavior, page grouping for full/partial/
  unaligned/cross-page requests and byte fallback, EECR.EEPE busy polling
  (immediate/3400 us/6000 us with 2 ms interval), bounded timeout +
  recovery, timeout=0 delay-only legacy mode and zero-delay fast path.
  `tools/test_avr_dw_gdbstub.py` covers the GDB RSP stub and XprogDwSession
  framing against a fake target/pseudo firmware: packet framing/checksum and
  ctrl-C, g/G 39-byte register layout + PC byte address, SREG/SP data
  addresses, m/M flash/data and CPU context preservation, page-splitting
  flash writes, Z0/Z1 breakpoints, run/breakpoint hit/step-over/remove,
  two-word step-over remove/step/reinsert, interrupt/HALT, reset, detach and
  CLI safety (`--self-test`, `--allow-debug`).
- Package/signature profiles: TPI adapter profile index 11 for ATtiny
  4/5/9/10/20/40; ATtiny102/104 profiles 8/9; bare fixture index 10; bare
  HVSP direct-header wiring presets 12 (default 8-pin positions) / 13 (14-pin
  positions, compile flag `-DATMEGAPROG_BARE_HVSP_PACKAGE=13`), and the
  target-independent bare fixed-signal HVPP fixture profile 10.
- Adapter safety/wiring: [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md)
  (shield) and
  [`hardware/bare_all_protocols_wiring.md`](hardware/bare_all_protocols_wiring.md)
  (bare circuits/level shifting).

### Frontends / pin maps / compile isolation

- `test_frontend_bare.cpp`, `test_frontend_shield.cpp`,
  `test_package_db.cpp`: shield Rev2 IDC06/KEY_OK/debugWIRE pin map and
  package-0 PF0/VTG input release, logical pin maps (including bare extended
  21-23/24-27/31-38, JTAG 41-44 to PG0/PL7..PL0/PB0..PB3/PK0-1/PG5/PE3/
  PH3/PH4, and clock-out 47 to PB7), D39/D40 reset/HV
  dead-time trace, 4053 `HV_apply` truth table, VCC/HV/fault hooks,
  programmable clock-out (`frontendClockOutSet` start/update/raw-mask/stop on
  D13/PB7 HAL_PORTB 0x80, shield manual `xtalSetup` 47 vs Timer2-fallback pin 9,
  bare mapping and init/disconnect preservation), package offsets, SHIELD/BARE
  pin register state including SDO input/HVSP setup, bare profiles 12/13
  rows/modes, init/disconnect extended pin safe states.
  `CMD_OSCCAL` coverage checks the fake HAL calibration start/stop port/mask;
  AVR builds use Timer4 for that clock and Timer1 OC1C for clock-out.
- `test_config_baud.cpp` (both frontends, plus focused
  `host_tests_baud_custom`): verifies the default stock `ATMEGAPROG_BAUDRATE`
  115200, the custom `1000000UL` profile, the `BAUDRATE` alias, the stock/custom
  constant values and `halSerialBegin(BAUDRATE)` propagation; the `#error`
  guard rejects 2 Mbaud and any other unsupported rate. PlatformIO env names
  are `shield_stock`, `shield_custom`, `bare_mega2560_stock` and
  `bare_mega2560_custom`; all keep `upload_speed = 115200`; custom envs use
  `monitor_speed = 1000000` with `monitor_dtr = 0`/`monitor_rts = 0`.
- Size/symbol gate (`tools/check_size.py`): all four PlatformIO envs build
  offline; bare ELF forbidden symbols exclude only truly absent UI/U8g2/
  Wire/signature-table/Timer2 symbols (all protocol engines including UPDI
  and debugWIRE are linked on bare, and clock-out uses Timer1 OC1C with no
  Timer2 fallback) while retaining `packageTable`/`HVxPpinsTable`; shield
  retains UI/signature/Timer2 symbols (Timer2 ISR remains the arbitrary-ZIF-pin
  fallback); flash/RAM baselines are updated explicitly per branch in
  `BASELINE_HISTORY` for all four env keys. Current sizes after the generic
  revision-aware JTAG OCD implementation: `shield_stock` 116,028 B flash /
  2,606 B RAM (limit 121,829 / 2,736), `shield_custom` 115,964 B / 2,798 B
  (121,762 / 2,937), `bare_mega2560_stock` 96,316 B / 1,341 B
  (101,131 / 1,408), `bare_mega2560_custom` 96,306 B / 1,533 B
  (101,121 / 1,609).

### Built-in per-device tables (`test_prog_device_db.cpp`, `test_prog_device_auto.cpp`, tools)

- `test_prog_device_db.cpp` (10 tests, both frontends): table counts (38
  XMEGA / 131 UPDI / 54 debugWIRE / 55 classic JTAG) and names; unique
  signatures and unique JTAG part numbers; page sizes are powers of two and
  within ranges; APP+BOOT=FLASH, extended SPMCSR, >64K-word and no-BSDL
  invariants; known reference rows (ATxmega128A1, ATtiny202, ATmega4809,
  AVR128DA48, ATmega328P, ATtiny13, ATmega128/16U4/324PB/406/2560/1280);
  direct `progDbApply*` host-override precedence including classic JTAG
  page/BSDL/OCD overrides.
- `test_prog_device_auto.cpp` (20 tests, both frontends): PDI ENTER signature
  read at `0x01000090`, default ATxmega128A1 selection + zero `SET_PARAM` +
  `XPRG_CMD_GET_DEVICE`, ATxmega16E5 flash/EEPROM/erase/CRC operations,
  host overrides winning, unknown signature fallback; JTAG all 16
  JTAG-flagged rows via IDCODE part bits 27:12 (revision ignored), operations
  incl. flash/EEPROM/erase/CRC, overrides and unknown Atmel IDCODE fallback; UPDI
  family representatives (tinyAVR 0/1/2, megaAVR 0, DA/DD/DU/EA/EB/LA/SD) +
  fake-side resolution of all 131 rows (signature at `sigBase` + SIB NVM
  version), ATtiny202 flash/EEPROM/APP+BOOT CRC/section erase with auto
  geometry, host overrides + SIB-version mismatch fallback, unknown signature
  fallback; debugWIRE all 54 rows identity, ATmega328P flash/EEPROM without
  `SET_PARAM`, ATtiny13 EEARH-absent EEPROM, ATtiny2313 vs ATtiny2313A DWDR
  `0x1F`/`0x27` probe, host overrides/unknown fallback; classic AVR JTAG
  all-entry OCD+boundary-scan zero-`SET_PARAM` auto-config (BSR/IR/opcodes for
  the rows that carry them; GET_DEVICE kind 4; ATmega406 no-BSR clean
  failure), representative OCD
  flash/EEPROM/extended-SPMCSR/debug ops incl. ATmega2560 clean write failure,
  host overrides and unknown Atmel IDCODE fallback, classic programming
  auto-config for mode 1 virtual page registers and mode 2 FDBR.
- `tools/check_device_tables.py` / `tools/gen_device_tables.py --check`
  (offline: both default to the vendored gzipped avrdude source snapshot in
  `tools/avrdude_snapshot/`; `AVRDUDE_SRC`/`--avrdude-src` optionally point at
  a full avrdude checkout to refresh/verify against upstream):
  checked-in `src/targets/prog_device_db.cpp` equals generator output from
  avrdude `avrdude.conf.in`/`avrintel.c`/`pickit5_lut_dw.c`/`tools/classic_jtag_bsdl.json`;
  coverage equals every avrdude.conf part per engine (38 XMEGA rows/50 parts,
  131 UPDI rows/140 parts, 54 debugWIRE rows/87 parts, 55 classic JTAG
  rows/81 parts; 15 recorded ambiguity notes); classic JTAG checks also verify
  manifest/source equality, unique IDCODE part numbers, ranges, opcodes,
  extended SPMCSR and >64K-word/no-BSDL invariants;
  `tools/test_device_tables.py` (7 tests, including classic JTAG `ocdrev`
distribution/validation) unit-tests the checker/parser,
  snapshot manifest/hashes and offline fallback.

## Fake target models

Host models observe the same frontend/HAL pin operations the firmware emits
and maintain virtual-time state / deterministic traces. All fake targets use
`frontendLogicalPin`/`frontendPinPort`/`frontendPinMask` so they work on both
frontends:

- `test/host/fake_tpi_target.h`: bit-level TPI target on shield adapter pins
  or bare D41/D42/D43 (12-bit frames, parity/stop checks, registers,
  NVM/poll model).
- `test/host/fake_xmega_target.h`: bit-level XMEGA PDI target (enable timing,
  frame/guard bits, PDI registers/instructions, NVM registers/memory/page
  buffers, busy/error injection); handles CLK/DATA on separate ports (bare
  PG0/PL7) as well as shared shield port; default signature ATxmega128A1
  `1E 97 4C`, configurable signature/`applyDevice(ProgXmegaDevice)`, 512-byte
  page buffer, configurable NVM base/EEPROM page/flash page, `readNvmCmdCount()`
  for the ENTER signature read (READNVM `0x43` excluded from `nvmCmdLog()` to
  preserve legacy command-log counts).
- `test/host/fake_hvsp_target.h`: bit-level HVSP target for shield package 4
  or bare wiring presets 12/13 (11-clock + ATtiny15 16-pulse transfer decode,
  SDO response timing, memory/page buffers, busy read-observer polling).
- Byte-level USART TPI responder in `test_tpi_usart.cpp`: observes the shared
  `halPdiUsartSendByte` frames and returns TPI TPIIR/TPISR/NVMCSR/SLD_PI
  responses through `halPdiUsartRecvByte` to exercise the TPI fast path.
- Byte-level USART PDI responder in `test_pdi_usart.cpp`: observes
  `halPdiUsartSendByte` frames and returns PDI responses through
  `halPdiUsartRecvByte` (registers/KEY/STS/LDS/ST pointer/LD indirect/
  REPEAT/ST indirect) to exercise the hardware-USART PDI fast path.
- `test/host/fake_jtag_tap.h` / `fake_xmega_jtag_target.h`: bit-level IEEE
  1149.1 TAP model (16-state TAP, 4-bit IR true shift register, TCK rising
  sampling, TDO driven on falling edges) plus `FakeJtagChain` (series devices
  in TDO-to-TDI order with per-device TDI/TDO routing and stream/bypass
  window handling), classic AVR target (IDCODE, PROG_ENABLE 0xA370, 15-bit
  PROG_COMMANDS instructions/polling, virtual page load/read, FDBR 8-bit
  page register with Update-DR/Capture-DR alternation, PC tracking, minimum
  Update-DR cycle-gap observation, EEPROM/fuse/lock/signature/OSCCAL, busy
  injection) and XMEGA JTAG target (IDCODE=3, PDICOM=7, 9-bit even-parity
  frames, BREAK/DELAY/EMPTY, PDI controller instructions, NVM controller/
  memory/page buffers, busy/delay/drop/key rejection injection; usable as a
  chain member with BYPASS; `applyDevice(ProgXmegaDevice)`, configurable
  IDCODE/signature/NVM base/page sizes for the auto-identity tests).
- `test/host/fake_jtag_ocd_target.h`: strict revision-parameterized
  (OCD rev 1..4, `setOcdRevision`/`applyDevice` selects `d.ocdRev`) bit-level
  classic AVR JTAG model for boundary scan and OCD (derived from
  `FakeJtagTap`/chain): configurable EXTEST/SAMPLE_PRELOAD boundary register
  length, IDCODE/BYPASS/USERCODE/AVR_RESET, OCD IR instructions 0x08..0x0C
  with rev-specific 0x0A DR width/layout (16-bit rev1/2 + 32-bit
  `0xFFFF0000` PC / flash pipeline, 32-bit rev3, 38-bit rev4), RTI execution
  timing (rev1/2 exact per-opcode cycle counts + extra-RTI PC drift; rev3/4
  one instruction per RTI TCK and +2 PC-field drift), nonzero-field
  flash-read pipeline with word-0 wrap, strict 21-bit two-scan register
  access (register echo, OCDR pending/reg-D bit4, rev4 regs 4..7, no 5-bit
  latch), register map (PSB0/PSB1/PDMSB/PDSB/BCR/BSR/OCDR/Control dynamic),
  compact AVR CPU interpreter (LDI/MOV/OUT/IN/LD/ST/SPM/ADIW/JMP/RJMP/IJMP/
  EIJMP/NOP/BREAK + 2-word LDS/STS; rev3 LPM reads own opcode, rev1 BREAK
  does not stop), configurable flash (22-bit word addressing on rev4, boot
  page SPM start)/SRAM/EEPROM/SPM page buffer (PGERS/RWWSRE/RWW semantics),
  configurable extended-data SPMCSR address, EEPROM EEMPE/EEPE/EERE with
  4-cycle EERE latency, EEPM modes 0/1/2 and busy-read/stuck-busy modeling,
  four comparators (one-shot reg0, rev4 high-byte compare, strict
  masked-match) and protocolErrors()/lastRunBcr()/eereCompletions()
  observations, usable in `FakeJtagChain`; `applyDevice(ProgJtagDevice)`
  configures IDCODE, revision, flash/EEPROM sizes, I/O map, extended SPMCSR,
  boot SPM PC, boundary length and IR width from a generated classic JTAG
  table row for all-entry auto-config tests.
- `test/host/fake_jtag_tap.h` also supports optional variable IR width
  (`setIrBits`) for host-supplied IR-length boundary-scan tests and classic
  target FDBR/page-size setters for auto-config tests; default stays 4 bits.
- `test/host/fake_updi_target.h`: virtual-time bit-level UPDI target on
  XPROG DATA (shield pin 3 / bare D42) using pin/time/read observers: open-drain
  8E2 host frame decode, BREAK/double-BREAK detection, target response bit
  stream, SYNCH/ACK, SIB/version, key/reset/ASI state, UPDI instructions and
  repeat/RSD streams, NVMCTRL v0/v2/v3/v4/v5/v6 registers/page buffers/memory,
  locked/unlock keys, busy/error/parity/stop/drop/ACK-error injection,
  configurable bit time (`setBitUs`), VCC never-driven observation, flash
  page-erase address log and status-error-after-N-page-erases injection;
  `applyDevice(ProgUpdiDevice)` sets SIB version, signature at `sigBase`,
  NVM base/page sizes/geometry, plus setters for overrides/mismatch tests
  (`setSibVersion`, `setNvmBase`, `setFlashPageSize`, `setEepromPageSize`).
- `test/host/fake_debugwire_target.h`: virtual-time bit-level classic-AVR
  debugWIRE target on shield IDC06 RESET J9 pin 5 (logical 44/PB4 via 4053) / bare D2/PE4 logical 39:
  open-drain line model (target only sinks low/releases high via host HAL
  external input), configurable target clock/128 bit time, BREAK/0x55 sync,
  0x06 disable and two-stage DWEN/power-cycle/RESET/ISP state, 0xF3 signature,
  D0/D1/D2 and 0x23/0x33 single-step execution, 0x07 reset/BREAK+0x55,
  0x30 GO/0x31 step with execution context 0x60/0x61/0x40/0x41 and one D1
  hardware comparator, F0 PC+1 afterStop and F1 hardware-BP reads, offline
  NOP/RJMP instruction execution, C2 register/SRAM modes, CPU r0–r31,
  SRAM/flash/EEPROM maps with page buffer/SPM erase+write+readback at 24-bit
  RAMPZ:Z addresses, optional configurable RAMPZ I/O register
  (`setRampzAddr`), DWDR IN/OUT byte exchange, LPM/ELPM/ADIW/SPM/EEPROM
  register instruction model (RAMPZ/ELPM/SPM counters and last SPM address
  observations), EEPROM EECR busy/EEPM 00/01/10 model (`setEepromBusyUs`,
  `setEepromStuckBusy`) and wrong-sync/never-respond/held-low collision/stop/
  bit corruption/drop injection plus host-drive-high and VCC-never-driven
  violation flags; `applyDevice(ProgDebugWireDevice)` for all-row table
  identity, configurable signature/I/O addresses (DWDR probe/EEARH-absent
  tests), default `1E 95 0F` signature.
- HVPP and ISP tests use `host_hal` virtual ports/pin events with scripted
  external drives (`driveExternal`, `queuePinReads`) and fake SPI responses;
  full signal-level HVPP/ISP model details and event trace conventions are in
  [`fake-target-spec.md`](fake-target-spec.md), updated for the resolved
  ATmega64A fuse mapping.

## Golden vectors

- Source/vendored file: `test/py/golden_vectors.json` (from
  `analysis/test-assets`, 82 vectors). Each vector records request/response
  wire bytes, spec (`baseline`/`hardened`), `expect`, notes and
  `target_frontend`.
- `test_golden_vectors.py` validates schema, decode/re-encode identity for
  every valid request/response frame, replays deterministic hardened response
  vectors against `sim_main_bare` (with a valid HVPP session so PP handler
  paths are exercised), and asserts the two documented final-firmware
  exceptions (`PARSE-ZERO-HARDENED` immediate `[00 C9]`;
  `GEN-XPROG-SETMODE-HARDENED` bare now accepts TPI SETMODE with
  `STATUS_CMD_OK`). Baseline vectors are reported and re-encode checked, not
  replayed against hardened firmware.

## Out-of-scope / intentionally not tested here

- The USB-serial 16U2 link itself (stock 115200 and custom 1,000,000 baud
  full-duplex bridge) and the Mega 2560 bootloader upload path are not
  exercised by host tests: `SerialTransport` DTR/RTS/baud behavior and its
  fixed-at-open timeout (no timeout/port reconfiguration during receive) are
  tested with a fake `serial` module, baud-profile selection with the host fake HAL,
  and the PlatformIO env config/sizes by the build gate. One bare Mega 2560 R3
  with the installed custom 1 Mbaud bridge (prior, COM13) has been
  bench-validated for the fixed 1 Mbaud STK500v2 link (`serial_smoke.py --port
  COM13 --baud 1000000`, DTR/RTS deasserted, 3/3 runs, 8/8 checks each) and the
  115200 bootloader upload path (`bare_mega2560_custom`, two uploads, m2560
  signature `0x1e9801`, 89,628 bytes written + read-back verified, fuses
  read-only `E:FD H:D8 L:FF`, no fuse/EEPROM writes); `bare_mega2560_custom`
  config verified `monitor_speed=1000000`, `monitor_dtr=0`, `monitor_rts=0`,
  `upload_speed=115200`. After restoring stock 16U2 firmware (COM7, candidate
  `33df757`), `bare_mega2560_stock` uploaded twice (m2560 signature `0x1e9801`,
  89,624 bytes written + read-back verified, fuses read-only `E:FD H:D8 L:FF`)
  and unmodified `serial_smoke.py --port COM7 --baud 115200` passed 4/4 runs,
  8/8 checks each, after the fixed-at-open timeout host transport fix (the
  custom 1 Mbaud smoke rerun after the fix is pending when the custom bridge is
  restored). Shield hardware/bench, a second board and all target-chip/protocol
  validation remain pending; 2 Mbaud is unsupported and rejected at compile time.
- JTAG, UPDI and debugWIRE are implemented and host-tested only; real-chip
  hardware validation, level-shifter behavior and fuse-disabled UPDI recovery
  need manual bench work / external HV equipment (native UPDI NVMCTRL has no
  CRC or section-erase command, so the firmware emulates them over real UPDI
  reads/page erases using table-populated geometry (host-supplied for unknown
  parts/overrides); `CONFIG` erase remains
  unsupported because UPDI has no CONFIG section; 12 V HV-UPDI activation is
  firmware-supported via one-shot flag/pulse width and requires the external
  HV pulse/protection circuit and target POR release). Classic AVR JTAG tests
  cover the ATmega128-style virtual page register protocol (`JTAG_PAGE_MODE=1`)
  and the ATmega16U4/32U4/AT90USB-class 8-bit Flash Data Byte Register
  protocol (`JTAG_PAGE_MODE=2`), multi-device scan chains, runtime
  `JTAG_HALF_US` timing, the generated 55-signature/81-part classic JTAG table
  (54 rows / 80 parts carry BSR/IR/opcodes; ATmega406 stores no BSR; all-entry
  zero-`SET_PARAM` OCD+boundary-scan auto-config, extended-data
  SPMCSR 0x68 on ATmega64/128, FDBR vs virtual page mode selection, host
  overrides and unknown IDCODE fallback), full IEEE 1149.1 boundary scan
  (`BS_*` 0x30–0x34, raw scans, chain positions) and the classic AVR JTAG OCD
  debugger (`OCD_*` 0x40–0x4F, revision profiles 1..4 resolved from the
  table/override before wire ops; only rev2 hardware-validated, rev1
  experimental/no-BREAK, rev3/4 OpenMUPP host-model sequences, four
  comparators/range mask/flow/step/BREAK causes, CPU/SRAM/flash/EEPROM debug
  memory incl. full 22-bit rev4 flash reads, PC/step/reset/run-to, clean
  leave) plus the JTAG GDB stub tests; genuine limits (OCDEN fuse + lock bits
  clear, vendor XPROG PC/status/SPM_PC API 16-bit so >64K-word parts like
  ATmega2560 tabulate `JTAG_SPM_PC=0` and OCD flash writes fail cleanly while
  rev4 flash reads work over 22-bit word addresses, rev3 16-bit field rejects
  >0xFFFF words and 128 KiB word 0 (OpenMUPP #105), OpenMUPP #123 last-word
  PC wrap, rev1/3/4 lack firmware hardware validation, PDMSB/PDSB range-mask
  exclusion, byte-wise EEPROM, USERCODE/cell-to-pin mapping host-supplied,
  and ATmega406 storing no BSR and needing a host BSR length, fuses/lock
  unavailable during debug) are documented in `docs/protocol-reference.md`
  and `docs/hardware/jtag_adapter.md`.
  debugWIRE tests cover the open-drain 8N1
  PHY/auto-baud, ENTER/LEAVE, signature/ID, registers, SRAM, flash page
  programming (including >64 KiB RAMPZ/ELPM+SPM and partial-page
  read-modify-write), EEPROM modes/ready/page polling, and the full debugger/
  OCD extension (halt/run/step/reset/PC/HWBP/BREAK/EXEC_INSTR/WAIT_STOP) with a
  bit-level fake target and the GDB RSP stub helper. debugWIRE's protocol has
  no erase or direct fuse/lockbit/user-signature programming commands (protocol
  fact), classic debugWIRE has one hardware comparator shared with
  run-to-cursor and single-step and no multi-comparator hardware breakpoint
  set (exposed via `DW_SET_HWBP`/`GET_HWBP`/`RUN_TO`/`CONTINUE` and one GDB
  `Z1` slot; software BREAK breakpoints in flash), and classic AVR CPU
  EEPROM has no page-buffer hardware over debugWIRE (parallel/SPI/JTAG
  programming interfaces only).
- XMEGA PDI and TPI hardware-USART fast paths are implemented
  (`XPRG_PARAM_PDI_USART=1`, USART3 default 2 MHz, runtime baud 50..8000 kHz
  via `XPRG_PARAM_PDI_USART_BAUD_KHZ=0xE2`; 8 MHz = F_CPU/2 is the
  ATmega2560 synchronous-master ceiling at 16 MHz; TPI: `TPI_USART` 0xE5,
  `TPI_USART_BAUD_KHZ` 0xE6, 50..2000 kHz default 1 MHz, 2 MHz TPI target
  limit). Their real-chip timing/level-shifter behavior remains part of
  manual hardware bring-up, like the bit-bang paths. 12 V HV-UPDI pulse timing, the
external R_HV/R_DATA/clamp/pull-up adapter and 3.3 V TXS0108E-style level
shifting are host-tested only and remain bench-validation items.
- Real hardware electrical timing, HV current limits, XMEGA/UPDI/JTAG/debugWIRE
  level-shifter behavior and avrdude/Python end-to-end programming are manual
  hardware checklist items, not host tests. Stock avrdude 8.3 cannot use XPROG
  over the serial STK500_2 identity (TPI/PDI/UPDI/JTAG/debugWIRE); generic
  STK600-over-serial support is proposed in avrdudes/avrdude PR #2260
  (pending, not merged); the
  documented read-only PDI path is `tools/xprog_pdi_smoke.py --allow-pdi-read`.
  UPDI/JTAG hardware validation requires a custom/generic STK500v2/XPROG
  client and is pending; debugWIRE has the full GDB RSP stub helper
  `tools/avr_dw_gdbstub.py` (`--self-test` offline, `--port/--tcp/--allow-debug`
  hardware).
