# Host-side tests for ATmegaProg

Offline, hardware-free tests that compile the **same portable core sources**
(`src/programmer`, `src/protocol`, `src/targets`, `src/frontends`) with the
host `g++` against a fake HAL and fake UI, plus a host firmware simulator,
Python protocol integration tests, vendored golden vectors, safe serial-smoke,
read-only XPROG/PDI smoke and debugWIRE/JTAG GDB stub tool tests (no dedicated UPDI smoke helper yet),
and a firmware size/symbol gate.

Current host results: **363** C++ tests in `host_tests_bare`,
**359** in `host_tests_shield`, **3** in the focused
`host_tests_bare_vcc` build (`-DATMEGAPROG_BARE_VCC_SWITCH=1`), and **1** in
the focused `host_tests_baud_custom` build
(`-DATMEGAPROG_BAUDRATE=1000000UL`), all 0 failed;
**31** Python tests in `test/py` (including the golden vector suite and XPROG
SETMODE simulator checks, 0 skipped); **63** tools tests in `tools/`
(8 serial smoke + 11 serial transport DTR/RTS/baud/fixed-at-open-timeout and
per-call receive-timeout + 9 XPROG/PDI smoke +
14 debugWIRE GDB stub/XPROG client + 14 classic AVR JTAG GDB stub/XPROG
client + 7 device-table generator/checker/snapshot suite; no dedicated UPDI
smoke helper yet); all four PlatformIO size/symbol checks pass (stock 16U2
115200 / custom 16U2 1 Mbaud envs: `shield_stock` 116,028 B flash / 2,606 B
RAM; `shield_custom` 115,964 B / 2,798 B; `bare_mega2560_stock` 96,316 B /
1,341 B; `bare_mega2560_custom` 96,306 B / 1,533 B; see current sizes in
`docs/test-plan.md` / `docs/architecture.md`).
The bare frontend enables all protocol engines (ISP/HVPP/HVSP/TPI/PDI/UPDI/
JTAG/debugWIRE/XPROG), so the protocol suites run on both frontends. See
[`../docs/hardware/bringup_checklist.md`](../docs/hardware/bringup_checklist.md).

No source files under `src/` are modified or mocked in place: the AVR-only
pieces (`src/hal/hal_avr.*`, `src/hal/ui_u8g2.cpp`, `src/app/app_shield.cpp`)
are excluded from the host build and replaced by `test/host/host_hal.cpp` and
`test/host/fake_ui_shield.cpp`.

## Quick start (Windows, PowerShell)

```powershell
# from the repository root
.\test\run_host_tests.ps1
# reuse existing .pio/build/*/firmware.elf without rebuilding firmware:
.\test\run_host_tests.ps1 -NoBuild
# skip the firmware size gate entirely:
.\test\run_host_tests.ps1 -SkipSize
```

The wrapper builds the host binaries, runs all C++ test suites, runs the
Python `unittest` simulator/golden-vector tests (`test/py`) and the tools
unit tests (`tools`: serial smoke + serial transport DTR/RTS/baud + XPROG/PDI
read-only smoke + GDB stub + device-table checker tests), and runs
`tools/check_size.py --build` (PlatformIO `pio run -e shield_stock -e
shield_custom -e bare_mega2560_stock -e bare_mega2560_custom`, offline via
cached deps). `*_stock` envs are the stock-16U2 115200 profile and `*_custom`
envs are the custom 1 Mbaud full-duplex 16U2 bridge (`ATMEGAPROG_BAUDRATE=1000000UL`);
all envs keep `upload_speed = 115200` for bootloader uploads.

Prerequisites: MinGW `g++` (tested 16.2.0), GNU `make`, Python 3 (stdlib
only, tested 3.13), PlatformIO CLI only for the size gate. No network is
needed: device-table generation/checking defaults to the vendored
`tools/avrdude_snapshot/` (an external `AVRDUDE_SRC` is optional and invalid
overrides fall back with a note), and firmware dependency versions are pinned
in `platformio.ini` (`atmelavr@5.3.0`, `framework-arduino-avr@5.4.0`,
`toolchain-atmelavr@1.70300.191015`, `U8g2@2.36.18`).

### Manual steps

```powershell
make -C test all            # build host_tests_{bare,shield,bare_vcc,baud_custom} + sim_main_{bare,shield}
make -C test check          # run all C++ test binaries (or filter: .\test\build\host_tests_bare.exe parser)
python -m unittest discover -s test/py -p "test_*.py" -v
python -m unittest discover -s tools -p "test_*.py" -v
python tools/gen_device_tables.py --check  # table matches offline vendored avrdude snapshot
python tools/check_device_tables.py        # table integrity/coverage/source checks (offline)
python tools/serial_smoke.py --self-test   # safe smoke suite over in-memory pseudo firmware
python tools/xprog_pdi_smoke.py --self-test   # read-only PDI smoke over in-memory pseudo firmware
python tools/avr_dw_gdbstub.py --self-test    # debugWIRE GDB stub over fake target
python tools/avr_jtag_gdbstub.py --self-test  # classic AVR JTAG GDB stub over fake target
python tools/check_size.py            # check existing .pio/build/*/firmware.elf
python tools/check_size.py --build    # run all four stock/custom envs first
```

Build outputs go to `test/build/` (git-ignored).

## Layout

```
test/
├── Makefile                  host g++ builds: host_tests_{bare,shield,bare_vcc,baud_custom}, sim_main_{bare,shield}
├── run_host_tests.ps1        one-command wrapper (make + C++ + Python/tools tests + size gate)
├── host/
│   ├── host_hal.h/.cpp       fake HAL: virtual/wall time + delay log, port bank
│   │                         (PORT/DDR/PIN semantics), Arduino pins, serial ring
│   │                         buffers, fake SPI, clock-out capture, event trace,
│   │                         synchronous PinObserver/PinReadObserver and
│   │                         virtual-time TimeObserver for bit-level fake targets
│   ├── fake_ui_shield.cpp    fake ui_* sink for shield builds (records trace calls,
│   │                         mirrors uiTraceCommand's newClear/viewMode side effect)
│   ├── test_runner.h/.cpp    tiny dependency-free test registry + CHECK macros
│   ├── host_test_utils.h     STK500v2 frame build/feed/validate helpers
│   ├── commands_test_utils.h shared command-test helpers (fresh Session, event queries)
│   ├── test_main.cpp         test binary entry point
│   ├── test_frame.cpp        frame codec, checksum, sequence wrap
│   ├── test_parser.cpp       hardened parser spec (275-byte limit, error responses, resync, timeout, fuzz)
│   ├── test_session_defaults.cpp  Session defaults + type layout invariants
│   ├── test_config_baud.cpp  ATMEGAPROG_BAUDRATE stock/custom profile, BAUDRATE alias, halSerialBegin(BAUDRATE) propagation (also built as host_tests_baud_custom with -DATMEGAPROG_BAUDRATE=1000000UL)
│   ├── test_device_db.cpp    signature lookup (ATmega64A 1E 96 02, clones, unknown)
│   ├── test_prog_device_db.cpp   built-in PROGMEM table counts/names, signature+JTAG uniqueness, page powers of two, ranges, known rows (incl. classic JTAG extended SPMCSR/FDBR/no-BSDL/>64K-word), apply override precedence (10 tests)
│   ├── test_prog_device_auto.cpp per-device auto-config at ENTER for XMEGA PDI/JTAG, UPDI, debugWIRE and classic AVR JTAG: zero SET_PARAM, GET_DEVICE kind 1..4, ops/CRC/erase, host overrides, unknown/SIB-mismatch fallback, ATtiny2313/A DWDR probe, EEARH-absent EEPROM, all-entry classic OCD+boundary-scan auto-config, extended SPMCSR/EEPROM/programming page modes (20 tests)
│   ├── test_package_db.cpp   package profiles, DIP offsets, setupISP/setupHVxP,
│   │                         SHIELD + BARE pin registers after pin setup
│   ├── test_frontend_bare.cpp    D22-D40 map, D39/D40 dead-time trace, hooks, D13/PB7 clock-out, no-op optional VCC switch
│   ├── test_frontend_bare_vcc.cpp optional bare D3/PE5 VCC load switch (compiled only in host_tests_bare_vcc with -DATMEGAPROG_BARE_VCC_SWITCH=1)
│   ├── test_frontend_shield.cpp  ZIF map, Rev2 IDC06/KEY_OK/debugWIRE pin map, 4053 HV_apply table, hooks, frontendClockOutSet/xtalSetup clock-out
│   ├── test_commands_baseline.cpp   general commands golden responses + UI trace hooks
│   ├── test_commands_general.cpp    parameter compat (1/2-byte), AVR068 fsys 7.3728 MHz OSC_PSCALE/CMATCH live clock-out conversion, SCK duration range validation, control stack, XPROG_SETMODE, LED hook
│   ├── test_stk500v2_completeness.cpp SET_DEVICE_PARAMETERS validation/storage, OSCCAL AVR053 ISP handshake, FIRMWARE_UPGRADE validation, PARAM_DATA, ISP entry/leave timing, TPI PARAM_DISCHARGEDELAY switched 510 Ω sink timing/order/cleanup/delay-0 (both frontends)
│   ├── test_legacy_device_params.cpp AVR061/AVR068 0x04 active-field behavior: progType/parMode gates, poll/selfTimed fallbacks, ENTER 0x53 poll fallback, flash/EEPROM poll values, flash/eeprom/page bounds, per-index fuse/lock bounds incl. ISP fuse command decode and 0xAC 0x80 rejection (ISP/HVPP/HVSP)
│   ├── test_osccal_jtag.cpp AVR053 CMD_OSCCAL classic AVR JTAG path: TDI clock/TDO handshake, timeout/TDO-low failure, TAP leave + pin/clock cleanup, XMEGA JTAG/other-mode rejection
│   ├── test_stk600_status.cpp STK600 status/cards/periphery/table-revision/AREF/CLOCK_CONF/RESET emulation, VTG_PIN ADC status on shield (including VTG/PF0 during and after shield IDC06 ISP) and deterministic PARAM_VTARGET emulation on bare, CMD_CHECK_TARGET_CONNECTION (both frontends)
│   ├── hvpp_test_utils.h            shared HVPP trace/decode helpers for the HVPP suites below
│   ├── test_hvpp_correctness.cpp    HVPP validation/gating, poll timeout, chip erase, failed ENTER status/cleanup
│   ├── test_hvpp_program_sequences.cpp  flash/EEPROM sequencing, fuse/lock BS tables (incl ext2), signature/OSCCAL
│   ├── test_hvpp_control_stack.cpp  default/uploaded stack, phased apply mapping (8 ops x 4 byteSels), primitives, stack traces, kInit/kDone
│   ├── test_hvpp_timing.cpp         ENTER/LEAVE timing params, resetDelay before HV, exact latchCycles, RDY wait, read page caching
│   ├── test_hvpp_data_bus.cpp       atomic bare PA0..7 data bus fast path + shield/nonstandard fallbacks
│   ├── test_hvpp_protocol_completeness.cpp  HVPP-01..11: failures, reset/latch/stack bytes, strobe-safe atomic/timing, alternate entry, ext address, fuse ext2, read cleanup, entry pin state, STK600 serial parity
│   ├── isp_test_utils.h             shared ISP trace/response/session helpers for the three suites below
│   ├── test_isp_validation.cpp      ISP gating/body/pollIndex validation + bare direct IDC06-enter tests
│   ├── test_isp_program_read.cpp    extended address, flash/EEPROM modes/commit/polls (including non-paged EEPROM per-byte termination), read bounds
│   ├── test_isp_multi_poll.cpp      chip erase, fuse/lock/signature/OSCCAL pollIndex, SPI_MULTI, UI helpers
│   ├── test_isp_limp_sck.cpp        full AVR068/STK600 SCK duration formula, hardware divider <= requested, ZIF virtual pulse width, low-speed GPIO software SPI, live SET reconfiguration, limp retries never faster than requested
│   ├── xprog_test_utils.h           XPROG response framing, pin/delay trace and enterTpi helpers
│   ├── fake_tpi_target.h            bit-level fake TPI target on shield or bare XPROG pins
│   │                                (12-bit frame decode, parity/stop checks, registers, NVM model)
│   ├── test_xprog_wrapper.cpp       SETMODE, XPROG framing, PDI/TPI/UPDI/JTAG/debugWIRE gating, shared SET_PARAM (both frontends)
│   ├── test_tpi_enter.cpp           TPI entry timing/pins/key, identity/PHY failures, NVMEN timeout, LEAVE, reset-driver latch-before-DDR glitch replay
│   ├── test_tpi_erase.cpp           TPI erase pointer/NVMCMD/poll sequence, config section, bounds, malformed
│   ├── test_tpi_mem.cpp             TPI word write/read, limits, malformed, parity/stop/timeout errors
│   ├── pdi_test_utils.h             PDI/XPROG request builders, ENTER helper, pin/delay trace helpers
│   ├── fake_xmega_target.h          bit-level fake XMEGA PDI target (enable timing, frames/guard, PDI regs/instructions,
│   │                                NVM controller/memory/page buffers, busy/error injection)
│   ├── test_pdi_phy.cpp             PDI enable timing/VCC safety/key/NVMEN, PHY errors, LEAVE reset retries/tristate, gating
│   ├── test_pdi_mem.cpp             PDI LDS/repeat reads, page/EEPROM/usersig/fuse/lock writes, 256 limits, malformed
│   ├── test_pdi_erase_crc.cpp       PDI erase commands/EEPROM page-size sequence, CRC mapping/byte order/errors, NVMBASE
│   ├── test_pdi_usart.cpp           optional hardware-USART3 PDI fast path, PDI_USART/baud params, byte-level responder
│   ├── test_tpi_usart.cpp           optional hardware-USART3 TPI fast path, TPI_USART/baud params, byte-level responder
│   ├── test_xprog_timing_params.cpp PDI_BIT_US/USART baud/UPDI_BIT_US/TPI_DELAY_US/DW delay params: defaults, lengths, ranges, virtual-time effects
│   ├── updi_test_utils.h            UPDI/XPROG request builders, SET_PARAM/ENTER helpers, read assertion helper
│   ├── fake_updi_target.h           virtual-time bit-level fake UPDI target on XPROG DATA (8E2/ACK/BREAK/SIB/keys/CS/ASI,
│   │                                NVMCTRL v0/v2..v6 registers/page buffers/memory, lock/unlock, error injection)
│   ├── test_updi_xprog.cpp          UPDI capability/SETMODE/SET_PARAM/12V HV activation flag+width/gating/malformed/CRC
│   ├── test_updi_enter.cpp          UPDI pins/VCC safety/BREAK/double-BREAK/SIB/key/enter/leave, locked/unlock, timeouts/errors
│   ├── test_updi_mem.cpp            UPDI DATA/SIB reads, flash/EEPROM/userrow/fuse/lock writes, page-size/bounds, PHY errors, >256-byte pages
│   ├── test_updi_erase.cpp          UPDI NVMCTRL v0/v2/v3/v4/v5/v6 command matrix + erase types/page-size validation/unset-geometry CRC
│   ├── test_updi_geometry_crc.cpp   UPDI section geometry params (0x18..0x1D), emulated CRC-16/CCITT-FALSE correctness/validation/errors, APP/BOOT section erase emulation/validation/error stop
│   ├── test_updi_hv.cpp              UPDI 12V HV activation one-shot/pulse width, shield 4053/D9+fault and bare D39/D40 pulse, high-Z release
│   ├── jtag_test_utils.h            JTAG/XPROG request builders, variant/page-size/ENTER helpers, READ_MEM payload helper
│   ├── fake_jtag_tap.h              bit-level IEEE 1149.1 TAP, FakeJtagChain multi-device series model (TDO-to-TDI
│   │                                order, bypass offsets) and classic AVR JTAG target (IDCODE, PROG_ENABLE 0xA370,
│   │                                PROG_COMMANDS Table 130, virtual page stream and 8-bit FDBR page mode,
│   │                                memory/fuses/lock, busy injection; optional variable IR width via setIrBits)
│   ├── fake_xmega_jtag_target.h     bit-level XMEGA JTAG target (IDCODE, PDICOM 9-bit parity frames, BREAK/DELAY/EMPTY,
│   │                                PDI byte engine + NVM controller/memory/page buffers, delay/drop/key rejection;
│   │                                usable as a chain member)
│   ├── test_jtag_tap_classic.cpp    TAP primitives, classic JTAG ENTER/LEAVE/ERASE/flash/EEPROM/fuse/lock/signature/OSCCAL,
│   │                                NEW parameter validation (chain/page-mode/half-us), HALF_US delay timing, FDBR
│   │                                page write/read/padding/ranges/timeout, params/gating/malformed/timeout,
│   │                                JTAG pin-map and VCC-safety contract (both frontends)
│   ├── fake_jtag_ocd_target.h       strict revision-parameterized (OCD rev 1..4) bit-level classic AVR JTAG model
│   │                                for boundary scan + OCD: configurable EXTEST/SAMPLE-PRELOAD boundary register,
│   │                                IDCODE/BYPASS/USERCODE/AVR_RESET, IR 0x08..0x0C with rev-specific 0x0A width/layout
│   │                                (16-bit rev1/2, 32-bit rev3, 38-bit rev4), field/PC drift and RTI execution timing
│   │                                (rev1/2 exact cycle counts; rev3/4 one RTI per instruction +2 field), nonzero-field
│   │                                flash-read pipeline, 21-bit two-scan OCD regs with OCDR pending model, rev4
│   │                                regs4..7, PSB0/PSB1/PDMSB/PDSB/BCR/BSR/Control, AVR CPU interpreter for
│   │                                LDI/MOV/OUT/IN/LD/ST/SPM/ADIW/JMP/RJMP/IJMP/EIJMP/NOP/BREAK (+2-word LDS/STS),
│   │                                configurable flash/SRAM/EEPROM/SPM page buffer, extended-data SPMCSR, EERE
│   │                                4-cycle latency, EEPM 0/1/2 and busy/stuck-busy polling, applyDevice(ProgJtagDevice)
│   │                                selecting d.ocdRev, four comparators/range masks/one-shot, strict
│   │                                protocolErrors()/lastRunBcr()/eereCompletions() observations
│   ├── test_jtag_boundary.cpp       classic AVR boundary scan: IDCODE/BYPASS/SAMPLE-PRELOAD/EXTEST/AVR_RESET, built-in
│   │                                table BSR/IR/opcodes for tabulated parts (e.g. ATmega128 205-bit + ATmega16
│   │                                141-bit, ATmega406 clean no-BSDL failure), host BSDL IR/BSR/opcode/USERCODE
│   │                                overrides, raw IR/DR scans, multi-device chain positions, validation/gating/pin release
│   ├── test_jtag_ocd.cpp            classic AVR JTAG OCD debugger across all four revision profiles: rev2 main
│   │                                geometry/PC/step/halt/continue/reset/run-to/wait-stop, JTAG_REGS+DATA context,
│   │                                EXEC_INSTR, four comparators/data/range mask, flow/step/software-BREAK causes,
│   │                                raw OCD regs, flash full/partial RMW, EEPROM EEPM/page grouping/EEPE busy
│   │                                polling/timeout, clean LEAVE/combined boundary→OCD, gating/validation errors;
│   │                                plus rev1 experimental/no-BREAK + extended SPMCSR, rev2 exact RTI cycles/PC bias/
│   │                                EERE latency, rev3 OpenMUPP PC-11/EIND/word-0 alias/BCR idle-step/reset, rev4
│   │                                38-bit regs4..7/22-bit flash reads/22-bit PC wrap, strict fake protocol checks
│   ├── test_jtag_chain.cpp          multi-device chain TAP/IDCODE/IR BYPASS/DR offsets for N=2,3 at all positions,
│   │                                target-vs-filler IDCODE selection, classic mode-1 streaming only with target
│   │                                first-in-chain (other positions rejected before activity), mode-2 FDBR flash/fuse
│   │                                and XMEGA 9-bit PDICOM frames through chains (both frontends)
│   ├── test_jtag_xmega.cpp          XMEGA JTAG IDCODE/PDICOM/ENTER/LEAVE, NVMBASE/EEPPAGESIZE, erase/read/write/CRC,
│   │                                DELAY/EMPTY/timeout/key-rejection paths, HALF_US timing, gating/malformed/no-frame-activity
│   ├── debugwire_test_utils.h       debugWIRE/XPROG request builders, SET_PARAM config, ENTER helpers, pin-safety checks
│   ├── fake_debugwire_target.h      virtual-time bit-level fake debugWIRE target (open-drain 8N1/BREAK/0x55, 0x06/D0-D2/C2/DWDR/LPM/ELPM/SPM/EEPROM,
│   │                                registers/SRAM/flash/EEPROM, optional RAMPZ I/O + 24-bit flash/page addressing, DWEN power-cycle, collision/stop/bit/drop injection, VCC/drive-high checks)
│   ├── test_debugwire_enter.cpp     debugWIRE capability/mode/SET_PARAM/gating, auto-baud 8/16/128 us, LEAVE 0x06/two-stage DWEN, timeout/wrong-sync/collision/error injection, pins
│   ├── test_debugwire_mem.cpp       debugWIRE ID/bit corruption, registers, SRAM, flash page erase/program/readback, EEPROM read/write, unsupported fuse/erase/CRC, validation
│   ├── test_debugwire_over64k.cpp   DW_RAMPZ_ADDR defaults/length/range validation, >64 KiB flash reads/writes across 64 KiB boundaries, ELPM/RAMPZ/SPM observation, 24-bit bounds, 16-bit SPM PC on D0
│   ├── test_debugwire_partial_page.cpp  partial/unaligned page writes via read-modify-write, neighbor preservation, fast-path/no-readback, page-size/config/cross-page rejection, >64 KiB partial, zero delay, readback failure abort
│   ├── test_debugwire_debug.cpp      debugWIRE debugger/OCD DW_* extension: halt/continue/step/reset/PC/HWBP/EXEC_INSTR/BREAK/WAIT_STOP/LEAVE-running, gating, validation, state access, SREG preserved across flash page writes
│   ├── test_debugwire_eeprom.cpp     EEPROM page-size/mode/timeout params, EEPM 00/01/10, page grouping, EEPE ready polling/timeout/legacy/zero-delay
│   ├── hvsp_test_utils.h            shield package-4 / bare wiring preset 12/13 HVSP pin/event helpers, ENTER helper
│   ├── fake_hvsp_target.h           bit-level fake HVSP target (11-clock + ATtiny15 16-pulse frames, SDO response/poll timing, memory/page buffers)
│   ├── test_hvsp_validation.cpp     HVSP gating, ENTER/malformed validation; bare auto-preset + shield no-package TOUT
│   ├── test_hvsp_enter_leave.cpp    shield ENTER timing/VCC/fault/LEAVE/STK600 aliases + bare reset-driver/package-switch tests
│   ├── test_hvsp_mem.cpp            chip erase, flash/EEPROM page+word/byte sequences, fuse/lock/signature/OSCCAL, 272 limit
│   ├── test_hvsp_poll.cpp           SDO ready/busy/timeout/skip polling, per-word/byte polls, transfer bit order/framing
│   ├── test_hvsp_attiny15.cpp       ATtiny15L 16-pulse SCI mode selection, 176 pulses/transfer, 8th/9th edge timing, memory reads
│   ├── test_hvpp_hardware_baseline.cpp  HVPP enter/leave/read-sig/program-flash traces,
│   │                                    bare ISP/HVSP enter leave, shield ISP enter/leave, fault
│   └── sim_main.cpp          raw-stdin/stdout host firmware simulator
├── py/
│   ├── stk500v2.py           vendored STK500v2 codec/client (see "Vendored assets")
│   ├── golden_vectors.json   vendored golden vectors (82: 67 baseline + 15 hardened)
│   ├── test_sim_integration.py  drives sim_main over pipes (framing, timeouts, resync)
│   └── test_golden_vectors.py   golden schema/re-encode + hardened replay on sim_main_bare
└── .gitignore
```

