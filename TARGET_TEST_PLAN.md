# ATmegaProg Target Hardware Test Path — Bare Mega 2560 (ATmega64A + XMEGA)

**Authority:** owner/orchestrator bench-validation brief for `feature/16u2-1mbaud`, plus the existing hardware references:
- [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) — bench safety, commands, checklist
- [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) — pin map, adapters, supplies
- [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md) and [`docs/hardware/jtag_adapter.md`](docs/hardware/jtag_adapter.md)
- [`FRONTENDS.md`](FRONTENDS.md) and [`docs/test-plan.md`](docs/test-plan.md)

**Scope:** persistent plan for the first target-chip hardware validation on the **bare Arduino Mega 2560 (no shield)** using only the two available spares: **ATmega64A** and **XMEGA** (actual available board: **Barion XM64**, **ATxmega128A3U**, signature `1E 97 42`, JTAG part `0x9742`; exact wiring in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md); confirm marking in slice 2.0 and substitute values if another part). Docs-only: no code, test, tool, firmware or sibling-repo changes, and no hardware access while writing this plan. No target-level result is claimed here.

**Companion checklist:** [`PROGRAMMER_QUALIFICATION_CHECKLIST.md`](PROGRAMMER_QUALIFICATION_CHECKLIST.md) maps every programmer/host path (P1–P14) to target chips, gates Q0–Q5, mandatory/optional/external status and acceptance/evidence fields.

**Locked constraints:**
- **2 Mbaud is unsupported** (only 115200 stock and 1,000,000 custom profiles exist).
- **USART3 fast path is not available on headers:** XCK3/PJ2 is ATmega2560 TQFP-100 pin 65, not on Arduino headers. Use the default **bit-bang** PDI/TPI path only; do not enable `XPROG_PARAM_PDI_USART`/`TPI_USART`.
- **Do not modify the sibling ATmega16U2 bridge firmware**; its neutral default identity is `ATmega16U2` / `ATmega16U2 USB Bridge`, VID/PID `2341:0042` (same as stock 16U2, so never identify the bridge by USB ID alone).
- **XMEGA is 3.3 V class:** level-safe wiring on PDI and JTAG is mandatory; never apply 5 V to XMEGA pins or 12 V to any logic pin.
- **The bare Mega never drives target VCC:** target VDD always comes from an external current-limited supply; common ground; spare/sacrificial chips only.

**Current status (2026-12-25):**
- Repo `C:\Users\jschl\dev\atmegaprog\readme-overhaul`, branch `feature/16u2-1mbaud` at candidate HEAD **`33df757`** (`fix(host): avoid reconfiguring serial timeout during receive`), parent `ea78e19`; earlier plan/bench commits `603fd38`, `dfc0473`, `ea78e19`; this update adds one docs-only commit on top. `integration/complete` untouched; untracked `STATUS.md` left untouched.
- Bench board: bare Arduino Mega 2560 R3, **no shield**. **Current state (after tests):** stock 16U2 restored (bootloader preserved), Mega running `bare_mega2560_stock` at **COM7** (`USB VID:PID=2341:0042 SER=5583834323335101B030`); no target chip connected. **Prior custom state:** custom fixed-1 Mbaud 16U2 bridge (neutral identity `ATmega16U2` / `ATmega16U2 USB Bridge`, COM13) with `bare_mega2560_custom`.
- [x] **Stock 16U2 restore/backup (JTAGICE mkII, read-only probe + raw restore):** probe verified ATmega16U2 signature `1E 94 89`, fuses `FF/D9/F4/FF`, backup `backups\16u2-backup-20261224-143702` hashes/integrity verified. Raw JTAGICE restore (`-c jtag2isp -B 125kHz -P usb`, chip erase + flash + EEPROM) succeeded after a >6 s settle between JTAGICE avrdude invocations; full 16 KiB flash and 512 B EEPROM read-back matched the backup byte-for-byte, bootloader preserved (`e441d3c0…`), fuses/lock `FF/D9/F4/FF`, user power-cycled. First attempt failed before any write because back-to-back JTAGICE sessions lose USB re-open; chip stayed intact on custom firmware, and the settle delay resolved it. Host/JTAGICE operational evidence only; no sibling updater edits.
- [x] **Stock 16U2 bench path PASS (candidate `33df757`):** flashed `bare_mega2560_stock` twice via `pio run -e bare_mega2560_stock -t upload --upload-port COM7` (m2560 signature `0x1e9801`, 89,624 B written+verified, fuses read-only `E:FD H:D8 L:FF`, `upload_speed` 115200/wiring). After the host transport fix `33df757`, unmodified `tools\serial_smoke.py --port COM7 --baud 115200` passed **4/4 runs, 8/8 checks each**. Before the fix, unmodified smoke failed at 115200 on Windows/pyserial 3.5 because `SerialTransport.recv_bytes()` assigned `serial.timeout` per call (`SetCommState` during receive corrupted frames); diagnostic fixed-timeout in-memory smoke passed 8/8, and `33df757` fixed it via a fixed nonblocking open timeout + monotonic/`in_waiting` polling.
- [x] **Custom 1 Mbaud prior bench (before transport fix):** flashed `bare_mega2560_custom` (89,628 B flash / 1,180 B RAM) twice via 115200 bootloader, read-back verified, fuses read-only `E:FD H:D8 L:FF`; `tools\serial_smoke.py --port COM13 --baud 1000000` passed **3/3 runs, 8/8 checks each**. Valid link evidence, but rerun the unmodified 1 Mbaud smoke with the fixed host transport when the custom bridge is restored.
- [ ] Minimal stock/custom read-only target reruns and custom post-fix 1 Mbaud smoke rerun — **pending** (no target chip connected; custom bridge not installed currently).
- [ ] ATmega64A target validation — **pending** (all slices below unchecked).
- [ ] XMEGA target validation (Barion XM64, ATxmega128A3U; wiring in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md)) — **pending** (marking confirmation and all slices unchecked).
- [ ] Shield hardware/bench, temperature behavior, second board — pending (out of scope here).
- **No target chip has been connected; no target-level protocol validation is claimed.** Host-side tests/simulators are not hardware evidence.

---

## Execution Rules

