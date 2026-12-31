# ATmega64A HVPP bench validation and HVPP-06 entry-mode research (2026-12-29/31)

**Status: PASS (2026-12-31) on both P2 stock 16U2 (COM7, 115200) and P1
custom fixed-1 Mbaud 16U2 (COM13, 1,000,000) profiles.** ATmega64A HVPP is
bench-validated on the combined fixed-signal fixture with the generic
alternate-entry path (`PARAM_HVPP_ENTRY_ALT`) and with normal entry after
temporary `CKSEL=0000`: read-only signature/fuses/lock + full flash/EEPROM
verify (Q2.3), chip erase/blank/full flash+EEPROM write/verify/readback (Q2.4),
fuse writes and lock tests `0xEF`/`0xFE`/`0xFC` with erase/restore (Q2.5-HVPP),
and PR-vs-baseline `-c stk600pp` regression (Q2.10) all PASS on both profiles.
Current bench state is left on the **P1 custom 1 Mbaud** profile (16U2 custom
image with stock bootloader preserved + `bare_mega2560_custom` 97,460 B with
active-low VCC-switch flags) for the glitch project; stock 16U2 backup and
stock `bare_mega2560_stock` restore are verified available. Final target state
was restored and read back as signature `1E 96 02`, fuses `BF/97/FF`, lock
`FF`, flash SHA-256
`421b7ebf5e693d0e103be8c22bfd8accb095b963fa961362329ca01581684214`, EEPROM
SHA-256 `0b0921c6312137eb7f7f195930fac7de4e648f368ce6ddd22b09590078d3d748`.

This is chip-specific bench evidence and HVPP-06 research; it does not change
the generic ATmegaProg architecture rule (no chip-specific firmware branches;
the implementation is the generic `PARAM_HVPP_ENTRY_ALT` capability path on
VCC-switching frontends). Host tests alone are not a bench pass.

## 1. Bench facts and outcome

- **Target:** spare ATmega64A, signature `1E 96 02`, **lfuse `0xBF`
  (`CKSEL3:0 = 1111` External Crystal/Ceramic Resonator, no crystal fitted)**,
  hfuse `0x97`, efuse `0xFF`, lock `0xFF`. The same chip passed full ISP and
  classic JTAG qualification (read/write/verify/locks) immediately before the
  HVPP wiring move, with final state `BF/97/FF/FF`, test flash/EEPROM exact.
  A brand-new ATmega64A spare was also briefly tested during bring-up: same
  signature `1E 96 02`, factory fuses `E1/99/FD`, lock `FF` (5/5 consistent
  reads); bench failures were not chip-specific.
- **HVPP wiring/static checks (owner, repeated):** D22–D40 fixture and D39/D40
  reset driver; D39/D40 non-overlap safe idle; `HVPP_Reset` pin 20 plateau
  ≈ **11.8 V** (DMM); target VCC pins 21/52 ≈ **5 V**; RESET-low/XTAL1 pin 24
  entry and load pulses observed on scope; `XA1/XA0 = 10` / `00`; WR high; OE
  low enables target data output; DATA3/DATA4 mapping verified; D30/PC7
  RDY/BSY pin 26 measures ≈ **5 V** (DMM).
- **Entry modes confirmed:** normal HVPP entry (VCC on, XTAL1 entry pulses)
  did not arm programming mode for `lfuse=0xBF` (`CKSEL=1111`, no crystal) and
  read `FF FF FF`; it was later bench-validated on real hardware after
  temporarily writing `lfuse=0xB0` (`CKSEL=0000`), including full flash/EEPROM
  verify, and `lfuse=0xBF` was restored (see §4). The alternate VCC+12 V
  sequence (DS8160 §31.6.1) enters reliably with original fuses: `PARAM_HVPP_ENTRY_ALT = 0x2B` set to `1`, with
  VCC switched off then applied together with +12 V to RESET. Stock avrdude
  `stk500pp`/`stk600pp` does not send vendor parameter `0x2B`; the host helper
  sends `CMD_SET_PARAMETER (0x2B, 1)` once after firmware boot and it persists
  in firmware RAM across avrdude invocations until reboot/reflash. The firmware
  enforces a generic minimum 10 ms VCC-off delay when the host supplies
  `powerOffDelay=0`, and honors `stabDelay` after the ≥100 µs VCC/HV wait.
