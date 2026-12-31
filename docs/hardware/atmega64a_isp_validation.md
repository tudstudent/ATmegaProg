# ATmega64A ISP bench validation (bare Mega 2560, stock + custom 16U2, 2026-12-25/28)

**Status: PASS** for the ATmega64A ISP path on the bare Mega 2560 with **both**
16U2 profiles:

- **Stock 16U2** (`bare_mega2560_stock`, COM7, 115200): full read-only +
  erase + 64 KiB flash / 2 KiB EEPROM write/verify/readback, repeated
  **3/3 back-to-back cycles** with the final firmware; **fully revalidated
  again 2026-12-27/28 with ISP wired in parallel with classic JTAG**,
  including full erase/flash/EEPROM cycle, Q2.5-ISP fuse/lock `0xEF`/`0xFE`
  **and optional mode 3 `0xFC`**, and Q2.6 PR-vs-baseline `-c stk600`
  read-only + full flash/EEPROM verify.
- **Custom fixed-1 Mbaud 16U2** (`bare_mega2560_custom`, COM13, 1,000,000):
  1 Mbaud `serial_smoke.py` 8/8 PASS and full erase + 64 KiB flash / 2 KiB
  EEPROM write/verify/readback **3/3 back-to-back cycles** with the final
  firmware; **fully revalidated again 2026-12-27/28 on the combined
  parallel wiring** with the same full cycle, fuse/lock `0xEF`/`0xFE`/`0xFC`
  and Q2.6 PR-vs-baseline full verify; stock 16U2 + stock Mega app restored
  afterwards.

Both profiles ran on the same spare ATmega64A at 5 V. This is real
target-level evidence, not a host-simulator result. Classic AVR JTAG
(read/write/boundary scan + OCD/GDB stub + fuse/lock, requiring a 10 kΩ TDO
pull-up to target VDD) is validated separately in
[`atmega64a_jtag_validation.md`](atmega64a_jtag_validation.md). **Wiring
requirement added 2026-12-28:** the original validation below was performed
with **direct wires and no series resistors**; final/reused ISP and JTAG
wiring must fit **220–330 Ω series resistors (330 Ω recommended)** on D50–D53
and D4–D7 (no pull-downs on ISP; D53/RESET is pull-up only; TDO 10 kΩ
pull-up target-side before its series resistor). **330 Ω resistors were
fitted by the owner on ISP D50–D53, JTAG D4–D7 and clock D13→XTAL1, and the
combined read/write re-smoke passed on 2026-12-28 (see the 330 Ω
series-resistor revalidation section below).** HVPP, TPI, UPDI, HVSP,
debugWIRE, XMEGA and multi-chain remain separately tracked (see
[`../../TARGET_TEST_PLAN.md`](../../TARGET_TEST_PLAN.md)
and [`../../PROGRAMMER_QUALIFICATION_CHECKLIST.md`](../../PROGRAMMER_QUALIFICATION_CHECKLIST.md)).

## Bench setup

- **Programmer:** bare Arduino Mega 2560 R3 (no shield).
  - Stock profile: stock 16U2 firmware restored from verified backup
    (`backups\16u2-backup-20261224-143702`, flash + EEPROM readback matched),
    Mega running `bare_mega2560_stock`, **COM7 / 115200** (fuses Mega
    `E:FD H:D8 L:FF`, m2560 signature `0x1e9801`).
  - Custom profile: sibling custom 16U2 image
    `atmega16u2-bridge\firmware\build\atmega16u2_bridge.hex` (SHA-256
    `7248f3aa…`) flashed with the stock bootloader preserved
    (`e441d3c0…`), EEPROM from the stock backup, fuses `FF/D9/F4` unchanged;
    Mega running `bare_mega2560_custom`, **COM13 / 1,000,000**. After the
    bench run the stock 16U2 image was restored and readback-verified again.
- **Target:** spare ATmega64A, external **5.00 V** target VDD (pins 21 and 52
  VCC, pin 64 AVCC), common GND (pins 22, 53, 63), 100 nF decoupling.