1. **One stage/slice at a time, sequential:** do not batch slices; finish and record a read-only slice before any write/erase slice.
2. **Read-only first:** identity/read checks (signature, IDCODE, fuse/lock read, PDI read) precede any erase/program/write; **write/erase only on spare chips** and only after the preceding read-only slice passes.
3. **Record everything:** exact candidate (git commit, env, hex SHA-256), tool versions (PlatformIO, Python, avrdude), COM port, 16U2 profile/baud, every command, full output/exit code, DMM/scope readings, target marking/package, supply limits and timestamps. Keep raw transcripts and scope captures in a dated bench evidence folder; later add only proven summaries to docs.
4. **Stop on mismatch or fault:** apply the stop rules below; never "retry until it works".
5. **Status discipline:** change `[ ] PENDING` to `[x] PASS`/`[x] FAIL` only with evidence; leave untested boxes pending; never claim a protocol/target passed without a recorded run.
6. **No unrelated edits:** code/tests/tools/firmware/sibling repo are off-limits; doc updates happen only in Stage 4 (docs-only) and only for proven claims.
7. **No merge/push assumptions:** the owner decides commit/push/merge; `STATUS.md` stays untracked.

---

## Test Environment Setup

| Profile | Mega env | Normal-session BAUD | Use |
|---|---|---:|---|
| Custom fixed-1 Mbaud 16U2 bridge | `bare_mega2560_custom` | `1000000` | Prior bench profile, COM13 when custom bridge is restored; `-b 1000000`, `--baud 1000000`, `-Baud 1000000` |
| Stock Mega 2560 16U2 | `bare_mega2560_stock` | `115200` | Current bench board (stock restored, COM7); `-b 115200`, `--baud 115200`, `-Baud 115200` |

- **Bootloader uploads are always 115200 + DTR**, even for `bare_mega2560_custom`: `pio run -e bare_mega2560_custom -t upload --upload-port COMx`; stock reflash uses `-e bare_mega2560_stock`. Do not try to upload at 1 Mbaud.
- **Port discovery:** `pio device list` (currently **COM7** with stock 16U2; **COM13** only when the custom bridge is restored; COM can change after re-enumeration). Do not select by VID/PID (`2341:0042` shared). Host serial tools deassert DTR/RTS before open so normal sessions do not reset the Mega.
- **Link/smoke pre-check (no target):** `python tools\serial_smoke.py --self-test`; stock `python tools\serial_smoke.py --port COM7 --baud 115200` (passed 4/4 runs after fix `33df757`); custom `python tools\serial_smoke.py --port COM13 --baud 1000000` (prior 3/3 runs before fix; rerun pending when custom bridge restored); `python tools\xprog_pdi_smoke.py --self-test`; `python tools\avr_jtag_gdbstub.py --self-test`.
- **External supplies:** target VDD supply set to **5.00 V** (ATmega64A / classic JTAG) or **3.30 V** (XMEGA); current limit start **0.10 A**. External **+12.00 V reset-driver supply** for HVPP only, current limit start **0.10 A**; it feeds only the all-MOSFET reset driver (`HVPP_Reset`), never a Mega GPIO or target pin directly. Common ground, 100 nF decoupling near target VCC/AVCC. Turn supplies on only with the correct wiring verified; rails off before rewiring or changing fixtures.
- **One target at a time:** connect only the spare/fixture under test; keep all other headers disconnected/unpowered. The HVPP fixture and HVSP header share `HVPP_Reset`; only one reset-driver target at a time. HVSP, TPI, UPDI and debugWIRE are **not applicable** to the two target chips in this plan (ATmega64A/XMEGA); do not wire them.

---

## Protocol Matrix

| Target (spare) | Interface | Bare Mega pins | Supply / level safety | Host path | Status |
|---|---|---|---|---|---|
| ATmega64A (64-pin TQFP/MLF, avrdude `m64a`) | **ISP** | D50 MISO, D51 MOSI, D52 SCK, D53 RESET | External 5.00 V to VCC/AVCC; common GND | avrdude `-c stk500v2 -p m64a -P COMx -b <BAUD>` | [ ] PENDING |
| ATmega64A | **HVPP** | Fixed fixture D22–D40 + reset driver D39/D40 + 64-pin passive adapter | External 5.00 V target VDD + external +12 V reset-driver supply | `tools\avrdude_preflight.ps1` / avrdude `-c stk500pp -p m64a -b <BAUD>` | [ ] PENDING |
| ATmega64A | **Classic AVR JTAG** | D4 TCK, D5 TMS, D6 TDI, D7 TDO | External 5.00 V; optional 33–100 Ω series | Custom STK500v2/XPROG client (`SETMODE JTAG(1)`, `JTAG_VARIANT=1`); no stock-avrdude serial-XPROG path | [ ] PENDING |
| ATmega64A | TPI / UPDI / PDI / HVSP / debugWIRE | — | — | **Not applicable** (not supported by this part/package) | N/A |
| XMEGA — Barion XM64, ATxmega128A3U (sig `1E 97 42`, JTAG part `0x9742`; substitute if other part) | **PDI** | D41 PDI_CLK, D42 PDI_DATA, GND; **D43 unused** → **TXS0108E** level shifter → XM64 **SV1** (1=PDI_DATA/MCU 56, 2=VCC 3.3 V ref, 5=RESET/PDI_CLK/MCU 57, 6=GND; 3/4 NC) | **External 3.30 V + TXS0108E level shifter mandatory**: VCCA = XM64 3.3 V rail (JP7.3-5 / SV1.2), VCCB = Mega 5 V header only, OE tied high to VCCA (10 kΩ/module pull-up), GND common, 100 nF at VCCA + VCCB; **Ch1 B1↔D41 / A1↔SV1.5, Ch2 B2↔D42 / A2↔SV1.1**; discrete divider/BSS138 fallback only; XM64 power via Mini-USB or external 3.3 V on JP7.3-5 with JP8 removed; see [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) | `python tools\xprog_pdi_smoke.py --port COMx --baud <BAUD> --allow-pdi-read` (read-only; sig `1e9742`) | [ ] PENDING |
| XMEGA — Barion XM64, ATxmega128A3U | **XMEGA JTAG** | D4 TCK, D5 TMS, D6 TDI, D7 TDO → **TXS0108E** level shifter → XM64 **JP3 pins 7/5/6/8** = PB6/PB4/PB5/PB7 = MCU pins 12/10/11/13 (JP3 pins 1-4 unused) | **External 3.30 V + TXS0108E level shifter on TCK/TMS/TDI/TDO** (VCCA = XM64 3.3 V, VCCB = Mega 5 V header, OE → VCCA, GND common, 100 nF at VCCA + VCCB; **Ch3 B3↔D4/A3↔JP3.7, Ch4 B4↔D5/A4↔JP3.5, Ch5 B5↔D6/A5↔JP3.6, Ch6 A6↔JP3.8/B6↔D7**); one TXS0108E covers PDI+JTAG (6/8 channels); discrete 74LVC/74AHCT fallback only; JTAGEN (Fuse Byte 4) programmed / `MCUCR.JTAGD` clear; see [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) | Custom STK500v2/XPROG client (`SETMODE JTAG(1)`, default variant 2 / PDICOM); local PR #2260 `-c stk600jtag -p x128a3u` only if verified; no stock-avrdude serial-XPROG path | [ ] PENDING |
| XMEGA | ISP / HVPP / HVSP / TPI / UPDI / debugWIRE | — | — | **Not applicable** | N/A |

