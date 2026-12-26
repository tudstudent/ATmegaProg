# ATmegaProg Programmer & Host Qualification Checklist — All Paths (ATmega64A + XMEGA)

**Authority:** owner/orchestrator qualification brief for `feature/16u2-1mbaud`, complementing [`TARGET_TEST_PLAN.md`](TARGET_TEST_PLAN.md) and the bench references there:
- [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) — bench safety, commands, checklist
- [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) — pin map, adapters, supplies
- [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md), [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md), [`docs/hardware/xprog_adapter.md`](docs/hardware/xprog_adapter.md)
- [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) — Barion XM64 target-board wiring plan (ATxmega128A3U: SV1 PDI, JP3 JTAG, JP7/JP8 power, level-shifter BOM, DMM checks, PDI-first test order)
- [`docs/test-plan.md`](docs/test-plan.md), [`test/README.md`](test/README.md), [`README.md`](README.md), [`FRONTENDS.md`](FRONTENDS.md), [`docs/protocol-reference.md`](docs/protocol-reference.md)

**Scope:** step-by-step qualification plan for **every programmer/host path (P1–P14)** and **which target chip** each must be validated on: the two available spare targets **ATmega64A** and **XMEGA** (actual available board: **Barion XM64**, **ATxmega128A3U**, signature `1E 97 42`, JTAG part `0x9742`; exact wiring in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md); confirm marking in Q3.0 and substitute values if another part), plus the **ATmega2560 bootloader path** and **external physical USB programmers**. Docs-only: no code/test/tool/firmware/sibling-repo changes and no hardware/COM access while authoring. Wiring/safety detail lives in `TARGET_TEST_PLAN.md` slices and is referenced rather than duplicated; enough commands are repeated here to execute each case. **Where this checklist and `TARGET_TEST_PLAN.md` overlap, the stricter safety rule applies.**

**Current candidate & status (2026-12-25; evidence recorded in [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md)):**
- Repo `C:\Users\jschl\dev\atmegaprog\readme-overhaul`, branch `feature/16u2-1mbaud`; commits through `7c46f58` (EEPROM per-byte fix) plus the custom-1M RX fix (`while (halSerialAvailable())` UART drain + `SERIAL_RX_BUFFER_SIZE=256` on custom envs only + custom RAM baselines in `tools/check_size.py`) and this docs update. `integration/complete` untouched; untracked `STATUS.md` left untouched.
- Bench board: bare Arduino Mega 2560 R3, **no shield**. **Current state after both-profile validation:** stock 16U2 restored (bootloader preserved, readback matched backup), Mega running `bare_mega2560_stock` (90,056 B flash / 1,180 B RAM; fuses read-only `E:FD H:D8 L:FF`; m2560 signature `0x1e9801`) at **COM7** (`USB VID:PID=2341:0042 SER=5583834323335101B030`). **Custom test state:** custom fixed-1 Mbaud 16U2 image (`atmega16u2_bridge.hex`, SHA-256 `7248f3aa…`, stock bootloader preserved, stock EEPROM restored, fuses `FF/D9/F4`) with `bare_mega2560_custom` (90,046 B flash / 1,372 B RAM) on **COM13, 1,000,000** — passed 3/3 full target cycles; stock restored afterwards.
- [x] **PASS (stock 16U2 restore/link/upload):** stock 16U2 restored via raw JTAGICE (`-c jtag2isp -B 125kHz -P usb`, chip erase + flash + EEPROM), full 16 KiB flash and 512 B EEPROM read-back matched backup, bootloader preserved (`e441d3c0…`), fuses/lock `FF/D9/F4/FF`; `bare_mega2560_stock` uploaded via COM7 (m2560 signature `0x1e9801`, 90,056 B latest image written+verified, fuses read-only `E:FD H:D8 L:FF`); unmodified `tools\serial_smoke.py --port COM7 --baud 115200` passed **4/4 runs, 8/8 checks each** after host transport fix `33df757`.
- [x] **PASS (ATmega64A ISP end-to-end, both 16U2 profiles, 2026-12-25/26):** external 5 V target; D51/MOSI→**PE0 pin 2**, D50/MISO→**PE1 pin 3**, D52/SCK→PB1 pin 11, D53/RESET→pin 20, D13/PB7 8 MHz clock→XTAL1 pin 24 (OWON VDS1022 CH1 measured ~7.98 MHz); signature `1E 96 02`, initial fuses `BF/97/FF`, original lock `FC`→`FF`; **stock COM7/115200 and custom COM13/1,000,000 each passed 3/3 back-to-back full cycles** (chip erase + 64 KiB flash write/verify/raw readback + 2 KiB EEPROM write/verify/raw readback, exact SHA-256). Two firmware defects fixed: non-paged EEPROM per-byte termination (`7c46f58`) and custom-1M RX overflow on 266-byte page frames (`while` drain + `SERIAL_RX_BUFFER_SIZE=256` custom envs). Final target fuse state after the hung 1M flash write reads `1B/03/FC` via both profiles (chip functional; root cause: stray fuse-write ISP opcodes from a bit-shifted SPI stream after a target clock glitch — see validation doc). Details: [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md).
- [x] **PASS (custom 1 Mbaud link/target, post-fix):** custom 16U2 image flashed/verified with `jtag2isp`; `serial_smoke.py --port COM13 --baud 1000000` 8/8 PASS; 3/3 full ATmega64A cycles at 1,000,000/-B500kHz PASS; stock 16U2 restored afterwards.
- Host gate recorded green after the fixes (see `docs/test-plan.md` / `test/README.md`): C++ **359** bare / **355** shield / **3** bare VCC-switch / **1** custom-1M tests passed; Python **31**; tools **62**; all four envs size/symbol PASS — `shield_stock` 109,714 B flash / 2,445 B RAM; `shield_custom` 109,758 / 2,637 B; `bare_mega2560_stock` 90,056 / 1,180 B; `bare_mega2560_custom` 90,046 / 1,372 B (custom RAM +192 B for RX buffer; custom baselines updated in `tools/check_size.py`).
- AVRDUDE PR #2260: local fork `C:\Users\jschl\dev\avrdude`, branch `feature/stk600-serial-xprog` @ **`2ba63556`** (PR commits `38edd4e2` + `2ba63556`; pre-PR upstream baseline `cd9a696b`); existing fork artifact `build\src\avrdude.exe` (18,167,899 B) is **not provenance-verified** and baseline/PR binaries must be built/verified in Q0.3. Stock AVRDUDE 8.3 is on PATH; offline check shows it has **no `stk600jtag` programmer id**.
- [ ] **PENDING:** ATmega64A HVPP and classic JTAG/AJTAG slices; all XMEGA target slices (direct mkII PDI verified on XM64: `Vtarget 3.3 V`, signature `1E 97 42`; ATmegaProg PDI blocked pending BSS138/2N7002 PDI_DATA shifter — TXS0108E on PDI_DATA failed); P12 physical USB STK600 (external); P13 physical USB AVRISP mkII (optional external); P6/P7 conditional AVRDUDE programmer types; P10 bench-only XPROG client; optional writes/OCD/fuse tests.
- PR #2260 context: upstream PR is pending/not merged; historical CI/comment status is not re-queried here; nit reply posted on the PR; stefan's request for a **real target example** is pending the Q3.2 with-PR vs baseline transcript. No PR posting/contact is performed by this checklist.

---

## Execution Rules, Constraints & Status Legend

1. **Sequential, one gate at a time;** read-only checks precede any erase/program/write; writes only on **spare/sacrificial chips** with recorded originals and a recovery path. Never use an original/production chip.
2. **Safety constraints (locked):**
   - **XMEGA is 3.3 V class:** external target VDD **3.30 V**, 0.10 A limit start, common ground, 100 nF decoupling; **level-safe adapters mandatory** — **PDI_DATA (D42 ↔ SV1.1) uses a BSS138/2N7002 pass-MOSFET + two 10 kΩ pull-ups** (gate = XM64 3.3 V rail, source = SV1.1 + 10 kΩ to 3.3 V rail, drain = Mega D42 + 10 kΩ to Mega 5 V, common GND); **never use TXS0108E on PDI_DATA** (always-on ~4 kΩ smart pull-up + edge accelerators fight the XMEGA PDI_DATA bus keeper; bench PDI via TXS on DATA failed `RSP_FAILED`/timeout even at 3.3/3.3 V, while direct mkII PDI reads `1E 97 42` at `Vtarget 3.3 V`). PDI_CLK (D41→SV1.5) uses 1 kΩ/2 kΩ divider, 74LVC125/74LVC1T45 on XM64 3.3 V, or **TXS0108E Ch1 only** (VCCA=XM64 3.3 V, VCCB=Mega 5 V, OE→VCCA, GND common, 100 nF at VCCA+VCCB). **TXS0108E is for JTAG** (Ch3 D4→JP3.7, Ch4 D5→JP3.5, Ch5 D6→JP3.6, Ch6 JP3.8→D7; Ch1 optional PDI_CLK; **Ch2 NEVER PDI_DATA**; Ch7–Ch8 spare) or discrete 74LVC/74AHCT fallback; target-side signals must stay **≤3.3 V and never >3.6 V**. Never apply 5 V or 12 V to XMEGA pins. D43 is unused for PDI. **Available board: Barion XM64, ATxmega128A3U (sig `1E 97 42`, JTAG part `0x9742`); exact SV1 PDI, JP3 JTAG and JP7/JP8 power rules are in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md).** XM64 power: Mini-USB cable (JP8 fitted, onboard 1117 → 3.3 V) **or** external current-limited 3.3 V on JP7 pins 3–5/GND with JP8 removed — never both, never Mega 5 V/VCC to XM64. Verified SV1 pinout (vendor PDF/crop + working mkII guide `XM64/docs/programming/README.md` §2.3): 1=PDI_DATA (MCU 56), 2=VCC 3.3 V rail (reference/measure only), 3/4=NC, 5=RESET/PDI_CLK (MCU 57), 6=GND. The original `XM64/docs/XM64_pinmap.md` agrees and is right; the modified local KiCad netlist under `hardware_schematics/Barion_XM64` swaps pins 2/6 and must not be used for physical wiring. Verify with unpowered DMM continuity first.
   - **The bare Mega never drives target VCC** (logical VCC pin 19 is a no-op); target VDD always comes from the external current-limited supply. ATmega64A/classic JTAG target VDD **5.00 V**, 0.10 A limit start.
   - **HVPP 12 V reset driver only:** external **+12.00 V** reset-driver supply, 0.10 A limit start, feeds only the all-MOSFET `HVPP_Reset` node (D39/D40) — never a Mega GPIO or target logic pin. Safe idle: 12 V off, D39 = 0 V, D40 high, `HVPP_Reset` ≤~0.2 V. Power down/rails off before rewiring.
   - **No 2 Mbaud** (unsupported; only 115200 stock and 1,000,000 custom profiles exist). **No USART3 fast path** (XCK3/PJ2 is pin 65, not on headers; use default bit-bang PDI/TPI only, D14/D15 unused).
   - **No sibling firmware edits** (`atmega16u2-bridge` untouched); one target/fixture at a time; HVPP and HVSP share `HVPP_Reset` — never connect both.