- **Alternate-entry VCC switch for this bench:** optional D3/PE5 load switch
  enabled with `-DATMEGAPROG_BARE_VCC_SWITCH=1`; the temp bench circuit is
  active-low, selected generically at compile time with
  `-DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1` (default 0 keeps active-high
  documented reference switch). Build used for bench qualification:
  `PLATFORMIO_BUILD_FLAGS='-DATMEGAPROG_BARE_VCC_SWITCH=1 -DATMEGAPROG_BARE_VCC_SWITCH_ACTIVE_LOW=1'`
  on `bare_mega2560_stock` (production restore pending after qualification).
- **P1 custom transport profile:** custom ATmega16U2 bridge runs fixed 1,000,000 8N1 (host line coding ignored) with stock 16U2 bootloader preserved; Mega `bare_mega2560_custom` uses `-DATMEGAPROG_BAUDRATE=1000000UL -DSERIAL_RX_BUFFER_SIZE=256` plus the bench active-low VCC switch flags for HVPP. Full HVPP validation passed on this profile as well as P2 stock.
- **Bring-up signal-integrity/contact lesson:** intermittent `FF FF FF` /
  `00 01 02` reads, and later read-after-write failures that kept writes working
  while reads returned `FF`, tracked bench contact/probe contact on control
  lines (including a probe touching pin 20/SDA pin31 contacts). Scope captures
  during a 6-page-write session with clean connections showed VDD
  `4.72–4.96 V` and RESET/+12 V `11.76–11.92 V` stable; OE read pulses were
  present (~22 µs low). Reverting all temporary firmware diagnostic edits and
  correcting the probe/wiring contacts gave 24/24 clean write+read cycles and
  the full validation PASS below — **no firmware defect in the HVPP
  write/read path was found for this bench failure**; the separate audit
  corrections in this branch are documented in protocol-reference/tests.
- **Host-tool note:** stock avrdude **8.3** has a host-side 256-byte HVPP flash
  page bug fixed in newer mainline (`stk500v2_mode_for_pagesize`/HVPP paged
  write); it fails/falls back on ATmega64A 256-byte flash pages. Full validation
  and PR-vs-baseline regression used the merged mainline/PR build
  (`8.3-20261221 (2ba63556)`), and baseline build `8.3-20261217 (cd9a696b)`
  was also exercised for Q2.10.
- **Protocol-completeness branch coverage:** HVPP-01 through HVPP-12
  (failed-ENTER status/cleanup, resetDelay ordering, exact host latchCycles,
  kInit/kDone, Table 32-7 timing/atomic controls, generic
  `PARAM_HVPP_ENTRY_ALT`, extended addressing, fuse program ext2 / read
  rejection of index 3, readByte cleanup, RDY hardening, STK600 serial dialect
  parity) plus the active-low VCC macro are implemented and host-tested; bench
  evidence below is the first full ATmega64A HVPP qualification.

## 2. HVPP-06: official requirement and why it matches this bench

**ATmega64A datasheet DS8160 §31.6.1 "Enter Programming Mode":** normal entry
is VCC on (wait ≥100 µs), RESET low + toggle XTAL1 ≥6 times, Prog_enable
`0000`, then 11.5–12.5 V on RESET. The datasheet then states the caveat and
alternate algorithm:

> Note, if the RESET pin is disabled by programming the RSTDISBL Fuse, it may
> not be possible to follow the proposed algorithm above. The same may apply
> when External Crystal or External RC configuration is selected because it is
> not possible to apply qualified XTAL1 pulses. In such cases, the following
> algorithm should be followed:
> 1. Set Prog_enable pins to `0000`.
> 2. Apply 4.5–5.5 V between VCC and GND simultaneously as 11.5–12.5 V is
>    applied to RESET.
> 3. Wait 100 µs (ATmega64A DS8160 §31.6.1 timing; the online ATmega8A
>    datasheet text says 100 ns for step 3 — wait at least 100 µs, which
>    covers both).
> 4. Re-program the fuses to ensure External Clock is selected
>    (`CKSEL3:0 = 0b0000`) and RESET is activated; if Lock bits are programmed,
>    chip erase first.
> 5. Exit programming mode (power down or RESET low).
> 6. Enter programming mode with the original algorithm.

