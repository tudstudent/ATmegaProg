# Host-side tests for ATmegaProg

Offline, hardware-free tests that compile the **same portable core sources**
(`src/programmer`, `src/protocol`, `src/targets`, `src/frontends`) with the
host `g++` against a fake HAL and fake UI, plus a host firmware simulator,
Python protocol integration tests, and a firmware size/symbol gate.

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

The wrapper builds the host binaries, runs both C++ test suites, runs the
Python `unittest` simulator tests and runs `tools/check_size.py --build`
(PlatformIO `pio run -e shield -e bare_atmega64a`, offline via cached deps).

Prerequisites: MinGW `g++` (tested 16.2.0), GNU `make`, Python 3 (stdlib
only, tested 3.13), PlatformIO CLI only for the size gate. No network is
needed.

### Manual steps

```powershell
make -C test all            # build host_tests_{bare,shield} + sim_main_{bare,shield}
make -C test check          # run both C++ test binaries (or filter: .\test\build\host_tests_bare.exe parser)
python -m unittest discover -s test/py -p "test_*.py" -v
python tools/check_size.py            # check existing .pio/build/*/firmware.elf
python tools/check_size.py --build    # run `pio run -e shield -e bare_atmega64a` first
```

Build outputs go to `test/build/` (git-ignored).

## Layout

```
test/
├── Makefile                  host g++ builds: host_tests_{bare,shield}, sim_main_{bare,shield}
├── run_host_tests.ps1        one-command wrapper (make + Python tests + size gate)
├── host/
│   ├── host_hal.h/.cpp       fake HAL: virtual/wall time + delay log, port bank
│   │                         (PORT/DDR/PIN semantics), Arduino pins, serial ring
│   │                         buffers, fake SPI, clock-out capture, event trace
│   ├── fake_ui_shield.cpp    fake ui_* sink for shield builds (records trace calls,
│   │                         mirrors uiTraceCommand's newClear/viewMode side effect)
│   ├── test_runner.h/.cpp    tiny dependency-free test registry + CHECK macros
│   ├── host_test_utils.h     STK500v2 frame build/feed/validate helpers
│   ├── commands_test_utils.h shared command-test helpers (fresh Session, event queries)
│   ├── test_main.cpp         test binary entry point
│   ├── test_frame.cpp        frame codec, checksum, sequence wrap
│   ├── test_parser.cpp       hardened parser spec (275-byte limit, error responses, resync, timeout, fuzz)
│   ├── test_session_defaults.cpp  Session defaults + type layout invariants
│   ├── test_device_db.cpp    signature lookup (ATmega64A 1E 96 02, clones, unknown)
│   ├── test_package_db.cpp   package profiles, DIP offsets, setupISP/setupHVxP,
│   │                         SHIELD + BARE pin registers after pin setup
│   ├── test_frontend_bare.cpp    D22-D40 map, D39/D40 dead-time trace, hooks
│   ├── test_frontend_shield.cpp  ZIF map, 4053 HV_apply table, hooks, xtalSetup
│   ├── test_commands_baseline.cpp   general commands golden responses + UI trace hooks
│   ├── test_commands_general.cpp    parameter compat (1/2-byte), validation, control stack, XPROG_SETMODE, LED hook
│   ├── test_hvpp_hardware_baseline.cpp  HVPP enter/leave/read-sig/program-flash traces,
│   │                                    bare ISP/HVSP rejection, shield ISP enter/leave, fault
│   └── sim_main.cpp          raw-stdin/stdout host firmware simulator
├── py/
│   ├── stk500v2.py           vendored STK500v2 codec/client (see "Vendored assets")
│   ├── test_sim_integration.py  drives sim_main over pipes (framing, timeouts, resync)
│   └── test_golden_vectors.py   optional golden vectors (skipped if not vendored)
└── .gitignore
```

## How the host build selects the frontend

`src/config.h` selects the frontend at compile time. The Makefile builds each
test binary / simulator twice:

| Variant | Compile flag | Frontend under test |
|---|---|---|
| `bare` | `-DATMEGAPROG_FRONTEND=2` | `frontend_bare` (ATmega64A HVPP fixture, D22-D40, D39/D40 reset sequencing) |
| `shield` | `-DATMEGAPROG_FRONTEND=1` | `frontend_shield` (ZIF40/4053, IDC06, Timer2 clock-out, fake UI sink) |