- **Clock:** ATmega64A `lfuse` needs an external clock on **XTAL1 pin 24**
  (initial `0xBF`: `CKSEL3:0=1111` external crystal/ceramic 3.0–8.0 MHz;
  final state `0x1B`: `CKSEL3:0=1011`, same 3.0–8.0 MHz crystal/resonator
  group, `CKOPT=0`; no crystal fitted on the socket). Mega **D13/PB7**
  (Timer1 OC1C clock output, configured once per Mega boot through
  `PARAM2_CLOCK_CONF = 0xD000`, readback `d000`) was wired to pin 24.
  OWON VDS1022 CH1 measurement (vendored driver copied to TEMP,
  ChipWhisperer venv): clean square wave, median period ~125.25 ns =
  **~7.98 MHz** at 100 MS/s, 25 MS/s and triggered; ~5.5–5.6 V p-p.
  Re-applying `PARAM2_CLOCK_CONF` while the target is powered/running
  restarts Timer1 and can disturb the target; configure it **once after a
  Mega reset** before target sessions (see "Bench lessons" below).

## ISP pin mapping correction (ATmega64A-specific)

ATmega64A datasheet DS8160 §31.9 / Table 31-13: the programming interface
does **not** use the application SPI pins PB2/PB3 for data. It uses:

| Mega bare ISP signal | ATmega64A signal | ATmega64A 64-lead pin |
|---|---|---:|
| D51 MOSI (5 V) | **PE0 / PDI** (programming data in) | **2** |
| D50 MISO (5 V) | **PE1 / PDO** (programming data out) | **3** |
| D52 SCK | PB1 / SCK | 11 |
| D53 RESET | RESET | 20 |
| D13 clock output | XTAL1 (external clock) | 24 |

Wiring MOSI/MISO to PB2/PB3 (pins 12/13) produces `initialization failed
(rc = -1)` with no `0x53` echo even when the target clock is present. Moving
the data wires to PE0/PE1 fixed ISP entry immediately.

## Read-only identity / fuse evidence

Read via `avrdude -c stk500v2 -p m64a -P COMx -b <baud> -B 500kHz/125kHz`:

| Item | Initial (before stress) | Final bench state |
|---|---|---|
| Signature | `1E 96 02` | `1E 96 02` |
| lfuse | `0xBF` (`CKSEL3:0=1111`, BOD enabled) | **`0x1B`** (`CKSEL3:0=1011` external crystal/ceramic 3–8 MHz, `SUT=01`, BOD enabled) |
| hfuse | `0x97` (`SPIEN=0`, `JTAGEN=0`, `EESAVE=0`, `CKOPT=1`, `OCDEN=1`, `BOOTRST=1`) | **`0x03`** (`SPIEN=0` ISP still enabled, `JTAGEN=0`, `EESAVE=0`, `CKOPT=0`, `OCDEN=0`, `BOOTSZ=01`, `BOOTRST=1`) |
| efuse | `0xFF` | **`0xFC`** |
| lock | `0xFC` (original locked chip) | `0xFF` (cleared by the first chip erase; not restored) |
| calibration | `a4 a3 9f a1` | `a4 a3 9f a1` |
| prodsig | 24 bytes read | same 24 bytes read (same chip) |

**Fuse restore (2026-12-26, after root-cause analysis):** the fuse bytes were
restored via the stock ISP path (`COM7`, 115200, `-B 500kHz`,
`avrdude -c stk500v2 -p m64a -U lfuse:w:0xBF:m -U hfuse:w:0x97:m
-U efuse:w:0xFF:m`; each reported `1 byte written, 1 verified`), then read
back twice over separate sessions: signature `1E 96 02`, **`lfuse=0xBF`,
`hfuse=0x97`, `efuse=0xFF`, `lock=0xFF`**, stable. The fuse write erases
(unprograms) the accidentally cleared bits per datasheet Table 31-14;
lock `0xFF` remains (original `0xFC` is still not restorable via ISP). Log:
`m64a_e2e\fuse_restore_20261226.log`.

**Root cause of the fuse change (identified 2026-12-26):** the fuse bits
were programmed by **stray ISP fuse-write instructions generated during our
hung 1 Mbaud flash-write session**, not by a host `-U fuse:w` command, not
by a worker, and not by a spontaneous bit change. Evidence:

- Session transcript/timestamps: the earlier no-op fuse writes (`BF/97/FF`,
  ~20:27 and ~20:33 local) were verified unchanged; the custom path still
  read `lfuse=0xBF`/`hfuse=0x97` at 21:25:01Z. No fuse-write command was
  issued after that. The only target-write operation before the next fuse
  read (07:47Z) was `avrdude -c stk500v2 -p m64a -P COM13 -b 1000000
  -B 500kHz -U flash:w:test_flash.bin:r -U flash:v:test_flash.bin:r` at
  21:25:20Z, which hung for the 180 s shell timeout and left the ATmega64A
  not driving MISO (`00 01 02` signature crosstalk) until a power cycle.
- Fuses can only be programmed by ISP/JTAG/HVPP commands. Reconstructing the
  exact SPI MOSI stream the Mega sends for that avrdude page write
  (256-byte `CMD_PROGRAM_FLASH_ISP` frames from `test_flash.bin`) and
  decoding it at shifted bit alignments shows that a target which loses SPI
  byte alignment interprets ordinary flash-page/read instructions as valid
  fuse-write opcodes, whose values AND with the initial fuses to exactly
  the observed final values:
  - 1-bit-shifted page stream: `AC A0 26 1B` (page 152) -> low fuse
    `0xBF & 0x1B = 0x1B`; `AC A4 0B FC` (page 47) -> extended fuse
    `0xFF & 0xFC = 0xFC` (efuse implements only bits 1:0); `AC A9 A0 23`
    (page 142) -> high fuse `0x97 & 0x23 = 0x03` if byte-2 bits 1:0 are
    ignored (they are 00 for all datasheet fuse-write opcodes; `AC A8/AB`
    share the `1010 10xx` selection).
  - 3-bit-shifted flash read/verify stream: exact `AC A8 01 43` then
    `AC A8 01 03` at word ~0x7595 -> high fuse `0x97 & 0x43 & 0x03 = 0x03`.
- Why alignment shifted: test scripts repeatedly re-applied
  `PARAM2_CLOCK_CONF=0xD000` while the target was powered (restarting
  Timer1 OC1C and glitching the D13 clock on XTAL1). A disturbed ATmega64A
  system clock while in serial-programming mode makes it miss/miscount SCK
  edges, shifting MOSI byte boundaries. The exact pages/alignment executed
  cannot be uniquely reconstructed without a logic-analyzer capture, but
  the mechanism and value arithmetic are deterministic and match all three
  final fuse bytes.
- Contributing firmware gap: with avrdude 8.3's `-c stk500v2` (which does
  not issue `CMD_SET_DEVICE_PARAMETERS`), `programMemory()` forwards
  `cmd1`/`cmd2`/`cmd3` from the STK500v2 frame without checking they are
  flash load/page-write/read opcodes, so a shifted stream can reach the
  target as fuse-write opcodes (`0xAC 0xA0/0xA8/0xA4`). This is a
  robustness gap to harden; it was not triggered by a deliberate fuse
  command.

The chip remains fully functional for ISP and still requires the external
8 MHz XTAL1 clock; `SPIEN`, `JTAGEN` and `EESAVE` remain programmed/enabled.
These are the actual final values; future fuse-write testing must not assume
`BF/97/FF`. Operational rule: never re-apply `PARAM2_CLOCK_CONF` while the
target is powered; if MISO stops being driven, power-cycle the target
before continuing, and never leave a hung flash write running.

## Full end-to-end ISP protocol evidence

Test images (deterministic, raw binary):
- flash: 65,536 B, SHA-256 `421b7ebf5e693d0e103be8c22bfd8accb095b963fa961362329ca01581684214`
- EEPROM: 2,048 B, SHA-256 `0b0921c6312137eb7f7f195930fac7de4e648f368ce6ddd22b09590078d3d748`

Each **back-to-back cycle** was: chip erase → 64 KiB flash write + verify
(twice) → raw 64 KiB flash readback compare → 2 KiB EEPROM write + verify
(twice) → raw 2 KiB EEPROM readback compare. The loop repeated 3 times per
profile, each command in a separate avrdude invocation.

