# Test plan and verification status (implemented state)

This is the condensed, current test plan for the fork. All code-level
branches are implemented (parser/general hardening, HVPP, ISP, HVSP,
XPROG/TPI, PDI-XMEGA, frontends, size gate). Hardware bring-up is still
pending; see [`hardware/bringup_checklist.md`](hardware/bringup_checklist.md).

Companion references: [`architecture.md`](architecture.md),
[`fake-target-spec.md`](fake-target-spec.md),
[`hardware/xprog_adapter.md`](hardware/xprog_adapter.md),
[`hardware/bare_reset_driver.md`](hardware/bare_reset_driver.md), and the
host harness documentation in [`../test/README.md`](../test/README.md).

## Test layers

| Layer | What it exercises | Location |
|---|---|---|
| **PY** | STK500v2 codec/client, golden vector schema/re-encode and hardened replay against the bare simulator, shared protocol helpers | `test/py/` |
| **UNIT** | Portable firmware core compiled with host `g++ -std=c++11` against a fake HAL and fake UI; virtual time and pin/port event traces | `test/host/` |
| **SIM** | `sim_main_{bare,shield}` driven over stdin/stdout pipes by `stk500v2.py` | `test/py/test_sim_integration.py` |
| **TOOLS** | Safe serial smoke logic against an in-memory pseudo firmware (no hardware) | `tools/test_serial_smoke.py` |
| **SIZE** | PlatformIO AVR builds, `avr-size` budgets and `avr-nm` symbol isolation | `tools/check_size.py` |
| **HW** | Scope/rig/avrdude validation on spare hardware (manual; not yet run) | `docs/hardware/bringup_checklist.md`, `tools/` |

Everything in PY/UNIT/SIM/TOOLS/SIZE is deterministic and offline. Unit
timing assertions use the fake HAL virtual clock, never wall clock.

## How to run

```powershell
# One-command full wrapper (builds host + both firmware envs, runs C++,
# Python simulator/golden tests, tools tests and the size/symbol gate):
.\test\run_host_tests.ps1
.\test\run_host_tests.ps1 -NoBuild      # reuse .pio/build/.../firmware.elf
.\test\run_host_tests.ps1 -SkipSize     # skip PlatformIO/size gate

# Manual steps:
make -C test all
make -C test check                      # host_tests_{bare,shield}
python -m unittest discover -s test/py -p "test_*.py" -v
python -m unittest discover -s tools -p "test_*.py" -v
python tools/check_size.py --build      # pio run -e shield -e bare_atmega64a

# Safe hardware smoke, in-memory self-test, read-only preflight:
python tools/serial_smoke.py --self-test
python tools/serial_smoke.py --list
python tools/serial_smoke.py --port COM5 --baud 115200
powershell -NoProfile -ExecutionPolicy Bypass -File tools/avrdude_preflight.ps1 -Port COM5
powershell -NoProfile -ExecutionPolicy Bypass -File tools/avrdude_preflight.ps1 -Port COM5 -Execute
```

`tools/serial_smoke.py` is strictly read-only protocol smoke: SIGN_ON,
GET_PARAMETER identity/params, SET_PARAMETER (writes back the current
`SCK_DURATION` value), LOAD_ADDRESS 0, and malformed frames (bad checksum,
zero-length body, bad header timeout, unknown command) with parser recovery.
It never sends ISP/HVPP/HVSP/TPI/PDI/XPROG entry, erase, fuse/lock or program
commands. `tools/avrdude_preflight.ps1` prints (or with `-Execute` runs) the
read-only `stk500pp` signature/fuse/lock preflight and warns that it is for a
**spare target only**.

## Current automated results

- **C++ host tests:** bare **117 tests, 0 failed**; shield **183 tests, 0
  failed** (`host_tests_bare`, `host_tests_shield`).
- **Python `test/py`:** **30 tests, 0 failed, 0 skipped**, including the
  golden vector suite.