3. **Bootloader uploads are always 115200 + DTR**, for custom and stock bridges alike: PlatformIO `-t upload --upload-port COMx` or `avrdude -c wiring -p m2560 -b 115200`; never try to upload at 1 Mbaud.
4. **Record everything:** for every case record UTC/local date/time, operator, candidate git commit, Mega env, hex/binary/tool SHA-256, COMx, bridge profile/baud, target marking/package, exact commands, full output/exit codes, scope/DMM readings, supply limits, result, evidence folder/transcript path. Raw transcripts/captures stay in a dated bench evidence folder; add only proven summaries to docs.
5. **Status discipline:** `[ ] PENDING` → `[x] PASS` or `[x] FAIL` only with evidence; `[~] N/A` only with a stated reason; `[~] BLOCKED-EXTERNAL` for P12/P13 or missing hardware; `[!] STOPPED` after a stop rule. Leave untested boxes pending; never claim unrun target tests.
6. **Stop on mismatch/fault:** apply the stop rules below; at most one clean re-check after verifying wiring/port/rail; no retry-until-it-works. No push/merge/commit outside owner direction; `STATUS.md` stays untracked.

**Status legend:** `[ ] PENDING` · `[x] PASS` · `[x] FAIL` · `[~] N/A` · `[~] BLOCKED-EXTERNAL` · `[!] STOPPED`. **AVRDUDE aliases used below:** `COMx` = actual port (`COM7` currently for stock; `COM13` when the custom bridge is restored); `<BAUD>` = `1000000` for P1 custom / `115200` for P2 stock; `avrdude` = stock 8.3; `avrdude-baseline` = pre-PR `cd9a696b`; `avrdude-pr2260` = PR `2ba63556` build (record actual paths/SHA-256 in Q0.3).

---

## Programmer & Host Path Matrix

| ID | Programmer / host path | Transport / firmware | Target chip(s) / interface | Mandatory? | Current status | Reference cases |
|---|---|---|---|---|---|---|
| **P1** | ATmegaProg firmware on bare Mega 2560 + **custom fixed-1 Mbaud 16U2 bridge** (`bare_mega2560_custom`, 1,000,000, COM13) | Serial `STK500_2` over 16U2 USB-CDC, 1,000,000 8N1 | ATmega64A ISP/HVPP/classic JTAG; XMEGA PDI/JTAG | **Yes — primary bench programmer** | Link/upload **PASS** (prior); **post-fix 1 Mbaud smoke 8/8 PASS + ATmega64A ISP 3/3 full cycles PASS**; HVPP/JTAG/XMEGA **PENDING** (custom bridge swapped back to stock currently) | Q1.1, Q1.2, Q2.*, Q3.* |
| **P2** | ATmegaProg firmware on bare Mega 2560 + **stock 16U2** (`bare_mega2560_stock`, 115200) | Serial `STK500_2` over stock 16U2, 115200 8N1 | ATmega64A ISP/HVPP (+classic ISP under `stk600`); XMEGA PDI | **Yes — stock fallback** (16U2 restored on bench) | Restore/flash/115200 smoke **PASS**; **ATmega64A ISP full end-to-end 3/3 cycles PASS** (COM7, 2026-12-25/26); HVPP/XMEGA PDI **PENDING** | Q1.3, Q2.1/Q2.2, reruns of Q2.3/Q3.1 |
| **P3** | **AVRDUDE 8.3 `-c stk500v2`** against P1/P2 | Serial STK500v2 | **ATmega64A classic ISP** | **Yes** | **P2 stock and P1 custom PASS (Q2.1/Q2.2, full end-to-end 3/3 cycles each)** | Q2.1, Q2.2 |
| **P4** | **AVRDUDE 8.3 `-c stk500pp`** against P1/P2 + `tools\avrdude_preflight.ps1` | Serial STK500v2 HVPP | **ATmega64A HVPP** | **Yes** | PENDING | Q2.3, Q2.4, Q2.5 |
| **P5** | **AVRDUDE PR #2260 serial STK600 dialect `-c stk600`** vs baseline non-PR build, against P1/P2 | Serial STK500v2 framing, STK600 dialect | **XMEGA PDI** (`x128a3u` for XM64 ATxmega128A3U; substitute if other part); **ATmega64A classic ISP** regression | **Yes — PR regression + target example for stefan** | PENDING | Q2.6, Q3.2, Q4.1 |
| **P6** | **AVRDUDE PR #2260 serial `-c stk600jtag`** (conditional on build/config) against P1/P2 | Serial STK500v2 framing, XPROG JTAG | **XMEGA JTAG**; **ATmega64A classic JTAG is N/A** (config mode is `PM_XMEGAJTAG` only) | **Conditional/optional**; P10 covers fallback | PENDING (verify id/mode in Q0.3) | Q0.3, Q3.4 (Q2.7 fallback P10) |
| **P7** | **AVRDUDE PR #2260 serial `-c stk600pp`** (ATmega64A HVPP) and **`-c stk600hvsp`** (no HVSP chip → N/A target) | Serial STK500v2 framing | **ATmega64A HVPP**; HVSP **N/A** | **Optional/conditional** (do not block on `stk600hvsp`) | PENDING / N/A | Q2.10, P14 |
| **P8** | **Python read-only PDI smoke** `tools\xprog_pdi_smoke.py --allow-pdi-read` against P1/P2 | Serial STK500v2 + XPROG PDI (read-only; no erase/write in tool) | **XMEGA PDI** | **Yes** | PENDING | Q3.1, Q1.3 |
| **P9** | **Python classic JTAG GDB stub** `tools\avr_jtag_gdbstub.py --allow-debug` against P1/P2 | Serial STK500v2 + XPROG classic JTAG OCD | **ATmega64A classic JTAG OCD** (OCDEN programmed, lock clear) | **Optional** | PENDING | Q2.9 |
| **P10** | **Bench-only generic STK500v2/XPROG client** (not shipped; record script SHA-256) against P1/P2 | Serial STK500v2 + XPROG JTAG | **ATmega64A classic JTAG** IDCODE/read/boundary scan; **XMEGA JTAG** IDCODE/read where P6 unavailable | **Mandatory fallback** if P6 cannot cover read-only JTAG checks | PENDING (script to be identified/hashed) | Q2.7, Q2.8, Q3.4 fallback |
| **P11** | **Bootloader upload path** PlatformIO / `avrdude -c wiring -p m2560 -b 115200` through 16U2 pass-through | USB-CDC + Mega 2560 bootloader (115200 + DTR) | **ATmega2560 itself** (not target chip) | **Yes** | PlatformIO uploads **PASS** for custom (2×, prior) and stock (2×, COM7); explicit `-c wiring` **PENDING** | Q1.1, Q1.2, Q1.3 |
| **P12** | **Physical USB STK600 hardware** (external owner; e.g. MCUdude/upstream context) | Raw USB bulk framing (`-P usb`), baseline vs PR build | Owner's target/routing+socket card; optional `stk600jtag`/`stk600pp` if setup allows | **External — required before upstream qualification claim** | **BLOCKED-EXTERNAL** (not our bench) | Q4.2 |
| **P13** | **Physical USB AVRISP mkII** (optional external regression) | Raw USB bulk framing (`usb_frame` mkII path touched by PR) | Same part with baseline vs PR build | **Optional external** | **BLOCKED-EXTERNAL** | Q4.3 |
| **P14** | Other/not-applicable programmer paths (HVSP no chip, TPI/UPDI/debugWIRE, shield hardware, serial-over-USB framing, Atmel software) | — | Explicit N/A entries | N/A or optional | N/A | P14 table |

---

## Q0 — Build & Host Qualification Gate — `[ ] PENDING` (Q0.1 host gate PASS on `33df757`; Q0.2 self-tests PASS; Q0.3 AVRDUDE builds PENDING)

**Exit gate:** Q0.1–Q0.3 PASS with recorded evidence; all four environments build and pass host/size/device-table gates; baseline and PR AVRDUDE binaries exist, are hashed/versioned, and their programmer/part availability (especially `stk600jtag`) is recorded. No target/hardware result is needed for Q0.

### Q0.1 — Candidate snapshot, full host suite, size gate, device tables, diff/links — `[x] PASS` (recorded on `33df757`, after the transport fix)

**Recorded evidence (2026-12-25, after EEPROM per-byte fix):** full wrapper green: C++ **359** bare / **355** shield / **3** bare VCC-switch / **1** custom-1M (all 0 failed; +1 per frontend for `isp_program_eeprom_nonpaged_terminates_each_byte`), Python **31** OK, tools **62** OK, all four size/symbol checks PASS with actuals below; device tables up to date/consistent; self-tests pass.
- **Prereqs:** clean checkout on `feature/16u2-1mbaud` (record whether docs-only checklist commit is included); MinGW `g++`/`make`, Python 3, PlatformIO CLI; no hardware needed.
- **Commands (PowerShell, repo root):**
  ```powershell
  git status --short --branch; git rev-parse HEAD; git log --oneline -6
  .\test\run_host_tests.ps1          # builds 4 envs + C++/Python/tools + size/symbol gate
  python tools\check_size.py --build # shield_stock+shield_custom+bare_mega2560_stock+bare_mega2560_custom
  python tools\gen_device_tables.py --check
  python tools\check_device_tables.py
  git diff --check
  ```
- **Expected/pass criteria:** `run_host_tests.ps1` ends “All host tests and checks passed.” C++ **359** bare / **355** shield / **3** bare VCC / **1** custom-1M (all 0 failed); Python **31** OK; tools **62** OK; all four size/symbol checks PASS with actuals `shield_stock` 109,714 B flash / 2,445 B RAM (limit 114,727/2,567), `shield_custom` 109,758 / 2,637 (limit 114,731/2,768), `bare_mega2560_stock` 90,056 / 1,180 (limit 94,105/1,239), `bare_mega2560_custom` 90,046 / 1,372 (limit 94,109/1,440); `gen_device_tables.py --check` → UP TO DATE (XMEGA 38, UPDI 131, debugWIRE 54, classic JTAG 55); `check_device_tables.py` → OK (38/50 XMEGA, 131/140 UPDI, 54/87 debugWIRE, 55/81 classic JTAG); `git diff --check` exit 0; all relative markdown links in changed/root docs resolve to existing files (`Test-Path` each target), `STATUS.md` still untracked and untouched.
- **Evidence:** full wrapper transcript, size/table outputs, link/diff check result, git status/commit; **stop** if any build/test/size/table/link/diff check fails.

### Q0.2 — Offline helper self-tests & preflight dry-run (no hardware) — `[x] PASS` offline helper self-tests (recorded on `33df757`); `[ ] PENDING` preflight dry-run
- **Commands:**
  ```powershell
  python tools\serial_smoke.py --self-test
  python tools\xprog_pdi_smoke.py --self-test
  python tools\avr_jtag_gdbstub.py --self-test
  python tools\avr_dw_gdbstub.py --self-test          # optional debugWIRE helper; not target-qualified here
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Baud 1000000
  ```
- **Expected/pass criteria:** each self-test exits 0 with its OK line (serial smoke suite; `XPROG/PDI read-only self-test OK: 16 bytes ...`; JTAG fake-target GDB stub OK; optional DW OK); preflight dry-run exits 0 **without opening COMx**, prints exact read-only `stk500pp` command + warnings + “Dry run: pass -Execute to run this read-only preflight.” (no `-Execute`, no hardware access).
- **Evidence:** commands, exit codes, outputs; **stop** on any self-test failure or unexpected COM access.