| Profile | Cycles | Flash write+verify time | Flash readback | EEPROM write+verify | EEPROM readback | Result |
|---|---:|---:|---:|---:|---:|---|
| Stock 16U2 COM7, 115200, `-B 500kHz` | 3/3 | ~55.5 s | 18.6 s, 65,536 B exact | ~25.0 s | 2.9 s, 2,048 B exact | **PASS** |
| Custom 16U2 COM13, 1,000,000, `-B 500kHz` | 3/3 | ~35.5 s | 11.9 s, 65,536 B exact | ~20.4 s | 1.4 s, 2,048 B exact | **PASS** |

All cycles produced the exact flash/EEPROM SHA-256 values above. Earlier in
the stock validation, chip erase was confirmed to clear lock to `0xFF`,
empty flash (all `0xFF`), and preserve EEPROM (EESAVE programmed); same-value
fuse no-op writes (`BF/97/FF`, current at that time) verified unchanged;
`-B 125kHz` software-SPI read of signature/fuses/lock + full EEPROM passed.
The custom profile was additionally checked with 1 Mbaud
`tools\serial_smoke.py --port COM13 --baud 1000000` (8/8 PASS). The custom
full cycles ran on the `-B 500kHz` hardware-SPI path; a `-B 125kHz`
software-SPI enter on the custom path failed initialization and was not part
of the custom PASS claim.

## 2026-12-27 parallel ISP + JTAG combined-wiring validation

The ATmega64A was revalidated with **ISP (D50/D51/D52/D53) wired in parallel with the existing classic JTAG (D4–D7 + 10 kΩ TDO→target VDD)**, on the final 96,316 B generic revision-aware `bare_mega2560_stock` build, stock 16U2 COM7 115200, external 8 MHz clock `C1=0xD000` when ISP ran and `C1=0x0000` between sessions.

- **ISP read-only smoke:** `signature=1E9602`, `lfuse=0xBF`, `hfuse=0x97`, `efuse=0xFF`, `lock=0xFF` (log `isp_parallel_readonly_20261227.log` SHA-256 `9d8b0ca5…`).
- **Full ISP cycle (`isp_full_validation_20261227.py` SHA-256 `c315989c…`, log `isp_full_validation_20261227.log` SHA-256 `a7e4e1ec…`):** chip erase OK; full flash blank all-`FF`; full 64 KiB flash + 2 KiB EEPROM write/verify/readback exact (`421b7ebf…` / `0b0921c6…`); signature/fuses/lock unchanged.
- **Q2.5-ISP fuse/lock PASS:** same-value lfuse/efuse writes verified; `hfuse 0x97→0x17→0x97` readback `BF/17/FF` then `BF/97/FF`; lock `0xEF` write/readback, full flash/EEPROM readback exact while locked, ISP chip erase → lock `0xFF`, flash blank all-`FF`, EEPROM preserved exact, full images rewritten/verified; lock `0xFE` same flow PASS; final `signature=1E9602 fuses=BF/97/FF lock=FF`, full test images exact.
- **Q0.3 verified AVRDUDE builds:** baseline `cd9a696b` `C:\Users\jschl\AppData\Local\Temp\opencode\avrdude-baseline-build\src\avrdude.exe` (18,181,211 B, SHA-256 `ce0b6ca5…`); PR #2260 `2ba63556` `C:\Users\jschl\AppData\Local\Temp\opencode\avrdude-pr-build\src\avrdude.exe` (18,179,163 B, SHA-256 `f4b7d759…`); both fresh temp-worktree builds; `stk600jtag` is XMEGA-only and rejects `-p m64a` in both; `stk600` + `m64a` accepted.
- **Q2.6 PR/baseline classic ISP read-only PASS:** PR `-c stk600 -p m64a -P COM7 -b 115200` read-only exit 0, signature `1E 96 02`, fuses `BF/97/FF`, lock `FF` (`isp_q2_6_pr_stk600_readonly_20261227.log` SHA-256 `bfb76d0d…`; reports STK600 model, HW 2, FW 2.10, Vtarget 5.0 V, SCK 0.2 µs); baseline exit 0 with same signature/fuses/lock using legacy STK500/ISP dialect display (`isp_q2_6_baseline_stk600_readonly_20261227.log` SHA-256 `196bfff4…`).
- **Parallel classic JTAG recheck PASS:** read-only IDCODE `0x5960203F`, full flash/EEPROM exact, boundary-scan IDCODE + 205-bit SAMPLE (`jtag_parallel_readonly_20261227.log` SHA-256 `47b473b6…` and post-ISP `jtag_parallel_readonly_after_isp_20261227.log` SHA-256 `ab0c9581…`); full classic JTAG chip erase + 64 KiB flash + 2 KiB EEPROM write/verify/readback exact (`jtag_parallel_write_20261227.log` SHA-256 `a7f2c839…`, `JTAG_WRITE_VALIDATION_PASS`). Final target state restored with full test images, fuses `BF/97/FF`, lock `FF`, signature `1E9602`, target clock held off `C1=0000`.