Hardware-facing tooling lives in `../tools/`: `serial_smoke.py` (safe
read-only STK500v2 serial smoke + `--self-test`), `test_serial_smoke.py`
(8 unit tests using `test/py/stk500v2.py` and an in-memory transport),
`test_serial_transport.py` (11 unit tests for `SerialTransport`
DTR/RTS-deasserted-before-open ordering, optional control lines, baud
propagation for stock 115200 and custom 1,000,000 with the read timeout fixed
at open and never reassigned during receive, per-call receive timeout
semantics, forwarding and failed-open cleanup), `xprog_pdi_smoke.py` (explicit `--allow-pdi-read` read-only XMEGA PDI
ENTER/READ_MEM/LEAVE smoke + `--self-test`; no erase/write commands),
`test_xprog_pdi_smoke.py` (9 unit tests), `avr_dw_gdbstub.py` (debugWIRE GDB
RSP stub + XPROG mode-4 debug client + `--self-test`; hardware requires
`--allow-debug`), `test_avr_dw_gdbstub.py` (14 unit tests),
`avr_jtag_gdbstub.py` (classic AVR JTAG GDB RSP stub + XPROG mode-1/OCD debug
client + `--self-test`; hardware requires `--allow-debug`),
`test_avr_jtag_gdbstub.py` (14 unit tests), `avrdude_preflight.ps1`
(manual-only read-only `stk500pp` preflight helper requiring PowerShell and
avrdude, dry-run by default; not covered by the automated test suite),
`gen_device_tables.py` (regenerates
`src/targets/prog_device_db.cpp` from avrdude primary sources and
`tools/avrdude_snapshot/` and `tools/classic_jtag_bsdl.json`; default offline,
`--avrdude-src`/`AVRDUDE_SRC` optional; `--check` verifies up-to-date),
`check_device_tables.py` (integrity/uniqueness/range/source-consistency gate;
currently 38 XMEGA rows/50 parts, 131 UPDI rows/140 parts, 54 debugWIRE
rows/87 parts, 55 classic JTAG rows/81 parts), `test_device_tables.py`
(6 unit tests for the generator/checker/snapshot, including literal BSDL XMEGA
and classic JTAG IDCODE cross-checks) and `check_size.py`.

## How the host build selects the frontend

`src/config.h` selects the frontend at compile time. The Makefile builds each
test binary / simulator twice:

| Variant | Compile flag | Frontend under test |
|---|---|---|
| `bare` | `-DATMEGAPROG_FRONTEND=2` | `frontend_bare` (all protocols: target-independent fixed-signal HVPP fixture D22-D40 + reset driver, ISP D50-D53, XPROG D41-D43, JTAG D4-D7, debugWIRE D2/PE4, HVSP D44-D49/A8 wiring presets 12/13, clock-out D13/PB7) |
| `shield` | `-DATMEGAPROG_FRONTEND=1` | `frontend_shield` (ZIF40/4053, IDC06, D13/PB7 Timer1 OC1C clock-out + Timer2 ISR fallback for arbitrary ZIF pins, fake UI sink) |
| `bare_vcc` | `-DATMEGAPROG_FRONTEND=2 -DATMEGAPROG_BARE_VCC_SWITCH=1` | focused optional bare D3/PE5 VCC load-switch tests |
| `baud_custom` | `-DATMEGAPROG_FRONTEND=2 -DATMEGAPROG_BAUDRATE=1000000UL -DATMEGAPROG_TEST_BAUD_CUSTOM=1` | focused custom 1 Mbaud baud-profile selection test (normal host binaries also cover the default 115200 profile) |

Common sources compiled into every host binary: `programmer/session.cpp`,
`protocol/{frame,parser,commands,cmd_general,cmd_xprog,cmd_isp,cmd_hvpp,cmd_hvsp}.cpp`,
`targets/{device_db,prog_device_db,prog_device_apply,package_db,hvpp,hvsp,isp,bitbang_spi,tpi,pdi,xmega_nvm,updi,updi_nvm,jtag_tap,jtag,classic_jtag,jtag_bsdl,jtag_ocd,debugwire}.cpp`,
`frontends/frontend_{bare,shield}.cpp` (the non-selected one compiles to an
empty TU; all protocol handlers/engines are compiled on both frontends, with
bare-only package profiles 12/13 conditionally included) plus
`test/host/host_hal.cpp` and `test/host/fake_ui_shield.cpp`. All protocol test
suites (ISP/HVSP/TPI/PDI/XPROG/HVPP) run in both binaries using
frontend-agnostic fake target/helper pin lookup; `frontend_bare`/`frontend_shield`
specific tests and bare-only mapping/profile tests are guarded accordingly.

### Fake HAL semantics worth knowing

* **Time:** deterministic virtual microsecond clock by default (`halDelayUs/Ms`
  advance it and record `DelayEvent`s; `advanceUs/advanceMs` let tests move
  time, e.g. to cross the 100 ms inter-byte timeout or 32-bit `millis()`
  wrap). The simulator calls `hosthal::useWallClock(true)` so timeouts advance
  while it is blocked on stdin.
* **Port bank:** `PORT`/`DDR`/`PIN` registers per AVR port A..L. Reading a pin
  returns driven output for `DDR=1`, strong external drive (`driveExternal`)
  for `DDR=0`, otherwise the `PORT` bit (AVR pull-up on/off; floating reads
  low). This lets the real `zifMode/zifWrite/zifRead` code run verbatim.
* **Event trace:** ordered `hosthal::events()` (port/DDR writes, pin writes,
  delays, serial writes, SPI transfers, clock-out with `c = (pscale << 8) |
  cmatch`, UI calls) and filtered `delayEvents()` for timing/order assertions
  (e.g. D39/D40 dead time). Clock-out getters also expose active state,
  port/mask, pscale/cmatch and start/stop counts.
* **Pin observer:** `hosthal::setPinObserver(cb, ctx)` installs a synchronous
  callback after every port/DDR write (cleared by `reset()`). The TPI fake
  target uses it to decode clock edges, drive DATA on read clocks and model
  the target registers/NVM without polling the event log.
* **Serial:** `feedSerial()` input queue, `takeSerialOut()` output capture.
* **SPI:** `setSpiFixedResponse(byte)` or `queueSpiResponse(bytes)`; MOSI/MISO
  logs + begin/transaction/end counters.
* **UI:** shield builds record `ui_*` calls in `hosthal::uiEvents()`;
  `uiTraceCommand` also clears `Session.newClear`/resets `viewMode` like the
  real `lcdClear()`. Bare builds use the inline no-op stubs from `src/hal/ui.h`.

## Simulator (`sim_main`)