### Q0.3 — AVRDUDE stock 8.3 + baseline/PR #2260 builds & capability check — `[ ] PENDING`
- **Prereqs:** stock AVRDUDE 8.3; fork `C:\Users\jschl\dev\avrdude` on branch `feature/stk600-serial-xprog` @ `2ba63556`; clean build environment (observed CMake/Ninja/`C:/msys64/mingw64/bin/gcc.exe`, RelWithDebInfo; USB support if testing physical P12/P13). Do **not** modify/clean the fork's tracked files or assume its existing `build\src\avrdude.exe` matches `2ba63556`; build from clean checkouts/worktrees/copies of `cd9a696b` (baseline, without PR) and `2ba63556` (PR #2260) using the fork's CMake/Ninja workflow, recording exact build commands and config flags. Keep baseline/PR binaries in separate paths (`avrdude-baseline`, `avrdude-pr2260`).
- **Commands (offline/version/capability only; no `-P`/port):**
  ```powershell
  avrdude -v; avrdude -c '?' | Select-String 'stk500v2|stk500pp|stk600|wiring|avrisp'
  avrdude -p x128a3u -c '?' | Select-String 'stk600|stk500v2|avrispmkII'
  avrdude -p m64a  -c '?' | Select-String 'stk600|stk500v2|stk500pp|wiring'
  avrdude-baseline -v; avrdude-pr2260 -v
  avrdude-pr2260 -c '?' | Select-String 'stk600|stk600jtag|stk600pp|stk600hvsp|stk500v2|stk500pp|wiring'
  avrdude-pr2260 -p x128a3u -c '?' | Select-String 'stk600|stk600jtag'
  avrdude-pr2260 -p m64a  -c '?' | Select-String 'stk600|stk500pp|stk600pp'
  Get-FileHash avrdude-baseline,avrdude-pr2260,avrdude -Algorithm SHA256
  git -C C:\Users\jschl\dev\avrdude rev-parse HEAD; git -C C:\Users\jschl\dev\avrdude log --oneline -4
  git -C C:\Users\jschl\dev\avrdude diff --stat cd9a696b..2ba63556 -- src/stk500v2.c src/stk500v2_private.h
  ```
- **Expected/pass criteria:** stock prints `Avrdude version 8.3`; baseline/PR print their build version and commit provenance (`2ba63556` / `38edd4e2`; record if `-v` lacks git id and record binary SHA-256); both list `stk600`, `stk600pp`, `stk500v2`, `stk500pp`, `wiring`; fork diff touches only `src/stk500v2.c` and `src/stk500v2_private.h`; **record explicitly** whether `stk600jtag` is present in PR build and which modes it reports (`avrdude-pr2260 -p x128a3u -c ?`): current fork config defines `stk600jtag` as `PM_XMEGAJTAG` only (no classic `PM_JTAG`), so `-c stk600jtag -p m64a` is expected unsupported → P6 classic AVR is N/A and **P10 fallback is mandatory**. Stock 8.3 currently has no `stk600jtag` id. Record `-c stk600 -p m64a` as classic ISP (STK600 dialect), and `-c stk600 -p x128a3u` as PDI for the XM64 ATxmega128A3U (substitute part if different).
- **Evidence:** paths, versions, SHA-256 of stock/baseline/PR binaries, fork commit IDs, diffstat, capability table, decision for P6 (available vs fallback P10) and P7; **stop** if PR binary cannot be built/provenanced or `stk600` serial support is absent — record and do not run target claims.

---

## Q1 — Link / Bridge Qualification Gate — `[ ] PENDING` (stock restore/flash/115200 smoke, custom post-fix 1 Mbaud smoke, ATmega64A ISP target validation on both profiles and PlatformIO uploads PASS; explicit `-c wiring` upload and HVPP/XMEGA target checks PENDING)

**Exit gate:** P1 custom 1 Mbaud link+smoke and bootloader uploads verified; explicit `-c wiring` upload recorded; P2 stock 16U2 restored/flashed/115200 link+upload and minimal read-only target checks verified. Current state: stock restore/flash/115200 smoke PASS (COM7, candidate `33df757`); **custom post-fix 1 Mbaud `serial_smoke.py` 8/8 PASS + ATmega64A ISP 3/3 full cycles PASS (COM13, 2026-12-26);** **ATmega64A ISP target validation PASS on both profiles** (see [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md)); stock 16U2 restored afterwards; explicit `-c wiring` upload PENDING; ATmega64A HVPP and XM64 PDI target checks PENDING (XM64 PDI blocked pending BSS138/2N7002 PDI_DATA shifter; direct mkII PDI works).

### Q1.1 — P1 custom 1 Mbaud link smoke, identity, firmware & upload re-check — `[x] PASS` (recorded 2026-12-24/25, before host transport fix `33df757`; rerun unmodified 1 Mbaud smoke after fix when custom bridge is restored)
- **Recorded evidence (2026-12-24/25):** `bare_mega2560_custom` flashed twice via 115200 bootloader, read-back verified, prior 89,628 B flash / 1,180 B RAM, sig `0x1e9801`, fuses read-only `E:FD H:D8 L:FF`; bridge enumerates `ATmega16U2` / `ATmega16U2 USB Bridge`, COM13, `2341:0042`; `python tools\serial_smoke.py --port COM13 --baud 1000000` → exit 0, **3/3 runs, 8/8 checks each**. **2026-12-26 rerun after host transport fix + custom-1M RX fix:** sibling custom 16U2 flashed/readback-verified (bootloader preserved), `bare_mega2560_custom` 90,046 B uploaded/verified, unmodified `tools\serial_smoke.py --port COM13 --baud 1000000` **8/8 PASS**, and ATmega64A 1 Mbaud ISP **3/3 full cycles PASS**; stock 16U2 restored afterwards.
- **Re-check commands (no target connected):**
  ```powershell
  pio device list
  python tools\serial_smoke.py --list
  python tools\serial_smoke.py --port COMx --baud 1000000
  Get-FileHash .pio\build\bare_mega2560_custom\firmware.hex -Algorithm SHA256
  ```
- **Expected/pass:** port is `ATmega16U2`/`ATmega16U2 USB Bridge` (never select by VID/PID alone), smoke exits 0 with **8/8 checks PASS** (`sign_on: "STK500_2"`, build/hw/sw/vtarget/SCK parameters, benign SET_PARAMETER/LOAD_ADDRESS, malformed-frame recovery); DTR/RTS remain deasserted before open; no target entry/erase/write commands.
- **Evidence:** env, hex SHA-256, port/identity, smoke transcript, run count; **stop** on identity/timeout/checksum mismatch or ambiguous port (at most one clean re-check after verifying port/baud).

### Q1.2 — P11 bootloader upload path (custom and stock; PlatformIO + explicit `avrdude -c wiring`) — `[x] PASS` PlatformIO (custom 2× prior, stock 2× COM7); `[ ] PENDING` explicit `-c wiring`
- **Recorded evidence:** custom bridge: `bare_mega2560_custom` uploaded twice at 115200, 89,628 B written+verified, sig `0x1e9801`, fuses read-only `E:FD H:D8 L:FF`. Stock bridge: `bare_mega2560_stock` uploaded twice via `pio run -e bare_mega2560_stock -t upload --upload-port COM7`, 89,624 B written+verified, sig `0x1e9801`, fuses read-only `E:FD H:D8 L:FF`, `upload_speed` 115200/wiring. Explicit `avrdude -c wiring` upload not yet run (PENDING).
- **Commands (bootloader always 115200 + DTR, never 1 Mbaud):**
  ```powershell
  pio run -e bare_mega2560_custom -t upload --upload-port COMx
  # explicit avrdude/bootloader path through 16U2 pass-through (same image):
  avrdude -c wiring -p m2560 -P COMx -b 115200 -U flash:w:.pio\build\bare_mega2560_custom\firmware.hex:i
  ```
- **Expected/pass:** upload writes/verifies 89,628 B flash (record hex SHA-256; read-back/verification OK); Mega resets into application, custom 1 Mbaud smoke still 8/8; `avrdude -c wiring` exits 0 (“avrdude done. Thank you.” or equivalent) and leaves application running; no fuse/EEPROM writes. Both custom and stock paths use the **same 115200 + DTR bootloader upload**; only the normal-session BAUD differs.
- **Evidence:** `pio`/avrdude transcripts, hex hash, read-back/verify, signature/fuses read-only; **stop** on DTR/upload failure, wrong signature or port switch.

### Q1.3 — P2 Stock 16U2 stage (user restores stock firmware) — `[x] PASS` restore/flash/115200 link smoke (COM7) + ATmega64A ISP full target validation; `[ ] PENDING` HVPP / XMEGA PDI target reruns
- **Recorded evidence (2026-12-25; candidate `33df757`):**
  - **JTAGICE mkII read-only probe:** ATmega16U2 signature `1E 94 89`, fuses `FF/D9/F4/FF`; backup `backups\16u2-backup-20261224-143702` all hashes/integrity verified.
  - **Stock restore:** raw JTAGICE restore (`-c jtag2isp -B 125kHz -P usb`, chip erase + flash + EEPROM) succeeded after a **>6 s settle** between JTAGICE avrdude invocations; full 16 KiB flash and 512 B EEPROM read-back matched the backup byte-for-byte, bootloader preserved (`e441d3c0…`), fuses/lock `FF/D9/F4/FF`, user power-cycled. Note: the first restore attempt failed before any write because back-to-back JTAGICE avrdude sessions lose USB re-open; the chip stayed intact on custom firmware, and with the settle delay the restore succeeded. This is host/JTAGICE operational evidence only; no sibling updater edits.
  - [x] **Enumeration:** stock firmware enumerates as **COM7** (`USB VID:PID=2341:0042 SER=5583834323335101B030`).
  - [x] **Stock firmware flash:** `pio run -e bare_mega2560_stock -t upload --upload-port COM7` succeeded (115200 + DTR, wiring bootloader; m2560 signature `0x1e9801`, latest **90,056 B** written+verified, fuses read-only `E:FD H:D8 L:FF`, `upload_speed` 115200/wiring).
  - [x] **Stock 115200 link smoke:** before the fix, unmodified `tools\serial_smoke.py` failed at 115200 on Windows/pyserial 3.5 because `SerialTransport.recv_bytes()` assigned `serial.timeout` per call (`SetCommState` during receive corrupted frames); a diagnostic fixed-timeout in-memory smoke passed 8/8, confirming the firmware/app path. Fixed in `33df757` (fixed nonblocking open timeout + monotonic/`in_waiting` polling; no post-open timeout/port writes). After the fix, unmodified `python tools\serial_smoke.py --port COM7 --baud 115200` passed **4/4 runs, 8/8 checks each** (`STK500_2`, params, benign commands, malformed-frame recovery).
  - [x] **ATmega64A ISP stock target validation: PASS (COM7, 115200, 2026-12-25/26).** Correct wiring D51/MOSI→**PE0 pin 2**, D50/MISO→**PE1 pin 3**, D52/SCK→PB1 pin 11, D53/RESET→pin 20, D13/PB7 clock→XTAL1 pin 24 (no crystal; OWON VDS1022 measured ~7.98 MHz). Initial signature `1E 96 02`, fuses `BF/97/FF`, lock `FC`→`FF`; chip erase, 64 KiB flash and 2 KiB EEPROM program/verify/raw readback exact; final firmware **3/3 back-to-back full cycles PASS**; EEPROM per-byte firmware defect found and fixed; final target fuse readback after later custom bench stress is `1B/03/FC` via both profiles (chip remains functional; see validation doc). Evidence summary: [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md).
  - [ ] **ATmega64A HVPP and XMEGA PDI stock reruns: PENDING.** ATmega64A HVPP not wired/tested (external 12 V reset driver needed). XM64 direct mkII PDI works (`Vtarget 3.3 V`, sig `1e9742`), but ATmegaProg PDI is blocked pending a BSS138/2N7002 PDI_DATA shifter (TXS0108E on PDI_DATA failed — see Q3). `COMx` = COM7 while stock is installed; set `<BAUD> = 115200` for all P2 sessions (`-b 115200`, `--baud 115200`, `-Baud 115200`).
