# ATmega64A classic JTAG bench validation (bare Mega 2560, stock 16U2, 2026-12-26)

**Status: PASS** for classic AVR JTAG programming, boundary scan, classic JTAG
OCD/GDB-stub debug, and the Q2.5-JTAG fuse/lock tests on the spare ATmega64A
using the bare Mega 2560 direct header, **standalone** (JTAGICE mkII
disconnected; no `VID_03EB` USB device present during the run), once a
**10 kΩ pull-up from TDO (ATmega64A pin 55) to target VDD (+5 V)** was fitted.

This is real target-level evidence, not a host-simulator result. XMEGA JTAG,
multi-device chains, the shield frontend and other target parts remain
separately tracked and are not claimed by this validation.

## Pull-up finding (wiring correction)

The ATmega64A has internal pull-ups on **TDI (PF7), TMS (PF5) and TCK (PF4)**
when `JTAGEN` is enabled, but **TDO (PF6) has no internal pull-up** and is
tri-stated outside `Shift-IR` / `Shift-DR`. The ATmega64A datasheet
(DS8160 §14.8.7 and §29.3) explicitly requires TDO to be connected to a
pull-up resistor (or the next device's pulled-up TDI).

Without that pull-up the Mega-only JTAG path failed IDCODE entry with TDO
floating; a parallel JTAGICE mkII session could still work. With a 10 kΩ
TDO→target VDD pull-up and the JTAGICE disconnected, the full read-only,
write/verify and boundary-scan runs below passed. The wiring documentation
now requires this pull-up (`jtag_adapter.md`,
`bare_all_protocols_wiring.md`, `schematics/jtag_wiring.*`).

**Back-powering lesson:** the TDO pull-up must go to **target VDD**, never to
the Arduino 5 V pin. Pulling TDO to Arduino 5 V back-powers an unpowered
ATmega64A through the TDO clamp diode, which can prevent a clean POR/JTD
clear and leave JTAG/debug state inconsistent. Keep the pull-up on target
VDD and power-cycle the target with Mega JTAG pins idle when recovering.

## Bench setup

- **Programmer:** bare Arduino Mega 2560 R3 (no shield), stock 16U2 at
  115200 (`COM7`), firmware `bare_mega2560_stock` (90,056 B for the earlier
  classic JTAG programming/boundary-scan run; 90,680 B for the OCD/fuse/lock
  bug-fix build; **96,316 B for the final generic revision-aware OCD build**
  revalidated 2026-12-27).
- **Target:** spare ATmega64A at external **5 V** VDD, common GND, RESET
  unconnected, fuses **lfuse `0xBF`, hfuse `0x97`, efuse `0xFF`, lock
  `0xFF`**.
- **Clock:** Mega **D13/PB7** clock output (Timer1 OC1C, configured with
  `PARAM2_CLOCK_CONF=0xD000` once per Mega boot) → ATmega64A **XTAL1 pin 24**
  (~8 MHz).
- **JTAG wiring:** Mega **D4/PG5 → pin 57 TCK**, **D5/PE3 → pin 56 TMS**,
  **D6/PH3 → pin 54 TDI**, **D7/PH4 → pin 55 TDO**, **Mega GND → target
  GND**, plus **10 kΩ TDO (pin 55 / D7) → target VDD (+5 V)**.
- **JTAGICE:** disconnected (verified no USB `VID_03EB` device present).

## Results

Read-only run:

- `ENTER_PROGMODE` (classic JTAG) PASS, `LEAVE_PROGMODE` PASS.
- `GET_IDCODE = 0x5960203F` (revision `5`, part `0x9602`, Atmel
  manufacturer `0x01F`, LSB 1).
- `GET_DEVICE` → kind `4`, index `41`, name `ATmega64`.
- Signature via JTAG factory calibration: `1E 96 02`.
- Fuses via JTAG: `lfuse=0xBF hfuse=0x97 efuse=0xFF`; lock `0xFF`.
- Full flash readback 65,536 B exact, SHA-256
  `421b7ebf5e693d0e103be8c22bfd8accb095b963fa961362329ca01581684214`.
- Full EEPROM readback 2,048 B exact, SHA-256
  `0b0921c6312137eb7f7f195930fac7de4e648f368ce6ddd22b09590078d3d748`.
- Boundary scan: `BS_ENTER` PASS; `BS_LOAD_IR` IDCODE + `BS_SCAN_DR` 32-bit
  IDCODE `0x5960203F` matches; `BS_LOAD_IR` SAMPLE/PRELOAD + `BS_SCAN_DR`
  205-bit SAMPLE captured 26 bytes
  `004002200000000000000080d080000000244992350044000101`; `BS_LEAVE` PASS.

Write/verify run:

- Chip erase PASS.
- Flash write 65,536 B / 256 pages PASS (49.28 s), readback exact.
- EEPROM write 2,048 B PASS (21.07 s), readback exact.
- Signature, fuses (`BF/97/FF`) and lock (`FF`) unchanged after the write
  run; `LEAVE_PROGMODE` status 0.
- No fuse or lock write was performed in the earlier programming/boundary-scan
  validation (fuse/lock writes are covered separately below).

## Q2.9 — classic JTAG OCD debugger / GDB stub PASS

The ATmega64A is OCD revision 2 (`ATDF OCD_REVISION=2`, OCDR I/O `0x22`). The
implementation is now a generic, revision-aware classic AVR JTAG OCD core
keyed only by OCD revision 1..4 (table `ocdRev` from avrdude/ATDF metadata or
`XPRG_PARAM_JTAG_OCD_REVISION`, resolved immediately after IDCODE validation;
unknown IDCODE requires an explicit revision override). **Only revision 2
has real-hardware evidence (this ATmega64A bench validation).** Revision 1
is an experimental rev2-like profile with no BREAK software-breakpoint
support and no hardware validation; revisions 3/4 implement the OpenMUPP
reference sequences (32/38-bit IR `0x0A`, PC-11 `WDR`/`EIND`/`EIJMP` + five
restore instructions, nonzero-field flash reads, 22-bit rev4 flash fields,
rev4 regs 4..7, idle `0xC000`/step `0xA000` BCR) and are covered only by
strict host fake-target tests here — they have not been bench-tested on this
firmware. Documented remaining limitations: OpenMUPP issue #105 (rev3 128 KiB
word-0 alias cannot fit the 16-bit field; firmware rejects cleanly), issue #123
(stop on last flash word PC-field wrap), Cornell's unresolved conflicting
16-bit rev3 execute claim, and the vendor XPROG 16-bit PC/status/SPM_PC API
(rev4 wire flash reads use 22-bit word addresses, but >64K-word top boot pages
remain unreachable for SPM_PC writes).