`test/host/sim_main.cpp` is the host firmware harness: it owns one static
`Session`, calls `frontendInit()`, reads raw STK500v2 bytes from **stdin**,
feeds them to `stk500v2Process()` and writes raw response bytes to **stdout**
(binary mode on Windows, flushed after each response). It does not use the
AVR app loop/UI.

```
test/build/sim_main_bare.exe   [options]    # bare_mega2560 frontend
test/build/sim_main_shield.exe [options]    # shield frontend
  --package=N            initial Session.currentMCUpackage (default 10 bare / 0 shield)
  --ext=PORT:MASK:VALUE  strong external drive on input pins (repeatable), e.g. --ext=C:0x80:0x80
  --pin=PIN:LEVEL        fake Arduino-numbered input pin level (repeatable), e.g. --pin=2:1
  --spi-rx=BYTE          fixed hardware-SPI RX byte (default 0xFF)
  --help
```

Port letters are `A..H,J,K,L`; numbers accept decimal or `0x` hex.
Useful examples:

```powershell
# bare fixture: package 10, RDY/BSY (PC7) high, data bus reads 0x5A
.\test\build\sim_main_bare.exe --package=10 --ext=C:0x80:0x80 --ext=A:0xFF:0x5A
# shield: no ZIF package (IDC06 path), hardware SPI returns poll value 0x53
.\test\build\sim_main_shield.exe --package=0 --spi-rx=0x53
# shield: package 1 with VPP_CSENSE (D2) high -> HVPP enter fails
.\test\build\sim_main_shield.exe --package=1 --pin=2:1
```

Python tests use the vendored `stk500v2.py` (`PipeTransport` +
`Stk500v2Client`) to speak to these processes; the same client can later be
pointed at a real COM port via `SerialTransport`.

## Hardened behavior vs remaining baseline quirks

**Hardened parser behavior (locked by `test_parser.cpp` and Python
`MalformedStreamSimTests`):**

* Request body limit is `STK_MAX_REQUEST_BODY = 275` bytes (AVR068/STK500
  hardware limit; `Session::msgBuffer` stays 285). 275-byte bodies are
  accepted and delivered; 276+ headers are dropped silently to idle, except
  that `MESSAGE_START` bytes restart header parsing (see resync).
* Zero-length body frames (`1B seq 00 00 0E cs`, token still present) go
  straight to the checksum state. On a valid checksum no handler is
  dispatched; the reply is a 2-byte body `[0x00, STATUS_CMD_UNKNOWN]` with
  the request seq and normal frame checksum. A zero-length frame with a bad
  checksum returns the checksum-error response instead.
* Bad checksum returns a 2-byte body `[ANSWER_CKSUM_ERROR,
  ANSWER_CKSUM_ERROR]` (`0xB0 0xB0`) with the request seq, never executes the
  command, and the parser is immediately ready for the next frame.
* Safe header resync: `MESSAGE_START` in place of `TOKEN` or as the size-high
  byte restarts header parsing at that byte; in the size-low byte it restarts
  only when the combined length would exceed 275 (so a size-low `0x1B` for a
  valid small length such as 27 still works); sequence number `0x1B` is
  accepted; `0x1B` inside a body or as checksum byte is data. Bad token /
  non-restart oversized headers drop to idle. A truncated frame that runs
  into the next frame is reported as a checksum error for the first frame
  (no mid-body resync).
* Unchanged: 100 ms inter-byte timeout (`> 100` boundary, wrap-safe across the
  32-bit `millis()` rollover), sequence echo, concatenated frames, garbage
  before/between frames, and a deterministic seeded fuzz test (80 rounds)
  that checks parser invariants, Session guard canaries and timeout recovery.
* Unknown command bytes return `STATUS_CMD_UNKNOWN` (`0xC9`) with
  `STKError = cmd`. All AVR068 general commands (`0x01`–`0x07`, `0x2D`) are now
  recognized: `SET_DEVICE_PARAMETERS` (`0x04`) validates its 20-byte body and
  applies fields as documented fallbacks/gates/bounds while STK500v2
  per-command fields remain authoritative, `OSCCAL` (`0x05`) runs the AVR053
  calibration handshake on the ISP path or classic AVR JTAG TDI/TDO path, and
  `FIRMWARE_UPGRADE` (`0x07`) validates the exact 11-byte body/`"fwupgrade"`
  magic and deliberately returns `STATUS_CMD_FAILED` with no side effects
  because ATmegaProg is not an Atmel STK500/STK600/AVRISP programmer and has no
  Atmel-compatible upgrade mode (Atmel software may invoke it and must receive
  FAILED; firmware updates use the Arduino Mega 2560 bootloader via PlatformIO
  or `avrdude -c wiring`). Malformed frames fail with `STKError = cmd` and no
  pin activity.

**Hardened general commands / parameters (locked by
`test_commands_general.cpp`, updated baseline tests and Python sim tests):**

* `SET_PARAMETER` validates body length before reading: missing param byte,
  truncated 1-byte value or truncated 2-byte value → `[02, 0xC0]`
  (`STATUS_CMD_FAILED`) with `STKError = CMD_SET_PARAMETER`; no stale reads or
  partial writes. Parameters `>= 0xC0` are 2-byte big-endian (hi, lo).
* Handled params: `VTARGET`/`VADJUST` (permissive 1-byte store, no strict
  50 mV rejection), `OSC_PSCALE`/`OSC_CMATCH` (raw AVR068 bytes stored/read
  back verbatim; every SET applies live to the clock output on D13/PB7:
  effective pscale 0 stops and releases, nonzero converts the STK500_2
  `fsys=7.3728 MHz` formula `ps_avr*(cmatch+1)*625/288` cycles to the closest
  16 MHz Timer1 prescaler (`/1,/8,/64,/256,/1024`) and 16-bit OCR1A; default
  stored 1/80 targets 45,511.1 Hz and renders 45,454.5 Hz (`/1`, cmatch 175,
  -0.12%); malformed SETs never touch the clock; clock off at boot),
  `SCK_DURATION` (1-byte SET, valid 0..254; 255 rejected with
  `STATUS_CMD_FAILED` and no mutation; zero-extends into the `uint16_t`
  storage), `PARAM2_SCK_DURATION` (0xC0, full 16-bit SET valid 0..4095;
  `>=4096` rejected with `STATUS_CMD_FAILED` and no mutation; selects the
  STK600 duration formula; both apply live to an active ISP session),
  `RESET_POLARITY`, `CONTROLLER_INIT`, `DISCHARGEDELAY`
  (0xA4, ms: real external switched 510 Ω discharge sink on D17/PH0 asserted
  for the programmed time before each TPI RESET level; delay 0 bypasses),
  `PARAM2_AREF0/1` (<=550 validated virtual values), `PARAM2_CLOCK_CONF`
  (STK600 OCT/DAC mapped to D13/PB7 Timer1 clock output), `PARAM_RESET`
  (idle-only target reset line drive), `PARAM_SCRATCHMONKEY_STATUS_LEDS`
  (0x2A, vendor mask, see below). Unknown param (1-byte or 2-byte) →
  `STATUS_CMD_FAILED` (0xC0, replacing the old `0x82`).
* `GET_PARAMETER` validates body length >= 2. 1-byte reads: build/hw/sw ids,
  VTARGET (busy-write rejected), VADJUST, OSC_PSCALE, OSC_CMATCH, SCK_DURATION
  (low byte), reset polarity, controller init, `TOPCARD_DETECT` (0x9A, 0 =
  no STK500 topcard), `STATUS` (0x9C: PROGMODE bit6, shield ADC VTG-error
  bit4), `DATA` (0x9D: live HVPP data-bus byte when an HVPP pin profile is
  loaded, 0 otherwise), `STATUS_TGT_CONN` (0xA1: 0x00 ISP ready / 0x10 target
  not detected; shield VTG_PIN ADC raw/20 >= 2.0 V, bare deterministic
  PARAM_VTARGET emulation), virtual STK600 card IDs (`0xA5`/`0xA6`/`0xA7`),
  periphery versions (`0xA8`..`0xAB`), `BOARD_ID_STATUS` (`0xAD`), `PARAM_RESET`
  (`0xB4`), read-back of stored `DISCHARGEDELAY` / LED mask. 2-byte GETs
  `PARAM2_SCK_DURATION` (0xC0), `PARAM2_CLOCK_CONF` (0xC1), `PARAM2_AREF0/1`
  (0xC2/0xC3), `PARAM2_RC_ID_TABLE_REV` (0xC8), `PARAM2_EC_ID_TABLE_REV`
  (0xC9) return `[cmd, STATUS_CMD_OK, hi, lo]`. `CMD_CHECK_TARGET_CONNECTION`
  (0x0D) returns the connection status byte + OK; `CMD_LOAD_RC_ID_TABLE`
  (0x0E) / `CMD_LOAD_EC_ID_TABLE` (0x0F) validate row structure/length and
  update the table revision. Unknown param (incl. unknown 2-byte ids and
  missing param byte) → `[cmd, 0xC0]` + `STKError = cmd`.
* `LOAD_ADDRESS` validates `msgLength == 5` before reading; malformed frames
  return `[06, 0xC0]` + `STKError` and leave `STKP_address` unchanged.
* `SET_CONTROL_STACK` requires exactly 33 bytes (cmd + 32), copies the 32
  stack bytes into `Session::controlStack` and sets `controlStackLoaded`
  (default false; stored bytes stay zero); malformed lengths fail without
  touching stored bytes. The HVPP bus engine now uses the uploaded stack when
  loaded and falls back to the built-in standard default stack otherwise (see
  the control-stack HVPP engine section below).
* `CMD_XPROG_SETMODE` (0x51) on both frontends requires length >= 2 and
  accepts PDI (`0`), JTAG (`1`), TPI (`2`) and UPDI (`3`), storing
  `Session::xprogMode`; response `[51, 00]`. Other modes and missing mode
  byte → `[51, C0]` + `STKError`, mode unchanged. Both frontends also handle `CMD_XPROG` (0x50)
  with XPROG framing; the former bare HVPP-only rejection is removed.
* Vendor status LED parameter (`PARAM_SCRATCHMONKEY_STATUS_LEDS` 0x2A,
  masks RDY=0x01, PGM=0x02, VFY=0x04, ERR=0x08): SET stores `statusLedMask`
  and calls `uiStatusLeds(s, mask)`. Shield mapping in `ui_u8g2.cpp`:
  PGM → `LED_PROG`, ERR → `LED_ERR`, RDY or VFY → `LED_RUN` (steady on/off).
  Once set, the vendor mask latches ownership of those LEDs: automatic
  `app_shield` updates go through `uiAutoLedProg`/`uiAutoLedErr` and the
  heartbeat is suppressed, so the last SET wins deterministically until reboot
  (auto behavior before any SET is unchanged). Bare frontend uses inline
  no-op UI stubs (no UI events), still stores/reads back the mask and returns
  OK.
* `SIGN_ON` (`"STK500_2"`). `CMD_SET_DEVICE_PARAMETERS` (0x04) exact 21-byte
  body stores all 20 legacy fields in Session (`deviceParamsLoaded`), malformed
  lengths fail with no mutation/activity, and when loaded the fields act as
  documented fallbacks/gates/bounds (progType/parMode entry gates, poll/
  selfTimed fallbacks, ENTER zero-poll fallback to AVR ISP sync value `0x53`
  — never `flashPollVal*` — flash/eeprom/page bounds, and fuse/lock byte-count
  bounds where ISP fuse commands decode per-index low/high/extended
  `0xAC 0xA0/0xA8/0xA4` and `0x50 0x00`/`0x58 0x08`/`0x50 0x08`, rejecting
  `0xAC 0x80` because that is Chip Erase, not a fuse write) while standard
  STK500v2 per-command fields remain authoritative. `CMD_OSCCAL` (0x05) exact
  body `[05]` drives the HAL calibration clock on MOSI (ISP path) or TDI
  (classic AVR JTAG path; Timer4 CTC ISR ~32.787 kHz on AVR; fake start/stop
  port/mask + 5 us sample loop on host), detects 8 MISO/TDO transitions
  (success) / 32 consecutive low samples (failure) / 32 ms timeout (≈1024
  nominal C-clock cycles), cleans up sessions/pins, rejects malformed or
  unsupported active HVPP/HVSP/TPI/PDI/UPDI/debugWIRE/XMEGA-JTAG sessions with
  no activity, and leaves programmer pins released. `CMD_FIRMWARE_UPGRADE` (0x07) requires
  exact body 11 (`"fwupgrade"` + NUL) and returns `STATUS_CMD_FAILED` with
  `STKError = cmd` and no pin activity/reset/jump or other side effects because
  ATmegaProg is not an Atmel STK500/STK600/AVRISP programmer and has no
  Atmel-compatible upgrade mode (Atmel software may invoke it and must receive
  FAILED; firmware updates use the Arduino Mega 2560 bootloader via PlatformIO
  or `avrdude -c wiring`; no fake `OK`).

**XPROG wrapper, TPI/PDI/UPDI/JTAG engines (locked by `test_xprog_wrapper.cpp`,
`test_tpi_*.cpp`, `test_pdi_*.cpp`, `test_updi_*.cpp`, `test_jtag_*.cpp`,
`test_prog_device_db.cpp`, `test_prog_device_auto.cpp`,
updated general/device/package/session tests and Python sim tests):**

* Built-in per-device tables (`targets/prog_device_db.*`, generated;
`targets/prog_device_apply.*`): XMEGA PDI/JTAG 38 unique signatures / 50
  avrdude parts (16 JTAG-flagged rows, 12 merged alias pairs), UPDI 131 / 140
  parts (85 AVR, 47 tinyAVR incl. 9 `*auto`, 8 megaAVR; 9 merged aliases),
  debugWIRE 54 / 87 parts (25 merged alias groups), classic AVR JTAG
  55 unique signatures / 81 `PM_JTAG` parts (BSDL/IR/opcode/page-mode from
  `tools/classic_jtag_bsdl.json`; 54 rows / 80 parts with BSR/IR/opcodes,
  ATmega406 `bsBsrBits=0`).
  At `ENTER_PROGMODE` (and classic `BS_ENTER`/`OCD_ENTER`):
  PDI reads the signature at `0x01000090` using NVM CMD `READNVM 0x43` +
  `LDS`; XMEGA JTAG maps IDCODE part bits 27:12 (revision ignored) = `(sig[1]
  << 8) | sig[2]` (DEVID1:DEVID2, e.g. ATxmega128A1 `1E 97 4C` -> `0x974C`)
  to the shared XMEGA table; UPDI uses SIB NVM version (`'0'`/`'2'`/`'3'` -> sig `0x1100`,
  `'4'`/`'5'`/`'6'` -> `0x1080`) and applies only when table `nvmVer` equals
  the SIB version; debugWIRE reads `0xF3` and applies table row (probing DWDR
  `0x1F`/`0x27` for shared-signature ATtiny2313/A, skipping EEARH write when
  `dwEepRegs[0]==0`, where EEPROM config requires DWDR+EEARL+EECR+EEDR);
  classic JTAG maps IDCODE part bits 27:12 (classic `(sig1<<8)|sig2` order)
  to the classic row and fills page size/mode, EEPROM page size, OCDR/SREG/SP/
  SPMCSR (low-I/O `OUT` or extended-data `STS` e.g. 0x68 ATmega64/128)/
  RAMPZ/EEPROM I/O addresses, SPM PC (0 for >128 KiB parts), EEPROM mode/page
  and BSR/IR/opcodes.
  Table application fills fields not overridden by host `SET_PARAM`
  (64-bit `Session::xprogParamOverrides` bitmask including all classic JTAG
  page/OCD/BSDL bits), records
  `xprogDevKind`/`xprogDevIndex` (kind 4 = classic JTAG), clears on
  LEAVE/failed ENTER, and `XPRG_CMD_GET_DEVICE` (0x11, exact `[0x50,0x11]`)
  returns `[0x50,0x11,OK,kind,index_be16,name[20]]` (26 bytes; FAILED when no
  row/inactive; also allowed during an active classic boundary-scan session).
  Unknown/SIB-mismatched parts leave selection empty and keep the legacy
  host-supplied flow. New tests: 10 + 20 per frontend
  (`test_prog_device_db.cpp`, `test_prog_device_auto.cpp`); tools
  `check_device_tables.py`/`test_device_tables.py` verify source consistency
  and `gen_device_tables.py --check`.