Table 13-1 selects External Crystal/Ceramic Resonator with `CKSEL3:0 = 1111`
etc., and External Clock with `0000`. The bench target is exactly the caveat
case: `lfuse=0xBF` (`CKSEL=1111`) with **no crystal**, so the normal
XTAL1-pulse entry may not produce qualified pulses and the device need not
arm its HVPP state machine.

**Protocol layer (host/tool):** AVR068 §5.3.1 `CMD_ENTER_PROGMODE_PP` and
AVR079 Chapter 5 define only fields such as `latchCycles`, `toggleVtg`,
`powerOffDelay`, `resetDelay` etc.; there is **no dedicated alternate-entry
field or command**, and the only normal statuses are
`STATUS_CMD_OK`/`STATUS_CMD_FAILED`. The programmer firmware/hardware owns the
entry sequence. Stock avrdude `stk500pp` therefore cannot ask for HVPP-06
alternate entry; ATmegaProg's generic vendor parameter
`PARAM_HVPP_ENTRY_ALT = 0x2B` (0/1) is a generic frontend-capability extension
requiring a frontend that can switch target VCC (`drivesVcc` shield ZIF or
`hasVccSwitch` optional bare D3/PE5 load switch). On bare default with
external permanent VCC it is rejected with `STATUS_CMD_FAILED` and no pin
activity. The non-hardware workaround is to set the target `CKSEL=0000`
(External Clock) through ISP/JTAG first.

## 3. Independent source research (beyond the datasheet/AVR068)