## 2026-12-27/28 final full combined-wiring revalidation (P2 stock + P1 custom, all locks)

After the user requested no-stone-left-unturned validation before removing all
ISP/JTAG wires, the complete mandatory + optional lock set was rerun on the
combined parallel wiring (D50–D53 ISP + D4–D7 classic JTAG + 10 kΩ TDO→target
VDD pull-up on the same spare ATmega64A) for **both** 16U2 profiles, on the
final 96,316 B generic revision-aware builds.

**P2 stock 16U2 / COM7 / 115200 / target clock `C1=0xD000` during ISP, `0x0000` between sessions:**
- Full ISP script (`final_stock_isp_full_20261227.log` SHA-256 `5dc188e3…`):
  initial `sig=1e9602 lfuse=bf hfuse=97 efuse=ff lock=ff`; chip erase → blank
  all-`FF`; 64 KiB flash + 2 KiB EEPROM write/verify/readback exact
  (`421b7ebf…`/`0b0921c6…`); same-value `lfuse`/`efuse` writes; `hfuse
  0x97→0x17→0x97` readback `BF/17/FF` then `BF/97/FF`; lock `0xEF` and `0xFE`
  write/readback/full image verify/chip erase→`0xFF`/flash blank/EEPROM
  preserved/full images restored exact; `ISP_FULL_VALIDATION_PASS`.
- Optional lock mode 3 (`0xFC`) via ISP (`final_stock_isp_lock_fc_20261227.log`
  SHA-256 `b1ed5541…`, script `lock_fc_isp_20261227.py`): write exit 0,
  readback `lock=fc`, fuses `bf97ff`, signature `1e9602`; read attempts exited
  0 but returned non-image/disable-mode data (not trusted); ISP chip erase
  exit 0 recovered `lock=ff`, flash 65,536 B blank all-`FF`, EEPROM exact
  preserved; full test images rewritten/verified exact; `ISP_LOCK_FC_PASS`.
- Q2.6 PR (`final_stock_q2_6_pr_stk600_20261227.log` SHA-256 `64edf59b…`)
  and baseline (`final_stock_q2_6_baseline_stk600_20261227.log` SHA-256
  `5fafa804…`) `-c stk600 -p m64a -P COM7 -b 115200` both exit 0 with
  `signature=1E9602`, fuses `BF/97/FF`, lock `FF`, and full
  `flash:v` 65,536 B + `eeprom:v` 2,048 B verified exact.
- Classic JTAG on the same combined wiring: read-only/BS
  (`final_stock_jtag_readonly_20261227.log` `fd379b22…`), full chip erase +
  write/verify/readback (`final_stock_jtag_write_20261227.log` `731e214a…`),
  Q2.9 prep/protocol/GDB RSP **after ISP wires were present** (logs SHA-256
  `1512b3cd…`/`b0daa491…`/`8d879221…`; PC sequence 0→1→0, Ctrl-C S02, D OK),
  Q2.5-JTAG locks `0xEF`/`0xFE` (`final_stock_jtag_fuse_lock_20261227.log`
  `7eaa37e4…`), and optional mode 3 `0xFC` via JTAG
  (`final_stock_jtag_lock_fc_20261227.log` `551e92a3…`): lock readback `fc`,
  locked flash read returned `0000000000000000` (verification disabled),
  JTAG chip erase recovered `lock=ff`, flash blank, EEPROM preserved, full
  images rewritten/verified exact.