---

## Stage 0 — Bench Preconditions — [ ] PENDING

- [ ] Record session metadata: UTC/local date/time, operator, `git rev-parse HEAD`, `git status --short`, Mega env (currently `bare_mega2560_stock` at COM7; `bare_mega2560_custom` at COM13 when the custom bridge is restored), hex SHA-256, tool versions (`pio`, `python`, `avrdude`).
- [ ] Confirm the Mega still runs the image matching the installed 16U2 (currently `bare_mega2560_stock`, 89,624 B, COM7; previously `bare_mega2560_custom`, 89,628 B, COM13) and the bridge enumerates as `ATmega16U2` / `ATmega16U2 USB Bridge` (`pio device list`); if reflashed, record signature `0x1e9801`, bytes, fuses read-only.
- [ ] Run `python tools\serial_smoke.py --port COMx --baud 115200` (stock, currently COM7; custom uses `--baud 1000000` when running `bare_mega2560_custom`): expect exit 0, **8/8 checks PASS** (`sign_on: "STK500_2"`, build/hw/sw/vtarget/SCK parameters, benign SET_PARAMETER/LOAD_ADDRESS, malformed-frame recovery). Record output and run count.
- [ ] Run the three offline self-tests listed above (`serial_smoke.py`, `xprog_pdi_smoke.py`, `avr_jtag_gdbstub.py`): each exits 0 without hardware. Record results.
- [ ] Configure external target VDD supply **off** with the correct voltage (5.00 V for ATmega64A; 3.30 V for XMEGA) and 0.10 A current limit. For HVPP, configure the separate +12.00 V reset-driver supply **off** at 0.10 A; verify polarity and common ground. No target connected yet.
- [ ] Verify Mega safe idle: +12 V off, D39 = 0 V, D40 ≈ 5 V (reset-low sink on), `HVPP_Reset` ≤ ~0.2 V; D4–D7, D41–D53 inputs/low; no heat/odour. Optional VCC-switch build is not used (`D3` untouched).
- [ ] Confirm only the spare target/fixture to be tested is wired; all other headers disconnected or unpowered; bench log open for evidence.
- **Acceptance:** metadata and link smoke recorded (8/8 PASS), supplies configured off/current-limited, safe idle verified. Target rows remain pending.

---

## Stage 1 — ATmega64A Target Path — [ ] PENDING

**Target reference:** spare ATmega64A (optionally ATmega64; same signature/row), 64-pin TQFP/MLF, avrdude `-p m64a`, signature **`1e9602`** (`1E 96 02`). No DIP ZIF profile: use external passive wiring/adapters. **Never assume fuse/lock values** — record actual lfuse/hfuse/efuse/lock; docs cite spare expected hfuse `97` and lock `FC`, which must be verified and flagged if different. Mega never drives target VCC.

### 1.0 Pin Mapping Reference & Verification (target unpowered) — [ ] PENDING

- [ ] Confirm chip marking/package (ATmega64A vs ATmega64, TQFP64/MLF64/VQFN64) and read pin numbers against the exact datasheet (DS8160); do not rely on memory. Record marking and package.
- [ ] **ISP wiring (one target only):** D50 → target MISO (PB3), D51 → target MOSI (PB2), D52 → target SCK (PB1), D53 → target RESET; per repo adapter table PB0..PB7 are 64-lead pins 10..17 (so PB1/PB2/PB3 = pins 11/12/13) and RESET = pin 20 — **verify against datasheet before wiring**. External 5.00 V to VCC pins 21, 52 and AVCC pin 64; GND pins 22, 53, 63; 100 nF decoupling; optional 100–330 Ω series resistors and 10 kΩ RESET pull-up. Leave other target pins unconnected for ISP.
- [ ] **HVPP wiring (fixed-signal fixture, passive 64-pin adapter):** D22–D29 → DATA0..DATA7 → target pins 10–17; D36 → PAGEL → pin 32; D35 → XA1 → pin 31; D34 → XA0 → pin 30; D33 → BS1 → pin 29; D37 → BS2 → pin 51; D31 → OE → pin 27; D32 → WR → pin 28; D30 (input) → RDY/BSY → pin 26; D38 → XTAL1 → pin 24; target RESET pin 20 → **`HVPP_Reset` reset-driver node only** (never D39/D40 or +12 V directly); external 5.00 V to pins 21/52 and AVCC 64; GND 22/53/63; leave PEN pin 1; 100 nF decoupling. Add optional 100–330 Ω series resistors on data/control lines. Confirm against [`docs/hardware/bare_all_protocols_wiring.md`](docs/hardware/bare_all_protocols_wiring.md) §1.1 and datasheet.
- [ ] **Classic JTAG wiring:** D4 → target TCK (PF4), D5 → TMS (PF5), D6 → TDI (PF7), D7 (input) → TDO (PF6); confirm exact 64-lead pin numbers and signal names from the datasheet; external 5.00 V + common GND; optional 33–100 Ω series on TCK/TMS/TDI. No 12 V on JTAG pins; no target VCC from Mega.
- [ ] **Unpowered DMM checks:** no short between target VDD/GND; no target pin wired to D39/D40/+12 V; reset-driver output reaches only target RESET; all supplies off. Record continuity/voltage checks.
- **Acceptance:** mapping verified against datasheet and recorded; DMM checks clean; supplies still off until the relevant slice.

### 1.1 ISP Read-Only (D50–D53 + external 5 V) — [ ] PENDING

- Wire ISP per 1.0 (only this target connected), enable external 5.00 V at 0.10 A limit; confirm ~5.00 V at VCC/AVCC and normal quiescent current, no heat.
- Command (custom profile; replace `COMx` and use `-b 115200` only for stock):
  `avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h`
- Expected: exit 0; "AVR device initialized and ready to accept instructions"; signature **`1e9602`**; all fuse/lock bytes recorded as read. Docs cite spare expected hfuse `97` and lock `FC` — **verify and flag** any difference, do not assume; record lfuse/efuse too. **No erase/write/fuse writes** are sent by this command.
- Optional scope: D53/D52/D51/D50 levels 0–5 V, clean SCK within requested rate; no 5 V overshoot beyond target rating.
- **Acceptance:** exit 0, signature matches, fuses/lock recorded with evidence, no anomaly. Only after PASS proceed to 1.2.