- **Tools unit tests:** **8 tests, 0 failed** (`tools/test_serial_smoke.py`).
- **Golden vectors:** `test/py/golden_vectors.json` (82 vectors: 67 baseline,
  15 hardened; all valid frames decode/re-encode exactly). Hardened
  deterministic response vectors replay against the bare simulator in an
  active HVPP session; two vectors whose original proposal predates the final
  hardened decision have dedicated final-behavior exceptions:
  `PARSE-ZERO-HARDENED` (final parser replies `[00 C9]` immediately instead of
  dropping) and `GEN-XPROG-SETMODE-HARDENED` (final bare firmware rejects
  0x51 with `0xC0` instead of `0xC9`). Baseline vectors document baseline
  behavior and are schema/re-encode checked, not replayed against hardened
  firmware.
- **Firmware size/symbol gate:** shield **40,410 B flash / 1,880 B RAM**
  (limit 42,430 / 1,916; baseline 40,410 / 1,825); bare **7,322 B flash /
  608 B RAM** (limit 11,776 / 637; baseline flash 11,216 / RAM 607). All
  baseline updates are documented in `BASELINE_HISTORY` in
  `tools/check_size.py`.
- **Hardware:** no rig/scope/avrdude validation has been run yet.

## Coverage map (implemented tests)

### Parser / frame / general

- `test_frame.cpp`, `test_parser.cpp`, `test/py/test_sim_integration.py`:
  checksum formula, sequence echo/wrap, body sizes up to 275, oversized
  rejection/resync, zero-length `[00 C9]` response without dispatch, bad
  checksum `[B0 B0]` response, bad token/header drop, 100 ms inter-byte
  timeout boundary, concatenated/garbage input, seeded fuzz + canaries.
- `test_commands_baseline.cpp`, `test_commands_general.cpp`, session/device/
  package/frontend tests: SIGN_ON, GET/SET_PARAMETER (`SCK_DURATION` 1-byte
  and 2-byte 0xC0, `DISCHARGEDELAY`, unknown -> FAILED, truncated no partial
  writes), LOAD_ADDRESS exact length, SET_CONTROL_STACK exact 33 bytes,
  LoadAddress, status LED vendor param 0x2A, signature lookups, package
  offsets, capability flags and pin mappings.

### HVPP (`test_hvpp_*`)

- `test_hvpp_correctness.cpp`: PP-mode gating, validation before activity,
  pollTimeout 0 no-poll, exact-timeout RDY polling, chip erase, malformed
  bodies.
- `test_hvpp_program_sequences.cpp`: flash/EEPROM sequencing, page cache,
  command/load/page-load/commit traces, fuse/lock mapping and BS restore.
  **Verified ATmega64A fuse mapping:** write Low BS2=0/BS1=0, High 0/1,
  Extended 1/0 (index 3/ext2 rejected); read Low 0/0, Lock 0/1, Extended
  1/0, High 1/1; lock write BS2=0/BS1=0.
- `test_hvpp_control_stack.cpp`: default stack fallback, uploaded stack
  override, 8 ops x 4 byte-select mapping, primitives, stack traces.
- `test_hvpp_timing.cpp`: ENTER/LEAVE timing, VCC power-off/stab delays,
  delta/dead-time, XTAL pulses, RDY wait, read page caching; bare vs shield.
- `test_hvpp_data_bus.cpp`: bare PA0..7 atomic fast path and fallbacks.
- Bare reset driver schematic/BOM/netlist: `docs/hardware/bare_reset_driver.*`;
  host frontend tests assert D39/D40 non-overlap and 2 µs dead time.

### ISP (`test_isp_*`, shield only)

- Validation/gating and bare compile-out rejection (0x10-0x1D -> FAILED, no
  activity); IDC06 hardware SPI vs ZIF40 software SPI; ENTER reset/sync/poll
  behavior; chip erase timed/poll; flash/EEPROM program/read and extended
  address; fuse/lock/signature/OSCCAL; SPI_MULTI; SCK duration mapping and
  software-SPI limp-mode retry/state tests.

### HVSP (`test_hvsp_*`, shield only; bare rejects 0x30-0x3E)

- `test_hvsp_validation.cpp`: all-command bare rejection, HVSP gating, ENTER
  validation/no-package, malformed/truncated/out-of-range validation.