Revision 2 profile behavior validated below:

- IR `0x0B` is a 21-bit OCD DR; reads are two 21-bit scans returning
  `register << 16 | data` (reg C second scan uses reg 0).
- IR `0x0A` instruction execution is 16-bit and cycle-accurate: 1-cycle
  LDI/MOV/OUT/IN; 2-cycle LD/ST/ADIW/IJMP; 4-cycle SPM; extra Run-Test/Idle
  TCKs move PC. Scans otherwise stay in Update-DR/Update-IR.
- PC write uses one-word `LDI Z` + 2-cycle `IJMP` + Z restore; PC field is
  PC+1 after RUN/break/step stops and is corrected by a tracked bias.
- Injected `LPM` cannot be used for flash reads; rev2 flash reads use
  32-bit IR `0x0A` scans (high half `0x0000`, low half word address; TDO
  high half = previous word).
- Injected EEPROM read waits four NOP cycles for EERE latency.
- Extended-data SPMCSR (`0x68`) is written with one-word `LDI r27/r26` +
  2-cycle `ST X,r16` (never a 2-word `STS`).

Evidence (stock P2 `COM7`, 115200, same current JTAG wiring):

- **Step 1 OCDEN fuse write PASS:** classic-JTAG `hfuse 0x97→0x17`; readback
  `fuses=bf17ff lock=ff sig=1e9602 IDCODE=5960203f`; script/log hashes below.
- **Step 2 offline self-test PASS:** `JTAG GDB stub self-test OK`.
- **Step 3 hardware OCD protocol PASS:** `GET_DEVICE` kind 4 index 41
  `ATmega64`; `ENTER` stopped; raw OCD reg0 write/read `0x1234`; `WRITE_PC
  0x0100 -> READ_PC 0x0100`; `READ_MEM APPL[0:8]` = `0000fecfffffffff` and
  `APPL[0x200:0x20C]` = `41e152e263e30000fecfffff`; five single-steps on a
  temporary program reported exact PCs `0x101,0x102,0x103,0x104,0x103`
  with registers `r20/r21/r22` changing in order `11/00/00 → 11/22/00 →
  11/22/33`; SRAM write/read `a55a` with PC preserved `0x0100`; debug EEPROM
  read `a5b2bfcc` matched `test_eeprom.bin`; continue/wait-stop stayed RUNNING
  in the loop; `HALT` stopped with Force Break BSR and corrected PC `0x0103`;
  `OCD_LEAVE` OK.
