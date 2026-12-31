# HVPP Protocol Completeness — Orchestrator Build Plan

Scope: **HVPP (high-voltage parallel programming) only** in `ATmegaProg` on
branch `feature/16u2-1mbaud`. This is a generic programmer: **no chip-specific
firmware branches**. ATmega64A bench evidence is qualification context only;
implement generic protocol/emulation behavior and test it with host fakes.

Read first: `README.md`, `docs/test-plan.md`, `test/README.md`,
`PROGRAMMER_QUALIFICATION_CHECKLIST.md`, `TARGET_TEST_PLAN.md`.

## Official references used for gap verification

- **ATmega64A datasheet DS8160**: §31.6.1 p387 (entry, including External
  Crystal/RC caveat and alternate entry), §31.6.2–31.6.14 pp387–393,
  Tables 31-9–31-12 pp394–395, Table 13-1 p53, Table 32-7 p422 (AC timing).
- **AVR068 STK500 Communication Protocol Rev. 2591C**: §5.1.5
  `CMD_LOAD_ADDRESS` (extended address bit 31), §5.3.1 pp15–16
  (`CMD_ENTER_PROGMODE_PP` fields and only `STATUS_CMD_OK`/`STATUS_CMD_FAILED`
  results), §5.3.2 p16 (`CMD_LEAVE_PROGMODE_PP`), §5.3.3–5.3.13 pp16–20,
  §5.3.14 p21 (`CMD_SET_CONTROL_STACK`), §5.7.14 p32
  (`PARAM_CONTROLLER_INIT`), §7.2.2 p35 (HV command sequence).
- **AVR079 STK600 Communication Protocol Rev. 8133A**: Chapter 5 pp14–20
  (PP commands are field/status-equivalent to AVR068 Chapter 5), §3.5 pp4–5
  (`CMD_LOAD_ADDRESS` extended address), §11.7 p41
  (`PARAM_CONTROLLER_INIT`), §10 pp39 (status values). Differences are
  transport/general-command level (USB bulk framing on real STK600, STK600
  routing/socket/connection commands and parameters), not PP command bytes.
- Implementation cross-checks (not official specs): avrdude `stk500v2.c` /
  `avrdude.conf` m64/m8 `pp_controlstack` and timing fields; ScratchMonkey
  `SMoHVPP.cpp` / `SMoHWIF_HVPP.h` / `SMoHWIF_Mega.h`.

## Verified NOT gaps (do not rewrite)

- Signatures/fuse/lock/flash/EEPROM PP command bytes, BS2/BS1 selectors,
  response framing (`[cmd,status,data]` for fuse/signature/lock, trailing
  status for flash/EEPROM), and signature read sequence are correct per
  AVR068/AVR079 and DS8160.
- Control-stack 32-byte upload framing (`msgLength == 33`, 32 bytes copied),
  default m8/m64 stack contents, group bases/byte-select offsets, and bit
  interpretation (bit0 BS2, bit2 OE, bit3 WR, bit4 BS1, bit5 XA0, bit6 XA1,
  bit7 PAGEL) match avrdude/ScratchMonkey; AVR068 itself defines the stack
  only as opaque 32-byte data.
- `PARAM_CONTROLLER_INIT` resets to 0 on programmer reset and is host
  read/write per AVR068 §5.7.14 / AVR079 §11.7.
- `readByte` using `kLoadData`→`kEnableRead` (XA=11 during OE low) matches
  ScratchMonkey/standard stack; DS8160 constrains XA only when XTAL is
  pulsed. XA=00 diagnostic also failed on bench.
- STK600 PP command opcodes/fields/valid statuses are identical to STK500 PP
  (AVR079 Chapter 5 vs AVR068 Chapter 5); USB bulk framing is a host/transport
  difference, not a serial STK500v2 firmware requirement. USB-native STK600
  enumeration (Atmel VID/PID/raw bulk) is not emulatable on this CDC-serial
  hardware; only serial STK500v2 framing with STK600 command dialect is.

## Mandatory orchestrator rules

- Work only on `feature/16u2-1mbaud`; do not touch `integration/complete`.
- Keep `STATUS.md` untracked.
- Do not modify sibling `atmega16u2-bridge`; keep avrdude fork clean/read-only.
- Use only visible `read`/`write`/`edit` tools for file edits (no shell/python
  rewrites of code/docs).
- Production/core docs stay chip-agnostic; put chip-specific evidence in
  validation/qualification truth docs.