- **Owner/prereqs:** stock 16U2 firmware is now restored/installed on the Mega 2560 by the user (user handles backup/restore; do **not** edit sibling bridge firmware or assume stock USB ID distinguishes it — still `2341:0042`). No target write/erase is needed for the remaining stock read-only checks; use spare targets and re-verify wiring.
- **Remaining steps/commands (record each):**
  - [ ] Minimal stock-fallback read-only reruns on spare targets (after wiring re-verified and supplies configured):
    - ATmega64A ISP: `avrdude -c stk500v2 -p m64a -P COM7 -b 115200 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h` → exit 0, signature `1e9602`, fuses/lock recorded.
    - ATmega64A HVPP: `powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COM7 -Baud 115200 -Execute` (or raw `avrdude -c stk500pp -p m64a -P COM7 -b 115200 -v ...`) → exit 0, signature `1e9602`, safe reset-driver idle restored.
    - XMEGA PDI: `python tools\xprog_pdi_smoke.py --port COM7 --baud 115200 --allow-pdi-read` → exit 0, all PASS lines + 16 bytes at `0x00800000` (signature region read optional; 3.30 V + level-safe adapter mandatory).
  - [ ] Optional stock-stage P5 read-only: `avrdude-pr2260 -c stk600 -p x128a3u -P COM7 -b 115200 -v -U signature:r:-:h` on the XM64 board (record; expected `1e9742`; P1 is primary P5 target) — only after Q0.3 confirms PR binary.
  - [ ] Explicit P11 alternative (if desired): `avrdude -c wiring -p m2560 -P COM7 -b 115200 -U flash:w:.pio\build\bare_mega2560_stock\firmware.hex:i` → exit 0 (remains PENDING in Q1.2).
- **Acceptance:** restore/flash/read-back and 115200 serial smoke 8/8 are **PASS** with evidence (above). Stock fallback is not fully proven until minimal ATmega64A ISP/HVPP + XMEGA PDI read-only checks also PASS; keep those pending. Record limitations if a target/test is deferred. **Stop** on wrong signature, overcurrent, heating/odour, or unsafe idle.

---

## Q2 — ATmega64A Target Qualification Gate — ISP `[x] PASS`; HVPP/JTAG `[ ] PENDING`

**Target:** spare **ATmega64A** (optionally ATmega64; avrdude `-p m64a`), 64-pin TQFP/MLF, signature **`1e9602`** (`1E 96 02`). **Never assume fuse/lock values:** docs cite spare expected hfuse `97` and lock `FC`; record actual lfuse/hfuse/efuse/lock and flag any difference. Reference wiring/safety slices: `TARGET_TEST_PLAN.md` §1.0–1.9 and `docs/hardware/bare_all_protocols_wiring.md`. **Exit gate:** Q2.1–Q2.4 (and Q2.6 P5 read-only) PASS with evidence; Q2.7/P10 mandatory if P6 unavailable; optional slices recorded or explicitly deferred. **ISP evidence:** [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md).

### Q2.0 — Target pre-slice: marking, package, pin mapping, unpowered DMM — `[x] PASS` ISP wiring verified; HVPP/JTAG mapping pending
- [ ] Inspect marking/package (ATmega64A vs ATmega64, TQFP64/MLF64/VQFN64); record it. Confirm exact pin numbers against the part datasheet and `TARGET_TEST_PLAN.md` §1.0; do not rely on memory. Record which interface will be wired first (ISP).
- [x] **ISP wiring one target only (verified 2026-12-25):** **ATmega64A programming data uses PE0/PE1, NOT PB2/PB3** (DS8160 §31.9 / Table 31-13): D51/MOSI → **PE0/PDI pin 2**; D50/MISO → **PE1/PDO pin 3**; D52/SCK → PB1 pin 11; D53/RESET → RESET pin 20; D13/PB7 clock output → **XTAL1 pin 24** (external clock needed with `lfuse=0xBF`, `CKSEL=1111`, no crystal; OWON VDS1022 CH1 ~7.98 MHz). External **5.00 V** to VCC pins 21/52 + AVCC 64, common GND pins 22/53/63, 100 nF decoupling. Wiring data to pins 12/13 failed ISP entry even with clock.
- [ ] HVPP/JTAG wiring as applicable per `TARGET_TEST_PLAN.md` §1.0 (HVPP D22–D40 + D39/D40 `HVPP_Reset` only + passive 64-pin adapter; JTAG D4 TCK, D5 TMS, D6 TDI, D7 TDO). Supply rails **off**; no short VDD–GND; no target pin wired to +12 V/D39/D40 except `HVPP_Reset` to RESET only.
- **Acceptance/evidence:** marking/package, pin map, DMM checks, supplies off. **Stop** on any mapping/orientation doubt.

### Q2.1 — P1/P3 (P2 stock rerun) ISP read-only via stock AVRDUDE `-c stk500v2` — `[x] PASS` P2 stock + P1 custom (2026-12-25/26)
- **Prereqs:** Q2.0 clean; only ISP target connected; external 5.00 V on, 0.10 A limit; Mega runs P1 (`bare_mega2560_custom`, COMx) — P2 rerun in Q1.3 with `-b 115200`.
- **Command (P1; replace COMx; use `-b 115200` for P2):**
  ```powershell
  avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
  ```
- **Expected/pass:** exit 0; “AVR device initialized and ready to accept instructions”; signature **`1e9602`**; record all fuse/lock bytes (verify/flag expected hfuse `97`, lock `FC`; no writes sent by this command). Supply current normal, no heating.
- **Recorded P2 stock PASS (COM7, 115200, `-B 125kHz` and `-B 500kHz`):** exit 0; signature `1E 96 02`; initial `lfuse=0xBF`, `hfuse=0x97`, `efuse=0xFF`, original `lock=0xFC`; calibration `a4 a3 9f a1`; prodsig 24 bytes read; external clock on XTAL1 pin 24 ~7.98 MHz (OWON VDS1022). **Recorded P1 custom PASS (COM13, 1,000,000, `-B 500kHz`):** exit 0; signature `1E 96 02`; initial same fuses/lock; 1 Mbaud `serial_smoke.py` 8/8 PASS. **Final bench state (after custom stress + power cycle):** both profiles read signature `1E 96 02` and fuses `1B/03/FC`, lock `FF`; chip remains functional with external clock; fuse change caused by stray fuse-write ISP opcodes from a bit-shifted SPI stream after a target clock glitch during the hung 1M flash write. Evidence summary: [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md).
- **Evidence:** full `-v` transcript/exit code, signature/fuses/lock, supply reading, optional scope D50–D53 0–5 V and SCK rate. **Stop (S\*)** on any other signature, wrong device, timeout, overcurrent, or fuse mismatch review. Proceed to Q2.2 only after PASS.

### Q2.2 — P1/P3 (P2 stock rerun) ISP erase / program / verify / EEPROM (spare only) — `[x] PASS` P2 stock + P1 custom (2026-12-25/26)
- **Prereqs:** Q2.1 PASS; same wiring/supplies. Prepare small known `test_m64a.hex` and `test_m64a.eep`; record SHA-256 of both.
- **Commands (P1 `-b 1000000`; P2 uses `-b 115200`):**
  ```powershell
  avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -v -e
  avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -v -U flash:w:test_m64a.hex:i -U flash:v:test_m64a.hex:i
  avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -v -U flash:r:readback_m64a.hex:i
  avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -v -U eeprom:w:test_m64a.eep:i -U eeprom:v:test_m64a.eep:i
  avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -v -U eeprom:r:readback_m64a.eep:i
  ```
- **Expected/pass:** chip erase OK; flash program/verify OK; readback/flash byte-identical to test image (compare via `fc /b` or Python hash); EEPROM write/verify/readback identical; signature/fuses/lock unchanged from Q2.1 (no fuse/lock writes here).
- **Recorded P2 stock PASS (COM7, 115200, `-B 500kHz`, final firmware 90,056 B):** **3/3 back-to-back cycles PASS** — each: chip erase OK (lock `FC`→`FF`, flash empty, EEPROM preserved by EESAVE) → 64 KiB deterministic flash (`SHA-256 421b7ebf…`) write/verify/raw readback exact → 2 KiB EEPROM (`SHA-256 0b0921c6…`) write/verify/raw readback exact; same-value fuse writes `BF/97/FF` verified unchanged earlier before stress; `-B 125kHz` read path (signature/fuses/lock + full EEPROM) passed earlier. **Recorded P1 custom PASS (COM13, 1,000,000, `-B 500kHz`, final firmware 90,046 B):** **3/3 back-to-back cycles PASS** with exact flash/EEPROM SHA-256 above (write/verify ~35.5 s, readback ~11.9 s per flash cycle). **Firmware fixes during this validation:** (1) non-paged EEPROM mode 0x84 per-byte termination (`7c46f58`); (2) custom-1M RX overflow on 266-byte page frames — UART drained every poll + `SERIAL_RX_BUFFER_SIZE=256` custom envs only; full custom cycle failed before the fix and passed 3/3 after. Evidence summary: [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md).
- **Evidence:** all transcripts/exit codes, image hashes, comparison output, read-back hashes. **Stop** on verify/compare mismatch; power down target and disconnect ISP fixture before HVPP wiring.

### Q2.3 — P1/P4 (P2 stock rerun) HVPP dry-run + read-only preflight (spare; 5 V + 12 V reset driver) — `[ ] PENDING`
- **Prereqs:** Q2.2 PASS; power off; wire HVPP per `TARGET_TEST_PLAN.md` §1.0/§1.3 and `docs/hardware/bare_all_protocols_wiring.md` §1.1; external 5.00 V target VDD and external +12.00 V reset-driver supply, both 0.10 A limited; verify idle D39≈0 V, D40≈5 V, `HVPP_Reset`≤~0.2 V before entry; never connect 12 V to a Mega GPIO/logic pin.
- **Commands:**
  ```powershell
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Baud 1000000
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Baud 1000000 -Execute
  # raw equivalent:
  avrdude -c stk500pp -p m64a -P COMx -b 1000000 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
  ```
  (P2: `-Baud 115200` / `-b 115200`.)