- **Step 3 GDB RSP PASS:** target set to safe loop word 0, stub entered via
  IDCODE table (`ATmega64`, OCDR `0x22` table value resolved; help text
  corrected). RSP `? -> S05`, `qSupported -> PacketSize=400;swbreak+;hwbreak+`,
  `qAttached -> 1`, `g -> 78 hex chars`, `m0,4 -> 0000fecf`, two `s` steps
  moved PC `0 -> 1 -> 0`, `c`+Ctrl-C returned `S02` at PC `1`, `D -> OK`,
  clean server exit.
- **Step 4 restore PASS:** classic-JTAG `WRITE_MEM FUSE` address 1 data `0x97`;
  readback `signature=1e9602 fuses=bf97ff lock=ff IDCODE=0x5960203F`; chip
  erase + full 65,536 B flash and 2,048 B EEPROM rewrite/readback exact
  (SHA-256 `421b7ebf…`, `0b0921c6…`). Target ran the safe loop and released
  JTAG during the OCD/GDB runs; the final full deterministic test image was
  restored with CPU clock output held off (`C1=0000`) so the random test
  image cannot set `MCUCSR.JTD` and disable JTAG.

### 2026-12-27 generic revision-aware core revalidation (rev2 hardware)

After replacing the implicit rev2-only protocol with the generated-`ocdRev`
revision profiles 1..4, the ATmega64A rev2 Q2.9 flow was rerun end to end on
the 96,316 B `bare_mega2560_stock` build:

- Prep (`jtag_prep_q2_9_revalidation.py` SHA-256 `917c8ce2…`, log
  `jtag_ocd_prep_20261227.log` SHA-256 `1512b3cd…`): `hfuse 0x97→0x17`
  readback `bf17ff`, lock `ff`; chip erase; safe page0 + temp page `0x200`
  written/readback exact.
- Raw hardware protocol (`jtag_ocd_protocol_e2e_20261226.py` rerun): exact
  same `Q2_9_HARDWARE_PROTOCOL_PASS` output, log SHA-256 `b0daa491…`; all
  register/PC/flash/step/SRAM/EEPROM/continue/halt/leave checks passed.
- GDB RSP (`jtag_ocd_set_safe.py` log `9467ef93…`; server log
  `jtag_ocd_gdbstub_server_revaware_20261227.log` SHA-256 `2c672205…`;
  RSP log `jtag_ocd_rsp_revaware_20261227.log` SHA-256 `d4fd94ca…`):
  `Q2_9_GDB_RSP_PASS`, PC `0→1→0`, `m0,4=0000fecf`, Ctrl-C `S02`, `D OK`;
  self-test log SHA-256 `40a4a5fb…`.
- Restore/final verify (`jtag_verify_final_revaware.py` SHA-256
  `e5bf847d…`, log `jtag_final_verify_revaware_20261227.log` SHA-256
  `b96222a6…`): `hfuse 0x97`, `fuses=bf97ff`, `lock=ff`,
  `signature=1e9602`, full flash/EEPROM equal exact (SHA-256 `421b7ebf…`/
  `0b0921c6…`), target clock `C1=0000`. Host gate re-run green
  (`host_gate_revaware_final_20261227.log` SHA-256 `22ae2cf0…`): C++ 363
  bare / 359 shield / 3 VCC / 1 custom-1M, Python 31, tools 63, all four
  size/symbol gates PASS.

### 2026-12-27 parallel-wiring recheck (ISP D50–D53 wired alongside classic JTAG)

After the owner added ISP D50/D51/D52/D53 in parallel with the existing classic
JTAG wiring (D4–D7 + 10 kΩ TDO→target VDD pull-up), the 96,316 B generic
revision-aware `bare_mega2560_stock` build / stock 16U2 COM7 115200 / target
clock `C1=0000` was rechecked:

- Read-only (`jtag_readonly.py`, log
  `jtag_parallel_readonly_20261227.log` SHA-256 `47b473b6…`, and post-ISP
  `jtag_parallel_readonly_after_isp_20261227.log` SHA-256 `ab0c9581…`):
  IDCODE `0x5960203F`, `GET_DEVICE` ATmega64 kind 4 index 41, signature
  `1E 96 02`, fuses `BF/97/FF`, lock `FF`, full 65,536 B flash readback exact
  (`421b7ebf…`), full 2,048 B EEPROM readback exact (`0b0921c6…`), BS IDCODE
  `0x5960203F` match, 205-bit SAMPLE captured
  `004002200000000000000880d180000000244902350044000101` (live pin-state
  capture; differs from the earlier 2026-12-26 read-only capture — IDCODE match
  is the criterion), `BS_LEAVE`/`LEAVE_PROGMODE` status 0.
- Full write/verify (`jtag_write.py`, log
  `jtag_parallel_write_20261227.log` SHA-256 `a7f2c839…`): chip erase +
  full 65,536 B flash write 256 pages (49.29 s) + readback exact, full
  2,048 B EEPROM write (21.08 s) + readback exact, signature/fuses/lock
  unchanged, `JTAG_WRITE_VALIDATION_PASS`. ISP full-cycle/fuse/lock tests did
  not disturb parallel JTAG.
- Follow-up (2026-12-27/28): Q2.9 OCD/GDB stub was then rerun **with ISP
  wires present** on both profiles: stock P2 (`final_stock_jtag_ocd_prep_20261227.log`
  `1512b3cd…`, protocol `b0daa491…`, GDB RSP `8d879221…`) and custom P1/COM13
  1 Mbaud (`final_custom_jtag_ocd_protocol_20261227.log` `876ae75f…`, GDB RSP
  `1bbfcd95…`; PC 1→0→1, Ctrl-C S02, D OK). Full write/verify and lock tests
  were also rerun after adding ISP wires on both profiles; see the final
  revalidation summary below.

### 2026-12-27/28 final full combined-wiring revalidation (stock P2 + custom P1)

- **Stock P2/COM7 115200:** read-only/BS (`final_stock_jtag_readonly_20261227.log`
  `fd379b22…`), chip erase + full 64 KiB flash + 2 KiB EEPROM write/verify/readback
  (`final_stock_jtag_write_20261227.log` `731e214a…`), Q2.9 OCD/GDB after
  parallel ISP wiring (`8d879221…`, `Q2_9_GDB_RSP_PASS`), Q2.5-JTAG locks
  `0xEF`/`0xFE` (`final_stock_jtag_fuse_lock_20261227.log` `7eaa37e4…`), and
  optional lock mode 3 `0xFC` (`final_stock_jtag_lock_fc_20261227.log`
  `551e92a3…`; lock readback `fc`, locked flash read returned zeros, JTAG chip
  erase recovered `lock=ff`, flash blank, EEPROM preserved, full images restored
  exact).
- **Custom P1/COM13 1,000,000 (custom 1 Mbaud 16U2 ROM + 96,306 B
  `bare_mega2560_custom`):** read-only/BS (`final_custom_jtag_readonly_20261227.log`
  `69e53298…`), full write/verify/readback (`final_custom_jtag_write_20261227.log`
  `53825204…`), Q2.9 prep/protocol/GDB RSP after parallel ISP wiring
  (`final_custom_jtag_ocd_protocol_20261227.log` `876ae75f…`,
  `final_custom_jtag_ocd_rsp_20261227.log` `1bbfcd95…`, `Q2_9_GDB_RSP_PASS`),
  Q2.5-JTAG locks `0xEF`/`0xFE` (`final_custom_jtag_fuse_lock_20261227.log`
  `d22af153…`) and `0xFC` (`final_custom_jtag_lock_fc_20261227.log` `1bf23380…`;
  locked flash read zeros, JTAG chip erase recovered, full images restored).
- Stock 16U2 + stock Mega app were restored and readback-verified afterwards;
  final target state `signature=1E9602 fuses=BF/97/FF lock=FF`, full flash/EEPROM
  exact, `C1=0000` (`final_stock_target_state_verify_20261227.log` `44ca9097…`).

### 2026-12-28 330 Ω series-resistor revalidation PASS

Owner fitted **330 Ω series resistors** on ISP D50–D53, JTAG D4–D7 and D13
clock (TDO 10 kΩ pull-up target-side before D7 series). Stock P2 COM7
115200 / 96,316 B generic build was re-tested on the 64A:

- Read-only/BS (`resistor330_jtag_readonly_20261228.log` SHA-256
  `d7a6f17e…`): IDCODE `0x5960203F`, signature `1E 96 02`, fuses `BF/97/FF`,
  lock `FF`, full flash 65,536 B + EEPROM 2,048 B exact, BS IDCODE
  `0x5960203F` + 205-bit SAMPLE + `BS_LEAVE`/`LEAVE_PROGMODE` status 0.
- Full write/verify (`resistor330_jtag_write_20261228.log` SHA-256
  `ad761513…`): chip erase + full 64 KiB flash write 256 pages (49.28 s) +
  readback exact, full 2 KiB EEPROM write (21.07 s) + readback exact,
  signature/fuses/lock unchanged, `JTAG_WRITE_VALIDATION_PASS`; final state
  full images exact, `C1=0000`.
- ISP side of the same fitted-resistor wiring (`resistor330_isp_readonly_verify_20261228.log`
  `24abaf02…`, `resistor330_isp_full_cycle_20261228.log` `c508c21a…`)
  passed read-only verify + full erase/write/verify cycle; see
  `atmega64a_isp_validation.md`. Locks/OCD/Q2.6 not repeated solely for the
  resistor change; prior full validation remains the protocol evidence.

## Q2.5-JTAG — fuse and lock tests PASS (combined ISP+JTAG wiring)

- Fuse write/read/restore is covered by Q2.9 `0x97→0x17→0x97` with readbacks
  `BF/17/FF` then `BF/97/FF`, lock `FF`.
- **Lock `0xEF` PASS:** write/readback `lock=ef`, fuses `bf97ff`, signature
  `1e9602`; full flash and EEPROM readback exact while locked; JTAG chip erase
  OK → `lock=ff`, flash blank all-`FF` (65,536 B), EEPROM preserved exact with
  EESAVE programmed; full flash+EEPROM test images rewritten and verified
  exact.
- **Lock `0xFE` PASS:** write/readback `lock=fe`, fuses `bf97ff`; full flash
  readback exact while locked, EEPROM exact; JTAG chip erase OK → `lock=ff`,
  flash blank all-`FF`, EEPROM preserved; full test images rewritten/verified
  exact; final `signature=1e9602 fuses=bf97ff lock=ff`.
- **Lock `0xFC` (optional mode 3) PASS on both profiles (2026-12-27/28):**
  stock P2 and custom P1 write/readback `lock=fc`, fuses `bf97ff`, signature
  `1e9602`; locked flash read returned zeros (verification disabled), JTAG chip
  erase recovered `lock=ff`, flash blank all-`FF`, EEPROM preserved exact; full
  test images rewritten/verified exact. Logs `final_stock_jtag_lock_fc_20261227.log`
  SHA-256 `551e92a3…`, `final_custom_jtag_lock_fc_20261227.log`
  SHA-256 `1bf23380…`.
- Final state: `signature=1E 96 02`, `fuses=BF/97/FF`, `lock=FF`, flash/EEPROM
  exact, `C1=0000` (target clock held off), JTAG released, stock 16U2/Mega app
  restored.

## Logs

Bench scripts and logs are in the session temp directory (not committed):

- `C:\Users\jschl\AppData\Local\Temp\opencode\m64a_e2e\jtag_readonly_tdo_pullup_20261226.log`
- `C:\Users\jschl\AppData\Local\Temp\opencode\m64a_e2e\jtag_write_tdo_pullup_20261226.log`
- `C:\Users\jschl\AppData\Local\Temp\opencode\m64a_e2e\jtag_parallel_readonly_20261227.log` SHA-256 `47b473b63813c27c2b7d22019e4ffae76d71206284dee9f53f9ce244bc0fb128`
- `C:\Users\jschl\AppData\Local\Temp\opencode\m64a_e2e\jtag_parallel_readonly_after_isp_20261227.log` SHA-256 `ab0c9581c4e38f9d7862c5cda642625662d76a302a2c2fb34d5608144f508900`
- `C:\Users\jschl\AppData\Local\Temp\opencode\m64a_e2e\jtag_parallel_write_20261227.log` SHA-256 `a7f2c839f1e5e9d789e82f209858cbe68c3a809a36fb9b747d5424cc353e054d`
- Final combined-wiring revalidation logs: `final_stock_jtag_readonly_20261227.log` `fd379b22…`; `final_stock_jtag_write_20261227.log` `731e214a…`; `final_stock_jtag_ocd_protocol_20261227.log` `b0daa491…`; `final_stock_jtag_ocd_rsp_20261227.log` `8d879221…`; `final_stock_jtag_fuse_lock_20261227.log` `7eaa37e4…`; `final_stock_jtag_lock_fc_20261227.log` `551e92a3…`; `final_custom_jtag_readonly_20261227.log` `69e53298…`; `final_custom_jtag_write_20261227.log` `53825204…`; `final_custom_jtag_ocd_protocol_20261227.log` `876ae75f…`; `final_custom_jtag_ocd_rsp_20261227.log` `1bbfcd95…`; `final_custom_jtag_fuse_lock_20261227.log` `d22af153…`; `final_custom_jtag_lock_fc_20261227.log` `1bf23380…`; `final_stock_target_state_verify_20261227.log` `44ca9097…`.
- `jtag_ocd_step1.py` SHA-256 `d02b616e7043c46d4792db2648d66bc95381adbf934f6826f2f0c525c7ed71db`;
  log `jtag_ocd_step1_fuse_20261226.log` SHA-256 `71bea1c849fb51a535ac2ab4713e0022798de74653a799e7f3fa61ba75c21385`