- Target final state verified with stock profile (`final_stock_target_state_verify_20261227.log`
  `44ca9097…`): `signature=1E9602`, fuses `BF/97/FF`, lock `FF`, full 64 KiB
  flash + 2 KiB EEPROM verified exact, target clock left off `C1=0000`.

**P1 custom fixed-1 Mbaud 16U2 / COM13 / 1,000,000 / Mega `bare_mega2560_custom` 96,306 B:**
- 16U2 custom image flashed via JTAGICE mkII:
  `custom_combined_16u2.hex` (contains sibling
  `atmega16u2_bridge.hex` SHA-256 `1c0b1690…` at 0x0000 + verified backup
  bootloader at 0x3000; full 16 KiB image verified) + backup EEPROM
  (`final_custom_16u2_flash_20261227.log` `c2263596…`); after user power
  cycle, COM13 enumerated (no serial; VID/PID `2341:0042`) and
  `bare_mega2560_custom` uploaded/verified via bootloader pass-through
  (`final_custom_mega_upload_com13_20261227.log` `28f6b223…`), serial smoke
  8/8 PASS (`final_custom_serial_smoke_20261227.log` `75139bdb…`).
- Full ISP profile script (`final_isp_profile_20261227.py` SHA-256
  `345ef646…`, log `final_custom_isp_full_20261227.log` SHA-256 `e99308f3…`):
  full erase/blank/64 KiB flash + 2 KiB EEPROM write/verify/readback exact,
  fuse no-ops + `hfuse 0x97→0x17→0x97`, locks `0xEF`/`0xFE`/`0xFC`
  write/readback (FC readback `lock=fc`) / chip erase→`0xFF` / flash blank /
  EEPROM preserved / full images restored exact / final
  `sig=1e9602 fuses=bf97ff lock=ff`; `CUSTOM_ISP_FULL_VALIDATION_PASS`.
- Q2.6 PR (`final_custom_q2_6_pr_stk600_20261227.log` `c1d49324…`) and
  baseline (`final_custom_q2_6_baseline_stk600_20261227.log` `1b4cdc65…`)
  `-c stk600 -p m64a -P COM13 -b 1000000` both exit 0 with full flash/eeprom
  verify exact.
- Classic JTAG on combined wiring, custom profile: read-only/BS
  (`final_custom_jtag_readonly_20261227.log` `69e53298…`), full chip erase +
  write/verify/readback (`final_custom_jtag_write_20261227.log` `53825204…`),
  Q2.9 prep/protocol/GDB RSP (`final_custom_jtag_ocd_prep_20261227.log`
  `1512b3cd…`, `final_custom_jtag_ocd_protocol_20261227.log` `876ae75f…`,
  `final_custom_jtag_ocd_rsp_20261227.log` `1bbfcd95…`; PC 1→0→1, Ctrl-C
  S02, D OK; `Q2_9_GDB_RSP_PASS`), Q2.5-JTAG locks `0xEF`/`0xFE`
  (`final_custom_jtag_fuse_lock_20261227.log` `d22af153…`) and `0xFC`
  (`final_custom_jtag_lock_fc_20261227.log` `1bf23380…`; locked flash read
  zeros, chip erase recovered, images restored exact).
- Cleanup: stock 16U2 backup restored via JTAGICE mkII
  (`final_stock_16u2_restore_20261227.log` `769e7a9f…`) and readback verified
  byte-for-byte against the backup: flash 16,384 B (padded image SHA-256
  `54683e4a…`; bootloader region 0x3000–0x3FFF equal), EEPROM 512 B SHA-256
  `9f56cda7…`, fuses `FF/D9/F4`, lock `FF` (readback log `086a0f90…`); stock
  `bare_mega2560_stock` 96,316 B uploaded/verified (`final_stock_mega_upload_20261227.log`
  `12d1abfe…`), serial smoke 8/8 PASS (`3b5f71da…`), final target state
  exact (`44ca9097…`). Note: when flashing/reading 16U2 via JTAGICE mkII its
  ISP pin 2 (`Vtarget` ~5.1 V) back-feeds the 16U2 VCC, so power-cycling the
  Mega requires disconnecting JTAGICE pin 2 (or JTAGICE) first; otherwise
  the 16U2 stays in DFU `03EB:2FEF` and no COM port appears.

