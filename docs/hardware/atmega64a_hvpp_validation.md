# ATmega64A HVPP bench validation and HVPP-06 entry-mode research (2026-12-29/30)

**Status: IN PROGRESS / NOT PASS.** HVPP is wired on the bench and read-only
preflight has been attempted, but the target signature still reads
`FF FF FF` (earlier attempts also saw `00 01 02` / fuse reads `F7`). **No HVPP
erase, flash/EEPROM write, fuse or lock write has been attempted.** Q2.3,
Q2.4, Q2.5-HVPP and Q2.10 remain **PENDING**.

This is chip-specific bench evidence and HVPP-06 research; it does not change
the generic ATmegaProg architecture rule (no chip-specific firmware branches;
the implementation is the generic `PARAM_HVPP_ENTRY_ALT` capability path on
VCC-switching frontends). Host tests alone are not a bench pass.

## 1. Bench facts already established

- **Target:** spare ATmega64A, signature `1E 96 02`, **lfuse `0xBF`
  (`CKSEL3:0 = 1111` External Crystal/Ceramic Resonator, no crystal fitted)**,
  hfuse `0x97`, efuse `0xFF`, lock `0xFF`. The same chip passed full ISP and
  classic JTAG qualification (read/write/verify/locks) immediately before the
  HVPP wiring move, with final state `BF/97/FF/FF`, test flash/EEPROM exact.
- **HVPP wiring/static checks (owner, repeated):** D22–D40 fixture and D39/D40
  reset driver; D39/D40 non-overlap safe idle; `HVPP_Reset` pin 20 plateau
  ≈ **11.8 V** (DMM); target VCC pins 21/52 ≈ **5 V**; RESET-low/XTAL1 pin 24
  entry and load pulses observed on scope; `XA1/XA0 = 10` / `00`; WR high; OE
  low enables target data output; DATA3/DATA4 mapping verified; owner reports
  no wiring errors. D30/PC7 RDY/BSY pin 26 measures ≈ **5 V** (DMM).
- **Read-only preflight result (COM7 stock 16U2 115200, `stk500pp -p m64a`):**
  `Device signature = FF FF FF (retrying)` → `invalid device signature`;
  expected `1E 96 02`. avrdude logs `AVR device initialized and ready to
  accept instructions` before the signature read.
- **Protocol-completeness firmware does not change the result without VCC
  switching:** `feature/hvpp-protocol-completeness` commit `1cad188` (HVPP-01
  through HVPP-12: failed ENTER status/cleanup, resetDelay ordering,
  host latchCycles, kInit/kDone, Table 32-7 timing/atomic controls, generic
  `PARAM_HVPP_ENTRY_ALT`, extended addressing, fuse ext2, readByte cleanup,
  RDY hardening, STK600 serial dialect parity) was flashed to COM7 and tested
  read-only with the optional VCC switch **not** installed: result unchanged,
  `FF FF FF`. Production `bare_mega2560_stock` from `feature/16u2-1mbaud` was
  restored afterward. This is expected if the failure is entry-mode: all
  protocol fixes keep the **normal** entry sequence when the target VCC
  cannot be switched; `PARAM_HVPP_ENTRY_ALT=1` on bare default without VCC
  switching returns `STATUS_CMD_FAILED` with no pin activity.
- **Independent direct-port diagnostic sketch** (no production firmware code)
  reproduced the same `FF FF FF` / `F7` reads even with long delays/pulse
  widths and no dead time `deadUs=2`; DATA0 appeared driven high during an
  OE-low read (CH2 ~2.6 V where 5 V reads ~3.5 V on that probe).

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
| ScratchMonkey issue #6 (`github.com/microtherion/ScratchMonkey/issues/6`) and MightyOhm forum (`mightyohm.com/forum/viewtopic.php?t=4509`) | HVPP is sensitive to signal integrity/board connections; a crystal fitted on XTAL1 interferes with the HVPP XTAL1 signal; HV programming fails if a chip is still connected to a PCB crystal/power network; users saw `0x000000`/`0x000100` signatures from miswired/coupled lines | Supports treating data-line mid-level/contention and XTAL1 loading as real diagnostics if entry-mode is ruled out, not as proof of a specific fault |

### 3.1 Verdict from the research

**What is proven (official + independent):**

1. With `lfuse=0xBF` (`CKSEL=1111`, External Crystal/Ceramic) and **no
   crystal**, normal HVPP entry by toggling XTAL1 is explicitly **not
   guaranteed** by the ATmega64A datasheet; the datasheet prescribes the
   alternate sequence (Prog_enable `0000`, VCC and 12 V to RESET
   simultaneously, wait ≥100 µs, then set `CKSEL=0000`).
2. Real-world working recovery programmers implement exactly this alternate
   path (Fusebit Doctor fallback when RDY/BSY does not go high; RescueAVR and
   Sine Lab method 2 unconditionally/by default).