- Every task requires: implementation, host tests, audit against the cited
  official requirement, and full build/size gate. Do not mark a task complete
  without test evidence.
- Never claim bench PASS from host tests; bench read-only HVPP preflight only
  after all code tasks and audit.

## Tasks (implement in order; each task must be tested and audited)

### HVPP-01 — ENTER_PP failure status and session cleanup
- **Gap:** `handleEnterProgmodePp()` returns `STATUS_RDY_BSY_TOUT` on RDY
  timeout and sets `s.progMode = STK_PROGMODE_HVPP` before checking timeout.
- **Official:** AVR068 §5.3.1 Table 5-35 and AVR079 §5.1 Table 5-3 allow only
  `STATUS_CMD_OK` / `STATUS_CMD_FAILED` for `CMD_ENTER_PROGMODE_PP`; failed
  entry must not leave an active HVPP session.
- **Fix:** on failure return `STATUS_CMD_FAILED` with `STKError` set;
  ensure `progMode` remains/returns `STK_PROGMODE_NONE`; leave target safe
  (HV off, reset held low, bus released) exactly like a failed entry.
- **Tests:** fake target with RDY never ready → response status FAILED (not
  timeout), later PP read rejected as not in HVPP, pins safe; success path
  unchanged; RDY timeout timing still bounded.
- **Audit:** official status table; no chip-specific branch; shield + bare
  host tests; size gate.

### HVPP-02 — Apply `resetDelayMs`/`resetDelayUs` before RESET goes high
- **Gap:** current code applies `resetDelayMs`/`resetDelayUs` after
  `frontendHvOn()` applies +12 V to RESET.
- **Official:** AVR068 Table 5-33 and AVR079 Table 5-1: total RSTDELAY =
  `resetDelayMs` + `resetDelayUs*10` is an additional delay **between Vtg is
  turned on and reset goes high**.
- **Fix:** apply the reset delay at the correct point between VCC-on and the
  RESET-high/+12 V transition (keep existing fixed short 10 µs post-HV delay
  if required); `resetDelayUs` stays ×10.
- **Tests:** fake frontend/clock ordering proves delay occurs before HV-on;
  nonzero ms and us×10 both honored; zero delay leaves current behavior;
  existing timing tests updated.
- **Audit:** AVR068/AVR079 field definition; no off-by-10 scaling error.

### HVPP-03 — Honor host `latchCycles` exactly
- **Gap:** current code clamps `xtalCycles` to at least 6 (`if < 6 => 6`).
- **Official:** AVR068 Table 5-33 / AVR079 Table 5-1 define `latchCycles` as
  a host/XML field (`Number of xtal cycles used to latch OSCCAL`).
- **Fix:** honor the supplied count (including 0); remove unconditional
  min-6 clamp. ATmega64A hosts already send 6, but generic hosts may send
  other values (e.g., m8 family sends 5).
- **Tests:** entry pulse count for latchCycles = 0, 1, 5, 6, 255; m64a
  default config still yields 6; no stack/timing regressions.
- **Audit:** no chip-specific min/max override; count matches request.

### HVPP-04 — Apply control-stack `kInit` and post-entry `kDone`
- **Gap:** `kInit` stack byte is ignored; after entry only WR/OE are raised,
  leaving XA=00 instead of `kDone` idle pattern.
- **Official:** AVR068 §5.3.14 defines only opaque 32-byte stack; the
  kLoadAddr/kLoadData/kLoadCmd/kDone/kCommitData/kEnableRead/kPageLoad/kInit
  group convention is implemented by STK500/ScratchMonkey. ScratchMonkey
  applies `kInit` during setup and `kDone` after entry.
- **Fix:** apply `controlStack[kInit]` during HVPP setup/entry (before HV,
  respecting safe sequencing) and apply `kDone` low-byte idle after entry
  (XA=11, BS=00, OE/WR per stack). For ATmega64A default stack kInit=0x00.
- **Tests:** uploaded custom stack with distinctive kInit/kDone bytes is
  observed at expected entry points; default m8/m64 stack unchanged
  behaviorally; values applied as whole control bytes (see HVPP-05).
- **Audit:** convention aligned with ScratchMonkey; AVR068 opaque-stack
  framing untouched; no chip-specific condition.