* Shared XPROG state (`Session`): `xprogNvmBase` default `0x010001C0`,
  `xprogEepPageSize` default `32`, `xprogNvmCmdReg` default `0x33`,
  `xprogNvmCsrReg` default `0x32`, `xprogFlashPageSize` default `64`,
  `xprogUpdiNvmBase` default `0x1000`, `xprogUpdiNvmVer` default `0xFF`,
  `xprogUpdiFlags` default `0`, UPDI section geometry `xprogUpdiAppBase`,
  `xprogUpdiAppSize`, `xprogUpdiBootBase`, `xprogUpdiBootSize`,
  `xprogUpdiFlashBase`, `xprogUpdiFlashSize` all default `0` (unset),
  `xprogJtagVariant` default `2` (XMEGA),
  `jtagActiveVariant` default `0`, `xprogJtagPageSize` default `256`,
 `jtagIdcode` default `0`; JTAG boundary/OCD defaults `jtagBsIrBits=4`,
 `jtagBsPart=0`, `jtagBsBsrBits=0`, `jtagBsOpcodeValid=0x2F` (EXTEST 0x0,
 IDCODE 0x1, SAMPLE 0x2, BYPASS 0xF, AVR_RESET 0xC; USERCODE unset),
 `jtagBsActive=0`, `jtagOcdActive=0`, `jtagOcdState=0`, `jtagOcdCause=0`,
 `jtagOcdOcdrAddr=0`, `jtagOcdSregAddr=0x3F`, `jtagOcdSplAddr=0x3D`,
 `jtagOcdSphAddr=0x3E`, `jtagOcdSpmDelayMs=5`, `jtagOcdEepDelayMs=5`,
 `jtagOcdEepPageSize=1`, `jtagOcdEepTimeoutMs=20`, `jtagOcdSpmcsrData=0`,
 EEPROM/SPMCSR/RAMPZ addresses 0, comparator slots OFF; debugWIRE fields `dwBitUs=0`, `dwDwdrAddr=0`,
 `dwSpmcsrAddr=0`, `dwEepRegs[4]=0`, `dwRampzAddr=0`, `dwSpmPc=0`, `dwSpmDelayMs=5`,
 `dwEepromDelayMs=5`, `dwEepPageSize=1`, `dwEepMode=0`, `dwEepReadyTimeoutMs=20`,
 `dwPc=0`, `dwHwbp=0`, `dwState=0`, `dwStopCause=0`,
 `xprogParamOverrides=0`, `xprogDevKind=0`, `xprogDevIndex=0xFFFF`,
 `dwDwdrAltAddr=0`,
 `xprogPdiBitUs=1`, `xprogPdiUsartBaudKhz=2000`,
 `xprogUpdiBitUs=10`, `xprogTpiDelayUs=1`, `xprogJtagPageMode` default `1`
 (virtual page registers; `2` = FDBR), `xprogJtagChainLen` default `1`,
 `xprogJtagChainPos` default `0`, `xprogJtagHalfUs` default `2` (all restored by
  `sessionInitDefaults`). Capabilities: `hasTpi`/`hasPdi`/`hasUpdi`/`hasJtag`/
  `hasDebugWire` true on both frontends. Shield adapter logical pins
  `XPROG_PIN_VCC=1`, `CLK=2`, `DATA=3`, `RESET=4`, `GND=40`; JTAG pins
  5/6/7/8/40; debugWIRE pin `DEBUGWIRE_PIN_DATA=IDC06_PIN_RESET=44` (J9 pin 5, PB4/D10 via 4053).
  bare uses `VCC=19`/`GND=20` no-op placeholders, `CLK=21` (D41/PG0),
  `DATA=22` (D42/PL7), `RESET=23` (D43/PL6), debugWIRE `DEBUGWIRE_PIN_DATA=39`
  (D2/PE4) with external VCC (UPDI uses DATA/PL7 only; VCC/CLK/RESET stay
  inputs; debugWIRE uses no internal pull-up and never drives high/VCC).
* `CMD_XPROG` (0x50) framing on both frontends: request `[0x50, subcmd, ...]`,
  response `[0x50, subcmd, xprog_status, data...]` with `msgLength =
  3 + dataLen` and `XPRG_ERR_OK=0/FAILED=1/TIMEOUT=3/ILLEGAL_PARAM=4/
  LOCKED=5/CRC=6`. Length < 2 echoes subcmd `0` with `XPRG_ERR_FAILED`.
  Unknown subcommands and unknown modes return `[0x50, subcmd,
  XPRG_ERR_FAILED]` without pin activity; TPI, PDI, UPDI, JTAG and DEBUGWIRE
  dispatch by `xprogMode` (`XPRG_MODE_TPI`/`XPRG_MODE_PDI`/`XPRG_MODE_UPDI`/
  `XPRG_MODE_JTAG`/`XPRG_MODE_DEBUGWIRE`). `XPRG_CMD_CRC` returns
  `XPRG_ERR_FAILED` on TPI and debugWIRE and is implemented on PDI/JTAG
  (XMEGA) and UPDI (firmware emulation over real UPDI reads using host
  geometry, see below). XPROG error responses do not change `STKError`.
* `XPRG_CMD_SET_PARAM` (0x07) is shared across modes and validates exact
  body length before storing anything: `NVMBASE` 4 bytes BE (body len 7),
  `EEPPAGESIZE` 2 bytes BE (5), `NVMCMD_ADDR`/`NVMCSR_ADDR` 1 byte (4),
  `FLPAGESIZE` 2 bytes BE (5; legacy `UNKNOWN_1` id 0x05),
  `NVMCMD_ADDRX` 2 bytes BE UPDI NVM base (5), `12V_UPDI_ACTIVATION` 1 byte
  (4; 0 clears / 1 arms one-shot HV pulse, other -> `XPRG_ERR_ILLEGAL_PARAM`), `CHIP_ERASE_TO_ENTER` 1 byte
  (4; 0/1 one-shot unlock flag), `JTAG_VARIANT` 1 byte (4; 1 classic AVR,
  2 XMEGA default, other -> `ILLEGAL_PARAM`), `JTAG_PAGESIZE` 2 bytes BE
  (5; power of two 1..256, default 256, other -> `ILLEGAL_PARAM`),
 `JTAG_CHAIN_LEN` 1 byte (4; 1..16 default 1, 0/>16 or new length <=
 current chainPos -> `ILLEGAL_PARAM`), `JTAG_CHAIN_POS` 1 byte (4;
 0..chainLen-1 default 0, from TDO, other -> `ILLEGAL_PARAM`),
 `JTAG_PAGE_MODE` 1 byte (4; 1 virtual page registers default, 2 = 8-bit
 FDBR, other -> `ILLEGAL_PARAM`), `JTAG_HALF_US` 1 byte (4; 1..50 µs
 default 2, 0/>50 -> `ILLEGAL_PARAM`), `PDI_USART` 1 byte (4; 0 bit-bang /
 1 USART3 fast path), vendor `PDI_BIT_US` 0xE1 1-byte PDI half-bit delay
 1..50 us (4, default 1), `PDI_USART_BAUD_KHZ` 0xE2 2-byte BE 50..8000 kHz
 (5, default 2000), `UPDI_BIT_US` 0xE3 1-byte UPDI 8E2 bit time 4..100 us
 (4, default 10), `TPI_DELAY_US` 0xE4 1-byte TPI phase delay 1..20 us
 (4, default 1), and debugWIRE
 `DW_DWDR_ADDR` 0x10 / `DW_SPMCSR_ADDR` 0x11 1-byte I/O addresses <=0x3F (4),
 `DW_EEPROM_REGS` 0x12 four I/O addresses <=0x3F (7), `DW_SPM_PC` 0x13
 2-byte BE full 16-bit word PC 0..0xFFFF (5), `DW_RAMPZ_ADDR` 0x14 1-byte
 I/O address <=0x3F (4; 0 clears/disables, default; >0x3F -> `ILLEGAL_PARAM`), `DW_SPM_DELAY_MS` 0x15 and
 `DW_EEPROM_DELAY_MS` 0x16 1-byte delays 0..50 ms (4, default 5), classic JTAG
 boundary-scan/OCD params `JTAG_BSDL_IR_LEN`/`BSR_LEN`/`OPCODE`/`PART`
 0x30–0x33 and `JTAG_OCDR_ADDR`..`JTAG_EEPROM_READY_TIMEOUT_MS` 0x20–0x2C
 (each sets its override bit; explicit `JTAG_SPMCSR_ADDR` clears the tabulated
 extended-data address), and UPDI section geometry `UPDI_APP_BASE` 0x18, `UPDI_APP_SIZE` 0x19, `UPDI_BOOT_BASE` 0x1A, `UPDI_BOOT_SIZE` 0x1B, `UPDI_FLASH_BASE` 0x1C, `UPDI_FLASH_SIZE` 0x1D (each 4-byte BE, body length 7, default 0 = unset, stored verbatim and validated at CRC/erase use before pin activity). Truncated,
 oversized or unknown params -> `XPRG_ERR_FAILED`; out-of-range values ->
 `XPRG_ERR_ILLEGAL_PARAM` with no partial writes.
* TPI only when `xprogMode == XPRG_MODE_TPI`: `ENTER`/`LEAVE` dispatch
  without an active-session gate; `ERASE`/`WRITE_MEM`/`READ_MEM` validate the
  request length/fields first and then require `progMode ==
  STK_PROGMODE_TPI`, otherwise `XPRG_ERR_FAILED` with no pin activity.
* TPI PHY (`targets/tpi.cpp`, fixed adapter pins): 12-bit frames (start low,
  8 data bits LSB-first, even parity, 2 stop bits high), half-duplex DATA
  driven then released to input pull-up for reads, 1 us HAL phase delays by
  default (`TPI_DELAY_US` 0xE4 selects 1..20 us).
  Response read scans at most 256 clock slots for the start bit
  (`XPRG_ERR_TIMEOUT`), then validates parity + both stop bits
  (`XPRG_ERR_FAILED`).
* TPI `ENTER`: GND output low, VCC output low, 150 ms, RESET/DATA/CLK
  outputs low, RESET high, VCC high, 150 ms, RESET low, 10 ms, 32 HIGH DATA
  clocks, `SSTCS TPIPCR(0x02) <- 0x07`, `SLDCS TPIIR(0x0F)` must read `0x80`
  (else `FAILED`), `SKEY 0xE0` + key `FF 88 D8 CD 45 AB 89 12`, then poll
  `SLDCS TPISR(0x00)` bit 1 (`NVMEN`) at most 100 tries (exhausted →
  `TIMEOUT`). Each RESET toggle with `PARAM_DISCHARGEDELAY` != 0 releases the
  RESET drive, asserts the external 510 Ω discharge sink on D17/PH0 for that
  many ms and releases it before driving the new RESET level (delay 0 bypasses);
  `tpiWriteReset()` latches PORT to the intended level before enabling DDR so
  the driver enable cannot glitch the reset line low (covered by
  `test_tpi_enter.cpp` event replay).
  Success sets `progMode = STK_PROGMODE_TPI`; any failure calls the TPI leave
  cleanup (RESET output high, DATA/CLK inputs, `progMode = NONE`; VCC/GND
  remain driven as set) and returns `FAILED`/`TIMEOUT`.
* TPI `LEAVE`: no protocol frames; RESET output high (then
  switched 510 Ω `PARAM_DISCHARGEDELAY` sink pulse then RESET high), DATA/CLK inputs, `progMode = NONE`,
  response OK. `xprogMode` stays TPI.
* TPI `ERASE`: body len >= 7 `[0x50,0x03,eraseType,addr_be32]`. Programs the
  pointer low 16 bits (`SSTPR+0=0x68` + LSB, `SSTPR+1=0x69` + second byte),
  writes NVMCMD (`SOUT` with `SIO_ADDR(x)=((x&0x30)<<1)|(x&0x0F)`) `0x14` for
  `XPRG_ERASE_CONFIG` else `0x10`, triggers with `SST 0x60` + `0xFF`, polls
  NVMCSR busy bit 7 (`SIN NVMCSR`) up to 200 reads, writes NVMCMD `0x00` and
  polls again. Status OK/TIMEOUT (plus PHY errors).
* TPI `WRITE_MEM`: body len >= 10, `<memType,writeMode,addr_be32,len_be16,
  data[len]>`; requires even `len <= 256` and `10 + len <= msgLength`
  (zero length accepted). Pointer + NVMCMD `0x1D`, then per 2-byte word
  `SST_PI 0x64` + low, `SST_PI 0x64` + high, poll NVMCSR (200 bound); ends
  with NVMCMD `0x00` + poll. Status OK/TIMEOUT; timeout returns immediately
  before no-op cleanup (remaining NVMCMD observed).
* TPI `READ_MEM`: body len >= 9,
  `[0x50,0x05,memType,addr_be32,len_be16]`; requires `len <= 256` (zero
  length still programs the pointer). Pointer, then per byte `SLD_PI 0x24` +
  read response byte; OK response `[0x50,0x05,0x00,data...]` (max body 259);
  errors have no data bytes (`FAILED` parity/stop, `TIMEOUT` missing start).
* PDI/XMEGA only when `xprogMode == XPRG_MODE_PDI`: `ENTER` is not gated;
  `LEAVE`/`ERASE`/`WRITE_MEM`/`READ_MEM`/`CRC` validate length/fields first
  and then require `progMode == STK_PROGMODE_PDI`, else `XPRG_ERR_FAILED` with
  no pin activity. LEAVE clears `progMode`; failed ENTER also clears it.
* PDI PHY (`targets/pdi.cpp`, fixed adapter pins; VCC logical pin 1 forced
  input/high-Z and never driven): 12-bit frames (start low, 8 data bits
  LSB-first, even parity, 2 stop high), clock idle low, data changes on
  falling/sampled on rising edge, 1 us half-bit delays by default
  (`PDI_BIT_US` 0xE1 selects 1..50 us), DATA input pull-up
  for reads, one leading IDLE high bit before every TX frame. Response scan
  is bounded to 256 clock slots (guard + latency): missing start ->
  `XPRG_ERR_TIMEOUT`; parity/stop error -> `XPRG_ERR_FAILED`.