3. The STK500/STK600 PP protocol has no command/field for alternate entry,
   and the bare default fixture cannot switch target VCC, so ATmegaProg
   without the optional VCC switch could not have been executing HVPP-06.
   The unchanged `FF FF FF` result of the protocol-completeness branch
   (`1cad188`) without the VCC switch is therefore **not evidence against
   HVPP-06** — it never exercised alternate entry.
4. HVPP-06 is a required, generic capability for qualification completeness
   and is the **primary, datasheet-mandated hypothesis** for this bench.

**What is NOT yet proven:**

- That HVPP-06 is the *actual* cause of the `FF FF FF` reads on this specific
  board. The same signature pair (`00 01 02` / `FF FF FF`) is independently
  documented as a symptom of a damaged chip or PCB/wiring fault (Fusebit
  Doctor FAQ). Some counter-evidence is softened by the target passing full
  ISP/JTAG just before the HVPP move and by owner-verified wiring, but it does
  **not** exclude:
  - target HVPP data/control pin damage or adapter contact/contention
    (note the earlier DATA0 mid-level ~2.6 V and the open question whether a
    second socket (U7) shares the HVPP nets);
  - RDY≈5 V being a floating/unarmed pin rather than a genuine ready state
    (the Fusebit FAQ explicitly warns a floating RDY reads high without a
    target);
  - VCC/12 V edge-slope/timing quality (Fusebit author reports "entered
    parallel mode but not HV" with bad edges; bench reset driver has R64
    pull-up/RC rise and 2 µs dead time).
- No HVPP bench PASS may be claimed until an actual signature read returns
  `1E 96 02` and the read-only preflight exits 0.

**Bottom line:** HVPP-06 is the real, official entry path for this fuse state
and the most probable explanation; the research is conclusive that it must be
implemented and bench-tested, but only the decisive bench test below can
conclusively prove it is the cause of the current `FF FF FF` failure. If that
test still returns `FF FF FF`, the Fusebit-Doctor-style counter-evidence
(hardware/PCB/edge-timing fault) becomes primary and must be investigated
before any write.

## 4. Decisive bench tests (in order; read-only until PASS)

**Test A — temporary `CKSEL=0000` via ISP/JTAG (no optional VCC hardware
needed).** Rewire to ISP or classic JTAG with the Mega D13/PB7 ~8 MHz clock on
XTAL1 pin 24 as during the earlier qualification. Record fuse state, then
write `lfuse=0xB0` (`CKSEL3:0=0000` External Clock, other bits unchanged from
`0xBF`; use the project's ISP/JTAG fuse procedure on the spare sample only).
Rewire/return to HVPP normal entry (`stk500pp -p m64a`, read-only preflight).
- **If signature reads `1E 96 02`:** normal-entry HVPP works once qualified
  XTAL1 pulses are possible → entry mode (HVPP-06) is confirmed as the cause of
  the previous failure. Restore `lfuse=0xBF` through the now-working HVPP
  session (or ISP/JTAG while clocked), verify `BF/97/FF/FF`, then repeat the
  alternate-entry test below to qualify the official recovery path.
- **If signature still reads `FF FF FF`:** entry mode alone is not sufficient;
  stop and investigate the HVPP data/control path, RDY validity, bus
  contention (including any second socket), reset-driver/12 V edge timing and
  target/adapter integrity per the counter-evidence above.

**Test B — optional VCC-switch alternate entry (`PARAM_HVPP_ENTRY_ALT=1`).**
Bench temp schematic page 12 (`hardware_schematics/Atmega64A_Glitching`,
`phase_b_programmer.kicad_sch`): Q6 high-side switch between `CH2_PWR` and
`CH2_PWR_SW` → R47 → VDD, with **R72 0 Ω bypass fitted by default**; **remove
R72** to enable switching. The temp Q6 PNP block is **active-low**: D3/PE5
LOW = Q6 ON (target VCC on), HIGH/Hi-Z = OFF (R70 10 kΩ B-E pull-up); R71
1 kΩ base drive; Q6 ON when D3 LOW. Keep RESET-low sink on while target VCC
is off.
- Verify static: with R72 removed, D3 high or Hi-Z → target VDD ≈ 0 V; D3 low
  → VDD ≥ 4.5 V under load (Q6 VCE + R47 drop budget); safe idle restored.
- **Firmware polarity note:** the existing branch
  `ATMEGAPROG_BARE_VCC_SWITCH`/`frontendVccSwitch()` logic currently drives
  D3 HIGH for VCC on (matching the documented Q4/Q5 active-high P-MOS design
  in `bare_all_protocols_wiring.md` §1.2). The temp Q6 active-low schematic
  needs inverted polarity (or a generic compile-time active-low option);
  align firmware before enabling this circuit. Also configure HVPP-06 VCC/RESET
  simultaneous entry per DS8160 (no resetDelay between simultaneous VCC and
  12 V; ≥100 µs wait) and use `PARAM_HVPP_ENTRY_ALT=1` plus read-only preflight.
- **PASS criterion:** signature `1E 96 02`, preflight exit 0, no writes beyond
  required fuse restoration; then record and proceed to Q2.3/Q2.4/Q2.5-HVPP in
  lockstep in both checklist and plan.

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