Common sources compiled into every host binary: `programmer/session.cpp`,
`protocol/{frame,parser,commands,cmd_general,cmd_isp,cmd_hvpp,cmd_hvsp}.cpp`,
`targets/{device_db,package_db,hvpp,hvsp,isp,bitbang_spi}.cpp`,
`frontends/frontend_{bare,shield}.cpp` (the non-selected one compiles to an
empty TU) plus `test/host/host_hal.cpp` and `test/host/fake_ui_shield.cpp`.
`frontend_bare`-only tests are compiled under `#if AT...BARE_MEGA2560`,
shield-only tests under `#if ...SHIELD`; the general/protocol tests run in
both binaries.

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
  delays, serial writes, SPI transfers, clock-out, UI calls) and filtered
  `delayEvents()` for timing/order assertions (e.g. D39/D40 dead time).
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
test/build/sim_main_bare.exe   [options]    # bare_atmega64a frontend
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
  `STKError = cmd` (previously `0xC0`); fixed handlers that already returned
  `0xC9` (`SET_DEVICE_PARAMETERS`, `OSCCAL`, `FIRMWARE_UPGRADE`) are
  unchanged.

**Hardened general commands / parameters (locked by
`test_commands_general.cpp`, updated baseline tests and Python sim tests):**

* `SET_PARAMETER` validates body length before reading: missing param byte,
  truncated 1-byte value or truncated 2-byte value → `[02, 0xC0]`
  (`STATUS_CMD_FAILED`) with `STKError = CMD_SET_PARAMETER`; no stale reads or
  partial writes. Parameters `>= 0xC0` are 2-byte big-endian (hi, lo).
* Handled params: `VTARGET`/`VADJUST` (permissive 1-byte store, no strict
  50 mV rejection), `OSC_PSCALE`, `OSC_CMATCH`, `SCK_DURATION` (1-byte SET
  zero-extends into the `uint16_t` storage), `PARAM2_SCK_DURATION` (0xC0,
  full 16-bit SET), `RESET_POLARITY`, `CONTROLLER_INIT`, `DISCHARGEDELAY`
  (0xA4, STK600 TPI param stored only), `PARAM_SCRATCHMONKEY_STATUS_LEDS`
  (0x2A, vendor mask, see below). Unknown param (1-byte or 2-byte) →
  `STATUS_CMD_FAILED` (0xC0, replacing the old `0x82`).
* `GET_PARAMETER` validates body length >= 2. 1-byte reads: build/hw/sw ids,
  VTARGET, VADJUST, OSC_PSCALE, OSC_CMATCH, SCK_DURATION (low byte), reset
  polarity, controller init, explicit `0` stubs `TOPCARD_DETECT` (0x9A),
  `STATUS` (0x9C), `DATA` (0x9D), `STATUS_TGT_CONN` (0xA1), and read-back of
  stored `DISCHARGEDELAY` / LED mask. `PARAM2_SCK_DURATION` (0xC0) returns a
  4-byte body `[cmd, STATUS_CMD_OK, hi, lo]`. Unknown param (incl. unknown
  2-byte ids and missing param byte) → `[cmd, 0xC0]` + `STKError = cmd`
  (previously OK with value 0).
* `LOAD_ADDRESS` validates `msgLength == 5` before reading; malformed frames
  return `[06, 0xC0]` + `STKError` and leave `STKP_address` unchanged.
* `SET_CONTROL_STACK` requires exactly 33 bytes (cmd + 32), copies the 32
  stack bytes into `Session::controlStack` and sets `controlStackLoaded`
  (default false); malformed lengths fail without touching stored bytes. The
  HVPP engine keeps its fixed-pin behavior in this branch (no control-stack
  use yet).
* `CMD_XPROG_SETMODE` (0x51) requires length >= 2, stores `Session::xprogMode`
  and replies `[51, 00]`; malformed → `[51, C0]` + `STKError`. `CMD_XPROG`
  (0x50) remains `STATUS_CMD_UNKNOWN` (0xC9) until the TPI branch.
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
* `SIGN_ON` (`"STK500_2"`), `SET_DEVICE_PARAMETERS`/`OSCCAL`/`FIRMWARE_UPGRADE`
  (0xC9) and all other command families are unchanged in this branch.