- `jtag_ocd_protocol_e2e_20261226.py` SHA-256 `9ee39691dc5f1632612043d08961c725b228baac8970bf15bdbb5792b5c302e0`;
  log `jtag_ocd_protocol_e2e_20261226.log` SHA-256 `b0daa491011aaf8846115b778f518ad3bf29f00861ccf8cfb94f378db7a2850b`
- `jtag_ocd_selftest_20261226.log` SHA-256 `40a4a5fb2bf15ac4e58e37f29fb9dba87522add8addd768d6aac94a33a768707`
- `jtag_ocd_set_safe.py` SHA-256 `6a3c130fce3f5a973beb1d155b879dd30186cab2b41c51e6e094a21dd338ea2a`;
  log `jtag_ocd_set_safe_20261226.log` SHA-256 `9467ef93ccf9e86914115222bec8345d8894670c4d15e694cbd6245493547137`
- GDB stub server log `jtag_ocd_gdbstub_server_20261226.log` SHA-256 `fac132fd2d5b62a1501cd7fa54188ce4af88710b4c6b7d22cca2f73808130335`;
  RSP client `jtag_ocd_rsp_test.py` SHA-256 `ee2860606011a4ab561f415f676e8fca11e203204777a59f00e6015f4157f485`;
  RSP log `jtag_ocd_rsp_20261226.log` SHA-256 `1b4fc5e7dd447d3a0b0d36f0f1531147e694559c1c2c1bf1bf45ae152948692e`
- `jtag_fuse_lock_tests_20261226.py` SHA-256 `41812a243781262bfdb2acaf20c89b03e43e161d1863877374a74a5e6d8f8ce5`;
  Q2.9 restore + Q2.5 `0xEF` log `jtag_fuse_lock_tests_20261226.log` SHA-256 `10655db2d9564ef16db829913ad284de229a823369d9ea4c5fffe4b2721c673d`
  (this long run timed out during `0xFE` locked readback after the lock write);
  `jtag_fe_resume.py` SHA-256 `1a7c3acb6007f7a4e49655769b80f5af64097f44eba5d21360b4e392de998242`;
  completion log `jtag_fe_resume_20261226.log` SHA-256 `88e76db0cd4bae976dfd8ad5091d724d4df56fcc850c0216687c20e902889833`
- Deterministic test images: `test_flash.bin` SHA-256 `421b7ebf5e693d0e103be8c22bfd8accb095b963fa961362329ca01581684214`;
  `test_eeprom.bin` SHA-256 `0b0921c6312137eb7f7f195930fac7de4e648f368ce6ddd22b09590078d3d748`

## Not yet validated / limitations

- Only one ATmega64A spare and one bare Mega 2560 board were used.
- XMEGA JTAG, multi-device scan chains, other classic AVR JTAG parts and the
  shield frontend are not covered by this validation.
- Lock mode 3 (`0xFC`) was tested after all: both stock P2 and custom P1
  profiles recovered cleanly via JTAG chip erase and full images/state restored.
- Original full validation ran with direct wires/no series resistors; the
  fitted 330 Ω series-resistor re-smoke (read-only/BS + full write/verify)
  passed 2026-12-28.
- The ATmega64A test flash/EEPROM contain deterministic test images; fuses
  remain restored to `BF/97/FF`, lock `0xFF`, and CPU clock output is left off
  (`C1=0000`) to keep the random test image from executing / setting
  `MCUCSR.JTD`.