### 1.2 ISP Erase / Program / Verify / EEPROM (spare only) — [ ] PENDING

- Prepare a small known host test image (`test_m64a.hex`, record SHA-256) and EEPROM pattern (`test_m64a.eep`); same wiring/supplies as 1.1.
- Commands (custom `-b 1000000`; stock `-b 115200`):
  `avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -e`; `avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -U flash:w:test_m64a.hex:i -U flash:v:test_m64a.hex:i`; `avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -U flash:r:readback_m64a.hex:i`; `avrdude -c stk500v2 -p m64a -P COMx -b 1000000 -U eeprom:w:test_m64a.eep:i -U eeprom:v:test_m64a.eep:i`.
- Expected: chip erase ok; flash program/verify ok; readback byte-identical to `test_m64a.hex` (compare with `fc /b` or Python); EEPROM program/verify/readback identical; signature and fuses/lock unchanged from 1.1 (no fuse/lock writes here).
- **Acceptance:** all commands exit 0, readback/verification byte-identical, no anomalies; power down target and disconnect ISP fixture before HVPP wiring.

### 1.3 HVPP Read-Only Dry-Run + Preflight (D22–D40 + reset driver + 5 V + 12 V + 64-pin adapter) — [ ] PENDING

- Wire HVPP per 1.0 §1.1; connect external 5.00 V target VDD and +12.00 V reset-driver supply, both 0.10 A limited. Verify reset-driver static idle before entry: D39 ≈ 0 V, D40 ≈ 5 V, `HVPP_Reset` ≤ ~0.2 V (after rails on, per [`docs/hardware/bringup_checklist.md`](docs/hardware/bringup_checklist.md) §2 and [`docs/hardware/bare_reset_driver.md`](docs/hardware/bare_reset_driver.md)); stop if Q1/Q2/Q3 or rails are abnormal.
- Dry-run (prints exact command/warnings; no hardware): `powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Baud 1000000` — expected exit 0; echoes `signature 1e9602, hfuse 97, lock FC` + dry-run message.
- Execute read-only preflight (manual helper; requires `avrdude` on PATH; spare only): `powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COMx -Baud 1000000 -Execute`
- Raw equivalent: `avrdude -c stk500pp -p m64a -P COMx -b 1000000 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h`
- Expected: exit 0; signature **`1e9602`**; record lfuse/hfuse/efuse/lock (docs spare expected hfuse `97`, lock `FC` — verify/flag, never assume); **no erase/program/fuse writes**.
- Scope/observe (recommended): D39 and D40 never both high; dead time ~2 µs; `HVPP_Reset` ≈ 11.8–11.9 V only during entry; RDY/BSY rises when ready; WR pulse; supply currents stay within limits; no heating/odour.
- **Acceptance:** exit 0, signature matches, safe waveform/idle checks, 12 V off and D39 = 0 / D40 high (reset-low sink on) at end; evidence recorded. Only after PASS proceed to 1.4.

### 1.4 HVPP Blank / Erase / Program / Verify / EEPROM (spare only) — [ ] PENDING

- Keep HVPP wiring/supplies from 1.3; prepare `test_m64a.hex`/`.eep`; commands (custom `-b 1000000`; stock `-b 115200`):
  `avrdude -c stk500pp -p m64a -P COMx -b 1000000 -e`; `avrdude -c stk500pp -p m64a -P COMx -b 1000000 -U flash:r:blank_m64a.hex:i` (confirm blank `0xFF`); `avrdude -c stk500pp -p m64a -P COMx -b 1000000 -U flash:w:test_m64a.hex:i -U flash:v:test_m64a.hex:i`; `avrdude -c stk500pp -p m64a -P COMx -b 1000000 -U flash:r:readback_m64a.hex:i`; `avrdude -c stk500pp -p m64a -P COMx -b 1000000 -U eeprom:w:test_m64a.eep:i -U eeprom:v:test_m64a.eep:i`.
- Expected: chip erase ok; blank flash reads `0xFF` (65,536 bytes = 64 KiB); program/verify ok; readback byte-identical; EEPROM write/verify/readback identical; fuses/lock unchanged from 1.3.
- **Acceptance:** all commands exit 0, byte-identical verification, no current/thermal anomaly, safe idle restored (12 V off, D39 = 0, D40 high); power down before changing wiring.

### 1.5 Optional Fuse Mapping / Lock Tests (last, spare only) — [ ] PENDING (DEFERRED/OPTIONAL)

- Only after 1.1–1.4 pass, and only on a spare with recorded original fuse/lock bytes and a known recovery path (ISP/HVPP). Use avrdude `-c stk500pp`/`-c stk500v2` fuse writes to exercise mapping per datasheet/`docs/hardware/bringup_checklist.md` §3.1, read back after each write, then **restore the recorded originals and verify**. Lock-bit writes are last and may make the part unreadable until chip erase/High-Voltage recovery — do not touch lock bits unless prepared to sacrifice the spare. Record every write/readback and restoration; never run on an original/production chip. **Acceptance:** restored values verified or spare disposition documented.

### 1.6 Classic AVR JTAG Read-Only (D4–D7 + external 5 V) — [ ] PENDING

- Wire D4 → TCK, D5 → TMS, D6 → TDI, D7 → TDO per 1.0; external 5.00 V (0.10 A), common GND; target JTAGEN programmed and JTD clear (record fuse state; pulse RESET per datasheet only as specified). Verify D4–D7 are inputs/LOW before starting; no 12 V on JTAG.
- Stock avrdude cannot select XPROG over this firmware's serial `STK500_2` identity (upstream avrdudes/avrdude PR #2260 pending, not merged). Use a **custom/generic STK500v2/XPROG client** (e.g. built on `test/py/stk500v2.py`; record client script and SHA-256) — no edits to repo tools/tests as part of this bench run.
- Host sequence (XPROG commands): `SETMODE JTAG` (mode `1`), `SET_PARAM JTAG_VARIANT=1`, `ENTER_PROGMODE`, `GET_IDCODE` (`0x50 0x10`), read-only memory reads, `LEAVE_PROGMODE`.
- Expected IDCODE: **`0x?960203F`** — revision nibble `?` varies; Atmel manufacturer `0x01F` in bits 11:1, LSB = 1, part bits 27:12 = **`0x9602`**. Auto-identified row: page mode **1** (256-byte flash pages), IR length **4**, BSR length **205**, extended-data SPMCSR **`0x68`** (written via `STS`). **OCDR uncertainty:** the brief lists `0x31`; repo generated table `src/targets/prog_device_db.cpp` and vendored `avrdude.conf.in` record `idr = 0x22` for ATmega64/64A, while one docs line says `0x31` for ATmega16/32/64 — flag this discrepancy, verify against datasheet/avrdude, and rely on firmware auto-apply (no per-device `SET_PARAM` needed); record what the session uses.
- Read-only checks: flash/EEPROM/fuse reads succeed; signature via `FACTORY_CALIBRATION` bytes 0..2 expected `1E 96 02`; optional `GET_DEVICE` reports the classic JTAG row; `LEAVE_PROGMODE` releases D4–D7 to inputs/low. **Acceptance:** IDCODE matches `0x?960203F`, reads return sane data, clean leave, evidence recorded.

