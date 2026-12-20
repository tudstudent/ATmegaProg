#!/usr/bin/env python3
"""Firmware size + symbol regression gate for the two PlatformIO environments.

Checks the existing build artifacts (.pio/build/<env>/firmware.elf) unless
--build is given, in which case `pio run -e shield -e bare_atmega64a` is
executed first. Offline, standard library only.

Budgets are relative to the accepted refactor baseline `b12558f` with
documented per-branch baseline updates (never silent; see BASELINE_HISTORY):
    shield         40,410 B flash / 1,825 B RAM (see BASELINE_HISTORY)
    bare_atmega64a 11,216 B flash /   607 B RAM (see BASELINE_HISTORY)
with a +5% tolerance over baseline (override with --tolerance) and the hard
Mega2560 limits (253,952 B flash / 8,192 B RAM). Also asserts that the bare
ELF stays free of UI/U8g2/Wire/signature-table/Timer2 symbols while the
shield ELF keeps its U8g2 UI, signature table and Timer2 ISR.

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
ENVS = {
    "shield": {
        "baseline_flash": 40410,  # updated from 37470 in fix/hvsp-completeness (see BASELINE_HISTORY)
        "baseline_ram": 1825,
        "max_flash": 253952,
        "max_ram": 8192,
        "forbidden_symbols": [],
        "required_symbols": ["signatureTable", "display", "u8g2_font_lubB14_tr", "__vector_39"],
    },
    "bare_atmega64a": {
        "baseline_flash": 11216,  # updated from 10338 in fix/hvpp-command-correctness (see BASELINE_HISTORY)
        "baseline_ram": 607,  # updated from 570 in fix/general-params-and-compat (see BASELINE_HISTORY)
        "max_flash": 253952,
        "max_ram": 8192,
        "forbidden_symbols": [
            "u8g2", "U8G2", "u8x8", r"\bdisplay\b", r"\bWire\b", "TwoWire", r"\btwi_",
            "signatureTable", "TIMER2_COMPA_vect", "__vector_39", r"\bfindDevice\b",
            r"\bdetectMCUsize\b",
            # ISP and bit-banged SPI are compiled for the shield frontend only;
            # the bare HVPP-only build must not link them (names verified with
            # avr-nm -C on the shield ELF, absent from the bare ELF).
            "spi_transaction", "spi_transfer", "ispLoadExtendedAddress",
            "ispPollReady", "BitBangedSPI", "virtualSpi",
            # XPROG wrapper and TPI engine are compiled for the shield
            # frontend only; the bare HVPP-only build must not link them
            # (names verified with avr-nm -C on the shield ELF, absent from
            # the bare ELF).
            "handleXprog", "cmd_xprog", "tpiEnter", "tpiLeave", "tpiErase",
            "tpiWriteMemory", "tpiReadMemory", "tpiSendBit", "tpiReadBit",
            "tpiSendByte", "tpiReadByte", "tpiPollNvmReady", "tpiSetPointer",
            "tpiSetNvmCommand", "kTpiNvmKey",
            # PDI physical layer and XMEGA NVM engine are compiled for the
            # shield frontend only; the bare HVPP-only build must not link
            # them (names verified with avr-nm -C on the shield ELF, absent
            # from the bare ELF).
            "pdiEnablePhysical", "pdiDisablePins", "pdiSendByte",
            "pdiReceiveByte", "pdiTxBit", "pdiRxBit", "waitPdiNvmBusReady",
            "xmegaEnter", "xmegaLeave", "xmegaErase", "xmegaWriteMemory",
            "xmegaReadMemory", "xmegaCrc",
            # HVSP helpers/handlers are compiled for the shield frontend
            # only; the bare HVPP-only build must not link them (names
            # verified with avr-nm -C on the shield ELF, absent from bare).
            "doubleTransfer", "toggleSCI", "hvspWaitReady", "validateHvsp",
            "handleEnterProgmodeHvsp", "handleLeaveProgmodeHvsp",
            "handleChipEraseHvsp", "handleProgramFlashHvsp",
            "handleReadFlashHvsp", "handleProgramEepromHvsp",
            "handleReadEepromHvsp", "handleProgramFuseHvsp",
            "handleReadFuseHvsp", "handleProgramLockHvsp",
            "handleReadLockHvsp", "handleReadSignatureHvsp",
            "handleReadOsccalHvsp",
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
    cmd = [pio, "run", "-e", "shield", "-e", "bare_atmega64a"]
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
                    help="run `pio run -e shield -e bare_atmega64a` before checking")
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
    header = (f"{'env':<15} {'text':>6} {'data':>5} {'bss':>5} | {'flash':>7} {'limit':>7} "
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
        print(f"{env:<15} {text:>6} {data:>5} {bss:>5} | {flash:>7} {flash_limit:>7} "
              f"{flash - cfg['baseline_flash']:>+7} | {ram:>6} {ram_limit:>6} "
              f"{ram - cfg['baseline_ram']:>+6} | {status}")

    if failures:
        print("\nSize/symbol gate FAILED:")
        for f in failures:
            print("  - " + f)
        return 1
    print("\nSize/symbol gate PASSED (symbols OK for both envs).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