| Source | What it establishes | Relevance to this bench |
|---|---|---|
| Microchip ATmega64A datasheet DS8160 §31.6.1 + Table 13-1; ATmega8515 datasheet has the same note with "simultaneously" wording | Official alternate VCC+12 V entry for External Crystal/RC/RSTDISBL; reprogram `CKSEL=0000` then re-enter normally | Directly matches `lfuse=0xBF`, `CKSEL=1111`, no crystal, normal-entry-only failure |
| Microchip support articles "AVR: Device fused to incorrect clock source" and "High-Voltage Programming on AVR devices" (Article 000008211) | Wrong clock-source fuses make ISP fail; HV programming recovers the device; HV programming is not dependent on the target system clock | Confirms HVPP is the correct recovery interface and fuse state matters |
| Microchip AVR068 §5.3.1 `CMD_ENTER_PROGMODE_PP`, AVR079 Ch. 5 | No alternate-entry command/field in STK500/STK600 PP protocol; host supplies `latchCycles`/`toggleVtg`/delays only | Explains why `stk500pp` normal entry cannot perform HVPP-06; programmer firmware must implement it |
| **ATmega Fusebit Doctor** (original project page archived at `web.archive.org/web/20180225102717/http://mdiy.pl/atmega-fusebit-doctor-hvpp?lang=en`; mirror `github.com/SukkoPera/avr-fusebit-doctor`; summary at `radiolocman.com/shem/schematics.html?di=65084`) | Explicitly: after normal entry it waits for high on RDY/BSY; **if the patient does not respond with high state at RDY/BSY, it uses the other way to initiate programming mode even if XTAL pins are switched to external resonator** (alternate entry); the project is specifically for wrong CKSEL/SPIEN/RSTDISBL fuses and supports ATmega64/A | Real-world working implementation of the exact fallback; proves the alternate path is not theoretical |
| **RescueAVR** (`github.com/felias-fogg/RescueAVR`, `RescueAVR.ino` `enterHVProgMode`) | Always sets Prog_enable controls low, applies target VCC, waits **80 µs**, then applies 12 V to RESET, **with no XTAL preconditioning**; used for dead/wrong-fuse recovery | Independent working programmer that uses the alternate (simultaneous VCC+12 V) method by default |
| **Sine Lab, "AVR Parallel Programming"** (`sinelab.net/post/avr-parallel-programming`) | Documents two methods; for their locked chip they had to use **method 2**: set Prog_enable `0000`, apply 5 V and 12 V RESET simultaneously; method 1 (power, toggle clock six times, then 12 V) is the alternative | Independent bench write-up confirming method 2 is the working entry on a wrong-clock fuse case |
| **ScratchMonkey** (`microtherion.github.io/ScratchMonkey/HVPP.html`, `SMoHWIF_HVPP.h`, issue #6) | HVPP hardware uses a software-controlled **SVCC** pin because "the timing of the power pin matters." Source `Setup()` cycles VCC off/on, waits 50 µs, pulses XTAL1 `latchCycles` times, then applies 12 V (it implements normal method 1, not method 2) | Confirms target-VCC switching is a real HVPP hardware feature; also shows VCC switching alone is not automatically alternate entry (firmware must implement the simultaneous VCC+12 V sequence) |
| **Fusebit Doctor FAQ** (archived mdiy.pl page, mirrored in `github.com/SukkoPera/avr-fusebit-doctor` README): "Init programming…" stuck or signature `00 01 02` or `FF FF FF` → "Chip is broken, or there still are bugs on pcb"; meaningful signature like `1E 90 00`/`1E 1E 1E` → "Chip is good, it initiates, look for shortcuts on DATA, BS, XA lines"; no chip fitted → RDY floating high is read as high | **Counter-evidence:** identical `FF FF FF`/`00 01 02` symptoms are also reported for broken chips or PCB/wiring faults, and a floating RDY pin reads high without a target | Prevents overclaiming HVPP-06 as proven; RDY≈5 V DMM is not by itself proof the target armed; data/control path faults remain a competing hypothesis |
| Fusebit Doctor author comments (archived mdiy.pl page) | Bad rising/falling slopes or timing on +5 V and +12 V can leave the chip entering parallel mode but not HV (reported for ATtiny2313); check transistor drive/edges | Secondary candidate matching HVPP-10 reset-transition/dead-time/RC-rise concerns on the bench reset driver |
| ScratchMonkey issue #6 (`github.com/microtherion/ScratchMonkey/issues/6`) and MightyOhm forum (`mightyohm.com/forum/viewtopic.php?t=4509`) | HVPP is sensitive to signal integrity/board connections; a crystal fitted on XTAL1 interferes with the HVPP XTAL1 signal; HV programming fails if a chip is still connected to a PCB crystal/power network; users saw `0x000000`/`0x000100` signatures from miswired/coupled lines | Supports treating data-line mid-level/contention and XTAL1 loading as real diagnostics if entry-mode is ruled out — as happened on this bench with probe/contact faults |

### 3.1 Verdict from the research

1. With `lfuse=0xBF` (`CKSEL=1111`, External Crystal/Ceramic) and no crystal,
   normal HVPP entry by toggling XTAL1 is explicitly not guaranteed; the
   datasheet prescribes the alternate simultaneous VCC+12 V sequence.
2. Real-world recovery programmers implement exactly this alternate path.
3. The STK500/STK600 PP protocol has no alternate-entry field, and the bare
   default fixture cannot switch target VCC, so the earlier normal-entry-only
   `FF FF FF` result did not disprove HVPP-06.
4. Bench result: alternate entry (`PARAM_HVPP_ENTRY_ALT=1`) with switched VCC
   read the target signature and supported the full Q2.3/Q2.4/Q2.5-HVPP/Q2.10
   validation below. The earlier failure symptoms (`00 01 02`/`FF FF FF`) also
   matched a bench contact/probe fault, which was found and corrected; both
   factors (required alternate entry + corrected contacts) are recorded here.

## 4. Final bench validation results (2026-12-30/31)

All logs are in the bench temp folder
`C:\Users\jschl\AppData\Local\Temp\opencode\hvpp_validation_20261230\`
(not committed). The full validation script used the merged mainline/PR
avrdude build at `...\avrdude-pr-build\src\avrdude.exe` with `-A -c stk500pp
-p m64a -P COM7 -b 115200` and `PARAM_HVPP_ENTRY_ALT=1` before each invocation.

- **Full validation log** `validator_stdout_pr_mainline.log` (SHA-256
  `0321b005cd4a665aee159bc2a4eb14c57598da2a414681b84757e5fcef43fb05`,
  script `hvpp_full_validation_20261230.py` SHA-256
  `4deefc520a20652bb71ed0dd11dd6b638410023bc25b8ea6efeff3b1b7b206a1`):
  - **Q2.3 read-only PASS:** signature `1e9602`, `lfuse=bf hfuse=97 efuse=ff
    lock=ff`; full 65,536 B flash and 2,048 B EEPROM read/verify exact (SHA-256
    above).
  - **Q2.4 full cycle PASS:** chip erase OK; lock `FF`; flash blank all-`FF`;
    EEPROM preserved (EESAVE) exact; full flash + EEPROM write/verify/readback
    exact (59.5 s image write/verify cycle).
  - **Q2.5-HVPP fuse PASS:** no-op `lfuse=BF`/`efuse=FF`, `hfuse=97→17→97`
    readback verified, target state restored.
  - **Q2.5-HVPP lock PASS:** lock `0xEF`, `0xFE` and `0xFC` each written and
    read back; locked flash/EEPROM reads verified for `EF`/`FE`; mode-3 `FC`
    locked read hash only (untrusted verification disabled); each lock followed
    by chip erase → lock `FF`, blank flash, EEPROM preserved, full test image
    write/verify/readback, fuses `BF/97/FF`, lock `FF`.
  - **Result:** `HVPP_FULL_VALIDATION_PASS` with final flash SHA-256
    `421b7ebf…` and EEPROM SHA-256 `0b0921c6…`.
- **Q2.10 `-c stk600pp` PR-vs-baseline PASS:**
  - PR `8.3-20261221 (2ba63556)` read-only signature/fuses/lock exit 0
    (`hvpp_q2_10_pr_mainline_stk600pp_readonly.log` SHA-256 `8b211b1e…`);
    full flash verify 65,536 B and EEPROM verify 2,048 B exit 0; full flash
    write+verify+EEPROM verify exit 0 in 52.4 s
    (`hvpp_q2_10_pr_mainline_stk600pp_flash_write_verify.log` SHA-256
    `4834bc73…`).
  - Baseline `8.3-20261217 (cd9a696b)` read-only exit 0
    (`hvpp_q2_10_baseline_stk600pp_readonly.log` SHA-256 `096dea66…`); full
    flash verify 65,536 B and EEPROM verify 2,048 B exit 0.
- **Q2.3 preflight helper:** dry-run PASS (`hvpp_preflight_dryrun_20261231.log`
  SHA-256 `1FA4DBE8…`) and `-Execute` PASS with stock avrdude 8.3 read-only
  path while active-low firmware was temporarily flashed and
  `PARAM_HVPP_ENTRY_ALT=1` set (`hvpp_preflight_execute_20261231.log` SHA-256
  `24B9EB3DCC443A25C28861A762465329A12E8E1289F27F69EC0BE49F0B1B9EE7`):
  signature `1E 96 02`, `lfuse=0xBF`, `hfuse=0x97`, `efuse=0xFF`, lock `0xFF`.
- **Both HVPP entry paths validated on real hardware (2026-12-31):** normal
  entry was tested by temporarily writing `lfuse=0xB0` (`CKSEL=0000`) via
  alternate entry (`hvpp_normal_entry_step1_lfuse_b0_write.log` SHA-256
  `e490adde…`), clearing `PARAM_HVPP_ENTRY_ALT=0`, and running merged mainline
  `-c stk500pp` read-only + full 65,536 B flash/2,048 B EEPROM verify through
  the normal XTAL1-pulse entry path (`hvpp_normal_entry_step2_readonly_full_verify.log`
  SHA-256 `675a6548…`, signature `1E 96 02`, fuses `B0/97/FF`, lock `FF`,
  full images verified). `lfuse` was restored to `0xBF` through normal entry
  (`hvpp_normal_entry_step3_lfuse_bf_restore.log` SHA-256 `cf1d4a39…`), then
  the final state was re-verified through alternate entry
  (`hvpp_final_target_state_20261231_after_normal_entry.log` SHA-256
  `0a9ffb8b0f71ee660e4d10e5e33118295b9e6d6fcdf1fedb7388db9210aa2a96`):
  signature `1E 96 02`, `lfuse=0xBF`, `hfuse=0x97`, `efuse=0xFF`,
  `lock=0xFF`, full flash and EEPROM exact.
- **Final target state check (initial full-validation run)** (`hvpp_final_target_state_20261231.log`
  SHA-256 `64558c35570755dc514694b9e05536fcbc2224476346051024f287fe753ee3f5`):
  signature `1E 96 02`, `lfuse=0xBF`, `hfuse=0x97`, `efuse=0xFF`,
  `lock=0xFF` (superseded by the after-normal-entry log above).
- **P1 custom fixed-1 Mbaud full validation (late 2026-12-31):** after
  reflashing the sibling custom 16U2 image (stock bootloader preserved; flash
  + EEPROM verified, log `switch_custom_16u2_20261231.log` SHA-256
  `4F8550B572C96AC003550C63587A48B23FD7A7DB6517C5419ACE9E835F15A04A`) and
  uploading `bare_mega2560_custom` 97,460 B with active-low VCC-switch flags
  (`switch_custom_mega_1mbaud_20261231.log` SHA-256 `4651CAE8…`), COM13
  1,000,000 serial smoke passed 8/8 (`75139bdb…`). The same full HVPP
  validation script (parameterized to COM13/1,000,000; log
  `validator_stdout_custom_1mbaud.log` SHA-256
  `e5693d913623e5b73ae85bd45b5311d51ecd375104a29934277db506429f7cfd`,
  script SHA-256 `03624907…`) passed Q2.3/Q2.4/Q2.5-HVPP/FC lock and restore;
  Q2.3 helper `-Execute` PASS at 1 Mbaud
  (`hvpp_preflight_execute_custom_1mbaud.log` SHA-256 `c7f73099…`); Q2.10
  PR+build and baseline read-only/full verify PASS and PR full flash
  write/verify PASS in 32.4 s (`hvpp_q2_10_custom_*` logs); normal entry path
  also validated at 1 Mbaud with temporary `lfuse=0xB0` + full image verify,
  then `lfuse=0xBF` restored and final state re-verified
  (`hvpp_custom_normal_entry_step2_normal_readonly_full_verify.log` SHA-256
  `13e690e8…`, `hvpp_custom_normal_entry_step4_final_verify.log` SHA-256
  `984e3e38…`): signature `1E 96 02`, fuses `BF/97/FF`, lock `FF`, full
  flash/EEPROM exact.
- **Current bench state / production restore path:** the bench is intentionally
  left on the P1 custom 1 Mbaud profile (`bare_mega2560_custom` + custom 16U2,
  COM13/1,000,000) for the glitch project per owner request. The stock path
  (`bare_mega2560_stock` 97,318 B + stock 16U2 image from verified backup,
  COM7/115200) was fully validated and can be restored via the documented
  JTAGICE mkII + bootloader procedure. The host/build/size gate passed for the
  final branch (C++ 375 bare / 371 shield / 4 bare VCC / 1 custom-1M, Python
  32, tools 63; all four env size/symbol PASS; log
  `hvpp_host_gate_final4_20261231.log` SHA-256 `7c252a47…`).

## 5. Source URLs

- ATmega64A datasheet (DS8160) and ATmega8515 datasheet (same alternate-entry
  wording): Microchip product documentation; §31.6.1 "Enter Programming Mode",
  Table 13-1 clock select.
- AVR068 STK500 Communication Protocol §5.3.1 `CMD_ENTER_PROGMODE_PP`;
  AVR079 STK600 protocol Chapter 5 (PP commands).
- Microchip support: `https://support.microchip.com/s/article/AVR--Device-fused-to-incorrect-clock-source`
  and `https://support.microchip.com/s/article/High-Voltage-Programming-on-AVR-devices`
  (Article 000008211).
- Fusebit Doctor archived page:
  `https://web.archive.org/web/20180225102717/http://mdiy.pl/atmega-fusebit-doctor-hvpp?lang=en`
  (description, FAQ, author comments); mirror:
  `https://github.com/SukkoPera/avr-fusebit-doctor`;
  `https://www.radiolocman.com/shem/schematics.html?di=65084`.
- RescueAVR: `https://github.com/felias-fogg/RescueAVR` (`RescueAVR.ino`,
  `enterHVProgMode`, `digitalWrite(VCC, VCCON); delayMicroseconds(80);
  digitalWrite(RST, HIGH);`).
- Sine Lab: `https://sinelab.net/post/avr-parallel-programming`.
- ScratchMonkey: `https://microtherion.github.io/ScratchMonkey/HVPP.html`,
  `https://github.com/microtherion/ScratchMonkey` (`SMoHWIF_HVPP.h`),
  `https://github.com/microtherion/ScratchMonkey/issues/6`.
- MightyOhm forum: `https://mightyohm.com/forum/viewtopic.php?t=4509`.
- Bench evidence (not committed; temp folder):
  `C:\Users\jschl\AppData\Local\Temp\opencode\owon_capture_20261229\hvpp_debug_findings_20261229.md`
  and scope captures in the same folder.