### HVPP-05 — Strobe-safe atomic control writes + real HVPP delays
- **Gap:** `applyHvppControls()` writes 7 pins individually in fixed order
  (BS2,BS1,XA0,XA1,PAGEL,OE,WR). That can create intermediate states and
  violate DS8160 Table 32-7 setup/hold/pulse timings for custom stacks and
  for `pageLoad(LOW)` (BS1 changes while PAGEL high). `halDelayUs(1)` is
  effectively a no-op on AVR Arduino core (`delayMicroseconds(1)` returns
  immediately), masked only by slow per-pin `zifWrite` overhead.
- **Official:** DS8160 Table 32-7 p422: tDVXH 67 ns (data/control valid
  before XTAL1 high), tXLXH ≥200 ns (XTAL1 low→high), tXHXL ≥150 ns (XTAL1
  high width), tXLDX 67 ns (hold after XTAL1 low), tBVPH 67 ns (BS1 valid
  before PAGEL high), tPHPL ≥150 ns (PAGEL high width), tPLBX 67 ns (BS1
  hold after PAGEL low), tBVWL 67 ns (BS1 valid to WR low), tWLBX 67 ns
  (BS2/1 hold after WR low), tPLWL 67 ns (PAGEL low to WR low), tWLWH
  ≥150 ns (WR low width), tOLDV ≤250 ns (OE low to data valid), tOHDZ
  ≤250 ns (OE high to tri-state). Note: default-stack `commitWrite` has
  identical BS bits between DONE/COMMIT/DONE, so the specific audit claim
  that default fuse writes change BS while WR is low is false; custom stacks
  can still violate it, and `pageLoad(LOW)` changes BS1 while PAGEL high.
- **Fix:**
  - Add a fast atomic control-port write hook for frontends whose HVPP
    control pins share a port (bare fixture: all 7 control pins are PORTC
    bits 0..6); fallback generic path must update non-strobe fields before
    asserting strobes and hold strobe-related fields through required
    setup/hold times, including custom stacks.
  - Ensure `pageLoad()`/`commitWrite()` preserve datasheet setup/hold around
    PAGEL/WR/BS transitions (especially PAGE_LOAD→DONE for EEPROM low byte).
  - Provide a real ≥1 µs HVPP settle/access delay (fix `halDelayUs(1)` or
    use a safe AVR delay) for: control/data valid before XTAL1 high,
    XTAL1 pulse widths, data hold, OE-low read access wait, and WR/PAGEL
    strobe widths; do not rely on slow `zifWrite` calls.
- **Tests:** fake frontend/HAL records a single atomic control write where
  supported; timing assertions for all Table 32-7 minima/maxima; custom
  stack with differing BS bits; flash pageLoad HIGH and EEPROM pageLoad LOW;
  fuse commit low/high/ext/ext2; readByte sampling after real delay; host
  timing tests updated (do not merely weaken them).
- **Audit:** compare generated/recorded waveforms/timeline against DS8160
  Table 32-7; verify `halDelayUs(1)` actually delays; no regressions in
  existing HVPP control-stack/timing tests; measure flash/RAM size gate.

### HVPP-06 — Generic alternate HVPP entry for External Crystal/RC + VCC handling
- **Gap:** only the normal “VCC on → 6 XTAL pulses → 12 V” sequence exists.
  DS8160 §31.6.1 p387 warns that with External Crystal/RC fuses qualified
  XTAL1 pulses may not be possible (target `lfuse=0xBF`, `CKSEL=1111`, no
  crystal is the bench case) and specifies alternate entry:
  Prog_enable=0000; apply VCC and 11.5–12.5 V to RESET simultaneously; wait
  ≥100 µs; reprogram fuses to External Clock `CKSEL=0000`; exit; re-enter
  normally. AVR068/AVR079 ENTER_PP has no dedicated alternate-entry field;
  only `toggleVtg`/`powerOffDelay` and `latchCycles` exist.
- **Hardware constraint:** bare default has permanent external VCC
  (`drivesVcc=false`, `hasVccSwitch` only with optional D3/PE5 board switch);
  scratch/shield ZIF can drive VCC. AVR068 `toggleVtg=0` for m64a is
  protocol-compliant; ScratchMonkey always cycles VCC because it owns SVCC.