- **Expected/pass:** dry-run exits 0 and echoes `signature 1e9602, hfuse 97, lock FC` + exact command/warnings, **no hardware**; `-Execute`/raw exits 0; signature **`1e9602`**; fuses/lock recorded (verify/flag expected `97`/`FC`); **no erase/program/fuse writes**. Scope/observe recommended: D39 and D40 never both high, dead time ~2 µs, `HVPP_Reset` ≈11.8–11.9 V only during entry, RDY/BSY/WR sane, currents within limits, no heating/odour; end safe idle (12 V off, D39=0, D40 high).
- **Evidence:** preflight dry-run/execute outputs, full `-v`, exit codes, scope/DMM idle/entry/end readings, supply currents. **Stop (S\*)** on 12 V anomaly, D39=D40=1, overcurrent, wrong signature, or abnormal idle — turn off rails.

### Q2.4 — P1/P4 (P2 stock rerun) HVPP erase / blank / program / verify / EEPROM (spare only) — `[ ] PENDING`
- **Prereqs:** Q2.3 PASS; keep HVPP wiring/supplies; same `test_m64a.hex`/`.eep` hashes from Q2.2.
- **Commands (P1 `-b 1000000`; P2 `-b 115200`):**
  ```powershell
  avrdude -c stk500pp -p m64a -P COMx -b 1000000 -v -e
  avrdude -c stk500pp -p m64a -P COMx -b 1000000 -v -U flash:r:blank_m64a.hex:i
  avrdude -c stk500pp -p m64a -P COMx -b 1000000 -v -U flash:w:test_m64a.hex:i -U flash:v:test_m64a.hex:i
  avrdude -c stk500pp -p m64a -P COMx -b 1000000 -v -U flash:r:readback_m64a.hex:i
  avrdude -c stk500pp -p m64a -P COMx -b 1000000 -v -U eeprom:w:test_m64a.eep:i -U eeprom:v:test_m64a.eep:i
  ```
- **Expected/pass:** erase OK; blank flash reads `0xFF` (65,536 B = 64 KiB; compare/hash); program/verify OK; readback byte-identical to test image; EEPROM verify/readback identical; fuses/lock unchanged from Q2.3; currents/thermal normal; safe idle restored (12 V off, D39=0, D40 high) then power down before changing wiring.
- **Evidence:** all transcripts/exit codes, blank/readback hashes/comparison, scope/safe-idle, supply readings. **Stop** on mismatch/timeout/overcurrent/12 V anomaly.

### Q2.5 — Optional fuse mapping / lock tests (last, spare only) — `[ ] PENDING` (DEFERRED/OPTIONAL)
- **Prereqs:** Q2.1–Q2.4 PASS; recorded originals and known ISP/HVPP recovery path; spare only. Follow `TARGET_TEST_PLAN.md` §1.5 / `docs/hardware/bringup_checklist.md` §3.1: write fuse values via `-c stk500v2`/`-c stk500pp`, read back after each write, then **restore recorded originals and verify**. Lock-bit writes are last and may require chip erase/HV recovery; do not touch lock bits unless prepared to sacrifice the spare. Record every write/readback/restoration. **Acceptance:** restored values verified or spare disposition documented; no fuse/lock surprise.

### Q2.6 — P1/P5 AVRDUDE PR #2260 serial `-c stk600` on ATmega64A (classic ISP regression) — `[ ] PENDING`
- **Prereqs:** Q0.3 PR/baseline binaries verified; Q2.1 PASS (ISP wiring/supplies, 5.00 V); spare target; no HVPP needed (this is classic AVR ISP under the STK600 dialect; `-c stk600` on `m64a` selects ISP).
- **Commands (same target/wiring/baud, run sequentially, record both):**
  ```powershell
  avrdude-pr2260   -c stk600 -p m64a -P COMx -b 1000000 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
  avrdude-baseline -c stk600 -p m64a -P COMx -b 1000000 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
  ```
  (P2 stock: `-b 115200`; optional write/verify only after read-only PASS and only on spare: `avrdude-pr2260 -c stk600 -p m64a -P COMx -b 1000000 -v -U flash:v:test_m64a.hex:i`.)
- **Expected/pass:** PR exits 0, signature **`1e9602`**, fuses/lock recorded, STK600 dialect selected over serial `STK500_2` sign-on without physical routing/periphery hardware checks; baseline output/exit recorded and differences documented (baseline serial `stk600` may use STK500/ISP dialect or fail differently — record exact, do not assume). No erase/write in this read-only case. **Acceptance:** PR read-only PASS and baseline/PR comparison recorded.
- **Evidence:** both full transcripts/exit codes, binary SHA-256, exact errors/behavior differences. **Stop** on signature mismatch/unsafe idle.

### Q2.7 — P1/P6/P10 Classic AVR JTAG read-only: IDCODE, memory reads, boundary scan (mandatory fallback) — `[ ] PENDING`
- **P6 status check (record in Q0.3; repeat here):** stock 8.3 has no `stk600jtag` id; fork config defines `stk600jtag` as `PM_XMEGAJTAG` only, so **ATmega64A classic JTAG via `-c stk600jtag` is N/A** (`avrdude-pr2260 -p m64a -c '?' | Select-String stk600jtag` expected empty; record exact result). Do not force unsupported combinations. Use **P10** (bench-only generic STK500v2/XPROG client, e.g. built on `test/py/stk500v2.py`; not a shipped repo tool; record script path + SHA-256; no repo tool/test edits).
- **Prereqs/wiring:** external 5.00 V (0.10 A), common GND; D4 TCK, D5 TMS, D6 TDI, D7 TDO per `TARGET_TEST_PLAN.md` §1.0/§1.6; JTAGEN programmed and JTD clear (record fuse state; verify D4–D7 idle inputs/LOW; no 12 V on JTAG). Reference `docs/hardware/jtag_adapter.md`.
- **P10 host sequence (record exact client commands/outputs):** `SETMODE JTAG` (mode `1`), `SET_PARAM JTAG_VARIANT=1`, `ENTER_PROGMODE`; **read-only** checks: `GET_IDCODE` (`0x50 0x10`), flash/EEPROM/fuse reads, optional factory-calibration signature `1E 96 02`, optional `GET_DEVICE` (classic JTAG row); then `LEAVE_PROGMODE`. Boundary scan (no programming session active): `SETMODE JTAG(1)`, `JTAG_VARIANT=1`, `BS_ENTER` (`0x50 0x30`); `BS_LOAD_IR` IDCODE + `BS_SCAN_DR` 32 bits; `BS_LOAD_IR` SAMPLE/PRELOAD + `BS_SCAN_DR` 205 bits (record raw bits); **do not load EXTEST** unless known-safe loads/pull-ups are prepared; `BS_LEAVE` (`0x50 0x34`).
- **Expected/pass:** IDCODE **`0x?960203F`** (revision nibble `?` varies; manufacturer `0x01F` in bits 11:1, LSB=1, part bits 27:12 = **`0x9602`**); auto-identified row page mode **1** (256-byte pages), IR **4**, BSR **205**, extended SPMCSR **`0x68`**; **OCDR discrepancy flagged:** brief lists `0x31` while `src/targets/prog_device_db.cpp`/vendored avrdude conf record **`0x22`** for ATmega64/64A — record what the session uses, rely on firmware auto-apply (no per-device override unless separately justified); memory/fuse/signature reads sane; boundary IDCODE matches and 205-bit SAMPLE scan completes; `LEAVE_PROGMODE`/`BS_LEAVE` releases D4–D7 inputs/LOW; target VCC never driven, no unexpected pin drive.
- **Evidence:** P6 N/A proof + P10 script SHA-256, full command/transcript, IDCODE/auto-table/OCDR used, read data, raw boundary bits, leave/pin checks. **Stop** on IDCODE/enter/read mismatch or stuck pins.

### Q2.8 — P1/P10 Optional classic AVR JTAG write / verify (spare only) — `[ ] PENDING` (OPTIONAL)
- **Prereqs:** Q2.7 PASS; same P10 client/wiring; spare only. Chip-erase or page-program a small known image + EEPROM pattern via classic JTAG `PROG_COMMANDS` mapping (page mode 1), read back and compare byte-for-byte; no fuse/lock writes; clean `LEAVE_PROGMODE`; verify pins idle. **Acceptance:** verify/readback identical, no anomalies, evidence recorded. Stop on mismatch.

### Q2.9 — P1/P2/P9 Classic JTAG OCD GDB stub (optional, last, recoverability caveat) — `[ ] PENDING` (OPTIONAL)
- **Prereqs:** **OCDEN fuse programmed and lock bits clear**; JTAGEN enabled and JTD clear; external 5.00 V; D4–D7 wired; record original fuse/lock state and confirm ISP/HVPP recovery path before any change; stop if lock bits not clear or state unknown; spare only. Changing OCDEN/lock is a deliberate fuse/lock operation.
- **Commands (custom P1; P2 uses `--baud 115200`):**
  ```powershell
  python tools\avr_jtag_gdbstub.py --self-test
  python tools\avr_jtag_gdbstub.py --port COMx --baud 1000000 --allow-debug --flash-size 65536
  ```
- **Expected/pass:** attach (`OCD_ENTER`) returns status and PC read; firmware auto-applies IDCODE-selected classic table (page mode 1, IR 4, BSR 205, ext SPMCSR 0x68; OCDR discrepancy `0x22` vs `0x31` recorded, no hardcoded override); GDB connects to TCP default 3333; basic halt/status/step/continue work; `OCD_LEAVE`/`LEAVE_PROGMODE` resumes cleanly and releases D4–D7; recovery caveat: if attach/debug fails, stop output, power-cycle/reset target, recover via ISP/HVPP; never leave target stuck in debug. **Acceptance:** fuse/lock originals documented, attach/status/PC/halt/step/continue/clean leave recorded, no fuse/lock programming during debug.

### Q2.10 — P7 Optional/conditional `-c stk600pp` HVPP regression; `-c stk600hvsp` N/A — `[ ] PENDING` (OPTIONAL)
- **Prereqs:** Q0.3 PR binary has `stk600pp`; Q2.3/Q2.4 PASS; HVPP fixture/supplies/safe idle as in Q2.3; spare only. **Does not block core qualification.**
- **Commands (record baseline vs PR; optional write only after read-only):**
  ```powershell
  avrdude-pr2260   -c stk600pp -p m64a -P COMx -b 1000000 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h
  avrdude-baseline -c stk600pp -p m64a -P COMx -b 1000000 -v -U signature:r:-:h
  # optional spare-only PR verify/write (only after read-only PASS):
  avrdude-pr2260 -c stk600pp -p m64a -P COMx -b 1000000 -v -U flash:w:test_m64a.hex:i -U flash:v:test_m64a.hex:i
  ```
- **Expected/pass:** PR read-only exits 0, signature `1e9602`, fuses/lock recorded, safe idle restored; baseline output/exit recorded and differences noted; optional write/verify byte-identical; any failure recorded honestly (does not invalidate P4 stock `stk500pp`). **`-c stk600hvsp` on ATmega64A/XMEGA: N/A** (no HVSP-capable chip held; see P14). **Evidence:** transcripts/exit codes, safe idle, optional scope/currents.

---

## Q3 — XMEGA Target Qualification Gate — `[ ] PENDING`