## 2026-12-28 330 Ω series-resistor revalidation PASS

The owner fitted **330 Ω series resistors** on all ISP lines D50–D53, all
classic JTAG lines D4–D7, and the D13→XTAL1 clock line (TDO 10 kΩ pull-up
remained on the target side before its D7 series resistor). Stock 16U2 P2
COM7 115200 / 96,316 B `bare_mega2560_stock` was re-tested on the 64A:

- **ISP read-only + full image verify** (`resistor330_isp_readonly_verify_20261228.log`
  SHA-256 `24abaf02…`): signature `1E9602`, fuses `BF/97/FF`, lock `FF`;
  65,536 B flash + 2,048 B EEPROM verified exact; exit 0.
- **ISP full cycle** (`resistor330_isp_full_cycle.py` SHA-256 `96dafd42…`,
  log `resistor330_isp_full_cycle_20261228.log` SHA-256 `c508c21a…`):
  chip erase → blank flash all-`FF` → full 64 KiB flash + 2 KiB EEPROM
  write/verify/readback exact (`421b7ebf…`/`0b0921c6…`); EEPROM preserved;
  final `sig=1e9602 fuses=bf97ff lock=ff`; `RESISTOR330_ISP_FULL_CYCLE_PASS`.
- **Classic JTAG read-only/BS** (`resistor330_jtag_readonly_20261228.log`
  SHA-256 `d7a6f17e…`): IDCODE `0x5960203F`, signature `1E 96 02`, fuses
  `BF/97/FF`, lock `FF`, full 64 KiB flash + 2 KiB EEPROM exact; BS IDCODE
  `0x5960203F` + 205-bit SAMPLE + `BS_LEAVE` PASS.
- **Classic JTAG full write/verify** (`resistor330_jtag_write_20261228.log`
  SHA-256 `ad761513…`): chip erase + 64 KiB flash write/verify/readback
  exact (49.28 s write) + 2 KiB EEPROM write/verify/readback exact (21.07 s);
  signature/fuses/lock unchanged; `LEAVE_PROGMODE` status 0;
  `JTAG_WRITE_VALIDATION_PASS`. Final state `fuses=BF/97/FF`, lock `FF`,
  full test images exact, target clock `C1=0000`.

The resistor change affects only target-side signal lines (covered by both
ISP and JTAG full read/write cycles above); prior 2026-12-27/28 lock/OCD/Q2.6
full validation remains the protocol evidence (not repeated solely for this
series-resistor re-smoke).

## Firmware defects found and fixed during this validation

1. **EEPROM non-paged per-byte termination** (`src/protocol/cmd_isp.cpp`,
   commit `7c46f58`). avrdude uses non-paged EEPROM byte mode (`mode=0x84`,
   value polling, bit0=0) with 8 data bytes per `CMD_PROGRAM_EEPROM_ISP`.
   Each `cmd1` byte write starts a complete ATmega64A EEPROM cycle; the
   firmware sent all 8 bytes back-to-back and polled only once at the end,
   so bytes written while EEPE was busy were ignored (only byte 0 of each
   chunk programmed). Non-paged EEPROM writes now apply the AVR068
   termination (timed delay / value polling / data==poll-value delay
   fallback / RDY-BSY) after **each byte** at that byte's address; paged
   EEPROM/flash and flash word writes are unchanged. Regression tests:
   `isp_program_eeprom_nonpaged_terminates_each_byte` in
   `test/host/test_isp_program_read.cpp`.