- **Fix (generic, chip-agnostic):**
  - When the frontend can switch VCC (`drivesVcc` or optional
    `hasVccSwitch`), implement the datasheet alternate HVPP entry sequence
    (Prog_enable=0000 controls, VCC and reset +12 V together, ≥100 µs wait)
    behind a clean generic, host-selectable/frontend-capability mechanism
    (do not special-case a chip; verify existing `toggleVtg` behavior remains
    AVR068-compliant for toggleVtg=0/1).
  - On bare default without VCC control, document the hardware limitation
    and support the host workaround path (set `CKSEL=0000` via ISP/JTAG or
    use the optional D3 VCC switch) without chip-specific code branches;
    provide emulation tests using a fake VCC-switch frontend.
  - Verify entry-sequence ordering and timing; keep normal entry path
    unchanged when selected.
- **Tests:** fake frontend with VCC switch records VCC+12 V simultaneous,
  Prog_enable=0000, ≥100 µs wait; normal-entry tests unchanged; VCC-less
  frontend reports/document limitation without trying impossible switching;
  no chip-name branch in source.
- **Bench (after code audit):** if normal preflight still returns FF on the
  `lfuse=0xBF` spare, test alternate entry by switched external VCC (or
  temporarily set `CKSEL=0000` via ISP/JTAG), then retry read-only preflight.
- **Audit:** DS8160 §31.6.1/Table 13-1; AVR068/AVR079 toggleVtg semantics;
  generic-code rule.

### HVPP-07 — Extended address byte for >64 KiB HVPP parts
- **Gap:** PP read/write handlers only load address low/high; no
  load-extended-address byte (`kExtByte`/BS ext) handling.
- **Official:** AVR068 §5.1.5 and AVR079 §3.5: `CMD_LOAD_ADDRESS` bit31 set
  means following read/write is on memory >64 KiB and programmer must load
  extended address; ScratchMonkey loads `kExtByte` when address bit31 set.
- **Fix:** carry extended address in session/address state; in PP
  flash/EEPROM program/read sequences load ext byte (byteSel EXT) when
  needed and reload on change; preserve existing page optimizations for
  ≤64 KiB and ATmega64A behavior.
- **Tests:** fake target >64 KiB address cases (flash/EEPROM read/write,
  page boundary/high window changes) verify ext-byte loads; ATmega64A
  64 KiB scripts unchanged.
- **Audit:** AVR068 §5.1.5 + AVR079 §3.5; no chip-specific address-size
  branch; generic tests.

### HVPP-08 — Fuse program `ext2`; fuse read `ext2` (index 3) rejected
- **Gap:** `handleProgramFusePp()` and `handleReadFusePp()` both reject
  `fuse > 2`. AVR068 Table 5-47 / AVR079 Table 5-15 define program fuse
  address 0..3 (`low, high, ext, ext2`); classic HVPP has no documented
  separate ext2 fuse-read selector (lock read uses BS2/BS1 = 01).
- **Fix:** support fuse program address 0..3 where allowed by part/device
  capability, mapping to stack byte-select low/high/ext/ext2
  (`HVPP_BS_LOW/HIGH/EXT/EXT2`, `BS2/BS1` = 00/01/10/11); fuse read accepts
  0..2 only (low `00`, high `11`, ext `10`) and rejects index 3 with
  `STATUS_CMD_FAILED` and no pin activity rather than aliasing the lock
  selector; keep `deviceFuseBytes` legacy bounds.
- **Tests:** fake target traces for program addresses 0..3 including ext2 BS
  pattern; read 0..2 selectors; read index 3 and invalid >3 rejected;
  ATmega64A 0..2 behavior unchanged.
- **Audit:** AVR068/AVR079 fuse command tables and ATmega64A fuse selectors.

### HVPP-09 — ReadByte data-bus cleanup (low priority)
- **Gap:** `readByte()` leaves DATA bus as input after `kDone`; ScratchMonkey
  restores DATA output.
- **Official:** No AVR068/AVR079/DS8160 requirement for post-read bus state;
  every following load operation sets output mode; benign.
- **Fix:** restore data-bus output/idle after read (or document deliberate
  high-Z) without changing OE/read timing; test bus state after read.
- **Audit:** no timing regression; optional ScratchMonkey parity.

### HVPP-10 — Entry pin-state/contention and reset-transition verification
- **Gap/audit notes:** OE/WR low and DATA driven during +12 V edge (though
  DS8160 §31.6.1 only mandates Prog_enable=0000/no activity within 100 ns
  after +12 V; ScratchMonkey kInit=0x00 also holds controls low); bare RDY
  input floats if target not armed; `frontendHvOn()` has 2 µs sink-off to
  12 V-on dead time with R64 pull-up (RC rise is slow; deadUs=2 diagnostic
  also failed).