**Actual available board (updated):** **Barion XM64** with **ATxmega128A3U** (TQFP-64, 3.3 V, 16 MHz crystal, 3.3 V from USB VBUS via 1117 LDO; device-table row `ATxmega128A3`/`ATxmega128A3U`: signature **`1E 97 42`**, avrdude id **`x128a3u`**, JTAG part **`0x9742`** (IDCODE `0x?974203F`), app flash 128 KiB at `0x00800000`, 512-byte pages, boot 8 KiB at `0x00820000`, EEPROM 2 KiB at `0x008C0000`, signature region `0x01000090`). **Exact XM64 wiring is in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) (SV1 PDI pinout + orientation/DMM checks, JP3 JTAG pins, JP7/JP8 power, BSS138/2N7002 PDI_DATA shifter + TXS0108E JTAG-only wiring + BOM, test order).** **Direct JTAGICE mkII PDI on the XM64 SV1 header is verified (`Vtarget 3.3 V`, signature `1E 97 42`); ATmegaProg-driven PDI is blocked pending a BSS138/2N7002 PDI_DATA shifter (a TXS0108E on PDI_DATA failed with `RSP_FAILED`/timeout even at 3.3/3.3 V and after OE/channel checks — see Q3.1).** **Confirm the exact marking in Q3.0 before any wiring/expectation; if different (e.g. ATxmega128A1/A1U `1E 97 4C` / `0x974C` or revD `1E 97 41` / `0x9741`), stop, record marking, derive signature/part/pins/flags from exact datasheet and `src/targets/prog_device_db.cpp`, substitute expected values, and do not reuse XM64 pins.** **Mandatory: 3.3 V target rail + level-safe adapter on every signal; never >3.6 V; no +12 V anywhere in XMEGA slices; default bit-bang only (no USART3 pin 65 fast path).** Reference `TARGET_TEST_PLAN.md` §2.0–2.4 and [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md).

### Q3.0 — Pre-slice: exact part, package, JTAG support, voltage/level safety — `[ ] PENDING`
- [ ] Inspect board/chip marking with magnification; record board revision and exact part/revision/package. Confirm Barion **XM64** with **ATxmega128A3U** (TQFP-64), expected signature **`1E 97 42`**, avrdude id `x128a3u`, JTAG part **`0x9742`**, whether JTAG-capable (table flag `PROG_XMEGA_FLAG_JTAG`; 16 rows/21 avrdude parts; PDI available on all), and exact package pin numbers for PDI_CLK/RESET, PDI_DATA, VCC/AVCC, GND (and TCK/TMS/TDI/TDO if JTAG) from the exact datasheet. Record. If the part/board differs, substitute values/pins before proceeding.
- [ ] Record the XM64 vendor schematic PDF/crop mapping, verified against the working mkII wiring guide `XM64/docs/programming/README.md` §2.3 (the original `XM64/docs/XM64_pinmap.md` agrees and is right; the modified local KiCad netlist under `hardware_schematics/Barion_XM64` swaps SV1 pins 2/6 and must not be used for physical wiring): **SV1 pin 1 = PDI_DATA → ATxmega128A3U pin 56; SV1 pin 2 = VCC 3.3 V rail (reference/measure only); SV1 pins 3/4 = NC; SV1 pin 5 = RESET/PDI_CLK → pin 57 (10 kΩ R2 pull-up + S1 RESET); SV1 pin 6 = GND**. JTAG: **JP3 pin 5 = PB4 = TMS (MCU pin 10), JP3 pin 6 = PB5 = TDI (pin 11), JP3 pin 7 = PB6 = TCK (pin 12), JP3 pin 8 = PB7 = TDO (pin 13)**; JP3 pins 1–4 (PB0–PB3) unused; JP3 is the bottom-edge rightmost 8-pin header, silkscreen 0 left → 7 right = PB0..PB7 = pins 1..8. **Run the unpowered SV1 DMM continuity check in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) §3 and record results.**
- [ ] **Safety/level checks before inserting spare:** external target VDD set **3.30 V**, 0.10 A limit, common GND; verify with DMM Mega never sources target VCC; target-side signal max **3.3 V (never >3.6 V)**; no 12 V connected. Confirm PDI wiring: **PDI_DATA (D42 ↔ SV1 pin 1, PDI_DATA, MCU pin 56) = BSS138/2N7002 pass-MOSFET + two 10 kΩ pull-ups** — gate = XM64 3.3 V rail (JP7.3-5 / SV1.2), source = SV1 pin 1 + 10 kΩ to 3.3 V rail, drain = Mega D42 + 10 kΩ to Mega 5 V pin, common GND; **never TXS0108E on PDI_DATA**. **PDI_CLK (D41 → SV1 pin 5, RESET/PDI_CLK, MCU pin 57) = 1 kΩ + 2 kΩ divider to GND (~3.3 V), or 74LVC125/74LVC1T45 on XM64 3.3 V rail, or TXS0108E Ch1 ONLY** (VCCA/OE from target 3.30 V rail, VCCB from Mega 5 V header only, 100 nF at VCCA + VCCB, GND common). **D43 not connected**; 100 nF decoupling near target VCC/AVCC. Never connect Mega D41/D42 directly to XMEGA. XM64 power by **one** method: Mini-USB cable (onboard 1117 → 3.3 V, JP8 fitted) **or** external current-limited 3.3 V on JP7 pins 3–5/GND with JP8 removed — never both, never Mega 5 V/VCC to XM64. Confirm bit-bang only (D14/D15 unused; XCK3 pin 65 not on headers; no `XPROG_PARAM_PDI_USART`).
- **Acceptance/evidence:** marking/package/part-specific signature+pins, SV1 DMM continuity and adapter voltage checks, supplies off/current-limited, DMM readings. **Stop** on any >3.6 V target-side reading, wrong marking, or adapter uncertainty.

### Q3.1 — P1/P8 (P2 stock rerun) PDI read-only smoke (mandatory) — `[ ] PENDING`
- **Prereqs:** Q3.0 PASS; 3.3 V target VDD on (0.10 A limit), level-safe adapter verified, only target connected, P1 firmware on COMx (P2 rerun in Q1.3 with `--baud 115200`).
- **Commands (custom P1; P2 uses `--baud 115200`):**
  ```powershell
  python tools\xprog_pdi_smoke.py --self-test
  # stock 16U2 bench board currently at COM7, BAUD 115200 (P2); custom P1 bridge later COMx @ 1000000:
  python tools\xprog_pdi_smoke.py --port COMx --baud 1000000 --allow-pdi-read
  # optional signature-region read (record byte order; XM64 ATxmega128A3U expected 1e9742):
  python tools\xprog_pdi_smoke.py --port COMx --baud 1000000 --allow-pdi-read --address 0x01000090 --length 3
  ```
- **Expected/pass:** exit 0; `[PASS] sign_on: identity "STK500_2"`; `[PASS] setmode_pdi: XPRG_MODE_PDI selected`; `[PASS] enter_pdi: entered PDI programming mode`; `[PASS] read_mem: ...` (16 bytes reported at `0x00800000`); `[PASS] leave_pdi: programming mode released`; `Read-only PDI smoke passed (no erase/write/program commands sent).`; `Read 16 bytes at 0x00800000: <hex>`; `XPROG/PDI read-only smoke OK; no erase/write commands were sent.` Signature read matches confirmed part (**`1e9742`** for XM64 ATxmega128A3U; record exact byte order). Scope recommended: Mega-side D41/D42 0–5 V, target-side PDI_CLK/PDI_DATA stay 0–3.3 V never >3.6 V; clean bit-bang ~500 kHz edges, no excessive ringing; target VCC 3.30 V/current within limit, no heating. Tool is strictly read-only (no erase/write commands exist; refuses without `--allow-pdi-read`).
- **Evidence:** full transcript/exit code, read bytes/signature, scope/DMM, supply current. **Stop (S\*)** on any overvoltage >3.6 V, wrong/unexpected read/signature, timeout/parity errors, overcurrent/heating; power rails off before rewiring. Proceed to optional writes/JTAG only after PASS.

### Q3.2 — P1/P5 AVRDUDE PR #2260 `-c stk600` XMEGA PDI read-only + baseline fail record (mandatory; target example for stefan) — `[ ] PENDING`
- **Prereqs:** Q0.3 PR and baseline binaries built/verified; Q3.0/Q3.1 PASS; 3.3 V + level-safe PDI wiring/supplies; XM64 board (back up firmware before any writes; read-only here); **no writes** in this case. Use `-p x128a3u` for the confirmed XM64 ATxmega128A3U (if the exact part is different and listed under another avrdude id, record the mapping and substitute only the matching `-p` value consistently for both builds).
- **Commands (run PR first, then baseline; same port/baud/target; record exact output/errors/exit codes; stock 16U2 P2 uses `-b 115200`):**
  ```powershell
  avrdude-pr2260   -c stk600 -p x128a3u -P COMx -b 1000000 -v -U signature:r:-:h
  avrdude-pr2260   -c stk600 -p x128a3u -P COMx -b 1000000 -v -U flash:r:pre_x128a3u.bin:r
  avrdude-baseline -c stk600 -p x128a3u -P COMx -b 1000000 -v -U signature:r:-:h
  ```
  (If `flash` memory name is rejected for XMEGA, use the memory name shown by `-v`/conf such as `application`, record exact command; for P2 stock use `-b 115200`; optional verify-only/read-back check with known content after write tests: `-U flash:v:<known>.hex:i` — no write here.)
- **Expected/pass:**
  - **PR #2260 build:** exits 0; `-v` shows programmer/port/baud and PDI/XPROG flow (STK600 dialect selected over serial `STK500_2` sign-on); signature **`1e9742`** for XM64 ATxmega128A3U (substitute part value if different, recorded); flash read bytes recorded with SHA-256 (compare blank/known content; no expectation assumed); target-side signals stay ≤3.3 V; clean leave/rails safe. Capture **full `-v` output**.
  - **Baseline non-PR build (`cd9a696b`):** expected **FAIL / no XPROG** (stock behavior: serial sign-on `STK500_2` selected as STK500, XPROG not enabled, XMEGA PDI program-enable/initialization fails; record exact error text and exit code). Do not retry-until-pass; this failure is expected evidence answering stefan's request.
  - **Acceptance:** PR read-only PASS **and** baseline failure transcript recorded with exact outputs/exit codes; if PR fails, record FAIL/stop and do not claim; do not substitute a different programmer for this P5 case without recording it.
- **Evidence:** binary paths/SHA-256, full PR and baseline transcripts, signature/read hashes, scope/DMM, date/time/operator; attach/store for PR comment follow-up (no posting performed here).

### Q3.3 — P1 Optional PDI write / erase / CRC (spare only, later) — `[ ] PENDING` (OPTIONAL)
- **Prereqs:** Q3.1 and Q3.2 PASS; spare board or verified backup of the existing XM64 firmware with documented recovery; 3.3 V-safe wiring verified; **do not add erase/write to `tools\xprog_pdi_smoke.py`**. Use PR #2260 build (if verified for writes) or a separate custom/generic STK500v2/XPROG client; record tool/script SHA-256. Prepare small page-aligned (512-byte app flash pages at `0x00800000`) test image; note pre-state read/hash. No fuse/lock writes without a recovery plan.
- **Suggested sequence/commands:** read/record pre-state; chip or section erase (e.g. `avrdude-pr2260 -c stk600 -p x128a3u -P COMx -b 1000000 -v -e`, only if PR build supports), read blank/confirm; program test image and verify/read back (`-U flash:w:test_x128a3u.hex:i -U flash:v:test_x128a3u.hex:i`, readback binary compare); optional CRC read via client (`XPRG_CMD_CRC` if supported); optional EEPROM/fuse read only unless separately approved; clean LEAVE. Record exact commands/outputs.
- **Acceptance:** honest pass/fail; erase/program/verify/CRC results recorded; no fuse/lock surprises; clean LEAVE; evidence retained. Any failure stops the slice. **Do not modify shipped tools/tests/code.**