* PDI `ENTER`: GND low, VCC input; CLK high + DATA output low 100 us; DATA
  high delay 20 us; 24 high-DATA clocks (two IDLE frames); DATA input
  pull-up; `STCS RESET(0x01)<-0x59`, `STCS CTRL(0x02)<-0x02` (guard 32
  bits), `KEY(0xE0)` + key `FF 88 D8 CD 45 AB 89 12`; bounded `LDCS
  STATUS(0x00)` poll for bit 1 `NVMEN` (50 ms `halMillis()` deadline +
  2000-attempt cap; exhausted/missing -> `TIMEOUT`, framing -> `FAILED`). On
  failure releases reset key (`STCS RESET 0x00`), tristates DATA/CLK/VCC and
  clears `progMode`; success sets `progMode = STK_PROGMODE_PDI` and holds the
  target reset key.
* PDI `LEAVE`: on active session, polls NVM ready (bounded, best-effort),
  writes `STCS RESET 0x00` + `LDCS RESET` until 0 (up to 10 writes for XMEGA
  silicon retry behaviour), then tristates DATA/CLK/VCC to inputs (GND stays
  low), clears `progMode`, response OK.
* PDI NVM engine (`targets/xmega_nvm.cpp`): NVM register base default
  `0x010001C0` and EEPROM page size default 32 come from `SET_PARAM`;
  4-byte LSB-first addresses; `STS/LDS(4,1)`, pointer direct 0x6B, indirect
  LD 0x20/0x24, REPEAT 0xA0, indirect PI ST 0x64. NVM STATUS busy bit 7 is
  polled bounded by the same 50 ms deadline + 2000-attempt cap (exhausted ->
  `TIMEOUT`).
* PDI `READ_MEM`: body len >= 9 `[memType,addr_be32,len_be16]`; `len <= 256`;
  zero len returns OK with no PDI frames; len 1 uses `STS CMD<-READNVM(0x43)`
  + `LDS(4,1)` + address; len > 1 uses `ST pointer direct`, `REPEAT(len-1)`,
  `LD indirect PI` and streams response bytes; OK response body `3+len` (max
  259), errors have no data bytes.
* PDI `WRITE_MEM`: body len >= 10 `<memType,writeMode,addr_be32,len_be16,
  data[len]>`; `len <= 256`, `10+len <= msgLength`, no even-length
  restriction. APPL/BOOT/USERSIG use page-buffer load/erase (`0x23`/`0x26`)
  + page write (`0x24`/`0x2C`/`0x1A`); EEPROM uses `0x36`/`0x33`/`0x35`;
  writeMode bit0 erases buffer, bit1 commits page. FUSE (`0x4C`) and
  LOCKBITS (`0x08`) are single-byte writes and reject zero length.
  FACTORY_CALIBRATION and unknown types -> `FAILED` without activity.
* PDI `ERASE`: body len >= 7 `[eraseType,addr_be32]`; maps CHIP->0x40,
  APP->0x20, BOOT->0x68, EEPROM->0x30 (special page-buffer-tag + zero-fill
  sequence using `EEPPAGESIZE`, valid 1..256; invalid rejected before pin
  activity), APP_PAGE->0x22, BOOT_PAGE->0x2A, EEPROM_PAGE->0x32,
  USERSIG->0x18. CONFIG and unknown types -> `FAILED` without activity.
* PDI `CRC`: body len >= 3 `[crcType]`; APP->0x38, BOOT->0x39, FLASH/other
  ->0x78; reads DAT0..DAT2 via pointer direct + `REPEAT(2)` + `LD PI` and
  responds `[0x50,0x06,OK, DAT2, DAT0, DAT1]` (LUFA `crc>>16` then low16
  little-endian), 6-byte body; errors no data bytes; malformed len < 3 ->
  `FAILED` without activity.
* UPDI (`targets/updi.cpp`/`updi_nvm.cpp`, selected by `XPRG_MODE_UPDI=3`):
  single-wire open-drain DATA on shield logical pin 3 / bare D42, ~100 kbaud
  nominal (10 us bit time default, 8E2, selectable 4..100 us via
  `UPDI_BIT_US` 0xE3), SYNCH 0x55, ACK 0x40, BREAK/double-BREAK recovery, VCC/CLK/RESET inputs (VCC never driven). `ENTER` does link init
  (`STCS CTRLB=0x08`, `CTRLA=0x80`, `LDCS STATUSA!=0`), reads the 32-byte SIB
  (`0x55 0xE6`) and decodes NVM type 0/2/3/4/5/6 (16-bit datalink for v0,
  24-bit otherwise), checks lock status, supports one-shot
  `CHIP_ERASE_TO_ENTER` unlock via the `NVMErase` key, then `NVMProg ` key +
  reset-pulse NVMPROG entry; locked without the flag returns
  `XPRG_ERR_LOCKED`. `LEAVE` pulses reset and writes CTRLB=0x0C, releases
  pins, and is idempotent/pin-silent when inactive. `READ_MEM` supports
  DATA/SIB, `WRITE_MEM` DATA/flash/EEPROM/userrow/fuse/lock (including
  256-byte chunking for >256-byte flash pages), `ERASE` chip/pages/EEPROM/
  EEPROM page/userrow. Native UPDI NVMCTRL has no CRC or section-erase
  command, so the firmware emulates them using section geometry
  (`UPDI_{APP,BOOT,FLASH}_{BASE,SIZE}` 0x18..0x1D, body length 7, defaults 0;
  auto-populated from the per-device table at ENTER for table parts,
  host-supplied for unknown parts/overrides): `ERASE` APP/BOOT validates geometry/page alignment before pin
  activity, ignores the request address, and performs normal per-version NVM
  page erases in ascending order, stopping on first error; `CONFIG` remains
  FAILED with no activity (no UPDI CONFIG section). `CRC` APP/BOOT/FLASH
  validates geometry strictly before pin activity (unknown `crcType` ->
  FAILED), polls NVM ready, reads the section via `updiReadData` in chunks
  <=256 bytes, computes CRC-16/CCITT-FALSE (0x1021/0xFFFF/no reflection/
  xorout 0, check 0x29B1) read-only and returns `[0x50,0x06,OK,0x00,lo,hi]`.
  12 V UPDI activation is a one-shot `XPRG_PARAM_12V_UPDI_ACTIVATION` (0x07)
 flag with `UPDI_HV_PULSE_US` (0x1E, 100..1000 us, default 500); ENTER pulses the documented external HV-UPDI adapter path (shield 4053 pin 4 route or bare D39/D40 reset-driver output) and never applies 12 V directly to DATA. NVM polling is bounded (500 reads/200 ms) and ASI status polls bounded (1200 read cap).
* TPI hardware-USART fast path (`test_tpi_usart.cpp`): vendor XPROG SET_PARAM
  `TPI_USART (0xE5)` accepts 0 (default bit-bang) / 1 (USART3 sync 8E2
  master on D14/D15 + XCK3 TQFP pin 65) and rejects other values/lengths;
  `TPI_USART_BAUD_KHZ (0xE6)` selects 50..2000 kHz (default 1000 kHz) and the
  configured Hz reaches `halTpiUsartBegin(baudHz)`. Tests cover default and
  500/1000/2000/50 kHz calls, ENTER / READ_MEM / WRITE_MEM / LEAVE through a
  byte-level USART TPI responder, XPROG DATA/CLK pins left inputs, timeout
  cleanup and RX framing/parity/overrun error mapping to FAILED; runs on both
  frontends.
* UPDI 12 V HV activation (`test_updi_hv.cpp`): `12V_UPDI_ACTIVATION (0x07)`
  accepts 0/1 (one-shot armed/cleared; >1 ILLEGAL_PARAM; malformed FAILED) and
  `UPDI_HV_PULSE_US (0x1E)` 2-byte BE 100..1000 us (default 500; out-of-range
  ILLEGAL_PARAM, no pin activity). Armed ENTER checks shield 4053 select route
  to ZIF pin 4 + D9 active-low pulse width + VPP_CSENSE fault abort/cleanup,
  bare D40 sink-off/dead-time/D39 pulse/high-Z release/no DOM overlap, normal
  UPDI BREAK/link/SIB/key flow after the pulse, one-shot consumption on the
  next ENTER, LEAVE HV release and no target VCC drive.
* PDI hardware-USART fast path (`test_pdi_usart.cpp`): vendor XPROG SET_PARAM
  `PDI_USART (0xE0)` accepts 0 (default bit-bang) / 1 (USART3 sync 8E2
  master on D14/D15 + XCK3 TQFP pin 65) and rejects other values/lengths;
  `PDI_USART_BAUD_KHZ (0xE2)` selects 50..8000 kHz (default 2000 kHz) and the
  configured Hz reaches `halPdiUsartBegin(baudHz)`. Tests cover default 2 MHz
  and 500/1000/4000/50/8000 kHz calls, ENTER / single LDS read /
  REPEAT+LD_PI read / LEAVE, timeout cleanup and RX framing/parity/overrun
  error mapping to FAILED; AVR HAL configures USART3
  UBRR3=F_CPU/(2*baud)-1 (clamped 0..4095), UMSEL30=1 (synchronous), UPM31=1/
  UPM30=0 (even parity), 2 stop, UCPOL3=1, clears PRUSART3 and performs the
  100 us/20 us/24 idle-clock PDI enable with idle delay
  max(20 us, ceil(32e6/baud)).