- **Fix/hardening:** with HVPP-04 kInit semantics, verify safe data/control
  idle around HV application (tri-state DATA or defined stack level, avoid
  OE-target/data contention where possible); keep RDY-timeout failure
  cleanup from HVPP-01; optionally document/add hardware 10 kΩ RDY pulldown
  (generic board note); verify reset-transition waveform on bench; do not
  weaken non-overlap protection without hardware review.
- **Tests:** host tests for entry pin modes/levels around HV-on and
  abort path; no reliance on floating RDY for success (failure paths
  covered by HVPP-01); existing reset-driver frontend tests pass.
- **Audit:** DS8160 entry constraints; no documented requirement violated.

### HVPP-11 — STK600 dialect parity verification (AVR079)
- **Gap/check:** AVR079 Chapter 5 PP commands/fields/statuses are identical
  to AVR068; differences are USB bulk transport on physical STK600 and
  STK600 general commands/parameters (`CMD_CHECK_TARGET_CONNECTION`,
  `CMD_LOAD_RC_ID_TABLE`, `CMD_LOAD_EC_ID_TABLE`, `PARAM_STATUS_TGT_CONN`,
  `PARAM_DISCHARGEDELAY`, `PARAM_RESET`, two-byte `PARAM2_*`, STK600 target
  voltage ≥4.5 V for HV). Firmware already has some STK600 command/params
  handlers; verify PP equivalence and any missing emulatable general
  command/parameter behavior.
- **Host/transport boundary:** this hardware cannot enumerate as a USB
  STK600 (Atmel VID/PID, raw USB bulk endpoints); USB-native `stk600` /
  `stk600pp`/`stk600hvsp` profiles are **not emulatable** and must be
  documented as such. Only the STK500v2 serial framing is available over
  the 16U2 COM port. Serial STK600 dialect requires a host/avrdude build
  that supports STK600-over-serial (the local read-only avrdude fork branch
  `feature/stk600-serial-xprog` has this; stock scoop avrdude 8.3 does not
  and uses `stk500pp` for HVPP). Do not claim USB STK600 profile support.
- **Fix (if any gaps found):** implement missing STK600-emulatable general
  commands/parameters in a generic way, or explicitly document unsupported
  hardware-specific items (socket/routing/expansion card IDs, real USB bulk
  framing) as emulation boundaries; serial STK500v2 framing remains the
  transport for STK600-dialect PP over COM.
- **Tests:** host protocol tests for both `stk500pp` and `stk600pp` command
  sequences (same PP responses/statuses) using direct frames or the local
  STK600-over-serial host build; verify STK600 parameter/command handlers
  match AVR079 as applicable; ensure no regression to STK500 dialect.
- **Audit:** AVR079 §5/§10/§11 vs AVR068 §5/§7; generic emulation rules;
  confirm no false USB-STK600 enumeration claim in docs.

### HVPP-12 — Final qualification/docs gate
- **Documentation:** update HVPP portions of
  `PROGRAMMER_QUALIFICATION_CHECKLIST.md` / `TARGET_TEST_PLAN.md` only with
  verified test/bench evidence; keep core/production docs chip-agnostic;
  record ATmega64A evidence in validation/qualification truth docs only.
  `STATUS.md` stays untracked.
- **Automated gate:** run `.\test\run_host_tests.ps1` (includes C++ host
  tests, Python simulator/tool tests, all four firmware builds + size/symbol
  gate, `git diff --check`); require 0 failures. Add/update host tests under
  `test/host/test_hvpp_*.cpp` for every code task.
- **Code audit:** independent HVPP-only audit of the diff against
  AVR068/AVR079/DS8160 and generic-programmer rule; verify no chip-specific
  branches, no omitted audit findings, all timing tests meaningful.
- **Bench gate (only after automated pass):** upload
  `bare_mega2560_stock` to COM7/115200 and run read-only preflight
  (`tools/avrdude_preflight.ps1 -Port COM7 -Baud 115200 -Execute`); never
  claim PASS on signature/fuse failure; if `FF/F7` persists, record evidence
  and execute the HVPP-06 bench alternate-entry/CKSEL test before any writes.
- **Commit/push:** commit on `feature/16u2-1mbaud` with clear message and
  push to origin; do not touch `integration/complete`.
