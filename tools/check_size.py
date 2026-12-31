#!/usr/bin/env python3
"""Firmware size + symbol regression gate for the four PlatformIO environments.

Checks the existing build artifacts (.pio/build/<env>/firmware.elf) unless
--build is given, in which case
`pio run -e shield_stock -e shield_custom -e bare_mega2560_stock -e bare_mega2560_custom`
is executed first. Offline, standard library only.

Budgets are relative to the accepted refactor baseline `b12558f` with
documented per-branch baseline updates (never silent; see BASELINE_HISTORY):
    shield_stock           109,264 B flash / 2,445 B RAM
    shield_custom          109,268 B flash / 2,445 B RAM
    bare_mega2560_stock     89,624 B flash / 1,180 B RAM
    bare_mega2560_custom    89,628 B flash / 1,180 B RAM
(see BASELINE_HISTORY). The *_stock envs are the stock-16U2 115200 profile;
the *_custom envs differ only in ATMEGAPROG_BAUDRATE=1000000UL (custom
1 Mbaud full-duplex 16U2 bridge).
with a +5% tolerance over baseline (override with --tolerance) and the hard
Mega2560 limits (253,952 B flash / 8,192 B RAM). Also asserts that the bare
ELF stays free of UI/U8g2/Wire/signature-table/Timer2 symbols while the
shield ELF keeps its U8g2 UI, signature table and Timer2 ISR. The bare
frontend now enables all protocol engines (ISP/HVPP/HVSP/TPI/PDI/UPDI/XPROG),
so only truly absent UI/menu symbols remain forbidden there; bare clock-out
uses the Timer1 OC1C hardware path and CMD_OSCCAL uses Timer4 (no Timer2).

Exit codes: 0 = pass, 1 = budget/symbol violation, 2 = build/tool error.
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
TOLERANCE_DEFAULT = 0.05

# Baseline history (flash / RAM):
#   b12558f (refactor):             shield 32158 / 1825, bare 10338 / 570
#   fix/stk500v2-frame-parser:      within +5% (shield 32296 / 1825, bare 10498 / 570)
#   fix/general-params-and-compat:  bare RAM baseline 570 -> 607 (+37 B legitimate
#     Session growth: controlStack[32], controlStackLoaded, xprogMode,
#     statusLedMask, PARAM_DISCHARGEDELAY_VAL, uint16 PARAM_SCK_DURATION_VAL).
#     The old +5% limit was 598 B, so the 607 B Session cannot pass without this
#     explicit, documented baseline update. Flash baselines unchanged (still
#     within +5%: shield 32556 <= 33765, bare 10672 <= 10854). Shield RAM stays
#     at 1825 baseline (current 1863 <= 1916 limit).
#   fix/hvpp-command-correctness:   bare flash baseline 10338 -> 11216 (+544 B over
#     the previous branch's 10672 B for HVPP body validation, exact poll-timeout
#     helper, flash/EEPROM sequencing, fuse/lock checks and shared response
#     helpers). Old +5% limit was 10854 B, so 11216 B needs this explicit
#     baseline update (new limit int(11216*1.05) = 11776 B). Shield unchanged:
#     flash 32968 <= 33765 and RAM 1863 <= 1916 still pass on the old baselines;
#     bare RAM 607 unchanged.
#   feature/isp-limp-mode-and-sck:  shield flash baseline 32158 -> 34062 (+544 B over
#     the previous branch's 33518 B for PARAM_SCK_DURATION mapping/HAL clock arg,
#     software-SPI limp-mode helper/state and bounded ENTER retries). Old +5%
#     limit was 33765 B, so 34062 B needs this explicit baseline update (new
#     limit int(34062*1.05) = 35765 B). Shield RAM 1864 <= 1916, bare flash
#     9350 <= 11776 and bare RAM 600 <= 637 still pass on the old baselines.
#   feature/xprog-tpi:              shield flash baseline 34062 -> 37470 (+3408 B over
#     the previous branch's 34062 B for the shared XPROG wrapper (0x50/0x51,
#     SET_PARAM), bit-banged TPI engine (enter/leave, erase, word write/read,
#     bounded NVM polling), XPROG adapter package profile and six TPI tinyAVR
#     signature entries). Old +5% limit was 35765 B, so 37470 B needs this
#     explicit baseline update (new limit int(37470*1.05) = 39343 B). Shield
#     RAM 1880 <= 1916, bare flash 9356 <= 11776 and bare RAM 608 <= 637 still
#     pass on the old baselines.
#   fix/hvsp-completeness:          shield flash baseline 37470 -> 40410 (+2940 B
#     vs baseline; +2370 B over the previous branch's actual 38040 B for HVSP
#     completeness: validation/gating for every handler, bounded SDO polling,
#     ENTER/LEAVE timing/VCC/fault cleanup, flash page+word and EEPROM
#     page+byte sequences, STK600 aliases 0x3D/0x3E and SDO input setup).
#     Old +5% limit was 39343 B, so 40410 B needs this explicit baseline update
#     (new limit int(40410*1.05) = 42430 B). Shield RAM 1880 <= 1916 unchanged.
#     Bare flash drops 9356 -> 7322 (-2034 B, HVSP compiled out) and bare RAM
#     608 <= 637, both still within old baselines.
#   feature/bare-all-protocols:     bare flash baseline 11216 -> 20748 (+9532 B
#     over the old baseline; +13426 B over the previous actual 7322 B) and bare
#     RAM baseline 607 -> 617 (+10 B). The bare direct-wired frontend now
#     compiles/links all protocol engines (ISP, HVSP, XPROG wrapper, TPI,
#     PDI/XMEGA) and dispatches them, adds the bare pin map and the bare HVSP
#     package/HVxP profiles 12/13, and no longer compiles those engines out.
#     Old +5% limits were 11776 B flash / 637 B RAM; new limits are
#     int(20748*1.05) = 21785 B flash and int(617*1.05) = 647 B RAM. Shield is
#     unchanged at 40410 B flash / 1880 B RAM (bare-only profiles are
#     conditionally compiled for the bare frontend).
#   feature/hvsp-attiny15-bare-hvpp-adapters:
#     shield flash baseline 40410 -> 40636 (+226 B for the ATtiny15L
#     16-pulse SCI clock mode in targets/hvsp.cpp; shield RAM unchanged 1880
#     <= 1916). bare flash baseline 20748 -> 20942 (+194 B for the same HVSP
#     engine plus the target-independent bare HVPP profile selector; bare RAM
#     617 unchanged, <= 647). New +5% limits: shield int(40636*1.05) = 42667
#     B flash, bare int(20942*1.05) = 21989 B flash.
#   feature/updi-xprog:             shield flash baseline 40410 -> 45714 (+5304 B)
#     and RAM baseline 1825 -> 1902 (+77 B baseline / +22 B over the previous
#     actual 1880 B); bare flash baseline 20748 -> 26052 (+5304 B) and RAM
#     baseline 617 -> 639 (+22 B). Adds the full UPDI engine on both frontends:
#     XPROG UPDI mode/params/SETMODE/dispatch, bit-banged single-wire UPDI PHY
#     (open-drain 8E2, BREAK/double-BREAK, SIB/key/CS/ASI), NVMCTRL v0/v2/v3/
#     v4/v5/v6 flash/EEPROM/userrow/fuse/lock/erase engine (incl. >256-byte
#     flash page chunking), and tiny Session UPDI state.
#   integration/complete (merge of feature/hvsp-attiny15-bare-hvpp-adapters and
#     feature/updi-xprog): combined actual sizes are shield 45940 B flash /
#     1902 B RAM and bare 26246 B flash / 639 B RAM (+226 B / +194 B flash over
#     the UPDI branch due to the ATtiny15L 16-pulse HVSP mode plus generic bare
#     HVPP selector; RAM unchanged from the UPDI branch). Explicit combined
#     baseline update: new +5% limits int(45940*1.05)=48237 B flash /
#     int(1902*1.05)=1997 B RAM (shield) and int(26246*1.05)=27558 B flash /
#     int(639*1.05)=670 B RAM (bare).
#   feature/pdi-usart-cleanup: removed 35 legacy non-AVR AT89/MCS-51 names from
#     signatureTable, added the optional hardware-USART3 PDI fast path (HAL
#     USART3 synchronous 8E2 code on AVR, Session xprogPdiUsart flag, vendor
#     XPROG parameter 0xE0, host byte-level PDI tests) and docs/tests cleanup.
#     Actual sizes: shield 45922 B flash (-18) / 1904 B RAM (+2);
#     bare 26928 B flash (+682) / 641 B RAM (+2). Explicit baseline update:
#     baselines set to 45922 / 1904 (shield) and 26928 / 641 (bare); new +5%
#     limits int(45922*1.05)=48218 B flash / int(1904*1.05)=1999 B RAM
#     (shield), int(26928*1.05)=28274 B flash / int(641*1.05)=673 B RAM (bare).
#   feature/jtag-xprog:             shield flash baseline 45940 -> 50806 (+4866 B)
#     and RAM baseline 1902 -> 1910 (+8 B); bare flash baseline 26246 -> 31184
#     (+4938 B) and RAM baseline 639 -> 647 (+8 B). Adds the JTAG TAP bit-bang
#     PHY (jtag_tap.*), classic AVR JTAG engine (classic_jtag.*), XPROG JTAG
#     dispatch and XMEGA 9-bit PDICOM frame transport (jtag.*), JTAG header
#     pin mappings on both frontends, command/parameter dispatch and Session
#     JTAG state. New +5% limits: shield int(50806*1.05)=53346 B flash /
#     int(1910*1.05)=2005 B RAM; bare int(31184*1.05)=32743 B flash /
#     int(647*1.05)=679 B RAM.
#   integration/complete (merge of feature/pdi-usart-cleanup and
#     feature/jtag-xprog): combined actual sizes are shield 50744 B flash /
#     1912 B RAM and bare 31822 B flash / 649 B RAM. Explicit combined baseline
#     update: new +5% limits int(50744*1.05)=53281 B flash /
#     int(1912*1.05)=2007 B RAM (shield) and int(31822*1.05)=33413 B flash /
#     int(649*1.05)=681 B RAM (bare).
#   feature/debugwire:              shield flash baseline 45940 -> 50288 (+4348 B)
#     and RAM baseline 1902 -> 1911 (+9 B); bare flash baseline 26246 -> 30608
#     (+4362 B) and RAM baseline 639 -> 648 (+9 B). Adds the classic-AVR
#     debugWIRE programming engine on both frontends: single-wire open-drain
#     8N1 PHY on the dedicated dW/RESET pin (shield IDC06 RESET logical 44, J9 pin 5/PB4 via 4053,
#     bare D2/PE4 logical 39), BREAK/0x55 auto-baud, XPROG mode 4 with
#     ENTER/LEAVE/READ_MEM/WRITE_MEM, DWDR/LPM/SPM flash page programming and
#     EEPROM read/write via instructions, four vendor SET_PARAM registers
#     (DWDR/SPMCSR/EEPROM-regs/SPM-PC), vendor ID/REGS memory types, plus
#     the bit-level fake debugWIRE target and host tests. The +9 B RAM is the
#     six Session fields (dwBitUs, dwDwdrAddr, dwSpmcsrAddr, dwEepRegs[4],
#     dwSpmPc). Explicit baseline update: new +5% limits
#     int(50288*1.05)=52802 B flash / int(1911*1.05)=2006 B RAM (shield) and
#     int(30608*1.05)=32138 B flash / int(648*1.05)=680 B RAM (bare).
#   integration/complete (merge of pdi-usart-cleanup, jtag-xprog and debugwire):
#     combined actual sizes are shield 54996 B flash / 1921 B RAM and bare
#     36090 B flash / 658 B RAM. Explicit combined baseline update: new +5%
#     limits int(54996*1.05)=57745 B flash / int(1921*1.05)=2017 B RAM
#     (shield) and int(36090*1.05)=37894 B flash / int(658*1.05)=690 B RAM
#     (bare).
#   fix/pdi-usart-completeness: corrected USART3 PDI parity from odd
#     (UPM=11, bug found on review) to even (UPM=10), added hardware RX
#     framing/parity/overrun error handling mapped to XPRG_ERR_FAILED,
#     enabled PRUSART3 and replaced the XCK edge-polling idle loop with a
#     bounded 20 us idle-clock delay. Actual sizes: shield 54916 B flash /
#     1921 B RAM, bare 36010 B flash / 658 B RAM. Explicit baseline update:
#     new +5% limits int(54916*1.05)=57661 B flash / int(1921*1.05)=2017 B
#     RAM (shield), int(36010*1.05)=37810 B flash / int(658*1.05)=690 B RAM
#     (bare).
#   integration/complete (merge of feature/xprog-speed-params and
#     feature/jtag-full): combined actual sizes are shield 57178 B flash /
#     1932 B RAM and bare 38272 B flash / 669 B RAM (+850/+7 timing params plus
#     +1524/+4 JTAG speed/chain/FDBR over the prior integration baseline).
#     Explicit combined baseline update: new +5% limits
#     int(57178*1.05)=60036 B flash / int(1932*1.05)=2028 B RAM (shield) and
#     int(38272*1.05)=40185 B flash / int(669*1.05)=702 B RAM (bare).
#   feature/debugwire-full: >64 KiB classic-AVR flash via host-configured
#     RAMPZ (XPRG_PARAM_DW_RAMPZ_ADDR 0x14) with ELPM reads and RAMPZ-aware
#     SPM erase/page-buffer/page-write, partial/unaligned page writes via
#     read-modify-write, full 16-bit DW_SPM_PC, fake-target RAMPZ/ELPM/24-bit
#     page modeling and new host tests. Actual sizes: shield 57,804 B flash /
#     2,189 B RAM, bare 38,898 B flash / 926 B RAM (+626 B flash / +257 B RAM
#     on both frontends: +256 B static partial-page scratch buffer in
#     debugwire.cpp and +1 B Session::dwRampzAddr; old +5% RAM limits were
#     2,028/702 B so this explicit baseline update is required). Explicit
#     combined baseline update: baselines set to 57804 / 2189 (shield) and
#     38898 / 926 (bare); new +5% limits int(57804*1.05)=60694 B flash /
#     int(2189*1.05)=2298 B RAM (shield) and int(38898*1.05)=40842 B flash /
#     int(926*1.05)=972 B RAM (bare). Another UPDI branch will merge later;
#     the orchestrator reconciles the final combined baseline.
#   feature/stk500v2-completeness (based on integration/complete @ 1a84e65):
#     actual sizes are shield 59972 B flash / 1979 B RAM and bare 40842 B flash /
#     718 B RAM. Adds full STK500v2 general-command/entry-timing completeness:
#     CMD_SET_DEVICE_PARAMETERS exact 21-byte validation + 20-byte Session
#     storage (~24 B RAM), CMD_OSCCAL AVR053 clock/handshake engine with HAL
#     Timer1 calibration clock, CMD_FIRMWARE_UPGRADE exact magic validation +
#     honest FAILED response, PARAM_DATA live HVPP bus read, PARAM_DISCHARGEDELAY
#     TPI reset-toggle timing, HVPP progModeDelay/toggleVtg, HVSP
#     stabDelay/cmdexeDelay/toggleVtg/powerOffDelay, ISP stabDelay/cmdexeDelay/
#     byteDelay/leave pre/post delays, optional bare D3/PE5 VCC load switch
#     capability, plus host tests/docs. Old +5% limits (60036 B flash/2028 B
#     RAM shield; 40185 B flash/702 B RAM bare) were exceeded on bare (40842
#     flash, 718 RAM) and shield was within only 64 B; explicit baseline update:
#     new limits int(59972*1.05)=62970 B flash / int(1979*1.05)=2077 B RAM
#     (shield), int(40842*1.05)=42884 B flash / int(718*1.05)=753 B RAM (bare).
#   integration/complete final combined baseline (feature/updi-full +
#     feature/debugwire-full + feature/tpi-usart + feature/stk500v2-completeness):
#     combined actual sizes are shield 60856 B flash / 2239 B RAM and bare
#     41726 B flash / 978 B RAM (+884 B flash / +260 B RAM over the
#     feature/stk500v2-completeness branch baseline, from debugWIRE-full
#     +626/+257 and TPI-USART +250/+3 plus layout/alignment). Explicit combined
#     baseline update: baselines set to 60856 / 2239 (shield) and 41726 / 978
#     (bare); new +5% limits int(60856*1.05)=63898 B flash / int(2239*1.05)=2350 B
#     RAM (shield) and int(41726*1.05)=43812 B flash / int(978*1.05)=1026 B RAM
#     (bare).
#   feature/updi-hv:               adds 12 V HV-UPDI activation (one-shot flag,
#     UPDI_HV_PULSE_US, shield 4053 pin-4 route/fault sense and bare D39/D40
#     high-Z pulse, docs/schematic/tests). Actual sizes: shield 61436 B flash /
#     2241 B RAM, bare 42214 B flash / 980 B RAM (+580/+2 and +488/+2 over the
#     final combined baseline); still within the existing +5% limits, so no
#     baseline update is needed. HVPP flash word/byte mode (ATtiny28, AVR068
#     mode bit0=0) later adds +220 B shield / +286 B bare flash: current sizes
#     are shield 61656 B flash / 2241 B RAM and bare 42500 B flash / 980 B RAM,
#     still within the +5% limits.
#   feature/stk500-clockout:        implements the AVR068/STK500 programmable
#     clock output (PARAM_OSC_PSCALE/CMATCH applied live) on both frontends:
#     Timer1 OC1C hardware CTC toggle on PB7/D13 (exact /1../1024 prescalers,
#     no interrupt) for both frontends, shield-only Timer2 CTC ISR fallback for
#     arbitrary ZIF pins (single toggle per match, OCR2A clamped to >=32-cycle
#     period) and CMD_OSCCAL AVR053 calibration clock moved Timer1 -> Timer4.
#     Actual sizes: shield 62210 B flash / 2244 B RAM (+554/+3 over the prior
#     integration actual 61656/2241; +1354/+5 over baseline 60856/2239) and bare
#     42780 B flash / 981 B RAM (+280/+1 over 42500/980; +1054/+3 over baseline
#     41726/978). Bare now has clock-out (Timer1 OC1C) and Timer4 calibration
#     clock but still contains no Timer2 symbols; shield keeps Timer2 ISR
#     (__vector_39). Both remain within the existing +5% limits
#     (shield 63898/2350, bare 43812/1026), so no baseline update is needed.
#   feature/debugwire-ocd-full: full debugWIRE debugger/OCD extension v1
#     (`XPRG_CMD_DW_*` 0x20..0x2B: status record, HALT with BREAK+0x55
#     capture, CONTINUE/STEP/RESET with bounded stop sync and serial-abort
#     wait, word PC read/write with F0 PC+1 correction and dirty-D0 restore,
#     RUN_TO/SET/GET_HWBP single comparator, offline D2+0x23 EXEC_INSTR,
#     WAIT_STOP, software BREAK breakpoint primitives, running-state gating)
#     plus EEPROM EEPM modes/page-size grouping/EEPE ready polling with
#     timeout and legacy delay fallback (DW_EEPROM_PAGE_SIZE 0x17,
#     DW_EEPROM_MODE 0x1F, DW_EEPROM_READY_TIMEOUT_MS 0xE7). Actual sizes:
#     shield 65568 B flash / 2255 B RAM (+3358/+11 over the prior clock-out
#     actual 62210/2244; +4712/+16 over baseline 60856/2239) and bare 46138 B
#     flash / 992 B RAM (+3358/+11 over 42780/981; +4412/+14 over baseline
#     41726/978). Old +5% limits (63898/2350 and 43812/1026) were exceeded, so
#     this explicit baseline update is required: baselines set to 65568 / 2255
#     (shield) and 46138 / 992 (bare); new +5% limits
#     int(65568*1.05)=68846 B flash / int(2255*1.05)=2367 B RAM (shield) and
#     int(46138*1.05)=48444 B flash / int(992*1.05)=1041 B RAM (bare). The GDB
#     RSP stub is host-side Python (tools/avr_dw_gdbstub.py) and adds no
#     firmware size.
#   feature/full-stk500-protocol (rebased onto integration/complete @ 0b88a96,
#     combining the debugWIRE OCD/GDB/EEPROM work with the STK500/STK600 work):
#     adds full AVR068/STK600 ISP SCK durations (hardware divider <= requested
#     + GPIO software SPI for lower rates, ZIF virtual SPI, live SET
#     reconfiguration, slow-SCK-safe limp retries), active legacy
#     CMD_SET_DEVICE_PARAMETERS fields (entry gates, poll/self-timed/page/
#     size/fuse/lock fallbacks and bounds across ISP/HVPP/HVSP), AVR053
#     CMD_OSCCAL on the classic AVR JTAG TDI/TDO path, STK600 status/card/
#     AREF/CLOCK_CONF/RESET/table-revision emulation (+
#     CMD_CHECK_TARGET_CONNECTION, LOAD_RC/EC_ID_TABLE), and external switched
#     510 ohm PARAM_DISCHARGEDELAY discharge sink control on D17/PH0 with analog
#     VTG sensing HAL hook. Combined actual sizes: shield 71,104 B flash /
#     2,342 B RAM / 70,702 text / 402 data / 1,940 bss; bare 51,470 B flash /
#     1,035 B RAM / 51,400 text / 70 data / 965 bss. Over the debugWIRE-ocd-full
#     baseline (65,568/2,255 and 46,138/992) this is +5,536/+87 shield and
#     +5,332/+43 bare; over the pre-debugwire clock-out actual (62,210/2,244
#     and 42,780/981) it is +8,894/+98 shield and +8,690/+54 bare. Explicit
#     combined baseline update: baselines set to 71,104/2,342 (shield) and
#     51,470/1,035 (bare); new +5% limits int(71104*1.05)=74659 B flash /
#     int(2342*1.05)=2459 B RAM (shield), int(51470*1.05)=54043 B flash /
#     int(1035*1.05)=1086 B RAM (bare). Bare still has no Timer2 symbols.
#   feature/per-device-tables:       adds the built-in PROGMEM per-device
#     parameter tables and auto-identity/apply path for XMEGA PDI/JTAG, UPDI
#     and debugWIRE. Generated tables cover 38 unique XMEGA signatures
#     (50 avrdude parts), 131 unique UPDI signatures (140 parts) and 54 unique
#     debugWIRE signatures (87 parts); new targets/prog_device_db.{h,cpp},
#     targets/prog_device_apply.{h,cpp}, ENTER-time identity reads in
#     xmega_nvm/jtag/updi_nvm/debugwire, Session override bits + device
#     selection fields, and XPRG_CMD_GET_DEVICE 0x11. Combined actual sizes:
#     shield 93,468 B flash / 2,350 B RAM (93,066 text / 402 data / 1,948 bss),
#     bare 73,854 B flash / 1,043 B RAM (73,784 text / 70 data / 973 bss).
#     Over the feature/full-stk500-protocol baseline (71,104/2,342 and
#     51,470/1,035) this is +22,364/+8 shield and +22,384/+8 bare. Explicit
#     baseline update: baselines set to 93,468/2,350 (shield) and 73,854/1,043
#     (bare); new +5% limits int(93468*1.05)=98141 B flash /
#     int(2350*1.05)=2467 B RAM (shield), int(73854*1.05)=77546 B flash /
#     int(1043*1.05)=1095 B RAM (bare). Bare still has no Timer2 symbols; the
#     device tables are PROGMEM/const data referenced only through pgm_read_*
#     and are not the legacy signatureTable symbol.
#   feature/jtag-boundary-ocd-full merged with integration/complete @ 313d5f1:
#     adds full IEEE 1149.1 boundary scan (jtag_bsdl.*: BS_ENTER/BS_LOAD_IR/
#     BS_SCAN_DR/BS_SCAN_IR/BS_LEAVE, built-in ATmega128 205-bit and ATmega16
#     141-bit BSR tables, host BSDL IR/BSR length/opcode/part parameters,
#     1024-bit scan cap, chain BYPASS) and full classic AVR JTAG OCD debugger
#     (jtag_ocd.*: enter/leave, status/cause, halt/continue/step/reset/run-to/
#     wait-stop, 16-bit PC read/write, CPU/SREG/SP/SRAM/flash/EEPROM access
#     with EEPM modes/page grouping/EEPE ready polling, four hardware
#     comparators with PDMSB/PDSB range mask, flow/step/BREAK events, raw OCD
#     register access, EXEC_INSTR), XPROG vendor subcommands 0x30..0x34 and
#     0x40..0x4F, SET_PARAM 0x20..0x2C/0x30..0x33, Session state and host GDB
#     stub tools/avr_jtag_gdbstub.py. Combined with the integration/complete
#     STK500/STK600 work above, plus EEPROM page-size chunk grouping in the
#     JTAG OCD EEPROM writer (classic CPU EECR byte path, same host-configured
#     grouping model as debugWIRE). Actual combined sizes: shield 81,354 B
#     flash (80,940 text + 414 data) / 2,428 B RAM (414 data + 2,014 bss) and
#     bare 61,800 B flash (61,674 text + 126 data) / 1,165 B RAM (126 data +
#     1,039 bss). Over the integration/complete combined baseline
#     (71,104/2,342 and 51,470/1,035) this is +10,250/+86 shield and
#     +10,330/+130 bare. Old +5% limits (74,659 B flash / 2,459 B RAM shield;
#     54,043 B flash / 1,086 B RAM bare) were exceeded, so this explicit
#     baseline update is required: baselines set to 81,354/2,428 (shield) and
#     61,800/1,165 (bare); new +5% limits int(81354*1.05)=85,421 B flash /
#     int(2428*1.05)=2,549 B RAM (shield) and int(61800*1.05)=64,890 B flash /
#     int(1165*1.05)=1,223 B RAM (bare). Bare still has no Timer2 symbols.
#   feature/per-device-tables merged with integration/complete @ adffd66:
#     combines both feature sets and extends the generated PROGMEM tables to
#     classic AVR JTAG programming/OCD/boundary scan: 55 unique signatures /
#     81 avrdude PM_JTAG parts (tools/classic_jtag_bsdl.json cited manifest
#     plus avrdude.conf.in/avrintel.c). The classic JTAG row populates page
#     size/mode, EEPROM page size, OCDR/SREG/SP/SPMCSR(or extended data
#     address)/RAMPZ/EEPROM I/O addresses, SPM PC and BSR/IR/opcodes; ENTER
#     auto-applies by IDCODE part number for programming/BS/OCD with host
#     SET_PARAM overrides and unknown-part fallback. Exact combined sizes:
#     shield 108,538 B flash / 2,429 B RAM (108,136 text / 402 data / 2,027 bss),
#     bare 88,940 B flash / 1,166 B RAM (88,826 text / 114 data / 1,052 bss).
#     Over the integration/complete baseline (81,354/2,428 and 61,800/1,165)
#     this is +27,184/+1 shield and +27,140/+1 bare (the per-device branch's
#     22,364/22,384 growth plus the classic JTAG table/code growth). Explicit
#     combined baseline update: baselines set to 108,538/2,429 (shield) and
#     88,940/1,166 (bare); new +5% limits int(108538*1.05)=113,964 B flash /
#     int(2429*1.05)=2,550 B RAM (shield), int(88940*1.05)=93,387 B flash /
#     int(1166*1.05)=1,224 B RAM (bare). Bare still has no Timer2 symbols; the
#     device tables are PROGMEM/const data referenced only through pgm_read_*
#     and are not the legacy signatureTable symbol.
#   fix/hardware-audit-findings (based on adffd66): stock Rev2 schematic fixes:
#     shield IDC06 logical pins corrected to SCK=41/PB1, MOSI=42/PB2,
#     MISO=43/PB3, RESET=44/PB4 via 4053 to J9 pin 5 (debugWIRE uses the same
#     logical 44), KEY_OK corrected to D14/PJ1, and setupISP package 0/IDC06 no
#     longer drives logical pin 0 (PF0/A0 VTG ADC) and releases PF0 to input.
#     Exact sizes: shield 108,574 B flash (108,172 text + 402 data + 2,027 bss)
#     / 2,429 B RAM; bare 88,940 B flash / 1,166 B RAM (unchanged). Explicit
#     baseline update for shield: baseline 108,574/2,429, limits
#     int(108574*1.05)=114,002 B flash / 2,550 B RAM; bare remains 88,940/1,166
#     with limits 93,387/1,224. Bare still has no Timer2 symbols.

#   fix/firmware-audit-findings (firmware compliance/protocol audit fixes on
#     base adffd66): XMEGA/classic IDCODE part order, classic JTAG page-mode-1
#     first-in-chain streaming/rejection, GDB stub EEPROM memory map/configure-
#     before-ENTER/TCP checksum framing, debugWIRE SREG preservation across
#     flash page writes, TPI reset-driver latch-before-DDR glitch fix, legacy
#     ENTER 0x53 poll and fuseBytes per-index decoding, AVR068 fsys=7.3728 MHz
#     clock conversion, SCK duration range validation, bare HVPP profile 10
#     selection and docs/tests. Exact combined sizes: shield 109,210 B flash
#     (108,792 text / 418 data / 2,027 bss) / 2,445 B RAM (418 data + 2,027
#     bss); bare 89,624 B flash (89,496 text / 128 data / 1,052 bss) / 1,180 B
#     RAM (128 data + 1,052 bss). Over the previous baseline (108,538/2,429
#     and 88,940/1,166) this is +672/+16 shield and +684/+14 bare. Explicit
#     combined baseline update: baselines set to 109,210/2,445 (shield) and
#     89,624/1,180 (bare); new +5% limits int(109210*1.05)=114,670 B flash /
#     int(2445*1.05)=2,567 B RAM (shield), int(89624*1.05)=94,105 B flash /
#     int(1180*1.05)=1,239 B RAM (bare). Bare still has no Timer2 symbols.

#   fix/firmware-audit-findings merged with integration/complete (b9c3606):
#     combines the protocol/compliance audit fixes (XMEGA/classic IDCODE order,
#     classic JTAG page-mode-1 first-in-chain streaming/rejection, GDB stub
#     EEPROM map/configure-before-ENTER/TCP checksum framing, debugWIRE SREG
#     preservation, TPI reset-driver latch-before-DDR glitch fix, legacy ENTER
#     0x53 poll and fuseBytes per-index decoding, AVR068 7.3728 MHz clock
#     conversion, SCK duration bounds, bare HVPP profile 10) with the hardware
#     audit fixes (stock Rev2 IDC06/KEY_OK/debugWIRE pin map, PF0/A0 VTG safety,
#     discharge docs, offline avrdude snapshot, pinned PlatformIO versions,
#     regenerated schematics). Exact combined sizes: shield 109,264 B flash
#     (108,846 text / 418 data / 2,027 bss) / 2,445 B RAM (418 data + 2,027
#     bss); bare 89,624 B flash (89,496 text / 128 data / 1,052 bss) / 1,180 B
#     RAM (128 data + 1,052 bss). Over the previous baseline (108,538/2,429
#     and 88,940/1,166) this is +726/+16 shield and +684/+14 bare; over the
#     hardware-audit shield baseline 108,574/2,429 it is +690/+16. Explicit
#     combined baseline update: baselines set to 109,264/2,445 (shield) and
#     89,624/1,180 (bare); new +5% limits int(109264*1.05)=114,727 B flash /
#     int(2445*1.05)=2,567 B RAM (shield), int(89624*1.05)=94,105 B flash /
#     int(1180*1.05)=1,239 B RAM (bare). Bare still has no Timer2 symbols.
#
#   feature/16u2-1mbaud (base 888231f): splits the two frontend envs into
#     explicit stock-16U2 (115200) and custom-16U2 (1 Mbaud) serial profiles:
#     shield_stock, shield_custom, bare_mega2560_stock, bare_mega2560_custom.
#     Only src/config.h's ATMEGAPROG_BAUDRATE changes (115200 default legacy
#     value vs 1000000UL custom): no protocol code changes. Exact measured
#     sizes: shield_stock 109,264 B flash (108,846 text / 418 data / 2,027
#     bss) / 2,445 B RAM; shield_custom 109,268 B flash (108,850 text / 418
#     data / 2,027 bss) / 2,445 B RAM (+4 B flash for the 1,000,000 constant
#     in Serial.begin setup); bare_mega2560_stock 89,624 B flash (89,496 text
#     / 128 data / 1,052 bss) / 1,180 B RAM; bare_mega2560_custom 89,628 B
#     flash (89,500 text / 128 data / 1,052 bss) / 1,180 B RAM (+4 B flash).
#     Stock sizes are unchanged from the previous shield/bare baselines.
#     Explicit baseline update for the new env keys: shield_stock
#     109,264/2,445; shield_custom 109,268/2,445; bare_mega2560_stock
#     89,624/1,180; bare_mega2560_custom 89,628/1,180; new +5% limits
#     int(109264*1.05)=114,727 / 2,567 (shield_stock),
#     int(109268*1.05)=114,731 / 2,567 (shield_custom),
#     int(89624*1.05)=94,105 / 1,239 (bare_mega2560_stock),
#     int(89628*1.05)=94,109 / 1,239 (bare_mega2560_custom).
#
#   feature/16u2-1mbaud bench fixes (2026-12-26, after ATmega64A ISP validation):
#     - EEPROM non-paged per-byte termination fix (cmd_isp.cpp): +390 B flash
#       all envs (within existing +5% flash limits; baselines unchanged).
#     - 1 Mbaud custom-16U2 receive path: drain UART every poll in app.cpp/
#       app_shield.cpp and define SERIAL_RX_BUFFER_SIZE=256 for the custom envs
#       only (stock envs stay at the Arduino 64 B RX ring). A 266-byte
#       STK500v2 PROGRAM_FLASH page frame overflowed the 64 B ring at 1 Mbaud;
#       256 B RX ring adds +192 B RAM: shield_custom 2,445 -> 2,637 B and
#       bare_mega2560_custom 1,180 -> 1,372 B. Explicit custom RAM baseline
#       update: shield_custom 2,637 (limit int(2637*1.05)=2,768),
#       bare_mega2560_custom 1,372 (limit int(1372*1.05)=1,440); stock RAM
#       baselines unchanged (2,445 / 1,180). Stock flash 90,056 / shield stock
#       expected within existing +5% flash limits.
#
#   feature/16u2-1mbaud generic revision-aware classic JTAG OCD (2026-12-27):
#     replaces the implicit rev2-only OCD protocol with generated ocdRev data
#     from avrdude/ATDF and revision profiles 1..4 (rev2 preserved/bench-
#     validated; rev1/rev3/rev4 host-model-tested). Exact measured sizes:
#     shield_stock 116,028 B flash (115,456 text + 572 data) / 2,606 B RAM;
#     shield_custom 115,964 B flash (115,392 + 572) / 2,798 B RAM;
#     bare_mega2560_stock 96,316 B flash (96,034 + 282) / 1,341 B RAM;
#     bare_mega2560_custom 96,306 B flash (96,024 + 282) / 1,533 B RAM.
#     Explicit combined baseline update for the generic feature: new +5%
#     limits int(116028*1.05)=121,829 / int(2606*1.05)=2,736 (shield_stock),
#     int(115964*1.05)=121,762 / int(2798*1.05)=2,937 (shield_custom),
#     int(96316*1.05)=101,131 / int(1341*1.05)=1,408 (bare_mega2560_stock),
#     int(96306*1.05)=101,121 / int(1533*1.05)=1,609 (bare_mega2560_custom).
#     All four environments remain well within hard Mega2560 limits
#     (253,952 B flash / 8,192 B RAM) and required/forbidden symbols pass.
#
#   feature/hvpp-protocol-completeness: HVPP protocol completeness (failed
#     ENTER status/cleanup, RSTDELAY before RESET high, exact latchCycles,
#     kInit/kDone, strobe-safe atomic/phased controls + real >=1 us delays,
#     PARAM_HVPP_ENTRY_ALT generic alternate entry, >64 KiB ext address,
#     fuse ext2, readByte DATA cleanup, STK600 serial PP parity, tests/docs).
#     Exact measured sizes: shield_stock 116,926 B flash (116,354 text + 572
#     data) / 2,609 B RAM; shield_custom 116,916 B flash (116,344 + 572) /
#     2,801 B RAM; bare_mega2560_stock 97,270 B flash (96,988 + 282) / 1,344 B
#     RAM; bare_mega2560_custom 97,260 B flash (96,978 + 282) / 1,536 B RAM
#     (+898/+952 flash, +3 B RAM over the generic JTAG OCD baseline). Within
#     existing +5% limits; no baseline update required.

ENVS = {
    "shield_stock": {
        "baseline_flash": 116028,  # generic revision-aware JTAG OCD feature baseline (see BASELINE_HISTORY)
        "baseline_ram": 2606,  # generic revision-aware JTAG OCD feature baseline (see BASELINE_HISTORY)
        "max_flash": 253952,
        "max_ram": 8192,
        "forbidden_symbols": [],
        "required_symbols": ["signatureTable", "display", "u8g2_font_lubB14_tr", "__vector_39"],
    },
    "shield_custom": {
        "baseline_flash": 115964,  # generic revision-aware JTAG OCD feature custom profile (see BASELINE_HISTORY)
        "baseline_ram": 2798,  # includes +192 B SERIAL_RX_BUFFER_SIZE=256 for 1 Mbaud page frames
        "max_flash": 253952,
        "max_ram": 8192,
        "forbidden_symbols": [],
        "required_symbols": ["signatureTable", "display", "u8g2_font_lubB14_tr", "__vector_39"],
    },
    "bare_mega2560_stock": {
        "baseline_flash": 96316,  # generic revision-aware JTAG OCD feature baseline (see BASELINE_HISTORY)
        "baseline_ram": 1341,  # generic revision-aware JTAG OCD feature baseline (see BASELINE_HISTORY)
        "max_flash": 253952,
        "max_ram": 8192,
        "forbidden_symbols": [
            # Bare has no OLED/keys/LED UI, ZIF signature detection or Timer2
            # clock-output fallback (clock-out uses Timer1 OC1C; CMD_OSCCAL
            # uses Timer4); all protocol engines
            # (ISP/HVPP/HVSP/TPI/PDI/UPDI/JTAG/XPROG) are now linked on bare
            # and are therefore NOT forbidden.
            "u8g2", "U8G2", "u8x8", r"\bdisplay\b", r"\bWire\b", "TwoWire", r"\btwi_",
            "signatureTable", "TIMER2_COMPA_vect", "__vector_39", r"\bfindDevice\b",
            r"\bdetectMCUsize\b",
        ],
        "required_symbols": ["packageTable", "HVxPpinsTable"],
    },
    "bare_mega2560_custom": {
        "baseline_flash": 96306,  # generic revision-aware JTAG OCD feature custom profile (see BASELINE_HISTORY)
        "baseline_ram": 1533,  # includes +192 B SERIAL_RX_BUFFER_SIZE=256 for 1 Mbaud page frames
        "max_flash": 253952,
        "max_ram": 8192,
        "forbidden_symbols": [
            "u8g2", "U8G2", "u8x8", r"\bdisplay\b", r"\bWire\b", "TwoWire", r"\btwi_",
            "signatureTable", "TIMER2_COMPA_vect", "__vector_39", r"\bfindDevice\b",
            r"\bdetectMCUsize\b",
        ],
        "required_symbols": ["packageTable", "HVxPpinsTable"],
    },
}


def find_tool(name: str) -> str | None:
    """Locate an AVR binutils tool (PlatformIO toolchain first, then PATH)."""
    exe = name + (".exe" if os.name == "nt" else "")
    candidates = []
    env_override = os.environ.get(name.upper().replace("-", "_"))
    if env_override:
        candidates.append(Path(env_override))
    pio_core_dir = os.environ.get("PLATFORMIO_CORE_DIR")
    if pio_core_dir:
        candidates.append(Path(pio_core_dir) / "packages" / "toolchain-atmelavr" / "bin" / exe)
    candidates.append(Path.home() / ".platformio" / "packages" / "toolchain-atmelavr" / "bin" / exe)
    on_path = shutil.which(name)
    if on_path:
        candidates.append(Path(on_path))
    for cand in candidates:
        if cand.is_file():
            return str(cand)
    return None


def run(cmd: list[str], cwd: Path | None = None, capture: bool = True) -> subprocess.CompletedProcess:
    return subprocess.run(cmd, cwd=str(cwd) if cwd else None, text=True,
                          stdout=subprocess.PIPE if capture else None,
                          stderr=subprocess.STDOUT if capture else None)


def run_pio_build() -> bool:
    pio = os.environ.get("PIO") or shutil.which("pio") or shutil.which("platformio")
    if not pio:
        print("ERROR: PlatformIO CLI not found in PATH (set PIO or run without --build)", file=sys.stderr)
        return False
    cmd = [pio, "run", "-e", "shield_stock", "-e", "shield_custom",
           "-e", "bare_mega2560_stock", "-e", "bare_mega2560_custom"]
    print("Building firmware: " + " ".join(cmd))
    proc = run(cmd, cwd=ROOT, capture=True)
    if proc.returncode != 0:
        tail = "\n".join((proc.stdout or "").splitlines()[-25:])
        print("ERROR: PlatformIO build failed:\n" + tail, file=sys.stderr)
        return False
    return True


def read_sizes(elf: Path, avr_size: str) -> tuple[int, int, int]:
    proc = run([avr_size, str(elf)])
    if proc.returncode != 0:
        raise RuntimeError("avr-size failed: " + (proc.stdout or ""))
    row = None
    for line in (proc.stdout or "").splitlines():
        m = re.match(r"^\s*(\d+)\s+(\d+)\s+(\d+)\s+\d+\s+[0-9a-fA-F]+\s+\S+", line)
        if m:
            row = m
    if not row:
        raise RuntimeError("could not parse avr-size output:\n" + (proc.stdout or ""))
    return int(row.group(1)), int(row.group(2)), int(row.group(3))


def read_symbols(elf: Path, avr_nm: str) -> list[str]:
    proc = run([avr_nm, "-C", str(elf)])
    if proc.returncode != 0:
        raise RuntimeError("avr-nm failed: " + (proc.stdout or ""))
    names = []
    for line in (proc.stdout or "").splitlines():
        parts = line.split(None, 2)
        # Skip undefined, weak and vague-linkage symbols: every AVR ELF has
        # weak __vector_N aliases to __bad_interrupt in its vector table; only
        # strongly defined symbols prove that code/data was actually linked.
        if len(parts) == 3 and parts[1] not in ("U", "u", "w", "v", "W", "V"):
            names.append(parts[2])
    return names


def check_symbols(names: list[str], forbidden: list[str], required: list[str]) -> list[str]:
    problems = []
    for pattern in forbidden:
        rx = re.compile(pattern)
        hits = [n for n in names if rx.search(n)]
        if hits:
            problems.append(f"forbidden symbol /{pattern}/ present: {hits[0]}"
                            + (f" (+{len(hits) - 1} more)" if len(hits) > 1 else ""))
    for pattern in required:
        rx = re.compile(pattern)
        if not any(rx.search(n) for n in names):
            problems.append(f"required symbol /{pattern}/ missing")
    return problems


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--build", action="store_true",
                    help="run `pio run -e shield_stock -e shield_custom "
                         "-e bare_mega2560_stock -e bare_mega2560_custom` before checking")
    ap.add_argument("--tolerance", type=float, default=TOLERANCE_DEFAULT,
                    help=f"allowed growth over baseline (default {TOLERANCE_DEFAULT:.0%})")
    args = ap.parse_args()

    avr_size = find_tool("avr-size")
    avr_nm = find_tool("avr-nm")
    if not avr_size or not avr_nm:
        print("ERROR: avr-size/avr-nm not found (PlatformIO toolchain-atmelavr or PATH)",
              file=sys.stderr)
        return 2

    if args.build:
        if not run_pio_build():
            return 2

    failures: list[str] = []
    print(f"Firmware size gate (baseline b12558f, tolerance +{args.tolerance:.1%})")
    header = (f"{'env':<22} {'text':>6} {'data':>5} {'bss':>5} | {'flash':>7} {'limit':>7} "
              f"{'delta':>7} | {'ram':>6} {'limit':>6} {'delta':>6} | status")
    print(header)
    print("-" * len(header))

    for env, cfg in ENVS.items():
        elf = ROOT / ".pio" / "build" / env / "firmware.elf"
        if not elf.is_file():
            print(f"ERROR: {elf} not found; run with --build (or `pio run -e {env}`)", file=sys.stderr)
            return 2
        text, data, bss = read_sizes(elf, avr_size)
        flash = text + data
        ram = data + bss
        flash_limit = min(cfg["max_flash"], int(cfg["baseline_flash"] * (1.0 + args.tolerance)))
        ram_limit = min(cfg["max_ram"], int(cfg["baseline_ram"] * (1.0 + args.tolerance)))

        env_problems: list[str] = []
        if flash > flash_limit:
            env_problems.append(f"flash {flash} > limit {flash_limit}")
        if ram > ram_limit:
            env_problems.append(f"ram {ram} > limit {ram_limit}")
        if flash > cfg["max_flash"]:
            env_problems.append(f"flash {flash} exceeds device limit {cfg['max_flash']}")
        if ram > cfg["max_ram"]:
            env_problems.append(f"ram {ram} exceeds device limit {cfg['max_ram']}")

        symbols = read_symbols(elf, avr_nm)
        sym_problems = check_symbols(symbols, cfg["forbidden_symbols"], cfg["required_symbols"])
        env_problems.extend(sym_problems)
        failures.extend(f"{env}: {p}" for p in env_problems)

        status = "PASS" if not env_problems else "FAIL"
        print(f"{env:<22} {text:>6} {data:>5} {bss:>5} | {flash:>7} {flash_limit:>7} "
              f"{flash - cfg['baseline_flash']:>+7} | {ram:>6} {ram_limit:>6} "
              f"{ram - cfg['baseline_ram']:>+6} | {status}")

    if failures:
        print("\nSize/symbol gate FAILED:")
        for f in failures:
            print("  - " + f)
        return 1
    print("\nSize/symbol gate PASSED (symbols OK for all four envs).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