- `test_hvsp_enter_leave.cpp`: VCC powerOffDelay/syncCycles/reset delays,
  fault cleanup, LEAVE safe idle, STK600 aliases 0x3D/0x3E, SDO input setup.
- `test_hvsp_mem.cpp`: chip erase, flash page/word program and page-cache
  read, EEPROM page/byte program/read, fuse/lock/signature/OSCCAL, 272-byte
  read limit, zero-length reads.
- `test_hvsp_poll.cpp`: ready immediate, busy->ready, exact timeout,
  pollTimeout 0 skip/eraseTime delay, per-word/per-byte polls, bit order and
  transfer framing.
- Fake target: `test/host/fake_hvsp_target.h` (11-clock decode, SDO response
  timing, page buffers, busy poll injection).

### XPROG wrapper / TPI / PDI-XMEGA (`test_xprog_wrapper`, `test_tpi_*`,
`test_pdi_*`; shield only, bare rejects 0x50/0x51)

- Shared wrapper: SETMODE PDI/TPI accept, JTAG/other reject; XPROG framing
  `[0x50, subcmd, status, data...]`; unknown/malformed behavior; shared
  SET_PARAM exact lengths/values; bare rejection/compile-out.
- TPI: enable sequence/timing/key/identity failures/NVMEN timeout/LEAVE;
  erase pointer/NVMCMD/poll/config-section; word write/read, limits, malformed,
  PHY parity/stop/timeout (`fake_tpi_target.h`).
- PDI: enable timing/VCC safety/key/NVMEN; PHY errors/LEAVE reset-clear
  retries/tristate/gating; LDS/repeat reads, flash/EEPROM/usersig/fuse/lock
  writes, 256-byte limits; erase types, EEPROM page-size sequence; CRC
  mapping/byte order/errors/stuck-busy timeout; NVMBASE parameter
  (`fake_xmega_target.h`).
- Package/signature profiles: TPI adapter profile index 11 for ATtiny
  4/5/9/10/20/40; ATtiny102/104 profiles 8/9; bare fixture index 10.
- Adapter safety/wiring: [`hardware/xprog_adapter.md`](hardware/xprog_adapter.md).

### Frontends / pin maps / compile isolation

- `test_frontend_bare.cpp`, `test_frontend_shield.cpp`,
  `test_package_db.cpp`: logical pin maps, D39/D40 reset/HV dead-time trace,
  4053 `HV_apply` truth table, VCC/HV/fault hooks, Timer2 clock-out, package
  offsets, SHIELD/BARE pin register state including SDO input/HVSP setup.
- Size/symbol gate (`tools/check_size.py`): both PlatformIO envs build
  offline; bare ELF forbidden symbols exclude UI/U8g2/Wire/signature-table/
  Timer2 and ISP/HVSP/XPROG/TPI/PDI helpers while retaining
  `packageTable`/`HVxPpinsTable`; shield retains UI/signature/Timer2 symbols.

## Fake target models

Host models observe the same frontend/HAL pin operations the firmware emits
and maintain virtual-time state / deterministic traces. Implemented models:

- `test/host/fake_tpi_target.h`: bit-level TPI target on shield adapter pins
  (12-bit frames, parity/stop checks, registers, NVM/poll model).
- `test/host/fake_xmega_target.h`: bit-level XMEGA PDI target (enable timing,
  frame/guard bits, PDI registers/instructions, NVM registers/memory/page
  buffers, busy/error injection).
- `test/host/fake_hvsp_target.h`: bit-level HVSP target for package 4
  (11-clock transfer decode, SDO response timing, memory/page buffers, busy
  read-observer polling).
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
  `GEN-XPROG-SETMODE-HARDENED` bare `0xC0` rejection). Baseline vectors are
  reported and re-encode checked, not replayed against hardened firmware.

## Out-of-scope / intentionally not tested here

- UPDI, JTAG and debugWIRE (not implemented).
- XMEGA PDI hardware-USART fast path (not implemented; software bit-bang only).
- Real hardware electrical timing, HV current limits and avrdude end-to-end
  programming are manual hardware checklist items, not host tests.