### Q3.4 — P1/P6/P10 Optional XMEGA JTAG read-only (if JTAG-capable / JTAGEN clear) — `[ ] PENDING` (OPTIONAL)
- **Prereqs:** Q3.0 confirms JTAG-capable part (XM64 ATxmega128A3U); Fuse Byte 4 **JTAGEN programmed** and `MCUCR.JTAGD` clear (factory default; if disabled, changing JTAGEN is a spare-only fuse write with restore plan — do not do casually; use PDI instead); XM64 powered via Mini-USB (JP8 fitted) or external current-limited 3.30 V on JP7.3-5/GND with JP8 removed, common GND; disconnect PDI first (one interface at a time). **XM64 JP3 wiring ([`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) §6): TXS0108E for JTAG only (VCCA = XM64 3.3 V / VCCB = Mega 5 V / OE → VCCA / GND / 100 nF rules; Ch3–Ch6 JTAG, Ch1 optional PDI_CLK, Ch2 NEVER PDI_DATA, Ch7–Ch8 spare; PDI_DATA uses BSS138/2N7002 — never TXS0108E): Ch3 B3 ↔ D4 TCK / A3 ↔ JP3 pin 7 / PB6 / MCU pin 12; Ch4 B4 ↔ D5 TMS / A4 ↔ JP3 pin 5 / PB4 / pin 10; Ch5 B5 ↔ D6 TDI / A5 ↔ JP3 pin 6 / PB5 / pin 11; Ch6 A6 ↔ JP3 pin 8 / PB7 / pin 13 (TDO 3.3 V out) / B6 ↔ D7 (TDO input shifted to 5 V); JP3 pins 1–4 unused.** Discrete fallback only: 74LVC125/74LVC244 on XM64 3.3 V for D4–D6; TDO direct (Mega VIH ≈ 3.0 V) or optional 74AHCT125 powered 5 V. JP3 is the bottom-edge rightmost 8-pin header, silkscreen 0 left → 7 right = PB0..PB7 = pins 1..8. Short leads; no 12 V; PDI first then JTAG, one protocol at a time; verify D4–D7 idle inputs/LOW before enter. P6 command only if Q0.3 confirmed `stk600jtag` exists and `avrdude-pr2260 -p x128a3u -c ?` lists it (fork config: `PM_XMEGAJTAG`); otherwise use **P10** generic client (record script SHA-256) or record P6 unavailable.
- **Commands/sequence:**
  ```powershell
  # P6 if available (conditional; stock 16U2 P2 uses -b 115200):
  avrdude-pr2260 -c stk600jtag -p x128a3u -P COMx -b 1000000 -v -U signature:r:-:h
  # P10 fallback (generic client, no repo edits): SETMODE JTAG(1, variant default 2), ENTER_PROGMODE,
  # GET_IDCODE (0x50 0x10), READ_MEM at 0x00800000 (read-only), LEAVE_PROGMODE
  ```
- **Expected/pass:** IDCODE **`0x?974203F`** for XM64 ATxmega128A3U (revision nibble varies; part bits 27:12 = `0x9742`; manufacturer `0x01F`; LSB=1); default JTAG half-period 2 µs (~250 kHz); P6 shows XPROG JTAG mode over serial STK600 dialect without physical card checks; read data sane/recorded; target-side signals ≤3.3 V/never >3.6 V; `LEAVE_PROGMODE` releases D4–D7 inputs/LOW. If IDCODE/ENTER fails/times out: stop, remove target power, recheck level adapter/pinout/JTAGEN/JTAGD — do not retry blindly. **Optional; does not block mandatory PDI.**

### Q3.5 — P1 Optional XMEGA JTAG write / verify (spare only) — `[ ] PENDING` (OPTIONAL)
- **Prereqs:** Q3.4 PASS and level safety confirmed; spare board or verified backup/recovery; P10 client or PR build if it supports XMEGA JTAG serial. Program small known test image to app flash using auto-identified 512-byte pages; read back/verify byte-for-byte; optional CRC; clean LEAVE; no fuse/lock writes without recovery. **Acceptance:** verify/readback identical, clean leave, evidence recorded.

---

## Q4 — External / PR Regression Qualification Gate — `[ ] PENDING`

**Exit gate:** Q4.1 bench baseline-vs-PR evidence consolidated and Q4.2 physical USB STK600 result obtained from external owner (or explicitly recorded `BLOCKED-EXTERNAL`) before any upstream-qualification claim; Q4.3 optional external. **Our bench vs external is clearly separated: P1/P5–P10/P2 are ours; P12/P13 are external and not claimed here.**

### Q4.1 — PR #2260 baseline-vs-PR serial regression consolidation (P5/P6/P7) — `[ ] PENDING`
- [ ] Collect from Q2.6 (`-c stk600 -p m64a` ATmega64A), Q3.2 (`-c stk600 -p x128a3u` XM64 ATxmega128A3U **PR PASS vs baseline FAIL/no XPROG**), Q2.10 (`-c stk600pp` optional), Q3.4/P6 availability (or P10 fallback), and Q0.3 programmer-type evidence; record exact commands, binary SHA-256, full outputs/exit codes side-by-side in a comparison table. Confirm serial `stk600` uses STK500v2 framing and does **not** display/require physical USB STK600 routing/socket cards, periphery controllers, VAREF or oscillator (`usb_frame` gated); confirm USB framing path is left for P12/P13.
- **Acceptance:** table shows every P5/P6/P7 case as PASS/FAIL/N/A with evidence paths; stefan's target-example request has the exact Q3.2 PR-vs-baseline transcript ready (posting decided by owner, not done here); no unverified claim.

### Q4.2 — P12 Physical USB STK600 regression (EXTERNAL owner; not our bench) — `[~] BLOCKED-EXTERNAL`
- **Owner/status:** external physical-USB STK600 owner (MCUdude/upstream context; PR #2260 is pending/not merged; historical CI/comment context not re-queried here; **no posting/contact performed by this checklist**). Our bench cannot exercise this path; do not claim it. This checks PR #2260's preservation of existing **raw USB bulk framing** (`usb_frame` for `PGMTYPE_STK600`) and physical-board-only display/behavior.
- **Prereqs:** physical USB STK600 + proper routing card and socket card installed for the chosen spare target; target board/part powered/selected per STK600 setup; same host/cables/target/image for both builds; baseline (`cd9a696b`) and PR (`2ba63556`) binaries built with USB support, hashes recorded; AVRDUDE config includes `stk600`.
- **Checklist/commands (owner records exact `<part>`/card/target):**
  - [ ] Baseline `avrdude-baseline -c stk600 -P usb -p <target> -v -U signature:r:-:h` (read-only; optionally read flash to file; optional verify/upload only on spare): record full `-v` — expect STK600 identity, routing card, socket card, periphery versions, VAREF, oscillator, target voltage/target signature or read data; exit 0.
  - [ ] PR `avrdude-pr2260 -c stk600 -P usb -p <target> -v -U signature:r:-:h`: confirm `-v` **still shows routing card, socket card, periphery, VAREF, oscillator**, same card/target behavior, signature/read/verify works identically; exit 0.
  - [ ] Compare baseline vs PR field-by-field (card names, periphery majors/minors, VAREF values, oscillator frequency, target voltage, signature/data, exit code); optional same-image write/readback on spare if setup allows.
  - [ ] Optional if setup/cards allow: `avrdude-baseline/-pr2260 -c stk600jtag -P usb -p <xmega part> ...` and `-c stk600pp -P usb -p <avr part> ...` read-only (and spare-only write/verify) — same baseline-vs-PR comparison; `-c stk600hvsp` only if HVSP card/chip available, else N/A.
- **Acceptance/evidence:** external owner signs baseline and PR both PASS with unchanged routing/socket card, periphery, VAREF, oscillator display and read/verify; transcripts/photos/setup details archived and sent to owner; any regression stops PR qualification and is reported (not posted automatically). If unavailable, keep `[~] BLOCKED-EXTERNAL` and do not claim.

### Q4.3 — P13 Physical USB AVRISP mkII regression (optional EXTERNAL) — `[~] BLOCKED-EXTERNAL`
- **Owner/status:** optional external regression because PR #2260 touches the `usb_frame` dispatch for the mkII path (`PGMTYPE_AVRISP_MKII`). Not available on our bench; do not claim.
- **Steps (same physical mkII, same target/wiring, baseline vs PR):**
  - [ ] Baseline: `avrdude-baseline -c avrispmkII -P usb -p <part> -v -U signature:r:-:h` (or supported read/verify/upload on spare; mkII supports TPI/ISP/PDI per conf) → record full `-v`/exit 0.
  - [ ] PR: `avrdude-pr2260 -c avrispmkII -P usb -p <part> -v -U signature:r:-:h` (same operation) → identical result/output; no regression in raw USB framing.
- **Acceptance:** external optional sign-off with both transcripts; if not done, remains optional `BLOCKED-EXTERNAL`; not a blocker for serial STK600/serial qualification but noted honestly.

---

## P14 — Explicit N/A / Other Programmer Paths (coverage closure)

| Path / programmer | Chip / interface | Status | Reason / required handling |
|---|---|---|---|
| `avrdude -c stk500hvsp` HVSP | ATmega64A / XMEGA | `[~] N/A` | Neither target supports HVSP; no HVSP chip held. Do not wire HVSP. |
| `avrdude-pr2260 -c stk600hvsp` HVSP | No HVSP target held | `[~] N/A` target; optional smoke only | Do **not** block core qualification. Optional serial-connect smoke only if desired: `avrdude-pr2260 -c stk600hvsp -p t85 -P COMx -b 1000000 -v -n` (record handshake/parameter display then expected no-target failure/timeout; not a target PASS). Physical STK600 HVSP only under P12 if owner has card/chip. |
| TPI (`-c stk600` or custom XPROG) | No TPI tinyAVR chip | `[~] N/A` | Not part of ATmega64A/XMEGA bench; no TPI hardware claim. |
| UPDI (`-c stk600`/UPDI) | No UPDI part | `[~] N/A` | No UPDI target held; no dedicated UPDI smoke helper; not part of this bench. |
| debugWIRE (`avr_dw_gdbstub.py` hardware) | No debugWIRE-capable spare | `[~] N/A` | Host self-test only in Q0.2; no hardware/target claim. |
| Shield frontend hardware (`shield_stock`, `shield_custom`, ZIF40/OLED) | Shield unavailable | `[~] N/A` | Build/size gate only; no shield bench. |
| Serial `-c stk600` over **USB framing** | — | `[~] N/A` | Serial STK600 dialect is P5/P6/P7 over COMx; USB bulk framing is physical STK600 (P12). Do not mix. |
| `-c stk600jtag` classic AVR JTAG on ATmega64A | ATmega64A JTAG | `[~] N/A` (P6) | AVRDUDE config maps `stk600jtag` to `PM_XMEGAJTAG` only; classic AVR JTAG is covered by P10 (and optional P9 OCD). |
| `-c stk600pp` on non-HVPP targets | — | `[~] N/A` | Only ATmega64A HVPP (P7 optional) on this bench. |
| `avrdude -c wiring` for target programming | ATmega64A/XMEGA | `[~] N/A` | `-c wiring` is the ATmega2560 bootloader upload path only (P11); not a target programmer. |
| `-c avrisp2`/mkII on serial COMx | — | `[~] N/A` | mkII is USB only (P13 physical external); not a serial programmer. |
| Atmel Studio / MPLAB X / vendor software | — | `[~] N/A` (out of scope) | Not part of this AVRDUDE/Python qualification; `CMD_FIRMWARE_UPGRADE` returns FAILED by design and updates use the Mega bootloader. |
| 2 Mbaud profile / USART3 PDI fast path | — | `[~] N/A` (unsupported/unwired) | Locked constraints: no 2 Mbaud; XCK3 pin 65 not on headers; do not enable `XPROG_PARAM_PDI_USART`/`TPI_USART`. |
| `tools\avrdude_preflight.ps1` non-spare targets | — | `[~] N/A` | Manual read-only helper for spare ATmega64A only; never original chip; dry-run default. |

---

## Q5 — Evidence Closeout & Final Qualification Matrix — `[ ] PENDING`

- [ ] Consolidate every case Q0.1–Q4.3 + P14 into a final matrix (case ID, gate, programmer ID, target chip/interface, P1/P2/baseline/PR/external, env/BAUD, binary/tool/hash, result PASS/FAIL/N/A/BLOCKED, evidence path, limitations/stop events). Attach/retain raw transcripts, scope/DMM captures, supply settings, photos of marking/package, and binary/hex hashes in the dated bench evidence folder.
- [ ] Update ATmegaProg docs **only with proven claims** (what ran, which board/target/tool/binary, exact observed values/signatures/hashes); keep unrun items explicitly pending and list limitations: minimal stock/custom read-only target checks, custom 1 Mbaud smoke rerun after host transport fix, physical USB STK600 P12/mkII P13, shield unavailable, second board/temperature/scope formal items, XM64 marking/revision confirmation, optional fuse/lock/OCD/writes, any PR #2260 build/serial caveat.
- [ ] Record open discrepancies/uncertainties: XM64 ATxmega128A3U marking/revision vs expected row (`1E 97 42` / `0x9742`) and SV1 DMM continuity results vs the verified pinout (SV1 pin 2 = VCC 3.3 V, pin 6 = GND; local KiCad netlist under `hardware_schematics/Barion_XM64` swaps pins 2/6 and must not be used for physical wiring); ATmega64A OCDR `0x31` brief/docs vs `0x22` table/conf; actual fuse/lock vs cited expected `97`/`FC`; PR #2260 baseline/build/`stk600jtag` availability; P7 `stk600hvsp` no-chip N/A; external P12/P13 unclaimed.
- [ ] Final checks: `git status --short` shows only intended docs (plus untouched untracked `STATUS.md`); `git diff --check` clean; relative links verify; no code/tests/tools/firmware/sibling changes; no 2 Mbaud/fast-path/sibling edits; owner decides commit/push/merge (no push/merge from checklist execution).
- [ ] Sign-off: operator/date, reviewer/date, final candidate commit, qualification decision (e.g. **link/upload qualified: P1 prior custom link + P11 PlatformIO custom/stock; P2 stock restore/flash/115200 link smoke PASS (COM7, `33df757`); target protocol rows and explicit `-c wiring` pending; P12/P13 external pending**) — never mark unrun rows PASS.

---

## Stop Rules (Safety Stop Levels)

- **S — Stop slice:** stop the current case, return fixture to safe idle (12 V off, target VDD off or held safe, no further commands), record exactly what failed and why; do not advance until reviewed.
- **S\* — Stop all:** immediately switch off/remove target VDD and +12 V reset-driver rails (disconnect USB if needed); disconnect spare only after rails are off. Trigger on: signature/IDCODE mismatch or unexpected identity; overcurrent/tripped supply; heating/smoke/odour; target or Mega brownout/reset; **any target-side overvoltage** (XMEGA signal >3.6 V or any 5 V exposure; 12 V on any logic pin); **HVPP 12 V anomaly** (D39 = D40 = 1, `HVPP_Reset` outside expected range, 12 V on a Mega GPIO/target logic pin); timeout/ambiguous/locked/wrong COM port; excessive retries (no brute force — at most one clean re-check after verifying wiring/port/rail, otherwise stop); any doubt about adapter/target orientation.
- **A — Abort campaign:** escalate for investigation on hardware-damage risk, bench/mains hazard, risk to a non-spare chip, or ambiguous safety result; do not resume until root cause is fixed. Never connect an original/production chip; never bypass current limits; never leave 12 V enabled while rewiring.
- **Expected-failure exception:** baseline non-PR AVRDUDE Q3.2 failure is an expected negative result — record output/exit code, do not treat as bench fault or retry-until-pass; still stop on any electrical safety trigger.

---

## Deferred / Decision-Only Items

- **P2 stock 16U2 hardware stage:** stock 16U2 restored (backup/integrity verified, JTAGICE restore read-back byte-identical, bootloader preserved), `bare_mega2560_stock` flashed and 115200 serial smoke passed 4/4 runs at COM7 on `33df757`; **ATmega64A ISP target validation PASS on both stock (COM7, 115200) and custom 1 Mbaud (COM13, 1,000,000), 3/3 back-to-back full cycles each (2026-12-25/26; full evidence [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md))**; ATmega64A HVPP and XM64 ATmegaProg PDI reruns still pending (XM64 PDI needs BSS138/2N7002 PDI_DATA shifter; TXS0108E on PDI_DATA failed; direct mkII PDI works). Custom post-fix smoke/target PASS complete; stock restored. User handles backup/restore; no sibling bridge firmware edits. Both stock and custom upload use 115200 + DTR.
- **P12 physical USB STK600 / P13 physical USB AVRISP mkII:** pending external owners; not our bench; never claim until external evidence exists. PR #2260 upstream is pending/not merged; historical CI/comment context not re-queried; MCUdude contact context exists but no posting/contact is performed; nit reply posted; stefan target-example reply waits on Q3.2 transcript.
- **Shield hardware/bench:** unavailable/out of scope; build/size/host tests only.
- **Second board, temperature/clock tolerance, formal signal-integrity/scope campaign:** deferred; one board only; record scope readings opportunistically without claiming full characterization.
- **XMEGA exact part/package:** actual available board is the Barion XM64 with ATxmega128A3U (`1E 97 42`, avrdude `x128a3u`, JTAG part `0x9742`); confirm marking in Q3.0. Exact board wiring is in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md). If another XMEGA part is substituted (e.g. ATxmega128A1/A1U `1E 97 4C`/`0x974C`, revD `1E 97 41`/`0x9741`), use substituted signature/JTAG part/pins from device table/datasheet and do not reuse XM64 pins.
- **Optional fuse/lock mapping, classic JTAG OCD, classic/XMEGA JTAG writes, XMEGA PDI write/erase/CRC, P7 `stk600pp` write:** last, spare-only, with backups/restore/recoverability; never add erase/write to `xprog_pdi_smoke.py`; do not touch lock/OCDEN casually.
- **P10 generic XPROG client:** bench-only (not shipped); script and SHA-256 must be recorded; do not modify repo tools/tests/code while executing this docs-only plan.
- **P6/P7 AVRDUDE programmer availability:** verify in Q0.3; `stk600jtag` is XMEGA-JTAG only (classic AVR JTAG falls back to P10); `stk600hvsp` no HVSP chip → N/A target, optional connect smoke only; do not block core qualification on these.
- **Locked non-goals:** no 2 Mbaud; no USART3 pin-65 fast path; no sibling firmware edits; no push/merge unless owner decides; `STATUS.md` stays untracked.

---

## Suggested Next Action (today/tomorrow order)

1. **Q0:** Host gate Q0.1 is recorded PASS after the EEPROM per-byte and custom-1M RX fixes (re-run on the final docs commit if code/tests change); self-tests PASS, preflight dry-run still to record. Build and verify baseline (`cd9a696b`) and PR #2260 (`2ba63556`) AVRDUDE binaries in Q0.3 — record hashes/versions and whether `stk600jtag` exists; decide P6 available vs P10 fallback.
2. **Q1:** Stock path P2/Q1.3 restore/flash/115200 smoke PASS at COM7 (`33df757`), **custom post-fix 1 Mbaud smoke 8/8 PASS**, and **ATmega64A ISP full target validation PASS on both stock (COM7, 115200) and custom (COM13, 1,000,000), 3/3 back-to-back full cycles each**; stock 16U2 restored afterwards. Remaining: ATmega64A HVPP, explicit `avrdude -c wiring -p m2560 -b 115200` upload (Q1.2), and XMEGA PDI (blocked pending BSS138/2N7002 PDI_DATA shifter; TXS0108E on DATA failed, direct mkII PDI gives `1e9742`).
3. **Q2 (ATmega64A):** ISP slices Q2.1/Q2.2 are **PASS on both P2 stock and P1 custom** (full evidence [`docs/hardware/atmega64a_isp_validation.md`](docs/hardware/atmega64a_isp_validation.md)); final target fuse readback after bench stress is `1B/03/FC` via both profiles (chip functional; root cause identified: stray fuse-write ISP opcodes from a bit-shifted SPI stream after a target clock glitch during the hung 1M flash write). Remaining: Q2.3 HVPP dry-run/preflight → Q2.4 HVPP erase/program/verify/EEPROM; then Q2.6 P5 `-c stk600` PR-vs-baseline read-only; Q2.7 P10 classic JTAG/BS read-only; optional fuse/lock, JTAG write, Q2.9 OCD and Q2.10 `stk600pp` last.
4. **Q3 (XMEGA — Barion XM64 ATxmega128A3U):** fit **BSS138/2N7002 PDI_DATA pass-MOSFET + two 10 kΩ pull-ups** and 3.3 V-safe PDI_CLK shifter per [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) (never TXS0108E on PDI_DATA) → Q3.1 P8 PDI read-only smoke (`--allow-pdi-read`, signature `1e9742`; stock COM7 @ 115200 first, custom @ 1000000 later) → Q3.2 P5 `-c stk600 -p x128a3u` PR read-only PASS + **same command baseline FAIL/no XPROG transcript for stefan** → optional Q3.3 PDI write/erase/CRC (backup first) and Q3.4/Q3.5 JTAG read/write (IDCODE `0x?974203F`, JP3 pins 5–8; TXS0108E for JTAG only) only if safe/available.
5. **Q4/Q5:** Send/record the external P12 physical USB STK600 checklist result (and optional P13 mkII); consolidate Q4.1 baseline-vs-PR table and close Q5 evidence/sign-off with honest pending rows. Keep all target boxes pending until real evidence is recorded. Also record the `33df757` host/JTAGICE operational notes (fixed serial timeout polling; >6 s settle between JTAGICE avrdude sessions) in the evidence bundle; the stock restore was done outside this repo (no sibling edits).