### 1.7 Optional Classic JTAG Write / Verify (spare only) — [ ] PENDING (OPTIONAL)

- After 1.6 passes: using the same custom XPROG client, chip-erase or page-program a small known image and EEPROM pattern via the classic JTAG `PROG_COMMANDS` mapping (`APPL`/`EEPROM`, page mode 1), then read back/compare byte-for-byte; leave cleanly and verify pins idle. No fuse/lock writes in this slice. **Acceptance:** verify/readback identical, no anomalies, evidence recorded.

### 1.8 Classic AVR Boundary Scan Read-Only (spare; after 1.6) — [ ] PENDING

- No programming session active: `SETMODE JTAG(1)`, `SET_PARAM JTAG_VARIANT=1`, `BS_ENTER` (`0x50 0x30`). Auto table from IDCODE resolves ATmega64A: **BSR 205 bits, IR 4 bits**, public opcodes (EXTEST=0, IDCODE=1, SAMPLE/PRELOAD=2, AVR_RESET=0xC, BYPASS=0xF).
- Read-only checks: `BS_LOAD_IR` class 1 (IDCODE) + `BS_SCAN_DR` 32 bits → expect `0x?960203F`; `BS_LOAD_IR` class 2 (SAMPLE/PRELOAD) + `BS_SCAN_DR` 205 bits → captured boundary data, record raw bits. **Do not load EXTEST** (pin-drive consequences) unless known-safe pull-ups/loads are prepared; **BS_LEAVE** (`0x50 0x34`) resets TAP and releases pins.
- **Acceptance:** IDCODE and 205-bit SAMPLE scan complete, D4–D7 return to inputs/low, target VCC never driven, no unexpected pin drive; evidence recorded.

### 1.9 Optional Classic JTAG OCD GDB Stub (last, spare only; recoverability caveat) — [ ] PENDING (OPTIONAL)

- **Preconditions:** **OCDEN fuse programmed and lock bits clear** (otherwise Force Break/OCD is disabled); JTAGEN enabled and JTD clear; external 5.00 V; D4–D7 wired. Changing OCDEN/lock state is a deliberate fuse/lock operation: record originals, confirm ISP/HVPP recovery path first, and stop if lock bits are not clear. Never use a part whose fuse/lock state is unknown.
- Offline: `python tools\avr_jtag_gdbstub.py --self-test` (exit 0). Hardware:
  `python tools\avr_jtag_gdbstub.py --port COMx --baud 1000000 --allow-debug --flash-size 65536`
  (`--allow-debug` is required because debugging can write flash breakpoints and control the target; stock uses `--baud 115200`.)
- Expected: attach (`OCD_ENTER`) returns status and PC read; firmware auto-applies the IDCODE-selected classic table (page mode 1, IR 4, BSR 205, ext SPMCSR 0x68; **OCDR discrepancy 0x22 vs 0x31 as in 1.6** — verify, do not hardcode an override); GDB connects (default TCP 3333), basic halt/status/step/continue work; `OCD_LEAVE`/`LEAVE_PROGMODE` resumes target cleanly and releases D4–D7. Recovery caveat: if attach/debug fails, stop output, power-cycle/reset target and recover via ISP/HVPP; never leave the target stuck in debug.
- **Acceptance:** attach, status/PC, halt/step/continue and clean leave recorded; fuse/lock originals documented; no fuse/lock programming attempted during debug.

---

## Stage 2 — XMEGA Target Path — [ ] PENDING

**Actual available board (updated):** **Barion XM64** with **ATxmega128A3U** (TQFP-64, 3.3 V, 16 MHz crystal, 3.3 V from USB VBUS via 1117 LDO). Shared device-table row `ATxmega128A3`/`ATxmega128A3U`: signature **`1E 97 42`**, JTAG part **`0x9742`** (JTAG IDCODE **`0x?974203F`**), app flash 128 KiB at `0x00800000`, 512-byte flash pages, boot 8 KiB at `0x00820000`, EEPROM 2 KiB at `0x008C0000`, signature region `0x01000090`. **Exact XM64 wiring — verified SV1 2x3 PDI pinout + DMM verification, JP3 Port B JTAG pins/orientation, JP7/JP8 power rules, level-shifter BOM and test order — is in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md).** **Confirm the exact marking in 2.0 before any wiring/host expectation**; if the board/part is different (for example an ATxmega128A1/A1U spare with signature `1E 97 4C`, JTAG part `0x974C`, revD `1E 97 41` / `0x9741`, or any other XMEGA/package), stop, record marking, derive signature/part/pins/flags from the exact datasheet and `src/targets/prog_device_db.cpp`, substitute those expected values, and do **not** reuse the XM64 board pinout.

### 2.0 Pre-Slice: Exact Part, Package, JTAG Support, Voltage Safety — [ ] PENDING

- [ ] Inspect board/chip marking with magnification; record board revision, exact part number, revision and package. Confirm Barion **XM64** with **ATxmega128A3U** (TQFP-64) and that it is JTAG-capable (table flag `PROG_XMEGA_FLAG_JTAG`; 16 rows / 21 avrdude parts; PDI is available on all XMEGA parts). Confirm expected signature `1E 97 42`, avrdude id `x128a3u`, XMEGA JTAG part `0x9742`; if the actual part differs, substitute table values/pins before proceeding.
- [ ] Record exact package pin numbers from the exact part datasheet and the vendor XM64 schematic PDF/crop, verified against the working mkII wiring guide `XM64/docs/programming/README.md` §2.3 (the original `XM64/docs/XM64_pinmap.md` agrees and is right; the modified local KiCad netlist under `hardware_schematics/Barion_XM64` swaps SV1 pins 2/6 and must not be used for physical wiring): PDI_DATA = ATxmega128A3U pin 56 → **SV1 pin 1**; RESET/PDI_CLK = pin 57 (10 kΩ R2 pull-up + S1 RESET) → **SV1 pin 5**; VCC 3.3 V rail → **SV1 pin 2** (reference/measure only); GND → **SV1 pin 6**; SV1 pins 3/4 NC. JTAG: PB4/TMS = pin 10 → **JP3 pin 5**, PB5/TDI = pin 11 → **JP3 pin 6**, PB6/TCK = pin 12 → **JP3 pin 7**, PB7/TDO = pin 13 → **JP3 pin 8** (JP3 pins 1–4 unused). Run the unpowered SV1 DMM continuity verification in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) §3 and record results.
- [ ] **Level/voltage checks (before inserting spare):** external target VDD set **3.30 V**, 0.10 A limit, common GND; verify with DMM that the Mega never sources target VCC (logical VCC placeholder 19 is a no-op) and that no Mega pin drives the target side without a 3.3 V-safe adapter. TXS0108E VCCA/OE powered from target 3.30 V rail (VCCB from Mega 5 V only); target-side signal maximum **3.3 V (never > 3.6 V)**. No 12 V anywhere. No +12 V supply connected for XMEGA slices.
- [ ] Confirm **default bit-bang only**: XCK3 pin 65 is not on headers; leave D14/D15 unused, do not enable USART3 fast path; D43 unused for PDI.
- **Acceptance:** marking/package/part-specific signatures+pins recorded; level-safe adapter continuity/voltage verified before powering/inserting the spare.