**Remaining baseline behavior (intentional; later branches):**

* `test_commands_baseline.cpp` / `test_hvpp_hardware_baseline.cpp`: HVPP
  word mode (`mode bit0 == 0`) is a silent OK no-op; `ENTER_PROGMODE_PP`
  without a package returns `STATUS_CMD_TOUT`; bare rejects ISP/HVSP enter
  with `STATUS_CMD_FAILED`; shield `ENTER_PROGMODE_PP` fault path drives HV
  off and reports `STATUS_CMD_FAILED`.
* `test_package_db.cpp`: `setupISP(pkg 0)` on the shield drives logical pin 0
  (PORTF bit0); HVSP/Fixture offset mappings as implemented.

Do not "fix" baseline-labeled quirks in the harness; change the firmware in
its own branch and update the affected assertions there.

## Vendored assets and golden vectors

`test/py/stk500v2.py` is a verbatim copy of the shared test asset
`analysis/test-assets/stk500v2.py` (STK500v2 frame codec, streaming decoder,
transports, synchronous client). If the shared asset is updated, re-copy it.

`test/py/test_golden_vectors.py` looks for `test/py/golden_vectors.json`. The
shared `golden_vectors.json` was not present in `analysis/test-assets/` as of
this branch, so the module skips with a clear message. When
the file is published, drop it next to `test/py/` and the test will validate
its shape, decode/re-encode every valid request/response frame and report the
baseline/hardened split; hardened-spec vectors are documented in the file and
are not asserted against older firmware.

## Firmware size / symbol gate

`tools/check_size.py` reads `.pio/build/<env>/firmware.elf` (or builds both
envs with `--build`) and enforces per-env budgets relative to the accepted
refactor baseline `b12558f` with a +5% tolerance (override with
`--tolerance`). Per-branch baseline updates are explicit and recorded in
`BASELINE_HISTORY` in the script:

| env | baseline flash | baseline RAM |
|---|---:|---:|
| `shield` | 32,158 B (`b12558f`) | 1,825 B (`b12558f`) |
| `bare_atmega64a` | 10,338 B (`b12558f`) | 607 B (was 570 B at `b12558f`; +37 B `Session` state added in `fix/general-params-and-compat`) |

Current sizes after the general-params branch (within limits):

| env | flash | RAM |
|---|---:|---:|
| `shield` | 32,556 B (limit 33,765) | 1,863 B (limit 1,916) |
| `bare_atmega64a` | 10,672 B (limit 10,854) | 607 B (limit 637) |

Symbol assertions: `bare_atmega64a` must contain none of
`u8g2*/u8x8/display/Wire/TwoWire/twi_*/signatureTable/TIMER2_COMPA_vect/__vector_39/findDevice/detectMCUsize`
and must keep `packageTable`/`HVxPpinsTable`; `shield` must keep
`signatureTable`, `display`, `u8g2_font_lubB14_tr` and the Timer2 ISR
(`__vector_39`). Uses PlatformIO's `toolchain-atmelavr` `avr-size`/`avr-nm`
(found automatically) or `AVR_SIZE`/`AVR_NM` env vars / `PATH`.

## Known warnings / limitations

* Pre-existing compiler warnings from untouched `src/` files appear when the
  core is compiled with `-Wall -Wextra`: unused `is_high` (`cmd_isp.cpp`),
  `fuse` (`cmd_hvpp.cpp`), `synchCycles` (`cmd_hvsp.cpp`) and `o` used
  uninitialized in `targets/hvsp.cpp::doubleTransfer`. They are not errors
  (no `-Werror`) and belong to later firmware-cleanup branches.
* Host tests are signal/register-level (fake HAL), not a gate-level
  simulation; real 12 V switching, dead time and HVPP entry timings still
  need scope verification on hardware.
* The AVR app layer (`src/app/app_shield.cpp`, `src/ATmegaProg.ino`), `ui_u8g2.cpp` and `hal_avr.*` are intentionally not built for
  the host, so OLED drawing, Timer2 ISR register setup and `appInit/appPoll`
  are covered only by AVR builds + the fake UI/clock-out capture.