2. **1 Mbaud custom-profile RX overflow on large frames**
   (`src/app/app.cpp`, `src/app/app_shield.cpp`, `platformio.ini`,
   `tools/check_size.py`). `appPoll()`/`appShieldPoll()` processed only one
   UART byte per loop; at 1 Mbaud a 266-byte `PROGRAM_FLASH_ISP` page frame
   overflowed the default 64-byte Arduino RX ring (bytes arrive every
   ~10 µs while the parser is slower). Observed as page-program timeouts,
   corrupted/address-byte readbacks and stalled writes; the stock 115200
   profile was unaffected. Fix: drain all pending UART bytes per poll
   (`while (halSerialAvailable()) stk500v2Process(...)`) and build the
   custom envs with `-DSERIAL_RX_BUFFER_SIZE=256` (stock envs keep the 64 B
   ring). RAM cost is +192 B on custom only; `tools/check_size.py` custom
   RAM baselines updated to 2,637 B (shield_custom) / 1,372 B
   (bare_mega2560_custom). After the fix the custom profile passed 3/3 full
   cycles.

## Bench lessons / operational notes

- Configure `PARAM2_CLOCK_CONF=0xD000` once after each Mega firmware boot;
  do not re-apply it while the target is powered (restarts Timer1 OC1C and
  can glitch the target clock). If the target stops driving PDO/MISO
  (signature reads `00 01 02`, flash reads address bytes), power-cycle the
  target supply.
- On the custom 16U2, leave ~1 s between separate host avrdude sessions;
  rapid same-port reopen failures (`00 01 02` false entry due to MISO
  crosstalk) were avoided with the settle delay.
- Custom 16U2 reflash via JTAGICE mkII (`jtag2isp`) requires a USB cable
  unplug/replug (or board power cycle) after ISP reset to leave the 16U2
  DFU bootloader (`03EB:2FEF`) and enumerate `2341:0042`.
- **JTAGICE mkII Vtarget back-feed:** its 16U2 ICSP pin 2 supplies ~5.1 V,
  so unplugging only the Mega USB cable while JTAGICE pin 2 is connected
  leaves the 16U2 powered in DFU (`03EB:2FEF`). Disconnect JTAGICE pin 2
  (or the whole JTAGICE) before the Mega power cycle.

## Not yet validated / limitations

- TPI, UPDI, HVSP, debugWIRE and multi-device JTAG chains remain unvalidated
  on real hardware; no shield hardware was tested; only one Mega 2560 board
  and ATmega64A spares were used. Classic AVR JTAG programming/boundary scan
  and classic JTAG OCD/GDB stub (rev2 hardware, generic rev1/2/3/4 host-fake
  coverage) are validated separately in
  [`atmega64a_jtag_validation.md`](atmega64a_jtag_validation.md); ATmega64A
  HVPP Q2.3/Q2.4/Q2.5-HVPP/Q2.10 full validation PASSED 2026-12-30/31 in
  [`atmega64a_hvpp_validation.md`](atmega64a_hvpp_validation.md); XMEGA JTAG
  PASSED on XM64 ATxmega128A3U ([`xm64_wiring.md`](xm64_wiring.md)).
- XMEGA/Barion XM64 ATmegaProg PDI is **blocked pending a BSS138/2N7002
  PDI_DATA shifter**: direct JTAGICE mkII PDI works (`Vtarget 3.3 V`,
  signature `1E 97 42`), while an ATmegaProg run with a TXS0108E on PDI_DATA
  failed (`RSP_FAILED`/timeout) even at 3.3 V/3.3 V and after OE/channel
  checks. See [`xm64_wiring.md`](xm64_wiring.md).
- AVRDUDE PR #2260 XMEGA with/without-PR comparison example still requires the
  XM64 PDI shifter above; no PR merge/push was performed.
- Final target state: deterministic flash + EEPROM test images programmed and
  full-verified, lock `0xFF`; fuses `BF/97/FF` readback-verified (previously
  `1B/03/FC` from the hung-write stray fuse opcodes); Mega restored to stock
  16U2 (backup readback byte-identical) + `bare_mega2560_stock` (96,316 B
  generic revision-aware build, COM7, 115200, serial smoke 8/8); target clock
  held off `C1=0000` after combined-wiring validation. Both P2 stock and P1
  custom 1 Mbaud profiles are now full-validated including lock mode `0xFC`;
  the fitted **330 Ω series-resistor** wiring passed combined ISP + JTAG
  read/write revalidation on 2026-12-28.