### 2.1 PDI Read-Only Smoke (D41 CLK, D42 DATA, GND, external 3.3 V, level-safe adapter) — [ ] PENDING

- Wiring (XM64 board; full tables in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) §5–§7): **TXS0108E primary level shifter** (auto-direction, no DIR): VCCA = XM64 3.3 V rail (JP7.3–5 / SV1.2), VCCB = Mega 5V pin only, OE tied high to VCCA (10 kΩ/module pull-up; low until rails stable if sequencing), GND common (JP7.6–8 / SV1.6), 100 nF at VCCA + VCCB, A ≤ B (3.3 V ≤ 5 V); use labeled A1..A8/B1..B8 pins. **Ch1: B1 ↔ Mega D41 (XPROG_CLK 5 V) / A1 ↔ SV1 pin 5** (RESET/PDI_CLK, ATxmega128A3U pin 57, 10 kΩ R2 + S1 RESET); **Ch2: B2 ↔ Mega D42 (XPROG_DATA 5 V) / A2 ↔ SV1 pin 1** (PDI_DATA, MCU pin 56); **SV1 pin 2 = VCC 3.3 V rail** (reference/measure only, Mega never drives it; common rail with JP7 pins 3–5); **SV1 pins 3/4 = NC**; **SV1 pin 6 = GND** (common with JP7 pins 6–8); **D43 not connected**. Discrete fallback only: 1 kΩ series + 2 kΩ to GND (or 74LVC1T45/74LVC125 on XM64 3.3 V) on PDI_CLK and BSS138 pass-MOSFET + 10 kΩ pull-ups on PDI_DATA. Power XM64 via its Mini-USB cable (JP8 fitted, onboard 1117 → 3.3 V) **or** external current-limited 3.30 V on JP7 pins 3–5/GND with JP8 removed — never both, never Mega 5 V/VCC, common GND. Verify SV1 orientation/pins with the unpowered DMM continuity procedure before connecting (verified against vendor schematic PDF/crop and `XM64/docs/programming/README.md` §2.3; the original `XM64_pinmap.md` agrees, while the local KiCad netlist under `hardware_schematics/Barion_XM64` swaps pins 2/6 and must not be used for physical wiring). Never connect Mega D41/D42 directly to XMEGA.
- Offline first: `python tools\xprog_pdi_smoke.py --self-test` (exit 0). Hardware command for the current stock-16U2 bench board (COM7, `bare_mega2560_stock`):
  `python tools\xprog_pdi_smoke.py --port COM7 --baud 115200 --allow-pdi-read`
  (When the custom fixed-1 Mbaud bridge is restored: `--port COMx --baud 1000000`.) Optional signature region read: add `--address 0x01000090 --length 3` (or keep default 16 bytes at `0x00800000` and record hex data; compare with the backed-up/known board firmware, not assumed blank `FF`).
- Expected successful output: exit 0; `[PASS] sign_on: identity "STK500_2"`, `[PASS] setmode_pdi: XPRG_MODE_PDI selected`, `[PASS] enter_pdi: entered PDI programming mode`, `[PASS] read_mem: ...` (16 bytes reported; signature read should be **`1e9742`** for the XM64 ATxmega128A3U — record exact byte order), `[PASS] leave_pdi: programming mode released`, `Read-only PDI smoke passed (no erase/write/program commands sent).`, `Read 16 bytes at 0x00800000: <hex>`, `XPROG/PDI read-only smoke OK; no erase/write commands were sent.`
- Scope (before/while running): probe Mega-side D41/D42 (0–5 V) and target-side PDI_CLK/PDI_DATA (must stay 0–3.3 V, never >3.6 V); check clean edges at default bit-bang ~500 kHz (1 µs half-bit), no excessive ringing; verify target VCC 3.30 V and current within limit, no heating. Note: tool is strictly read-only (only SIGN_ON, SETMODE PDI, ENTER, READ_MEM, LEAVE; refuses without `--allow-pdi-read`).
- **Acceptance:** exit 0, all PASS lines, read bytes/signature recorded, scope levels/edges acceptable, no anomaly, LEAVE passed. Only after PASS may 2.2 or JTAG be attempted.

### 2.2 Optional PDI Write / Erase / CRC (spare only; explicit custom test, later) — [ ] PENDING (OPTIONAL)

- **Back up the existing XM64 board firmware first** (full application flash read/hash and recovery method documented) before any erase or write; prefer a spare/second board. **Do not add erase/write to `tools/xprog_pdi_smoke.py`** (default smoke tool is read-only). Only after 2.1 passes, on a spare with 3.3 V-safe wiring, use a separate custom script or a local **AVRDUDE PR #2260** build if available (`avrdude -c stk600 -p x128a3u -P COMx -b 115200 ...` for stock; `-b 1000000` for the custom bridge) — verify the binary actually supports STK600/XPROG over serial `STK500_2` framing before relying on it; otherwise drive the documented XPROG PDI commands with a generic STK500v2/XPROG client. No fuse/lock writes without a recovery plan.
- Suggested sequence: enter PDI (auto-identity signature), read/record pre-state, chip or section erase, read blank/confirm, program a small known page-aligned test image (512-byte app flash pages at `0x00800000`), read back/compare, CRC read-back (optional), EEPROM/fuse read only unless separately approved; LEAVE. Record exact script/avrdude version, commands and outputs.
- **Acceptance:** erase/program/verify/CRC results recorded honest pass/fail; no fuse/lock surprises; clean LEAVE; evidence retained. Any failure stops the slice.

### 2.3 XMEGA JTAG Read-Only (D4–D7 + external 3.3 V + level-safe adapter; if supported) — [ ] PENDING