* JTAG (`targets/jtag_tap.cpp`/`jtag.cpp`/`classic_jtag.cpp`, selected by
  `XPRG_MODE_JTAG=1`): shield logical pins 5 TCK/PF5, 6 TMS/PF6, 7 TDI/PF7,
  8 TDO/PK0, 40 GND/PB0; bare D4 TCK/PG5, D5 TMS/PE3, D6 TDI/PH3, D7
  TDO/PH4; VCC pin 1/placeholder 19 is input/no-op and never driven. TAP
  bit-bang half-period from `XPRG_PARAM_JTAG_HALF_US` (1..50 µs, default
  2 µs ≈ 250 kHz), 5+1 TMS clocks reset, default IDCODE read (LSB=1, Atmel
  0x01F) validated and stored; vendor GET_IDCODE subcmd 0x10 returns
  big-endian IDCODE while active. Multi-device chain (`JTAG_CHAIN_LEN`
  1..16, `JTAG_CHAIN_POS` from TDO): IR scans 4*N bits with BYPASS=0xF on
  non-target devices, DR scans W+(N-1) bits with target data at offset pos,
  streaming scans and 32*N post-reset IDCODE reads extract only the target at
  offset pos. Variant 2 (default XMEGA): IR PDICOM=7, 9-bit even-parity
  frames, two BREAK frames at ENTER and on receive resync, DELAY retried
  (256 attempts/50 ms), EMPTY/parity -> FAILED, shared `xmega_nvm` engine
  over JTAG transport (NVMBASE/EEPPAGESIZE, read/write/erase/CRC); variant 1
  classic AVR: AVR_RESET=1, PROG_ENABLE=0xA370, 15-bit PROG_COMMANDS
  (Table 130), chip erase only, flash page PROG_PAGELOAD/PAGEREAD with
  table-selected `JTAG_PAGE_MODE=1` virtual page registers (continuous stream,
  8-bit read latency; only valid when the target is first-in-chain/closest to
  TDI, `chainPos == chainLen-1`, with mode-1 flash `WRITE_MEM`/`READ_MEM`
  rejected before pin activity at any other chain position) or
  `JTAG_PAGE_MODE=2` 8-bit Flash Data Byte Register
  (one 8-bit DR scan per byte, low/high alternation, 13 TCK cycles between
  Update-DRs, immediate Capture-DR read, odd-offset/unaligned slice
  extraction) and table-selected `JTAG_PAGESIZE` page size, EEPROM page chunks
  with `EEPPAGESIZE`, fuse 0/1/2, lock, FACTORY_CALIBRATION addresses 0..2
  signature and 0x100 OSCCAL, poll result bit9 bounded 50 ms/1000 scans,
  CRC -> FAILED. At classic programming/BS/OCD ENTER the IDCODE-selected
  table row fills page/mode/EEPROM/OCD/SPM/BSDL fields (host `SET_PARAM`
  overrides win; unknown Atmel IDCODEs leave selection empty and keep host
  values); `GET_DEVICE` kind 4 reports it. Gating/malformed/range errors
  rejected before pin activity; LEAVE requires active classic
  programming/OCD session, clears programming state/table selection/reset and
  releases pins (VCC never driven). Classic AVR boundary scan (vendor
  `BS_*` 0x30–0x34, `jtag_bsdl.*`, params `JTAG_BSDL_IR_LEN`/`BSR_LEN`/
  `OPCODE`/`PART` 0x30–0x33 as host overrides): `BS_ENTER` validates config +
  Atmel IDCODE, clears previous selection and applies the built-in
  55-signature/81-part table (54 rows / 80 parts carry BSR/IR/opcodes from
  `tools/classic_jtag_bsdl.json`; ATmega406 stores `bsBsrBits=0` and needs a
  host BSR length)
  before resolving BSR (explicit host length wins; ATmega128 `0x9702`=205,
  ATmega16 `0x9403`=141, ATmega16U4 89, ATmega324PB 59, ATmega406 no BSR ->
  host override required; chains require 4-bit IR), `BS_LOAD_IR` class 0..5
  (USERCODE rejected until host supplies opcode), `BS_SCAN_DR` 1..1024 bits
  raw LSB-first with exact byte length, `BS_SCAN_IR` raw IR length 1..32,
  idempotent pin-silent `BS_LEAVE` clearing selection; separate session from
  programming/OCD (`progMode == NONE`, `GET_DEVICE` still allowed).
  Classic AVR OCD debugger (vendor `OCD_*` 0x40–0x4F, `jtag_ocd.*`, params
  `JTAG_OCDR_ADDR`..`JTAG_EEPROM_READY_TIMEOUT_MS` 0x20–0x2C plus
  `JTAG_OCD_REVISION` 0x2D): IR 0x08 Force Break/0x09 Run/0x0A Execute/
  0x0B Access OCD Registers/0x0C AVR_RESET; generic OCD revision profiles
  1..4 keyed only by table `ocdRev`/override, resolved immediately after
  IDCODE validation before any wire operation (unknown IDCODE needs explicit
  revision; only rev2 is hardware-validated, rev1 experimental rev2-like
  without BREAK software breakpoints, rev3/4 OpenMUPP host-model sequences:
  32/38-bit IR 0x0A, PC-11 WDR/EIND/EIJMP writeback, nonzero-field flash
  reads, rev4 regs4..7 and 22-bit flash words, idle 0xC000/step 0xA000 BCR).
  Registers are strict 21-bit two-scan reads/writes (no 5-bit latch) with
  reg0 second scan after OCDR; status record `[state,cause,pc_hi,pc_lo]`
  (16-bit API even though rev4 wire field is 22-bit), causes STOP/SW_BREAK/
  HWBP/RESET/STEP/FLOW/FORCE, flags TIMERS(`RUNTIMER`)/FLOW(`EN_FLOW`);
  ENTER applies the IDCODE-selected table row (OCDR/SP/SPMCSR low-I/O or
  extended-data written with one-word ST X/RAMPZ/EEPROM/SPM_PC/EEPROM page
  size/ocdRev) with host overrides winning, LEAVE clears selection and
  resumes cleanly, GET_STATUS/HALT/CONTINUE/STEP/RESET/READ_PC/WRITE_PC
  (rev1/2 IJMP Z-2; rev3/4 OpenMUPP EIJMP sequence)/RUN_TO/WAIT_STOP/
  EXEC_INSTR (one-word only; rev1/2 exact cycles, rev3/4 one RTI TCK and
  OpenMUPP field drift), SET/GET_HWBP slots 0 PSB0/1 PSB1/2 PDMSB/3 PDSB
  with program/data read/write/access modes and slot-3 range modes (mask in
  PDMSB under BMASK -> mutually exclusive with slot 2), raw READ/WRITE_OCD_REG,
  debug READ_MEM/WRITE_MEM for DATA/JTAG_REGS/APPL/BOOT/EEPROM with CPU
  context save/restore (incl. EIND on rev3/4), flash profile-specific IR 0x0A
  reads (rev1/2 direct 32-bit, rev3/4 two-scan field path; no injected
  LPM/ELPM) and SPM full/partial RMW page writes (SPMCSR/SPM_PC/optional
  RAMPZ; rev3/4 re-load PC before each SPM), EEPROM EECR byte reads/writes
  with EEPM modes 0/1/2, page-size chunk grouping, EEPE busy ready polling
  (busy-poll count, stuck-busy poll timeout returning `XPRG_ERR_TIMEOUT`,
  timeout-0 delay-only), EERE 4-cycle latency, fuse/lock/etc rejected during
  debug; genuine limits (OCDEN fuse + lock bits clear, 16-bit vendor PC/status
  and SPM_PC API -> >64K-word parts tabulate SPM_PC=0 so flash writes fail
  cleanly while rev4 reads use full 22-bit word addresses, rev3 16-bit field
  rejects >0xFFFF words and 128 KiB word 0 (OpenMUPP #105), OpenMUPP #123
  last-word PC wrap, rev1/3/4 lack firmware hardware validation, 4
  comparators, byte-wise EEPROM, USERCODE/cell mapping host-supplied, and
  ATmega406 storing no BSR and needing a host BSR length) documented in
  `docs/protocol-reference.md`.
* debugWIRE (`targets/debugwire.cpp`, selected by `XPRG_MODE_DEBUGWIRE=4`,
  `STK_PROGMODE_DEBUGWIRE`): ENTER auto-detects the `0xF3` signature and
  populates `FLPAGESIZE`/DWDR/SPMCSR/EEPROM regs/SPM PC/RAMPZ/EEPROM page+mode
  from the built-in table (host overrides win; unknown signatures keep
  host-supplied values; EEARH=0 skips the EEARH write; ATtiny2313/2313A probe
  DWDR `0x1F`/`0x27`); dedicated open-drain pin `DEBUGWIRE_PIN_DATA`
  (shield IDC06 RESET J9 pin 5 = logical 44/PB4 via 4053 / bare D2/PE4 logical 39), VCC/CLK unused
  inputs (never drive VCC/high), 3 ms BREAK + bounded 0x55 auto-baud
  (4..200 us bit time, 2 attempts), 8N1 TX/RX with collision-on-release and
  stop validation; ENTER/LEAVE (active LEAVE sends 0x06 and restores
  RESET/ISP; inactive LEAVE idempotent/pin-silent); `READ_MEM`/`WRITE_MEM`
  for vendor `DEBUGWIRE_ID (0x09)` signature via 0xF3, `DEBUGWIRE_REGS (0x0A)`
  r0..r31 via C2 05/01, DATA SRAM via C2 00/04, APPL/BOOT flash LPM/ELPM+SPM
  pages (D0 full 16-bit boot PC, SPMCSR PGERS/SPMWRT/RWWSRE, D2 0x23/0x33
  sync; >64 KiB with `DW_RAMPZ_ADDR` configured uses ELPM r0,Z+ 0x9007 and
  RAMPZ:Z SPM with RAMPZ reloaded per 64 KiB read chunk and per SPM phase,
  24-bit byte range 0..0xFFFFFF), partial/unaligned flash page writes via
  debugWIRE read-modify-write (full aligned pages skip readback; cross-page
  requests rejected before pin activity), and EEPROM EEAR/EECR/EEDR
  instruction sequences with EEPM modes 0 (atomic), 1 (erase-only) and 2
  (write-only), host page-size grouping, bounded EEPE ready polling and
  timeout-0 legacy delay fallback; flash page writes save/restore SREG around
  the ADIW/Z loop; post-SPM/EEPROM delays come from
  `DW_SPM_DELAY_MS`/`DW_EEPROM_DELAY_MS` (0..50 ms, default 5, 0 skips);
  ERASE/CRC/FUSE/LOCK/USERSIG return FAILED without pin activity. Tests cover
  auto-baud at 8/16/128 us, two-stage DWEN power-cycle, ID/registers/SRAM/
  flash/EEPROM, RAMPZ validation and >64 KiB reads/writes, partial pages and
  rejection paths, SPM PC 0x8000..0xFFFF, corruption/collision/timeout/drop,
  both frontend pin maps, no drive-high/VCC drive; debugger/OCD tests cover
  `DW_*` halt/continue/step/reset/PC/HWBP/EXEC_INSTR/BREAK/WAIT_STOP/LEAVE
  with one hardware comparator shared with run-to-cursor and single-step (no
  multi-comparator hardware breakpoint set; GDB exposes one `Z1` slot).
* Profiles/signatures: package index 11 is the XPROG adapter profile
  (`size=40,GND1=40,VCC1=1,HVPP/RESET=4,MOSI=0,MISO/DATA=3,SCK/CLK=2,XTAL=0`),
  bare fixture stays index 10, existing TPI profiles 8/9 stay. New signature
  entries map ATtiny4/5/9/10/20/40 to profile 11 (ATtiny102/104 stay 8/9).

**Hardened ISP protocol behavior (locked by `test_isp_validation.cpp`,
`test_isp_program_read.cpp`, `test_isp_multi_poll.cpp`,
`test_isp_limp_sck.cpp`, updated UI-trace baseline and Python sim tests):**

* Frontend behavior: ISP handlers (`cmd_isp.cpp`), helpers (`isp.cpp`) and
  the bit-banged SPI driver (`bitbang_spi.cpp`) are compiled on both
  frontends. On bare the direct D50-D53 header always uses
  `targetISP = IDC06` (logical 24 RESET=PB0, 25 MOSI=PB2, 26 MISO=PB3,
  27 SCK=PB1), skips `setupISP` package/power-pin setup on ENTER, and its
  LEAVE releases only those pins/hardware SPI without calling `setupISP(false)`.
  Target VCC is external; software-SPI limp mode uses the same four pins.
  `tools/check_size.py` no longer forbids protocol symbols on bare. UI
  helpers `signatureReadISP`/`signatureReadOLD` still compile/link and work
  on both frontends under the hardened validation.
* Gating: all ISP data/control commands `0x11-0x1D` (including
  `LEAVE_PROGMODE_ISP`) require `Session::progMode == STK_PROGMODE_ISP`,
  otherwise `STATUS_CMD_FAILED` + `STKError = cmd` with no pin/SPI activity.
  `ENTER_PROGMODE_ISP` is not gated; its normal 20 ms delay, reset sync loop
  and `uiTraceHex(loops, '#')` are unchanged (polling exhaustion now enters
  the limp-mode fallback described below and ends in `STATUS_CMD_FAILED` if
  all retries fail). Shield selects ZIF40/IDC06 from `currentMCUpackage`;
  bare always selects IDC06.
* Validation before any field read/pin/SPI activity (malformed → `0xC0`,
  `STKError = cmd`, no activity, address/state unchanged): ENTER_ISP >= 12;
  LEAVE_ISP >= 1; CHIP_ERASE_ISP >= 7 (`eraseDelay` body[1], `pollMethod`
  body[2], 4 command bytes body[3..6]); PROGRAM_FLASH_ISP >= 10 + even size +
  `10 + size <= msgLength` (data at 10); READ_FLASH_ISP >= 4 + even size +
  size <= 272; PROGRAM_EEPROM_ISP >= 10 + `10 + size <= msgLength` (data at
  10, any size); READ_EEPROM_ISP >= 4 + size <= 272; PROGRAM_FUSE_ISP /
  PROGRAM_LOCK_ISP >= 5 (4 command bytes body[1..4]); READ_FUSE_ISP /
  READ_LOCK_ISP / READ_SIGNATURE_ISP / READ_OSCCAL_ISP >= 6 with `pollIndex`
  body[1] in 1..4; SPI_MULTI >= 4, `4 + numTX <= msgLength`,
  `3 + numRX <= 275`, `rxStart <= numTX`.
* Extended address (`ispLoadExtendedAddress`, ScratchMonkey
  `LoadExtendedAddress`): highBits = `STKP_address >> 16`; when
  `(highBits >> 8) != (highBits & 0xFF)`, send `[0x4D, 0x00,
  highBits & 0x7F, 0x00]`, then normalize `STKP_address` high bits to
  `0x80 | (highBits & 0x7F)` mirrored into both bytes (e.g. word address
  `0x00010000` → `0x81810000`). No `0x4D` for <=64K word addresses or already
  mirrored high bytes (e.g. `0x0101`). Called once at start of
  PROGRAM_FLASH_ISP, READ_FLASH_ISP, PROGRAM_EEPROM_ISP, READ_EEPROM_ISP;
  crossing `0xFFFF -> 0x10000` mid-loop does not send a mid-loop `0x4D`
  (ScratchMonkey parity).
* Program memory (`programMemory`, ScratchMonkey `ProgramMemory`): FLASH
  sends word pairs `cmd1` then `cmd1 | 0x08` at the same 16-bit address (page
  and word modes) and increments `STKP_address` by `size/2` words in both
  modes; EEPROM sends one `cmd1` byte transfer per address and increments by
  `size` bytes. Page commit when `(mode & 0x81) == 0x81` sends `cmd2` at the
  captured start address (`startAddress >> 8`, `startAddress & 0xFF`) then
  `mode >>= 3` maps page bits 4..6 to termination bits 1..3; page mode
  without write bit has no commit or termination; word mode uses bits 1..3
  directly. Terminations: bit1 timed `halDelayMs(cmdDelay)`; bit2 value poll
  via `cmd3` at the start address comparing `pollVal1` (flash, body[8]) or
  `pollVal2` (EEPROM, body[9]) — if `pollVal == body[10]` (first data byte)
  only `halDelayMs(cmdDelay)` is done; else bounded poll with timeout
  `STKP_timeout ? STKP_timeout : 200` ms; bit3 RDY/BSY poll via
  `ispPollReady` (`0xF0 00 00 00`, nonzero = ready) with timeout
  `STKP_timeout ? STKP_timeout : 100` ms. All polls use wrap-safe
  `halMillis()` with a 10 µs gap and respond `STATUS_RDY_BSY_TOUT` +
  `STKError = cmd` on timeout (very small timeout windows follow millisecond
  granularity, i.e. expire at the first millis tick >= timeout).
* CHIP_ERASE_ISP: sends body[3..6]; `pollMethod == 1` uses bounded
  `ispPollReady(100 ms)` and `STATUS_RDY_BSY_TOUT` on timeout; otherwise
  delays `eraseDelay` ms when nonzero; success `STATUS_CMD_OK`. Fixes the old
  `100 * eraseDelay` false-timeout/underflow logic.
* Read memory: `cmd | 0x08` high-byte transfer at the same address for each
  flash word (address incremented after the pair); EEPROM one transfer per
  byte; response body layout unchanged (`[cmd, OK, data..., OK]`, max 272 data
  → 275 bytes).
* READ_FUSE_ISP / READ_LOCK_ISP / READ_SIGNATURE_ISP / READ_OSCCAL_ISP send
  body[2..5] and return the response byte at relative index `pollIndex - 1`
  (ScratchMonkey `SPITransaction(cmd, pollIndex-1)`); READ_SIGNATURE stores
  `signature[body[4]]` for body[4] <= 2. Response shape remains
  `[cmd, OK, value, OK]`; PROGRAM_FUSE/LOCK send body[1..4], wait 20 ms and
  reply `[cmd, OK, OK]`.
* SPI_MULTI: sends `numTX` TX bytes; captures up to `numRX` responses starting
  at transfer index `rxStart` among the TX transfers, then clocks extra zero
  bytes until `numRX` is captured; response `[cmd, OK, rxCount bytes..., OK]`
  with `msgLength = 3 + rxCount` (`numRX=0` → `[cmd, OK, OK]`).
* Shared helpers (`isp.h/cpp`): `spi_transfer` (limping software SPI when
  `ispLimpStep != 0`, else IDC06 hardware SPI or ZIF40 bit-banged),
  `spi_transaction(sendData, responseIndex=3)` / 4-byte overload,
  `ispLoadExtendedAddress`, bounded `ispPollReady` / `ispPollValue`.
* SCK duration (`PARAM_SCK_DURATION_VAL`, default 4) via `ispSckClockHz()`:
  value `0` → 2 MHz (16 MHz / 8), `1` → 500 kHz (16 MHz / 32), anything else
  (default 4, 2-byte `0xC0` values) → 125 kHz (16 MHz / 128). Nominal target
  clock (AVR `SPISettings` may quantize). IDC06 hardware path configures
  `halSpiBeginTransaction(clockHz)` / `SPISettings(clockHz, MSBFIRST,
  SPI_MODE0)` at ENTER; ZIF40 calls `virtualSpi().beginTransaction(
  vSPISettings(ispSckClockHz(s), ...))` so `BitBangedSPI::pulseWidth` is
  4 µs (125 kHz) or 1 µs (500 kHz / 2 MHz) per half-cycle. Values set by
  `CMD_SET_PARAMETER` (1-byte `0x98` or 2-byte `0xC0`) apply on the next
  `ENTER_PROGMODE_ISP`.
* Software-SPI limp mode (ScratchMonkey `SMoHWIF_ISP` parity, bounded):
  `Session::ispLimpStep` (1 byte, default 0) is 0 on the normal path, 1
  after `ispEnterSoftwareSpi()` and 2..7 during retries
  (`ispSlowdownSoftwareSpi` pre-increments and returns false at >= 8), reset
  to 0 on LEAVE/failure. Normal polling (`pollIndex` 3 or 4) that never
  matches `STKP_pollValue` switches to GPIO bit-bang software SPI on the
  active logical pins (IDC06 MOSI/SCK/MISO pins 43/42/44, ZIF40 package
  MOSI/MISO/SCK); hardware SPI is ended (or `virtualSpi().end()` for ZIF40)
  on the switch. Each retry (steps 2..7) does: RESET high/inactive, SCK low,
  `DelayMs(50)`, RESET low/active, `DelayMs(50)` (ScratchMonkey `delay(50)`;
  normal path keeps its 20 ms + 100 µs timing), then sends the four command
  bytes in SPI mode 0 MSB-first using the ScratchMonkey software transfer
  loop: MOSI setup, delay quarter-cycle, SCK high, delay quarter-cycle,
  sample MISO, delay quarter-cycle, SCK low, delay quarter-cycle, where
  quarter-cycle = `1 << step` µs = 4, 8, 16, 32, 64, 128 µs (four delays per
  bit, 128 delays per 4-byte transfer). `pollIndex` 3 captures byte 3,
  `pollIndex` 4 captures byte 4. Max 6 retries; on success `progMode` stays
  ISP and all later transactions (`spi_transaction`, reads, `SPI_MULTI`,
  polls) keep using the software path at the working step until LEAVE. On
  exhausted retries pins are released to safe inputs, `progMode = NONE`,
  `STKError = cmd` and the reply is `STATUS_CMD_FAILED` (ScratchMonkey
  parity, replacing the old `STATUS_CMD_TOUT` on exhausted polling); the
  legacy non-pollIndex path is unchanged. `LEAVE_PROGMODE_ISP` uses the
  shared `releaseIspPins()` (reset inactive, end still-active hardware SPI,
  `virtualSpi().end()`, pins to inputs, `setupISP(false)`, limp step 0).
* Clock output: ScratchMonkey's 1 MHz slave-clock output is intentionally
  **not** auto-enabled by `ENTER_PROGMODE_ISP`. The programmable AVR068/STK500
  oscillator (`PARAM_OSC_PSCALE`/`PARAM_OSC_CMATCH`; STK500_2 `fsys=7.3728 MHz`
  target `7,372,800/(2*ps*(cmatch+1))`, default 1/80 = 45,511.1 Hz, converted
  to the closest 16 MHz Timer1 prescaler/OCR1A = `/1`, cmatch 175, 45,454.5 Hz
  actual) is started/updated only by host SET or the shield UI helper on
  the dedicated D13/PB7 clock-out pin (logical 47; Timer1 OC1C hardware on
  both frontends). The shield manual `xtalSetup(p)` helper remains available
  for arbitrary ZIF pins via the Timer2 ISR fallback (OCR2A clamped to a
  >=32-cycle timer period), and D11/`KEY_DOWN` is no longer used for clock
  output. `CMD_OSCCAL` uses Timer4 for the AVR053 calibration clock.

**Hardened HVPP command behavior (locked by `test_hvpp_correctness.cpp`,
`test_hvpp_program_sequences.cpp`, `test_hvpp_control_stack.cpp`,
`test_hvpp_timing.cpp`, `test_hvpp_data_bus.cpp`,
`test_hvpp_protocol_completeness.cpp`, `test_frontend_bare_vcc.cpp`, updated
hardware baseline tests and Python sim tests):**

* PP-mode gating: every PP data/control command (0x22-0x2C) and
  `LEAVE_PROGMODE_PP` require `Session::progMode == STK_PROGMODE_HVPP` (set by
  `ENTER_PROGMODE_PP`); otherwise `[cmd, 0xC0]` + `STKError = cmd` with no pin
  activity. `LEAVE_PROGMODE_PP` outside HVPP mode is rejected (explicit
  gating); normal enter → leave works.
* Body-length/field validation before any pin activity: ENTER_PP >= 8
  (no-package `STATUS_CMD_TOUT` and entry timing unchanged), LEAVE_PP >= 1,
  CHIP_ERASE_PP >= 3, PROGRAM_FLASH_PP >= 5 (+ even size, `5 + size <=
  msgLength`, page bit0 required; word mode cleanly rejected with
  `STATUS_CMD_FAILED`), READ_FLASH_PP >= 3 (+ even size <= 272 so response
  body <= 275 bytes), PROGRAM_EEPROM_PP >= 5 (+ `5 + size <= msgLength`,
  page-load or commit bit required; 0xC0 commit-only hosts accepted),
  READ_EEPROM_PP >= 3 (+ size <= 272), PROGRAM_FUSE_PP >= 5 (+ fuse index
  0..3 low/high/ext/ext2, bounded by legacy `deviceFuseBytes` when 0x04
  loaded), READ_FUSE_PP >= 2 (+ fuse index 0..2; index 3 rejected), PROGRAM_LOCK_PP >= 5,
  READ_LOCK_PP/READ_SIGNATURE_PP/READ_OSCCAL_PP >= 2. Malformed requests
  return `[cmd, 0xC0]`, latch `STKError = cmd`, and leave pins/state untouched.
  ENTER_PP rejects target voltage <4.5 V (shield ADC / bare PARAM_VTARGET
  emulation) before pin activity; failed entry (HV fault or RDY timeout)
  returns `STATUS_CMD_FAILED` (never `STATUS_RDY_BSY_TOUT`), sets STKError,
  leaves `progMode = STK_PROGMODE_NONE` and releases HV/reset/bus (HVPP-01).
  `PARAM_HVPP_ENTRY_ALT` (0x2B, 0/1) selects generic DS8160 alternate entry;
  on a VCC-less frontend (bare default) it fails with no activity (HVPP-06).
* Poll semantics (`targets/hvpp.cpp::ppWaitReady`): `pollTimeoutMs == 0`
  skips polling and succeeds immediately (no delay even if RDY is low);
  otherwise RDY is polled every 10 µs until high (immediate OK when already
  high) or the accumulated wait reaches `pollTimeoutMs * 1000 µs` exactly,
  then `STATUS_RDY_BSY_TOUT` + `STKError = cmd`. Used by chip erase, program
  flash/EEPROM, program fuse and program lock. ENTER_PP entry wait is unchanged.
* PROGRAM_FLASH_PP: commit high-address byte comes from the page's start
  address (`startAddress >> 8`), not the incremented `STKP_address`;
  `STKP_address += size/2`; commit uses `loadAddress(high)` for the start high
  byte (BS2=0, BS1=1) then the stack `kCommitData` low pattern (WR low, XA
  idle, BS1=BS2=0); `loadCommand(0x00)` is always sent at the end (even on
  timeout) to leave flash programming mode; mode bit 0x40 is accepted as a
  harmless hint.
* PROGRAM_EEPROM_PP: per-byte `loadAddress(low)`, `loadData(low)`,
  `pageLoad(low)`; commit on mode bit 7 uses the stack `kCommitData` low
  pattern (BS1=BS2=0, XA idle; 0xC0 tolerated); `loadCommand(0x00)` is always
  sent at the end (also on timeout); address increments per byte.
* PROGRAM_LOCK_PP: commit via `commitWrite(pulseWidth, low)` (kCommitData low
  drives WR low with BS1=BS2=0, XA idle).
* Fuse/lock BS2/BS1 mapping (ATmega64A datasheet): write fuse index 0 Low
  BS2=0,BS1=0; 1 High BS2=0,BS1=1; 2 Extended BS2=1,BS1=0; 3 Ext2 BS2=1,BS1=1
  (byteSel ext2, HVPP-08); after a fuse write the stack kDone low pattern is
  applied to restore BS1=0,BS2=0. Read fuse/lock: index 0 Low BS2=0,BS1=0;
  1 High BS2=1,BS1=1 (byteSel ext2); 2 Extended BS2=1,BS1=0 (byteSel ext);
  3 Ext2 BS2=0,BS1=1 (byteSel high, remaining selector); lock BS2=0,BS1=1
  (byteSel high).
* `readByte` tri-states DATA, loads kLoadData byteSel, enables read via
  kEnableRead byteSel (OE low), waits >=1 µs OE access (settle + access delay),
  samples the data bus, ends with kDone low (OE high, BS idle) and restores
  DATA to output/idle 0x00 (HVPP-09); timing/trace covered by fuse/lock/
  control-stack/read tests and the completeness suite.

**Control-stack-driven HVPP bus engine (locked by
`test_hvpp_control_stack.cpp` and updated branch-5 trace tests):**

* 32-byte control stack (AVR068 / ScratchMonkey `pp_controlstack`): 8
  operation groups x 4 byte-select entries (`HVPP_BS_LOW`=0, `HVPP_BS_HIGH`=1,
  `HVPP_BS_EXT`=2, `HVPP_BS_EXT2`=3): `kLoadAddr`=0, `kLoadData`=4,
  `kLoadCommand`=8, `kDone`=12, `kCommitData`=16, `kEnableRead`=20,
  `kPageLoad`=24, `kInit`=28; entry index = group + byteSel.
* Fallback: `controlStackLoaded == false` (default; `controlStack` stays
  zero) uses the built-in PROGMEM default stack: `0x0e,0x1e,0x0f,0x1f,
  0x2e,0x3e,0x2f,0x3f, 0x4e,0x5e,0x4f,0x5f, 0x6e,0x7e,0x6f,0x7f,
  0x66,0x76,0x67,0x77, 0x6a,0x7a,0x6b,0x7b, 0xbe,0xfd,0x00,0x01,
  0x00,0x00,0x00,0x00` (standard ATmega8/64/ATmega328). After
  `SET_CONTROL_STACK` (`controlStackLoaded == true`) the uploaded bytes are
  used as-is, even when nonstandard; an all-zero uploaded stack drives all 7
  HVPP controls low (documented, not sanitized).
* Byte layout (signal levels, not inverted): bit0 BS2, bit1 unused/ignored,
  bit2 OE, bit3 WR, bit4 BS1, bit5 XA0, bit6 XA1, bit7 PAGEL.
  `applyHvppControls()` is strobe-safe/phased: release active strobes while
  holding BS/XA, update non-strobe fields with strobes inactive, assert new
  strobes, each phase settling with a real >=1 µs delay (AVR `halDelayUs(1)`
  uses a real 2 µs minimum instead of Arduino's no-op delayMicroseconds(1)).
  Bare fixed controls (PORTC bits 0..6) use one atomic `frontendFastControlWrite`
  port write per phase; shield/nonstandard maps fall back to ordered per-pin
  writes (BS2,BS1,XA0,XA1 then PAGEL,OE,WR), always rewriting all 7 pins per
  phase (no stale state). Custom stacks with differing BS bits and
  `pageLoad(low)` preserve DS8160 Table 32-7 setup/hold/width timing.
* Primitives (`targets/hvpp.cpp`): `loadCommand` = data output, kLoadCommand
  low, XTAL pulse (setup/high/low/hold >=1 µs phases); `loadAddress`/`loadData`
  = data output, kLoadAddr/kLoadData byteSel, XTAL pulse; `pageLoad` =
  kPageLoad byteSel then kDone byteSel (PAGEL release holds BS/XA before
  kDone); `commitWrite` = kDone byteSel, kCommitData byteSel, pulse delay (ms
  or 1 µs), kDone byteSel; `readByte` = DATA input, kLoadData byteSel,
  kEnableRead byteSel (OE low), >=1 µs access wait, data sample, kDone low
  (OE high with release settle), DATA restored output/idle 0x00.
* Command byteSel usage (default stack patterns): flash per word
  `loadAddress(low)`, `loadData(low)`, `loadData(high)`, `pageLoad` high
  (`0xfd`/`0x7e`), commit `loadAddress(high)` (`0x1e`) then `commitWrite(low)`
  (`0x6e/0x66/0x6e`), end `loadCommand(0x00)`; EEPROM per byte
  `loadAddress(low)`/`loadData(low)`/`pageLoad(low)` (`0xbe/0x6e`), commit
  low; chip erase `commitWrite(pulseWidth, low)`; lock program `commitWrite
  (pulseWidth, low)`. Read flash/EEPROM load the read command once
  (`0x02` / `0x03`) and cache the address high byte per 256-address page
  (prevPage sentinel `0x100`, so first page high `0xFF` is loaded; reloaded on
  page change such as `0x00FF -> 0x0100`); per word/byte `loadAddress(low)`
  then `readByte` (flash low+high, EEPROM low). Zero-size reads stay bus
  no-ops with the same 3-byte body; data/response/`STKP_address` behavior is
  unchanged.
* Fuse/lock byteSel (ATmega64A datasheet BS2/BS1): write fuse index 0 Low
  low `0x66` BS2=0,BS1=0; 1 High high `0x76` BS2=0,BS1=1; 2 Ext ext `0x67`
  BS2=1,BS1=0; 3 Ext2 ext2 `0x77` BS2=1,BS1=1; after commit kDone low
  (default `0x6e`) restores BS1=BS2=0.
  Read fuse: index 0 Low low `0x6a` BS2=0,BS1=0; 1 High ext2 `0x7b`
  BS2=1,BS1=1; 2 Ext ext `0x6b` BS2=1,BS1=0; index 3 rejected FAILED (no ext2
  read selector; lock read high `0x7a` BS2=0,BS1=1); signature low `0x6a`;
  OSCCAL high `0x7a`.
* >64 KiB extended address (HVPP-07): `CMD_LOAD_ADDRESS` bit31 marks an
  extended address (bits23..16 = ext byte, bits15..0 = low/high address);
  `STKP_address` preserves bit31 across increments; PP flash/EEPROM
  program/read load the ext byte via stack kLoadAddr EXT (`HVPP_BS_EXT`) on
  demand and reload when it changes (including 0x1FFFF->0x20000 window
  crossing); <=64 KiB traces (ATmega64A) stay unchanged.
* ENTER_PP timing (fields in protocol ms unless noted): `toggleVtg != 0`
  power-cycles target VCC off -> `DelayMs(powerOffDelay)` if nonzero -> on via
  shield ZIF VCC1/VCC2 pins (`drivesVcc=true`) or the optional bare D3/PE5
  load switch (`hasVccSwitch=true` with `-DATMEGAPROG_BARE_VCC_SWITCH=1`);
  `toggleVtg == 0` powers VCC on with no off pulse, and bare without the
  optional switch leaves permanent external VCC untouched (hardware
  constraint). `stabDelay` adds `DelayMs(stabDelay)` when nonzero after the
  always-kept 100 µs power-up stabilization (both frontends). `progModeDelay`
  is honored as `DelayMs(progModeDelay)` after successful RDY-ready entry
  before OK. Ordering: apply kInit stack pattern + tri-state DATA (HVPP-04/10)
  -> RESET low -> VCC on -> 100 µs + stabDelay -> exactly `latchCycles` XTAL
  pulses (HVPP-03) -> `resetDelayMs` + `resetDelayUs * 10 µs` BEFORE RESET
  high (HVPP-02) -> `frontendHvOn` (2 µs D40-off dead time) -> 10 µs -> HV
  fault check -> kDone low idle + restore DATA output 0 -> 50 ms
  (5000 x 10 µs) RDY wait -> progModeDelay -> response. Failed entry (HV fault
  or RDY timeout) returns `STATUS_CMD_FAILED`, clears `progMode`, and releases
  HV/reset/bus with STKError set (HVPP-01). Generic alternate entry
  (`PARAM_HVPP_ENTRY_ALT=1`, VCC-switch frontend only; HVPP-06): VCC off, then
  VCC+12 V together with kInit controls (no XTAL pulses / no inserted
  RSTDELAY), >=100 µs wait, kDone/RDY completion; rejected with no activity on
  bare default without the optional D3 switch.
* LEAVE_PP timing: body `[cmd, stabDelay, resetDelayMs]`; `stabDelay` (byte 1)
  is honored before shutdown when `msgLength >= 2` and `resetDelayMs` (byte 2)
  after HvOff/setupHVxP(false)/disconnect/`progMode = NONE` when
  `msgLength >= 3`; absent fields default to 0 for short frames (min length 1
  kept).
* Atomic data-bus fast path (`frontendFastDataMode/Write/Read` in
  `frontends/frontend.h`): on the bare fixture (`Session::HVPP.DATA` exactly
  logical 1..8 = PA0..PA7) `dataMode(OUTPUT)` is one `DdrWrite` `0xFF`,
  `dataMode(INPUT)` is one DDR clear + one port clear, `dataWrite` is one
  atomic `PortWrite` of the full byte (no intermediate per-bit states), and
  `dataRead` samples PINA once. `HAL_INPUT_PULLUP`, nonstandard data-pin lists
  and the shield frontend (data pins spread/permuted across ports) return
  false from the hooks and keep the per-pin `zifMode/zifWrite/zifRead` fallback
  (unchanged outputs and modes; shield still emits 8 per-pin DDR/port events).
* Timing trace change: strobe-safe phasing and XTAL setup/high/low phases make
  a chip erase with RDY high take 8 µs virtual time (loadCommand 4 µs +
  commitWrite 4 µs); `ppWaitReady` timeout offsets are unchanged. The
  completeness suite asserts actual Table 32-7 minimums/maximums from event
  timestamps (setup/hold/width/access) for standard and custom stacks.
* Chip-erase pulse width, lock/fuse `DelayMs(pulseWidth)` timing, signature
  and OSCCAL reads are covered by the new tests; HVPP-11 verifies STK600
  serial-dialect PP responses/event traces are identical to stk500pp (USB
  STK600 transport is not emulatable and not claimed).

**Hardened HVSP completeness (locked by `test_hvsp_validation.cpp`,
`test_hvsp_enter_leave.cpp`, `test_hvsp_mem.cpp`, `test_hvsp_poll.cpp`,
`test_hvsp_attiny15.cpp`, updated package/baseline/Python tests):**

* Frontend behavior/gating: `cmd_hvsp.cpp` and `targets/hvsp.cpp` are compiled
  on both frontends. On shield all HVSP data/control commands `0x32-0x3C` and
  LEAVE (`0x31`/`0x3E`) require `progMode == STK_PROGMODE_HVSP`; ENTER
  (`0x30`/`0x3D`) is ungated and keeps no-package `STATUS_CMD_TOUT`.
  On bare ENTER auto-selects `ATMEGAPROG_BARE_HVSP_PACKAGE` (12 default 8-pin
  wiring preset, or 13 via `-DATMEGAPROG_BARE_HVSP_PACKAGE=13` for 14-pin
  positions) and proceeds even if the session package was 0; external
  target VCC is used and target RESET is driven by the D39/D40 reset-driver
  output. Bare HVSP leaves all D44-D49/A8 pins inputs/low. HVPP ENTER sets
  `currentMCUpackage = ATMEGAPROG_BARE_HVPP_PROFILE` (10), so virtual card
  IDs deterministically report RC `0x05`/SC `0xF1` and an HVSP→HVPP sequence
  never carries stale profile 12/13; a bare HVPP test with session packages
  0/1/2 and an uploaded control stack verifies any HVPP part works without an
  ATmega64A assumption. STK600 aliases map to the same
  handlers and echo the request command byte; tests for aliases and shield
  timing remain shield-only, while HVSP memory/poll/validation suites run on
  both frontends with the fake HVSP target.
* Validation before field reads/pin activity (malformed → `STATUS_CMD_FAILED` +
  `STKError = cmd`, no pin activity, `STKP_address` unchanged): ENTER ≥ 9;
  LEAVE ≥ 1 (AVR068 optional stabDelay/resetDelay bytes default 0 for short
  frames); CHIP_ERASE ≥ 3;
  PROGRAM_FLASH ≥ 5 + even size + `5 + size <= msgLength` (data at 5;
  page mode bit0=1 with bit7 page commit, word mode bit0=0 with high address
  once and per-word write/poll); READ_FLASH ≥ 3 + even size ≤ 272;
  PROGRAM_EEPROM ≥ 5 + `5 + size <= msgLength` (page mode bit0=1/commit bit7,
  byte mode bit0=0); READ_EEPROM ≥ 3 + size ≤ 272; PROGRAM_FUSE ≥ 4 and fuse
  addr 0..2 only (ext2/index 3 rejected); READ_FUSE ≥ 2 and addr 0..2 only;
  PROGRAM_LOCK ≥ 4; READ_LOCK ≥ 1; READ_SIGNATURE ≥ 2 (store
  `Session::signature[addr]` only for addr ≤ 2); READ_OSCCAL ≥ 1.
* Polling (`hvspWaitReady(s, pollTimeoutMs)`): ready = SDO high; poll every
  10 µs up to exactly `pollTimeoutMs * 1000` µs (virtual-time friendly).
  `pollTimeoutMs == 0` skips polling and returns OK with no false timeout.
  CHIP_ERASE: pollTimeout nonzero polls and ignores eraseTime; pollTimeout 0
  delays `eraseTime` ms when nonzero. PROGRAM_FLASH page commit/word each
  word, PROGRAM_EEPROM page commit/byte each byte, PROGRAM_FUSE and
  PROGRAM_LOCK all poll/commit through the same helper; failure returns
  `STATUS_RDY_BSY_TOUT` + `STKError = cmd`; flash/EEPROM leave-mode
  (`0x4C`/`0x00`) is sent even after a timeout.
* ENTER/LEAVE timing and safety: pins/PEN=0 → RESET low; `toggleVtg != 0`
  cycles VCC off → `powerOffDelay` ms if nonzero → on (shield ZIF VCC pins or
  optional bare D3/PE5 switch; `toggleVtg == 0` leaves VCC on; bare without the
  switch uses permanent external VCC) → 100 µs stabilization → `stabDelay` ms
  if nonzero → `synchCycles` SCI sync cycles (one 10 µs high/low pulse via
  `toggleSCI`, or 16 pulses per logical cycle in ATtiny15 mode) → HV on via
  `frontendHvOn` → 10 µs → `frontendHvFault` check (fault: HvOff,
  `setupHVxP(false)`, `frontendDisconnect`, `FAILED`, `progMode = NONE`) →
  `resetDelayMs` + `resetDelayUs * 10` µs → 300 µs (≥ 50 µs) wait → release
  PEN2/SDO to inputs → `cmdexeDelay` ms if nonzero → `progMode =
  STK_PROGMODE_HVSP`. `latchCycles >= 16` selects the ATtiny15L 16-pulse SCI
  clock mode (avrdude `t15` sends 16). LEAVE body `[cmd, stabDelay,
  resetDelay]`: optional stabDelay before shutdown and resetDelay after safe
  idle (short frames default 0); traces `EndSP`, HV off, `setupHVxP(false)`
  (all ZIF pins inputs), `frontendDisconnect`, `progMode = NONE`,
  `newClear = true`, OK.
* `doubleTransfer` / SDO: standard 11-clock HVSP transfer (leading 0, 8
  instruction bits SII + 8 data bits SDI MSB-first with 4 µs pulse width,
  2 stop zero bits; returned byte initialized to 0 and SDO sampled MSB-first
  on the first 8 clocks) per Microchip HVSP timing. In ATtiny15L mode
  (`latchCycles >= 16`) each logical bit is clocked by 16 SCI pulses on PB3
  (physical DIP8 pin 2); SDI/SII are latched on the 8th rising edge, SDO is
  sampled after the 9th rising edge, and one 11-bit transfer uses 176 pulses
  (datasheet DS1187H Tables 25/26, Figures 30/31). `setupHVxP` HVSP branch
  configures SDO as input (target data output); ENTER explicitly drives
  PEN pins (including PEN2/SDO-shared parts) low until the post-HV release.
  READ_FLASH caches high address per 256-word page (first page 0xFF loaded),
  READ_EEPROM reloads low+high address per byte, READ_LOCK uses sequence
  `0x4C/0x04, 0x78, 0x6C`, READ_SIGNATURE/OSCCAL use `0x4C/0x08` +
  `0x0C/0x68/0x6C` and `0x0C/0x78/0x7C`.

**Remaining baseline behavior (intentional; later branches):**

* `test_commands_baseline.cpp` / `test_hvpp_hardware_baseline.cpp`: on
  shield `ENTER_PROGMODE_PP` without a package returns `STATUS_CMD_TOUT` and
  the fault path drives HV off and reports `STATUS_CMD_FAILED`; on bare
  `ENTER_PROGMODE_PP`, ISP ENTER and HVSP ENTER are accepted through the
  direct fixture/headers without a host-selected package.
* `test_package_db.cpp`: `setupISP(pkg 0)` on the shield releases PF0/A0
  (`VTG_PIN`) to a plain input with no pull-up and never treats logical pin 0
  as a real GND/VCC pin; HVSP/Fixture offset mappings as implemented.

Do not "fix" baseline-labeled quirks in the harness; change the firmware in
its own branch and update the affected assertions there.

## Vendored assets and golden vectors

`test/py/stk500v2.py` and `test/py/golden_vectors.json` are verbatim copies
of the shared test assets from `analysis/test-assets/` (STK500v2 frame
codec/client and 82 golden vectors: 67 baseline, 15 hardened). If the shared
assets are updated, re-copy them. `test_golden_vectors.py` lists
`GEN-GETPARAM-UNKNOWN-HARDENED` in `HARDENED_FINAL_EXCEPTIONS` because its
request parameter 0xAA is now the implemented virtual STK600 periphery-2
major version (see `docs/protocol-reference.md`).

`test/py/test_golden_vectors.py` no longer skips (the golden file is part of
the repository; a missing file fails the test):

- validates the vector schema and duplicate IDs;
- decodes and re-encodes every valid request/response frame byte-for-byte
  with the vendored codec; baseline vectors are reported here and intentionally
  not replayed against hardened firmware;
- replays the deterministic hardened response vectors against
  `sim_main_bare --package=10 --ext=C:0x80:0x80` after entering HVPP so the
  PP handler paths execute; verifies sign-on/parser recovery afterwards;
- asserts the three hardened vectors whose original proposal predates the final
  hardened firmware decision in a dedicated test:
  `PARSE-ZERO-HARDENED` (final parser replies `[00 C9]` immediately instead of
  dropping), `GEN-XPROG-SETMODE-HARDENED` (final bare firmware now enables
  XPROG: SETMODE TPI returns `STATUS_CMD_OK` 0x00 instead of the proposed
  `STATUS_CMD_UNKNOWN` 0xC9) and `GEN-GETPARAM-UNKNOWN-HARDENED` (0xAA is
  now implemented `PARAM_SW_MAJOR_PERIPHERY2`, so GET returns `[03 00 02]`
  with SWMAJOR=2; 0xCF still returns `STATUS_CMD_FAILED`).

## Firmware size / symbol gate

`tools/check_size.py` reads `.pio/build/<env>/firmware.elf` (or builds all
four stock/custom envs with `--build`) and enforces per-env budgets relative
to the accepted refactor baseline `b12558f` with a +5% tolerance (override
with `--tolerance`). Per-branch baseline updates are explicit and recorded in
`BASELINE_HISTORY` in the script:

| env | baseline flash | baseline RAM |
|---|---:|---:|
| `shield_stock` | 116,028 B (current generic revision-aware JTAG OCD build; baseline 116,028; see `BASELINE_HISTORY`) | 2,606 B (baseline 2,606; see `BASELINE_HISTORY`) |
| `shield_custom` | 115,964 B (current; custom 1 Mbaud profile; baseline 115,964; see `BASELINE_HISTORY`) | 2,798 B (+192 B RX buffer; baseline 2,798) |
| `bare_mega2560_stock` | 96,316 B (current generic revision-aware JTAG OCD build; baseline 96,316; see `BASELINE_HISTORY`) | 1,341 B (baseline 1,341; see `BASELINE_HISTORY`) |
| `bare_mega2560_custom` | 96,306 B (current; custom 1 Mbaud profile; baseline 96,306; see `BASELINE_HISTORY`) | 1,533 B (+192 B RX buffer; baseline 1,533) |

Current sizes (explicit four-env baseline update on `feature/16u2-1mbaud`
documented in `tools/check_size.py`):

| env | flash | RAM |
|---|---:|---:|
| `shield_stock` | 116,028 B (limit 121,829; baseline 116,028; 115,456 text + 572 data + 2,034 bss) | 2,606 B (limit 2,736; baseline 2,606) |
| `shield_custom` | 115,964 B (limit 121,762; baseline 115,964; 115,392 text + 572 data + 2,226 bss) | 2,798 B (limit 2,937; baseline 2,798) |
| `bare_mega2560_stock` | 96,316 B (limit 101,131; baseline 96,316; 96,034 text + 282 data + 1,059 bss) | 1,341 B (limit 1,408; baseline 1,341) |
| `bare_mega2560_custom` | 96,306 B (limit 101,121; baseline 96,306; 96,024 text + 282 data + 1,251 bss) | 1,533 B (limit 1,609; baseline 1,533) |

Symbol assertions: the `bare_mega2560_*` ELFs must contain none of the truly absent
`u8g2*/u8x8/display/Wire/TwoWire/twi_*/signatureTable/TIMER2_COMPA_vect/__vector_39/findDevice/detectMCUsize`
symbols and must keep `packageTable`/`HVxPpinsTable`; all protocol engines
are now expected on bare (they are no longer forbidden), and bare clock-out
uses Timer1 OC1C plus Timer4 for `CMD_OSCCAL` (no Timer2). The `shield_*`
ELFs must keep `signatureTable`, `display`, `u8g2_font_lubB14_tr` and the Timer2 ISR
(`__vector_39`, arbitrary-ZIF-pin clock-out fallback). Uses PlatformIO's
`toolchain-atmelavr` `avr-size`/`avr-nm`
(found automatically) or `AVR_SIZE`/`AVR_NM` env vars / `PATH`.

## Known warnings / limitations

* The HVSP hardening fixed the old `synchCycles` unused warning
  (`cmd_hvsp.cpp`) and the uninitialized `o` warning in
  `targets/hvsp.cpp::doubleTransfer`; `targets/tpi.cpp::tpiReadMemory` now
  uses its `Session& s` parameter for the runtime TPI phase delay. The host
  build now compiles warning-free with `-Wall -Wextra`.
* Host tests are signal/register-level (fake HAL), not a gate-level
  simulation; real 12 V switching, dead time and HVPP entry timings still
  need scope verification on hardware (see
  [`../docs/hardware/bringup_checklist.md`](../docs/hardware/bringup_checklist.md)).
* `SerialTransport` DTR/RTS-before-open ordering, baud propagation and the
  fixed-at-open timeout (no post-open timeout/port reconfiguration during
  receive) are tested with a fake `serial` module, and the baud profile test uses the host
  fake HAL. Bench validation so far is limited to one bare Mega 2560 R3 (no
  target chip connected): with the installed custom 1 Mbaud 16U2 bridge (prior,
  COM13) `tools/serial_smoke.py --port COM13 --baud 1000000` passed 3/3 runs
  (8/8 checks each) and `bare_mega2560_custom` uploaded twice through the 115200
  Mega 2560 bootloader (m2560 signature `0x1e9801`, 89,628 bytes written +
  read-back verified, fuses read-only `E:FD H:D8 L:FF`, no fuse/EEPROM writes);
  after restoring stock 16U2 firmware (current, COM7) `bare_mega2560_stock`
  uploaded twice (89,624 bytes written + read-back verified, fuses read-only
  `E:FD H:D8 L:FF`) and unmodified `tools/serial_smoke.py --port COM7 --baud
  115200` passed 4/4 runs (8/8 checks each) after host transport fix `33df757`
  (fixed nonblocking open timeout + monotonic/`in_waiting` polling; no
  post-open timeout/port writes). The custom 1 Mbaud smoke rerun after the fix
  is pending when the custom bridge is restored; shield hardware/bench, a
  second board and all target-chip/protocol programming (no chip connected)
  still need bench validation.
* The AVR app layer (`src/app/app_shield.cpp`, `src/ATmegaProg.ino`), `ui_u8g2.cpp` and `hal_avr.*` are intentionally not built for
  the host, so OLED drawing, Timer1 OC1C / Timer2 ISR / Timer4 register setup
  and `appInit/appPoll` are covered only by AVR builds + the fake
  UI/clock-out capture.