- Prerequisites: 2.0 confirms JTAG-capable part; Fuse Byte 4 **JTAGEN programmed** and `MCUCR.JTAGD` clear (factory default; if disabled, use PDI — changing JTAGEN is a spare-only fuse write with restore plan, do not do casually); XM64 powered via Mini-USB (JP8 fitted) or external current-limited 3.30 V on JP7 pins 3–5/GND with JP8 removed, common GND; **XM64 JP3 wiring** ([`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) §6): **TXS0108E primary** (VCCA = XM64 3.3 V rail, VCCB = Mega 5V pin only, OE tied high to VCCA via 10 kΩ/module pull-up, GND common, 100 nF at VCCA + VCCB; one part also covers PDI on Ch1–2): **Ch3 B3 ↔ D4 TCK / A3 ↔ JP3 pin 7 / PB6 / ATxmega pin 12**, **Ch4 B4 ↔ D5 TMS / A4 ↔ JP3 pin 5 / PB4 / pin 10**, **Ch5 B5 ↔ D6 TDI / A5 ↔ JP3 pin 6 / PB5 / pin 11**, **Ch6 A6 ↔ JP3 pin 8 / PB7 / pin 13 (TDO 3.3 V output) / B6 ↔ D7 (TDO input shifted to 5 V)**; **JP3 pins 1–4 (PB0–PB3) unused**. JP3 is the bottom-edge rightmost 8-pin header, silkscreen 0 left → 7 right = PB0..PB7 = pins 1..8. Discrete fallback only: **74LVC125/74LVC244 powered from XM64 3.3 V rail (5 V-tolerant inputs) or divider + Schottky clamp on TCK/TMS/TDI**; TDO (3.3 V out) direct to D7 (Mega VIH ≈ 0.6 × 5 V = 3.0 V) or via optional 74AHCT125 powered 5 V. Short leads; no 12 V; test PDI first then JTAG, one protocol at a time (both headers may stay wired to one TXS0108E). Verify D4–D7 idle inputs/LOW before ENTER.
- No ready-made XMEGA JTAG host script is shipped; use a custom STK500v2/XPROG client (or separately authorized host-side script work) — record script SHA-256 — or a verified local AVRDUDE PR #2260 build (`-c stk600jtag -p x128a3u`, only if Q0.3 confirms it exists/works over serial `STK500_2`). Sequence: `SETMODE JTAG` (mode `1`; **variant default 2**, do not send variant 1), `ENTER_PROGMODE`, `GET_IDCODE` (`0x50 0x10`), read-only `READ_MEM` (e.g. application flash bytes at `0x00800000`), `LEAVE_PROGMODE`.
- Expected: Atmel IDCODE **`0x?974203F`** for the XM64 ATxmega128A3U (revision nibble `?` varies; part bits 27:12 = **`0x9742`**, manufacturer `0x01F`, LSB 1; default JTAG half-period 2 µs ≈ 250 kHz); auto-identity populates `NVMBASE`/`EEPPAGESIZE`/`FLPAGESIZE`; read bytes are sane/recorded; `LEAVE_PROGMODE` releases D4–D7 as inputs/low. If IDCODE/ENTER fails/times out: stop, remove target power, recheck level adapter/pinout/JTAGEN/JTAGD — do not retry blindly.
- **Acceptance:** IDCODE matches, read data recorded, scope/DMM confirms target-side signals ≤3.3 V/3.6 V, clean LEAVE, evidence saved.

### 2.4 Optional XMEGA JTAG Write / Verify (spare only) — [ ] PENDING (OPTIONAL)

- Only after 2.3 passes and level safety is confirmed, and after backing up the existing board firmware: with the custom client (or PR #2260 build if it supports XMEGA JTAG over serial `STK500_2`), program a small known test image to app flash using auto-identified 512-byte pages, read back/verify byte-for-byte, optionally CRC, LEAVE; no fuse/lock writes without recovery. **Acceptance:** verify/readback identical, clean leave, evidence recorded.

---

## Stage 3 — Stock 16U2 Hardware Check — [x] PASS restore/flash/115200 link smoke (COM7, `33df757`); [ ] PENDING minimal target read-only reruns

- [x] User restored/installed **stock 16U2 firmware** on the Mega-2560 (user handled backup/restore; no sibling bridge firmware edits). Evidence: JTAGICE mkII read-only probe verified ATmega16U2 signature `1E 94 89`, fuses `FF/D9/F4/FF`; backup `backups\16u2-backup-20261224-143702` all hashes/integrity verified. Raw JTAGICE restore (`-c jtag2isp -B 125kHz -P usb`, chip erase + flash + EEPROM) succeeded after a >6 s settle between JTAGICE avrdude invocations; full 16 KiB flash and 512 B EEPROM read-back matched the backup byte-for-byte, bootloader preserved (`e441d3c0…`), fuses/lock `FF/D9/F4/FF`, user power-cycled. Note: first restore attempt failed before any write because back-to-back JTAGICE avrdude sessions lose USB re-open; the chip stayed intact on custom firmware and the settle delay resolved it. Host/JTAGICE operational evidence only.
- [x] Flashed stock-profile firmware: `pio run -e bare_mega2560_stock -t upload --upload-port COM7` (bootloader upload 115200 + DTR) succeeded **twice**: m2560 signature `0x1e9801`, **89,624 B** flash / 1,180 B RAM written+verified, fuses read-only `E:FD H:D8 L:FF`, `upload_speed` 115200/wiring.
- [x] Confirmed enumeration and port: stock firmware enumerates as **COM7** (`USB VID:PID=2341:0042 SER=5583834323335101B030`; VID/PID is shared with custom, identify by connection). **BAUD = 115200** for all normal stock sessions.
- [x] `python tools\serial_smoke.py --port COM7 --baud 115200`: after host transport fix `33df757`, unmodified tool passed **4/4 runs, 8/8 checks each** (`STK500_2`, params, benign commands, malformed-frame recovery). Before the fix, unmodified smoke failed at 115200 on Windows/pyserial 3.5 because `SerialTransport.recv_bytes()` assigned `serial.timeout` per call (`SetCommState` during receive corrupted frames); diagnostic fixed-timeout in-memory smoke passed 8/8, confirming the firmware/app path; `33df757` fixed it (fixed nonblocking open timeout + monotonic/`in_waiting` polling, no post-open timeout/port writes). Custom 1 Mbaud smoke rerun after the fix remains pending until the custom bridge is restored.
- [ ] Minimal stock-fallback read-only reruns on spare target(s) with wiring re-verified (**PENDING — no target chip connected; supplies/wiring not yet set up**):
  ATmega64A ISP: `avrdude -c stk500v2 -p m64a -P COM7 -b 115200 -v -U signature:r:-:h -U lfuse:r:-:h -U hfuse:r:-:h -U efuse:r:-:h -U lock:r:-:h` → `1e9602`.
  ATmega64A HVPP: `powershell -NoProfile -ExecutionPolicy Bypass -File tools\avrdude_preflight.ps1 -Port COM7 -Baud 115200 -Execute` (or raw `avrdude -c stk500pp -p m64a -P COM7 -b 115200 -v ...`) → `1e9602`.
  XMEGA PDI: `python tools\xprog_pdi_smoke.py --port COM7 --baud 115200 --allow-pdi-read` → all PASS lines + 16 bytes at `0x00800000`.
- **Status:** stock restore, stock-profile upload/read-back and 115200 link smoke are **PASS** (above). Stock target fallback is not proven until the minimal read-only target reruns pass; no write/erase needed for this stock check.

---

## Stage 4 — Evidence Closeout — [ ] PENDING

- [ ] Summarize pass/fail per slice (table: slice, target, interface, candidate/env/baud, command/script hash, result, evidence path, limitations/stop events).
- [ ] Update ATmegaProg docs **only with proven claims** (what ran, on which board/target/tool/candidate, exact observed values) and explicitly list still-pending limitations (unrun target protocols, stock/custom minimal target read-only reruns, custom 1 Mbaud smoke rerun after host transport fix, shield/bench, second board, temperature, scope items).
- [ ] Record open discrepancies/uncertainties for follow-up: XM64 board marking/revision vs expected ATxmega128A3U row (`1E 97 42` / `0x9742`) and SV1 DMM continuity results vs the verified pinout (pin 2 = VCC 3.3 V, pin 6 = GND; local KiCad netlist under `hardware_schematics/Barion_XM64` swaps pins 2/6 and must not be used for physical wiring); ATmega64A OCDR `0x31` brief/docs wording vs generated table/avrdude `0x22`; actual fuse/lock values vs cited expected `97`/`FC`; any PR #2260 build/serial-XPROG validation caveat.
- [ ] Check `git status --short` and `git diff --check`; ensure only intended docs changed, `STATUS.md` remains untracked, code/tests/tools/firmware/sibling untouched; owner reviews and decides commit/push/merge separately.

---

## Stop Rules and Safety Stop Levels

- **S — Stop slice:** stop the current step, return the fixture to safe idle (12 V off, target VDD off or held safe, no further commands), record exactly what failed and why; do not advance until reviewed.
- **S\* — Stop all:** immediately switch off/remove target VDD and +12 V reset-driver rails (and disconnect USB if needed); disconnect the spare only after rails are off. Trigger on: signature/IDCODE mismatch or unexpected identity; overcurrent/tripped supply; heating/smoke/odour; target or Mega brownout/reset; **any target-side overvoltage** (XMEGA signal >3.6 V or any 5 V exposure, or 12 V on any logic pin); **HVPP 12 V anomaly** (D39 = D40 = 1, `HVPP_Reset` outside expected range, 12 V on a Mega GPIO/target logic pin); timeout or ambiguous/locked/wrong COM port; excessive retries (no brute-force — at most one clean re-check after verifying wiring/port/rail, otherwise stop); any doubt about adapter/target orientation.
- **A — Abort campaign:** escalate for investigation on hardware damage risk, bench/mains hazard, risk to a non-spare chip, or ambiguous safety result; do not resume until root cause is fixed. Never connect an original/production chip; never bypass current limits; never leave 12 V enabled while rewiring.

---

## Deferred / Decision-Only Items

- **USART3 PDI/TPI fast path:** requires XCK3/PJ2 (ATmega2560 TQFP-100 pin 65), not present on Arduino headers; deferred. Default bit-bang PDI ~500 kHz only; do not enable fast-path params.
- **Stock 16U2 hardware check:** Stage 3 restore/flash/115200 link smoke PASS at COM7 on `33df757`; minimal target read-only reruns pending. Custom 1 Mbaud smoke rerun after the host transport fix pending when the custom bridge is restored. User handles stock restore/install and no sibling firmware changes are allowed here.
- **Shield hardware/bench:** unavailable/not in scope; this plan is bare Mega 2560 only.
- **Second board, temperature/clock-tolerance, signal-integrity/scope formal campaign:** deferred; current evidence is one board; record scope observations opportunistically but do not claim full characterization.
- **XMEGA exact part/package:** actual available board is the Barion XM64 with ATxmega128A3U (`1E 97 42`, JTAG part `0x9742`); confirm marking in 2.0. Exact board wiring is in [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md). If a different XMEGA part is substituted (e.g. ATxmega128A1/A1U `1E 97 4C`/`0x974C`, revD `1E 97 41`/`0x9741`), use substituted signature/JTAG part/pins from the device table/datasheet and do not reuse XM64 pins.
- **Optional fuse/lock mapping and classic JTAG OCD:** last, spare-only, with backups/restore and recoverability plan; do not touch lock/OCDEN casually.
- **XMEGA PDI write/erase/CRC and JTAG write/verify:** deferred until read-only passes; custom script or local AVRDUDE PR #2260 build only; do not add erase/write to `xprog_pdi_smoke.py`.
- **Host client for classic/XMEGA JTAG:** stock avrdude has no serial-XPROG path (PR #2260 pending); a custom/generic STK500v2/XPROG client is needed. No code/tool edits while executing this docs-only plan.
- **2 Mbaud:** unsupported and not a test option; **no sibling firmware edits**; no merge/push unless the owner decides.

---

## Suggested Next Action

Current board state: stock 16U2 restored, Mega running `bare_mega2560_stock` at COM7, no target chip connected. At the bench, start with **Stage 0** (record session metadata, confirm port/firmware, run a smoke check, configure supplies off/current-limited and verify safe idle), then **Stage 1.0–1.1** (ATmega64A pin verification and ISP read-only signature/fuse/lock, stock `-b 115200`). Do not begin write/erase until Stage 1.1 is recorded as PASS; keep all unchecked boxes pending until real evidence exists. Stage 2 (XMEGA) starts with 2.0 exact-part/voltage verification of the Barion XM64 ATxmega128A3U using [`docs/hardware/xm64_wiring.md`](docs/hardware/xm64_wiring.md) (verified SV1 pinout + DMM check, TXS0108E level shifter, JP7/JP8 power rules; PDI read-only first, then optional JTAG). Stage 3 stock restore/flash/link smoke is already PASS; its minimal target read-only reruns remain pending, and the custom 1 Mbaud smoke should be rerun after the host transport fix (`33df757`) when the custom bridge is restored.
