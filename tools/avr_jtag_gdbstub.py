#!/usr/bin/env python3
"""GDB Remote Serial Protocol (RSP) stub/helper for ATmegaProg classic AVR
JTAG XPROG mode 1 (classic AVR variant, vendor JTAG OCD extension v1).

The firmware JTAG OCD engine exposes classic AVR on-chip debug operations
(IR 0x08 Force Break, 0x09 Run, 0x0A Execute AVR Instruction, 0x0B Access
OCD Registers, 0x0C AVR_RESET plus CPU data/register/flash/EEPROM access via
IR 0x0A/OCDR) through XPROG vendor subcommands 0x40..0x4F and the existing
memory commands.  This tool is the host-side GDB stub that owns software
breakpoints (AVR BREAK opcode 0x9598 written into flash through the existing
page read-modify-write path), allocates the four AVR hardware comparators
(PSB0, PSB1, PDMSB, PDSB; data watchpoints use PDMSB/PDSB), and translates
GDB RSP packets to the firmware protocol.

Wire protocol details and primary references are in docs/protocol-reference.md.
This tool is host-side only; it never accesses firmware internals.  Hardware
use requires an explicit --allow-debug flag because debugging can write flash
(breakpoint opcodes) and control target execution. Serial opens keep DTR/RTS
deasserted before open; --baud defaults to 115200 for stock 16U2 firmware,
or pass --baud 1000000 for the custom 1 Mbaud full-duplex 16U2 bridge.

Examples:
  python tools/avr_jtag_gdbstub.py --self-test
  # Firmware ENTER auto-detects the classic AVR JTAG IDCODE and applies its
  # built-in table (ATmega128: OCDR 0x22, extended-data SPMCSR 0x68, SREG/SP,
  # EEPROM regs 0x1F/0x1E/0x1C/0x1D, RAMPZ 0x3B, 256-byte pages); do NOT send
  # register/page SET_PARAM overrides for table parts:
  python tools/avr_jtag_gdbstub.py --port COM5 --tcp 3333 --allow-debug \
      --flash-size 131072
  # Explicit overrides remain available for custom/unknown Atmel IDCODEs
  # (only supplied options are sent before OCD_ENTER):
  python tools/avr_jtag_gdbstub.py --port COM5 --tcp 3333 --allow-debug \
      --flash-size 131072 --flash-page 256 --ocdr 0x22 \
      --eeprom-regs 0x1F,0x1E,0x1C,0x1D --rampz 0x3B --spm-pc 0xFF80
"""

from __future__ import annotations

import argparse
import queue
import socket
import sys
import threading
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PY_DIR = ROOT / "test" / "py"
if str(PY_DIR) not in sys.path:
    sys.path.insert(0, str(PY_DIR))

import stk500v2 as s  # noqa: E402

CMD_XPROG = 0x50
CMD_XPROG_SETMODE = 0x51
XPRG_MODE_JTAG = 1
XPRG_JTAG_VARIANT_CLASSIC = 1

XPRG_CMD_ENTER_PROGMODE = 0x01
XPRG_CMD_LEAVE_PROGMODE = 0x02
XPRG_CMD_WRITE_MEM = 0x04
XPRG_CMD_READ_MEM = 0x05
XPRG_CMD_SET_PARAM = 0x07
XPRG_CMD_GET_DEVICE = 0x11

XPRG_CMD_JTAG_OCD_GET_STATUS = 0x40
XPRG_CMD_JTAG_OCD_HALT = 0x41
XPRG_CMD_JTAG_OCD_CONTINUE = 0x42
XPRG_CMD_JTAG_OCD_STEP = 0x43
XPRG_CMD_JTAG_OCD_RESET = 0x44
XPRG_CMD_JTAG_OCD_READ_PC = 0x45
XPRG_CMD_JTAG_OCD_WRITE_PC = 0x46
XPRG_CMD_JTAG_OCD_RUN_TO = 0x47
XPRG_CMD_JTAG_OCD_SET_HWBP = 0x48
XPRG_CMD_JTAG_OCD_GET_HWBP = 0x49
XPRG_CMD_JTAG_OCD_READ_OCD_REG = 0x4A
XPRG_CMD_JTAG_OCD_WRITE_OCD_REG = 0x4B
XPRG_CMD_JTAG_OCD_EXEC_INSTR = 0x4C
XPRG_CMD_JTAG_OCD_WAIT_STOP = 0x4D
XPRG_CMD_JTAG_OCD_ENTER = 0x4E
XPRG_CMD_JTAG_OCD_LEAVE = 0x4F

XPRG_JTAG_FLAG_TIMERS = 0x01
XPRG_JTAG_FLAG_FLOW = 0x02
XPRG_JTAG_STATE_STOPPED = 0
XPRG_JTAG_STATE_RUNNING = 1
XPRG_JTAG_CAUSE_STOP = 0
XPRG_JTAG_CAUSE_SW_BREAK = 1
XPRG_JTAG_CAUSE_HWBP = 2
XPRG_JTAG_CAUSE_RESET = 3
XPRG_JTAG_CAUSE_STEP = 4
XPRG_JTAG_CAUSE_FLOW = 5
XPRG_JTAG_CAUSE_FORCE = 6

XPRG_JTAG_BP_MODE_OFF = 0
XPRG_JTAG_BP_MODE_PROGRAM = 1
XPRG_JTAG_BP_MODE_DATA_READ = 2
XPRG_JTAG_BP_MODE_DATA_WRITE = 3
XPRG_JTAG_BP_MODE_DATA_ACCESS = 4

XPRG_MEM_TYPE_DATA = 0
XPRG_MEM_TYPE_APPL = 1
XPRG_MEM_TYPE_BOOT = 2
XPRG_MEM_TYPE_EEPROM = 3
XPRG_MEM_TYPE_JTAG_REGS = 0x0B

XPRG_PARAM_JTAG_VARIANT = 0x09
XPRG_PARAM_JTAG_PAGESIZE = 0x0A
XPRG_PARAM_JTAG_OCDR_ADDR = 0x20
XPRG_PARAM_JTAG_SREG_ADDR = 0x21
XPRG_PARAM_JTAG_SPL_ADDR = 0x22
XPRG_PARAM_JTAG_SPH_ADDR = 0x23
XPRG_PARAM_JTAG_SPMCSR_ADDR = 0x24
XPRG_PARAM_JTAG_RAMPZ_ADDR = 0x25
XPRG_PARAM_JTAG_EEPROM_REGS = 0x26
XPRG_PARAM_JTAG_SPM_PC = 0x27
XPRG_PARAM_JTAG_SPM_DELAY_MS = 0x28
XPRG_PARAM_JTAG_EEPROM_DELAY_MS = 0x29
XPRG_PARAM_JTAG_EEPROM_PAGE_SIZE = 0x2A
XPRG_PARAM_JTAG_EEPROM_MODE = 0x2B
XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS = 0x2C
XPRG_PARAM_JTAG_OCD_REVISION = 0x2D

XPRG_ERR_OK = 0
BREAK_OPCODE = 0x9598
# Standard AVR GDB memory map: SRAM/data at 0x800000-0x80FFFF, EEPROM at
# 0x810000-0x81FFFF (each 64 KiB window); flash is below 0x800000.
DATA_SPACE_BASE = 0x800000
EEPROM_SPACE_BASE = 0x810000
RSP_MAX_PACKET = 4096

# GDB AVR register-packet layout: r0..r31, SREG, SPL, SPH, PCL, PCH, 0, 0 =
# 39 bytes; PC is a byte address (word PC * 2) in the AVR GDB target layout.
AVR_REG_BYTES = 39


class JtagOcdSessionError(RuntimeError):
    """Raised when an XPROG JTAG OCD transport/status error occurs."""


def _u16be(value: int) -> bytes:
    return bytes(((value >> 8) & 0xFF, value & 0xFF))


def _from_u16be(data: bytes) -> int:
    if len(data) < 2:
        raise JtagOcdSessionError("short 16-bit XPROG response")
    return (data[0] << 8) | data[1]


class XprogJtagOcdSession:
    """STK500v2/XPROG client for JTAG mode 1 classic AVR OCD extension."""

    def __init__(self, transport: s.Transport, timeout_ms: int = 2000) -> None:
        self.transport = transport
        self.client = s.Stk500v2Client(transport, timeout_ms=max(1, timeout_ms),
                                       check_seq=False)
        self.seq = 0
        self._variant_sent = False

    def _next_seq(self) -> int:
        value = self.seq
        self.seq = (self.seq + 1) & 0xFF
        return value

    def send(self, command: int, payload: bytes = b"") -> s.Frame:
        seq = self._next_seq()
        self.transport.send_bytes(s.Frame.request(seq, command, payload).encode())
        frame = self.client.receive_frame(timeout_ms=self.client.timeout_ms)
        if frame.seq != seq:
            raise JtagOcdSessionError(
                f"STK500v2 sequence mismatch: got 0x{frame.seq:02X}, "
                f"expected 0x{seq:02X}")
        return frame

    def setmode(self) -> None:
        frame = self.send(CMD_XPROG_SETMODE,
                          bytes((XPRG_MODE_JTAG,)))
        if frame.body != bytes((CMD_XPROG_SETMODE, s.STATUS_CMD_OK)):
            raise JtagOcdSessionError(f"SETMODE JTAG failed: {frame.body.hex()}")

    def xprog(self, subcmd: int, payload: bytes = b"") -> tuple[int, bytes]:
        frame = self.send(CMD_XPROG, bytes((subcmd,)) + payload)
        body = frame.body
        if len(body) < 3 or body[0] != CMD_XPROG or body[1] != subcmd:
            raise JtagOcdSessionError(
                f"malformed XPROG response 0x{subcmd:02X}: {body.hex()}")
        return body[2], body[3:]

    def xprog_ok(self, subcmd: int, payload: bytes = b"") -> bytes:
        status, data = self.xprog(subcmd, payload)
        if status != XPRG_ERR_OK:
            raise JtagOcdSessionError(
                f"XPROG subcmd 0x{subcmd:02X} status {status}")
        return data

    def set_param(self, param: int, value: bytes) -> None:
        self.xprog_ok(XPRG_CMD_SET_PARAM, bytes((param,)) + value)

    def _ensure_variant(self) -> None:
        # Classic AVR variant selection is required before ENTER and is not
        # a per-device register/page override.
        if not self._variant_sent:
            self.set_param(XPRG_PARAM_JTAG_VARIANT,
                           bytes((XPRG_JTAG_VARIANT_CLASSIC,)))
            self._variant_sent = True

    def configure(self, *, flash_page: int | None = None,
                  ocdr: int | None = None, sreg: int | None = None,
                  spl: int | None = None, sph: int | None = None,
                  spmcsr: int | None = None, rampz: int | None = None,
                  eeprom_regs: bytes | None = None,
                  spm_pc: int | None = None,
                  spm_delay_ms: int | None = None,
                  eep_delay_ms: int | None = None,
                  eep_page_size: int | None = None,
                  eep_mode: int | None = None,
                  eep_timeout_ms: int | None = None,
                  ocd_revision: int | None = None) -> None:
        """Send only explicitly supplied register/page overrides before
        ENTER; None leaves the firmware IDCODE auto-detection table value
        untouched. Variant 1 (classic AVR) is always selected."""
        self._ensure_variant()
        if flash_page is not None:
            self.set_param(XPRG_PARAM_JTAG_PAGESIZE, _u16be(flash_page))
        if ocdr is not None:
            self.set_param(XPRG_PARAM_JTAG_OCDR_ADDR, bytes((ocdr,)))
        if sreg is not None:
            self.set_param(XPRG_PARAM_JTAG_SREG_ADDR, bytes((sreg,)))
        if spl is not None:
            self.set_param(XPRG_PARAM_JTAG_SPL_ADDR, bytes((spl,)))
        if sph is not None:
            self.set_param(XPRG_PARAM_JTAG_SPH_ADDR, bytes((sph,)))
        if spmcsr is not None:
            self.set_param(XPRG_PARAM_JTAG_SPMCSR_ADDR, bytes((spmcsr,)))
        if rampz is not None:
            self.set_param(XPRG_PARAM_JTAG_RAMPZ_ADDR, bytes((rampz,)))
        if eeprom_regs is not None:
            self.set_param(XPRG_PARAM_JTAG_EEPROM_REGS, eeprom_regs)
        if spm_pc is not None:
            self.set_param(XPRG_PARAM_JTAG_SPM_PC, _u16be(spm_pc))
        if spm_delay_ms is not None:
            self.set_param(XPRG_PARAM_JTAG_SPM_DELAY_MS,
                           bytes((spm_delay_ms,)))
        if eep_delay_ms is not None:
            self.set_param(XPRG_PARAM_JTAG_EEPROM_DELAY_MS,
                           bytes((eep_delay_ms,)))
        if eep_page_size is not None:
            self.set_param(XPRG_PARAM_JTAG_EEPROM_PAGE_SIZE,
                           _u16be(eep_page_size))
        if eep_mode is not None:
            self.set_param(XPRG_PARAM_JTAG_EEPROM_MODE, bytes((eep_mode,)))
        if eep_timeout_ms is not None:
            self.set_param(XPRG_PARAM_JTAG_EEPROM_READY_TIMEOUT_MS,
                           _u16be(eep_timeout_ms))
        if ocd_revision is not None:
            self.set_param(XPRG_PARAM_JTAG_OCD_REVISION,
                           bytes((ocd_revision,)))

    def enter(self) -> None:
        self.setmode()
        self._ensure_variant()
        self.xprog_ok(XPRG_CMD_JTAG_OCD_ENTER)

    def get_device(self) -> tuple[int, int, str]:
        data = self.xprog_ok(XPRG_CMD_GET_DEVICE)
        if len(data) < 23:
            raise JtagOcdSessionError("short GET_DEVICE response")
        kind = data[0]
        idx = (data[1] << 8) | data[2]
        name = data[3:23].split(b"\x00", 1)[0].decode("ascii", "replace")
        return kind, idx, name

    def leave(self) -> None:
        self.xprog_ok(XPRG_CMD_JTAG_OCD_LEAVE)

    def read_mem(self, mem_type: int, address: int, length: int) -> bytes:
        data = self.xprog_ok(
            XPRG_CMD_READ_MEM,
            bytes((mem_type,)) + address.to_bytes(4, "big") +
            _u16be(length))
        if len(data) != length:
            raise JtagOcdSessionError(
                f"READ_MEM returned {len(data)} bytes, expected {length}")
        return data

    def write_mem(self, mem_type: int, write_mode: int, address: int,
                  data: bytes) -> None:
        self.xprog_ok(
            XPRG_CMD_WRITE_MEM,
            bytes((mem_type, write_mode)) +
            address.to_bytes(4, "big") + _u16be(len(data)) + data)

    def _ocd(self, subcmd: int, payload: bytes = b"") -> bytes:
        return self.xprog_ok(subcmd, payload)

    @staticmethod
    def _status(data: bytes) -> tuple[int, int, int]:
        if len(data) < 4:
            raise JtagOcdSessionError("short JTAG OCD status record")
        return data[0], data[1], (data[2] << 8) | data[3]

    def get_status(self) -> tuple[int, int, int]:
        return self._status(self._ocd(XPRG_CMD_JTAG_OCD_GET_STATUS))

    def halt(self) -> tuple[int, int, int]:
        return self._status(self._ocd(XPRG_CMD_JTAG_OCD_HALT))

    def continue_(self, flags: int = 0,
                  wait_ms: int = 100) -> tuple[int, int, int]:
        return self._status(self._ocd(
            XPRG_CMD_JTAG_OCD_CONTINUE,
            bytes((flags,)) + _u16be(wait_ms)))

    def step(self, flags: int = 0) -> tuple[int, int, int]:
        return self._status(self._ocd(XPRG_CMD_JTAG_OCD_STEP, bytes((flags,))))

    def reset(self) -> tuple[int, int, int]:
        return self._status(self._ocd(XPRG_CMD_JTAG_OCD_RESET))

    def read_pc(self) -> int:
        return _from_u16be(self._ocd(XPRG_CMD_JTAG_OCD_READ_PC))

    def write_pc(self, word_pc: int) -> None:
        self._ocd(XPRG_CMD_JTAG_OCD_WRITE_PC, _u16be(word_pc))

    def run_to(self, flags: int, word_addr: int,
               wait_ms: int = 100) -> tuple[int, int, int]:
        return self._status(self._ocd(
            XPRG_CMD_JTAG_OCD_RUN_TO,
            bytes((flags,)) + _u16be(word_addr) + _u16be(wait_ms)))

    def set_hwbp(self, slot: int, mode: int, addr: int = 0,
                 mask: int = 0) -> None:
        self._ocd(XPRG_CMD_JTAG_OCD_SET_HWBP,
                  bytes((slot, mode)) + _u16be(addr) + _u16be(mask))

    def get_hwbp(self, slot: int) -> tuple[int, int, int]:
        data = self._ocd(XPRG_CMD_JTAG_OCD_GET_HWBP, bytes((slot,)))
        if len(data) < 5:
            raise JtagOcdSessionError("short GET_HWBP response")
        return data[0], (data[1] << 8) | data[2], (data[3] << 8) | data[4]

    def read_ocd_reg(self, reg: int) -> int:
        return _from_u16be(self._ocd(XPRG_CMD_JTAG_OCD_READ_OCD_REG,
                                     bytes((reg,))))

    def write_ocd_reg(self, reg: int, value: int) -> None:
        self._ocd(XPRG_CMD_JTAG_OCD_WRITE_OCD_REG,
                  bytes((reg,)) + _u16be(value))

    def exec_instr(self, opcode: int) -> tuple[int, int, int]:
        return self._status(self._ocd(XPRG_CMD_JTAG_OCD_EXEC_INSTR,
                                      _u16be(opcode)))

    def wait_stop(self, wait_ms: int) -> tuple[int, int, int]:
        return self._status(self._ocd(XPRG_CMD_JTAG_OCD_WAIT_STOP,
                                      _u16be(wait_ms)))


def _two_word_opcode(op: int) -> bool:
    return (((op & ~0x01F0) == 0x9000) or ((op & ~0x01F0) == 0x9200) or
            ((op & 0xFE0E) == 0x940C) or ((op & 0xFE0E) == 0x940E))


class JtagGdbStub:
    """GDB Remote Serial Protocol command handler over a JTAG OCD session."""

    def __init__(self, session, *, flash_size: int = 32768,
                 flash_page: int = 128, sreg_addr: int = 0x5F,
                 spl_addr: int = 0x5D, sph_addr: int = 0x5E,
                 wait_ms: int = 100, log=print) -> None:
        self.session = session
        self.flash_size = flash_size
        self.flash_page = flash_page
        self.sreg_addr = sreg_addr
        self.spl_addr = spl_addr
        self.sph_addr = sph_addr
        self.wait_ms = wait_ms
        self.log = log
        self.regs = bytearray(32)
        self.sreg = 0
        self.spl = 0
        self.sph = 0
        self.pc_word = 0
        self.sw_breakpoints: dict[int, int] = {}  # word addr -> original word
        # slot -> (kind, key) where kind is 'prog' or ('data', mode, addr)
        self.hw_slots: dict[int, tuple] = {}
        self.interrupt_requested = False
        self.leaving = False

    # ---- low-level state -------------------------------------------------
    def refresh_state(self) -> None:
        regs = self.session.read_mem(XPRG_MEM_TYPE_JTAG_REGS, 0, 32)
        pc = self.session.read_pc()
        io = self.session.read_mem(XPRG_MEM_TYPE_DATA, self.spl_addr, 3) \
            if self.sph_addr == self.spl_addr + 1 else b"\x00\x00\x00"
        sreg = self.session.read_mem(XPRG_MEM_TYPE_DATA, self.sreg_addr, 1)[0]
        self.regs = bytearray(regs)
        self.pc_word = pc
        self.spl = io[0]
        self.sph = io[1]
        self.sreg = sreg

    def _data_read(self, addr: int, length: int) -> bytes:
        out = bytearray()
        done = 0
        while done < length:
            n = min(128, length - done)
            out += self.session.read_mem(XPRG_MEM_TYPE_DATA, addr + done, n)
            done += n
        return bytes(out)

    def _data_write(self, addr: int, data: bytes) -> None:
        done = 0
        while done < len(data):
            n = min(128, len(data) - done)
            self.session.write_mem(XPRG_MEM_TYPE_DATA, 0, addr + done,
                                   data[done:done + n])
            done += n

    def _flash_read(self, byte_addr: int, length: int) -> bytes:
        out = bytearray()
        done = 0
        while done < length:
            n = min(64, length - done)
            out += self.session.read_mem(XPRG_MEM_TYPE_APPL,
                                         byte_addr + done, n)
            done += n
        return bytes(out)

    def _flash_write(self, byte_addr: int, data: bytes) -> None:
        done = 0
        while done < len(data):
            addr = byte_addr + done
            off = addr % self.flash_page
            n = min(self.flash_page - off, len(data) - done)
            # Firmware accepts partial/unaligned in-page writes (RMW);
            # multi-page writes are split here.
            self.session.write_mem(XPRG_MEM_TYPE_APPL, 0, addr,
                                   data[done:done + n])
            done += n

    def _eeprom_read(self, addr: int, length: int) -> bytes:
        out = bytearray()
        done = 0
        while done < length:
            n = min(64, length - done)
            out += self.session.read_mem(XPRG_MEM_TYPE_EEPROM,
                                         addr + done, n)
            done += n
        return bytes(out)

    def _eeprom_write(self, addr: int, data: bytes) -> None:
        done = 0
        while done < len(data):
            n = min(64, len(data) - done)
            self.session.write_mem(XPRG_MEM_TYPE_EEPROM, 0, addr + done,
                                   data[done:done + n])
            done += n

    # ---- breakpoints ----------------------------------------------------
    def _write_flash_word(self, word_addr: int, word: int) -> None:
        self._flash_write(word_addr * 2,
                          bytes((word & 0xFF, (word >> 8) & 0xFF)))

    def _read_flash_word(self, word_addr: int) -> int:
        b = self._flash_read(word_addr * 2, 2)
        return b[0] | (b[1] << 8)

    def insert_sw_breakpoint(self, byte_addr: int) -> bool:
        if byte_addr & 1 or byte_addr < 0 or byte_addr >= self.flash_size:
            return False
        word = byte_addr // 2
        if word in self.sw_breakpoints:
            return True
        original = self._read_flash_word(word)
        if original == BREAK_OPCODE:
            self.sw_breakpoints[word] = original
            return True
        self._write_flash_word(word, BREAK_OPCODE)
        self.sw_breakpoints[word] = original
        return True

    def remove_sw_breakpoint(self, byte_addr: int) -> bool:
        if byte_addr & 1 or byte_addr < 0 or byte_addr >= self.flash_size:
            return False
        word = byte_addr // 2
        original = self.sw_breakpoints.pop(word, None)
        if original is None:
            return True
        self._write_flash_word(word, original)
        return True

    def clear_sw_breakpoints(self) -> None:
        for word in list(self.sw_breakpoints):
            self._write_flash_word(word, self.sw_breakpoints.pop(word))

    def _at_sw_breakpoint(self) -> bool:
        return (self.pc_word in self.sw_breakpoints and
                self._read_flash_word(self.pc_word) == BREAK_OPCODE)

    def _alloc_slot(self, prefer: tuple[int, ...]) -> int | None:
        for slot in prefer:
            if slot not in self.hw_slots:
                return slot
        return None

    def _remove_hw_slot(self, slot: int) -> None:
        self.hw_slots.pop(slot, None)
        self.session.set_hwbp(slot, XPRG_JTAG_BP_MODE_OFF, 0, 0)

    def clear_hw_breakpoints(self) -> None:
        for slot in list(self.hw_slots):
            self._remove_hw_slot(slot)

    def insert_hw_breakpoint(self, byte_addr: int) -> bool:
        if byte_addr & 1 or byte_addr < 0 or byte_addr >= self.flash_size:
            return False
        word = byte_addr // 2
        key = ("prog", word)
        if key in self.hw_slots.values():
            return True
        slot = self._alloc_slot((0, 1, 2, 3))
        if slot is None:
            return False
        try:
            self.session.set_hwbp(slot, XPRG_JTAG_BP_MODE_PROGRAM, word, 0)
        except JtagOcdSessionError:
            return False
        self.hw_slots[slot] = key
        return True

    def remove_hw_breakpoint(self, byte_addr: int) -> bool:
        if byte_addr & 1 or byte_addr < 0 or byte_addr >= self.flash_size:
            return False
        key = ("prog", byte_addr // 2)
        for slot, val in list(self.hw_slots.items()):
            if val == key:
                self._remove_hw_slot(slot)
                return True
        return True

    def insert_watchpoint(self, addr: int, kind: int, data_mode: int) -> bool:
        # The AVR hardware comparators compare an address only; support
        # single-byte watchpoints (kind must be 1).
        if addr < 0 or addr > 0xFFFFFFFF or kind != 1:
            return False
        data_addr = ((addr - DATA_SPACE_BASE) & 0xFFFF
                     if addr >= DATA_SPACE_BASE else addr & 0xFFFF)
        key = ("data", data_mode, data_addr)
        if key in self.hw_slots.values():
            return True
        slot = self._alloc_slot((2, 3))
        if slot is None:
            return False
        try:
            self.session.set_hwbp(slot, data_mode, data_addr, 0)
        except JtagOcdSessionError:
            return False
        self.hw_slots[slot] = key
        return True

    def remove_watchpoint(self, addr: int, data_mode: int) -> bool:
        if addr < 0 or addr > 0xFFFFFFFF:
            return False
        data_addr = ((addr - DATA_SPACE_BASE) & 0xFFFF
                     if addr >= DATA_SPACE_BASE else addr & 0xFFFF)
        key = ("data", data_mode, data_addr)
        for slot, val in list(self.hw_slots.items()):
            if val == key:
                self._remove_hw_slot(slot)
                return True
        return True

    def _step_one(self, over_breakpoint: bool) -> None:
        if over_breakpoint and self._at_sw_breakpoint():
            original = self.sw_breakpoints[self.pc_word]
            if not _two_word_opcode(original) and original != BREAK_OPCODE:
                self.session.write_pc(self.pc_word)
                self.session.exec_instr(original)
            else:
                word = self.pc_word
                self._write_flash_word(word, original)
                self.session.write_pc(word)
                self.session.step(0)
                self._write_flash_word(word, BREAK_OPCODE)
        else:
            self.session.write_pc(self.pc_word)
            self.session.step(0)
        self.refresh_state()

    # ---- RSP command handling ------------------------------------------
    def _hex(self, data: bytes) -> str:
        return data.hex()

    def _unescape_mem(self, text: str) -> bytes:
        out = bytearray()
        i = 0
        raw = bytes.fromhex(text)
        while i < len(raw):
            if raw[i] == 0x7D and i + 1 < len(raw):
                out.append(raw[i + 1] ^ 0x20)
                i += 2
            else:
                out.append(raw[i])
                i += 1
        return bytes(out)

    def _stop_reply(self, cause: int) -> str:
        if cause == XPRG_JTAG_CAUSE_HWBP:
            return "T05hwbreak:;"
        if cause == XPRG_JTAG_CAUSE_SW_BREAK:
            return "T05swbreak:;"
        if self.pc_word in self.sw_breakpoints and \
                self._read_flash_word(self.pc_word) == BREAK_OPCODE:
            return "T05swbreak:;"
        return "S05"

    def handle_command(self, cmd: str) -> str:
        try:
            return self._handle_command(cmd)
        except (ValueError, IndexError, OverflowError, TypeError,
                UnicodeError):
            return "E01"

    def _handle_command(self, cmd: str) -> str:
        if cmd == "":
            return ""
        c = cmd[0]
        if c == "?":
            return "S05"
        if c == "q":
            if cmd.startswith("qSupported"):
                return "PacketSize=400;swbreak+;hwbreak+"
            if cmd == "qAttached":
                return "1"
            if cmd == "qOffsets":
                return "Text=0;Data=0"
            if cmd == "qTStatus":
                return ""
            return ""
        if cmd in ("Hg0", "Hc0", "Hc-1", "H"):
            return "OK"
        if c == "v":
            return ""
        if c == "g":
            self.refresh_state()
            pc_bytes = (self.pc_word * 2) & 0xFFFF
            payload = bytearray(self.regs)
            payload += bytes((self.sreg, self.spl, self.sph,
                              pc_bytes & 0xFF, (pc_bytes >> 8) & 0xFF,
                              0, 0))
            return self._hex(bytes(payload))
        if c == "G":
            try:
                raw = bytes.fromhex(cmd[1:])
            except ValueError:
                return "E01"
            if len(raw) < 32:
                return "E01"
            self.session.write_mem(XPRG_MEM_TYPE_JTAG_REGS, 0, 0, raw[:32])
            self.regs = bytearray(raw[:32])
            if len(raw) >= 35:
                self.sreg = raw[32]
                self.spl = raw[33]
                self.sph = raw[34]
                self._data_write(self.spl_addr, bytes((self.spl, self.sph)))
                self._data_write(self.sreg_addr, bytes((self.sreg,)))
            if len(raw) >= 37:
                pc_bytes = raw[35] | (raw[36] << 8)
                self.pc_word = pc_bytes // 2
                self.session.write_pc(self.pc_word)
            self.refresh_state()
            return "OK"
        if c == "m":
            try:
                addr_s, len_s = cmd[1:].split(",")
                addr, length = int(addr_s, 16), int(len_s, 16)
            except ValueError:
                return "E01"
            if length <= 0:
                return ""
            if addr < 0:
                return "E01"
            if addr < DATA_SPACE_BASE:
                if addr + length > self.flash_size:
                    return "E01"
                return self._hex(self._flash_read(addr, length))
            if DATA_SPACE_BASE <= addr < EEPROM_SPACE_BASE:
                data_addr = addr - DATA_SPACE_BASE
                if data_addr + length > 0x10000:
                    return "E01"
                return self._hex(self._data_read(data_addr, length))
            if EEPROM_SPACE_BASE <= addr < EEPROM_SPACE_BASE + 0x10000:
                eep_addr = addr - EEPROM_SPACE_BASE
                if eep_addr + length > 0x10000:
                    return "E01"
                return self._hex(self._eeprom_read(eep_addr, length))
            return "E01"  # 0x82xxxx reserved/unknown space
        if c == "M":
            try:
                head, hexdata = cmd[1:].split(":", 1)
                addr_s, len_s = head.split(",")
                addr, length = int(addr_s, 16), int(len_s, 16)
                data = self._unescape_mem(hexdata)
            except ValueError:
                return "E01"
            if addr < 0 or length < 0 or len(data) != length:
                return "E01"
            if addr < DATA_SPACE_BASE:
                if addr + length > self.flash_size:
                    return "E01"
                self._flash_write(addr, data)
            elif DATA_SPACE_BASE <= addr < EEPROM_SPACE_BASE:
                data_addr = addr - DATA_SPACE_BASE
                if data_addr + length > 0x10000:
                    return "E01"
                self._data_write(data_addr, data)
            elif EEPROM_SPACE_BASE <= addr < EEPROM_SPACE_BASE + 0x10000:
                eep_addr = addr - EEPROM_SPACE_BASE
                if eep_addr + length > 0x10000:
                    return "E01"
                self._eeprom_write(eep_addr, data)
            else:
                return "E01"
            return "OK"
        if c == "Z" or c == "z":
            try:
                parts = cmd[1:].split(",")
                bp_type = int(parts[0])
                addr = int(parts[1], 16)
                kind = int(parts[2], 16) if len(parts) > 2 else 1
            except (ValueError, IndexError):
                return "E01"
            if addr < 0:
                return "E01"
            if bp_type == 0:  # software breakpoint
                if c == "Z":
                    return "OK" if self.insert_sw_breakpoint(addr) else "E01"
                return "OK" if self.remove_sw_breakpoint(addr) else "E01"
            if bp_type == 1:  # hardware program comparator (4 slots)
                if c == "Z":
                    return "OK" if self.insert_hw_breakpoint(addr) else "E01"
                return "OK" if self.remove_hw_breakpoint(addr) else "E01"
            if bp_type in (2, 3, 4):  # watchpoints: write/read/access
                data_mode = {2: XPRG_JTAG_BP_MODE_DATA_WRITE,
                             3: XPRG_JTAG_BP_MODE_DATA_READ,
                             4: XPRG_JTAG_BP_MODE_DATA_ACCESS}[bp_type]
                if c == "Z":
                    return ("OK" if self.insert_watchpoint(addr, kind,
                                                           data_mode)
                            else "E01")
                return ("OK" if self.remove_watchpoint(addr, data_mode)
                        else "E01")
            return ""
        if c == "s" or c == "S":
            self.refresh_state()
            try:
                self._step_one(True)
            except JtagOcdSessionError:
                return "E01"
            if self.pc_word in self.sw_breakpoints and \
                    self._read_flash_word(self.pc_word) == BREAK_OPCODE:
                return "T05swbreak:;"
            return "S05"
        if c == "c" or c == "C":
            self.refresh_state()
            try:
                if self._at_sw_breakpoint():
                    self._step_one(True)
                    if self._at_sw_breakpoint():
                        return "T05swbreak:;"
                state, cause, pc = self.session.continue_(0, self.wait_ms)
                self.pc_word = pc
                while state == XPRG_JTAG_STATE_RUNNING:
                    if self.interrupt_requested:
                        self.interrupt_requested = False
                        self.session.halt()
                        self.refresh_state()
                        return "S02"
                    state, cause, pc = self.session.wait_stop(self.wait_ms)
                    self.pc_word = pc
                self.refresh_state()
            except JtagOcdSessionError:
                return "E01"
            return self._stop_reply(cause)
        if c == "R":
            try:
                self.session.reset()
                self.refresh_state()
            except JtagOcdSessionError:
                return "E01"
            return "OK"
        if c == "D":
            try:
                self.clear_sw_breakpoints()
                self.clear_hw_breakpoints()
                self.session.leave()
                self.leaving = True
            except JtagOcdSessionError:
                return "E01"
            return "OK"
        if c == "k":
            try:
                self.clear_sw_breakpoints()
                self.clear_hw_breakpoints()
                self.session.leave()
            except JtagOcdSessionError:
                pass
            self.leaving = True
            return "OK"
        return ""

    @staticmethod
    def frame_reply(payload: str) -> bytes:
        body = payload.encode("ascii")
        checksum = sum(body) & 0xFF
        return b"$" + body + f"#{checksum:02x}".encode("ascii")

    def handle_packet(self, packet_body: bytes) -> bytes:
        ack = b""
        if packet_body == b"\x03":
            self.interrupt_requested = True
            return ack
        return b"+" + self.frame_reply(
            self.handle_command(packet_body.decode("ascii", "replace")))


class _SelfTestJtagSession:
    """In-memory fake JTAG OCD firmware session used by --self-test/tests."""

    def __init__(self, flash_size: int = 32768, flash_page: int = 128) -> None:
        self.flash = bytearray(b"\xff" * flash_size)
        self.data = bytearray(0x10000)
        self.eeprom = bytearray(b"\xff" * 0x10000)
        self.regs = bytearray(32)
        self.pc = 0
        self.flash_page = flash_page
        self.running = False
        self.stop_cause = XPRG_JTAG_CAUSE_STOP
        self.hw = {i: [XPRG_JTAG_BP_MODE_OFF, 0, 0] for i in range(4)}
        self.ocd_regs = {i: 0 for i in range(16)}
        self.left = False
        self.instr = 0

    def set_word(self, word_addr: int, opcode: int) -> None:
        self.flash[word_addr * 2] = opcode & 0xFF
        self.flash[word_addr * 2 + 1] = (opcode >> 8) & 0xFF

    def read_mem(self, mem_type: int, address: int, length: int) -> bytes:
        if mem_type == XPRG_MEM_TYPE_JTAG_REGS:
            return bytes(self.regs[address:address + length])
        if mem_type == XPRG_MEM_TYPE_DATA:
            return bytes(self.data[address:address + length])
        if mem_type in (XPRG_MEM_TYPE_APPL, XPRG_MEM_TYPE_BOOT):
            return bytes(self.flash[address:address + length])
        if mem_type == XPRG_MEM_TYPE_EEPROM:
            return bytes(self.eeprom[address:address + length])
        raise JtagOcdSessionError("bad mem type")

    def write_mem(self, mem_type: int, write_mode: int, address: int,
                  data: bytes) -> None:
        del write_mode
        if mem_type == XPRG_MEM_TYPE_JTAG_REGS:
            self.regs[address:address + len(data)] = data
            return
        if mem_type == XPRG_MEM_TYPE_DATA:
            self.data[address:address + len(data)] = data
            return
        if mem_type in (XPRG_MEM_TYPE_APPL, XPRG_MEM_TYPE_BOOT):
            end = address + len(data)
            if address // self.flash_page != (end - 1) // self.flash_page:
                raise JtagOcdSessionError("cross-page flash write")
            self.flash[address:end] = data
            return
        if mem_type == XPRG_MEM_TYPE_EEPROM:
            self.eeprom[address:address + len(data)] = data
            return
        raise JtagOcdSessionError("bad mem type")

    def read_pc(self) -> int:
        return self.pc

    def write_pc(self, word_pc: int) -> None:
        self.pc = word_pc & 0xFFFF

    def _status(self, state: int,
                cause: int | None = None) -> tuple[int, int, int]:
        return state, (self.stop_cause if cause is None else cause), self.pc

    def set_hwbp(self, slot: int, mode: int, addr: int = 0,
                 mask: int = 0) -> None:
        if slot < 0 or slot > 3 or mode > 8:
            raise JtagOcdSessionError("bad hwbp slot/mode")
        if slot == 3 and mode >= 5:
            if self.hw[2][0] != 0:
                raise JtagOcdSessionError("PDMSB is range mask")
        if slot == 2 and mode not in (0, 1, 2, 3, 4):
            raise JtagOcdSessionError("bad PDMSB mode")
        self.hw[slot] = [mode, addr & 0xFFFF, mask & 0xFFFF]

    def get_hwbp(self, slot: int) -> tuple[int, int, int]:
        if slot < 0 or slot > 3:
            raise JtagOcdSessionError("bad hwbp slot")
        return tuple(self.hw[slot])

    def get_status(self) -> tuple[int, int, int]:
        state = (XPRG_JTAG_STATE_RUNNING if self.running
                 else XPRG_JTAG_STATE_STOPPED)
        return self._status(state)

    def read_ocd_reg(self, reg: int) -> int:
        if reg < 0 or reg > 0x0F:
            raise JtagOcdSessionError("bad ocd reg")
        if reg == 8:
            bcr = 0
            for i, vals in self.hw.items():
                mode = vals[0]
                if i == 0 and mode == 1:
                    bcr |= 0x0800
                elif i == 1 and mode == 1:
                    bcr |= 0x0400
                elif i == 2 and mode != 0:
                    bcr |= 0x0100
                elif i == 3 and mode != 0:
                    bcr |= 0x0080
            return bcr
        if reg == 9:
            return self.stop_cause
        return self.ocd_regs.get(reg, 0)

    def write_ocd_reg(self, reg: int, value: int) -> None:
        if reg < 0 or reg > 0x0F:
            raise JtagOcdSessionError("bad ocd reg")
        if reg in (0, 1, 2, 3):
            self.hw[reg][1] = value & 0xFFFF
        self.ocd_regs[reg] = value & 0xFFFF

    def run_to(self, flags: int, word_addr: int,
               wait_ms: int = 100) -> tuple[int, int, int]:
        del flags, wait_ms
        for slot in range(4):
            if self.hw[slot][0] == XPRG_JTAG_BP_MODE_OFF:
                old = list(self.hw[slot])
                self.hw[slot] = [XPRG_JTAG_BP_MODE_PROGRAM,
                                 word_addr & 0xFFFF, 0]
                st = self.continue_(0, 0)
                self.hw[slot] = old
                return st
        raise JtagOcdSessionError("all comparators busy")

    def _prog_bp_hit(self) -> bool:
        if self.hw[0][0] == 1 and self.pc == self.hw[0][1]:
            return True
        if self.hw[1][0] == 1 and self.pc == self.hw[1][1]:
            return True
        if self.hw[2][0] == 1 and self.pc == self.hw[2][1]:
            return True
        if self.hw[3][0] == 1 and self.pc == self.hw[3][1]:
            return True
        if self.hw[3][0] == 5:
            mask = self.hw[3][2]
            if ((self.pc ^ self.hw[3][1]) & (~mask & 0xFFFF)) == 0:
                return True
        return False

    def _data_bp_hit(self, addr: int, is_write: bool) -> bool:
        def mode_ok(code: int) -> bool:
            if code == 0:
                return not is_write
            if code == 1:
                return is_write
            if code == 2:
                return True
            return False
        # slot 2 (PDMSB) unless BMASK style range not modelled here
        if self.hw[2][0] in (2, 3, 4):
            if mode_ok(self.hw[2][0] - 2) and addr == self.hw[2][1]:
                return True
        if self.hw[3][0] in (2, 3, 4):
            if mode_ok(self.hw[3][0] - 2) and addr == self.hw[3][1]:
                return True
        if self.hw[3][0] in (6, 7, 8):
            mask = self.hw[3][2]
            if mode_ok((self.hw[3][0] - 4) - 2) and \
                    ((addr ^ self.hw[3][1]) & (~mask & 0xFFFF)) == 0:
                return True
        return False

    def _exec_op(self, op: int, check_data: bool = False) -> tuple[str, bool]:
        """Execute one instruction; returns (status, data_bp_hit)."""
        if op == 0x0000:
            self.pc = (self.pc + 1) & 0xFFFF
        elif (op & 0xF000) == 0xC000:  # RJMP
            k = op & 0x0FFF
            if k & 0x0800:
                k |= 0xF000
            k = k - 0x10000 if k >= 0x8000 else k
            self.pc = (self.pc + 1 + k) & 0xFFFF
        elif (op & 0xF000) == 0xE000:  # LDI
            rd = 16 + ((op >> 4) & 0x0F)
            k = ((op & 0x0F00) >> 4) | (op & 0x0F)
            self.regs[rd] = k
            self.pc = (self.pc + 1) & 0xFFFF
        elif (op & 0xFC00) == 0x2C00:  # MOV
            d = (op >> 4) & 0x1F
            r = (op & 0x0F) | ((op >> 5) & 0x10)
            self.regs[d] = self.regs[r]
            self.pc = (self.pc + 1) & 0xFFFF
        elif op == 0x930C:  # ST X, r16 (data write)
            addr = self.regs[26] | (self.regs[27] << 8)
            self.data[addr] = self.regs[16]
            self.pc = (self.pc + 1) & 0xFFFF
            if check_data and self._data_bp_hit(addr, True):
                return "ok", True
        elif op == 0x910C:  # LD r16, X (data read)
            addr = self.regs[26] | (self.regs[27] << 8)
            self.regs[16] = self.data[addr]
            self.pc = (self.pc + 1) & 0xFFFF
            if check_data and self._data_bp_hit(addr, False):
                return "ok", True
        elif (op & 0xFE0E) == 0x940C:  # JMP (2-word handled by PC)
            # handled in caller (fetches operand word)
            self.pc = (self.pc + 2) & 0xFFFF
        else:
            self.pc = (self.pc + 1) & 0xFFFF
        return "ok", False

    def _execute_one(self) -> str:
        op = self.flash[self.pc * 2] | (self.flash[self.pc * 2 + 1] << 8)
        if op == BREAK_OPCODE:
            return "break"
        if (op & 0xFE0E) == 0x940C:  # JMP k: operand is next flash word
            nxt = self.pc + 1
            k = (self.flash[nxt * 2] | (self.flash[nxt * 2 + 1] << 8))
            self.pc = k
            return "ok"
        self._exec_op(op)
        return "ok"

    def continue_(self, flags: int = 0,
                  wait_ms: int = 100) -> tuple[int, int, int]:
        del flags, wait_ms
        self.running = True
        for _ in range(10000):
            if self._prog_bp_hit():
                self.running = False
                self.stop_cause = XPRG_JTAG_CAUSE_HWBP
                return self._status(XPRG_JTAG_STATE_STOPPED)
            op = self.flash[self.pc * 2] | (self.flash[self.pc * 2 + 1] << 8)
            if op == BREAK_OPCODE:
                self.running = False
                self.stop_cause = XPRG_JTAG_CAUSE_SW_BREAK
                return self._status(XPRG_JTAG_STATE_STOPPED)
            if (op & 0xFE0E) == 0x940C:
                nxt = self.pc + 1
                self.pc = self.flash[nxt * 2] | (self.flash[nxt * 2 + 1] << 8)
                continue
            _, hit = self._exec_op(op, check_data=True)
            if hit:
                self.running = False
                self.stop_cause = XPRG_JTAG_CAUSE_HWBP
                return self._status(XPRG_JTAG_STATE_STOPPED)
        return self._status(XPRG_JTAG_STATE_RUNNING)

    def step(self, flags: int = 0) -> tuple[int, int, int]:
        del flags
        if not self._execute_one() == "ok":
            self.stop_cause = XPRG_JTAG_CAUSE_SW_BREAK
        else:
            self.stop_cause = XPRG_JTAG_CAUSE_STEP
        self.running = False
        return self._status(XPRG_JTAG_STATE_STOPPED)

    def exec_instr(self, opcode: int) -> tuple[int, int, int]:
        if _two_word_opcode(opcode) or opcode == BREAK_OPCODE:
            raise JtagOcdSessionError("illegal offline opcode")
        self._exec_op(opcode)
        self.stop_cause = XPRG_JTAG_CAUSE_STOP
        return self._status(XPRG_JTAG_STATE_STOPPED)

    def wait_stop(self, wait_ms: int) -> tuple[int, int, int]:
        del wait_ms
        return self._status(XPRG_JTAG_STATE_RUNNING)

    def halt(self) -> tuple[int, int, int]:
        if self.running:
            self.running = False
            self.stop_cause = XPRG_JTAG_CAUSE_FORCE
        return self._status(XPRG_JTAG_STATE_STOPPED)

    def reset(self) -> tuple[int, int, int]:
        self.pc = 0
        self.running = False
        self.stop_cause = XPRG_JTAG_CAUSE_RESET
        return self._status(XPRG_JTAG_STATE_STOPPED)

    def leave(self) -> None:
        self.left = True
        self.running = True


def run_self_test(log=print) -> None:
    dev = _SelfTestJtagSession()
    dev.set_word(0, 0x0000)  # nop
    dev.set_word(1, 0x0000)  # nop
    dev.set_word(2, 0x0000)  # nop
    dev.set_word(3, 0xCFFF)  # rjmp .
    stub = JtagGdbStub(dev, flash_size=32768, flash_page=128,
                       log=lambda _s: None)
    assert stub.handle_command("?") == "S05"
    assert stub.handle_command("qSupported").startswith("PacketSize=400")
    assert stub.handle_command("g").startswith("00" * 32)
    # Software breakpoint at byte address 4 (word 2).
    assert stub.handle_command("Z0,4,2") == "OK"
    assert dev.flash[4] == 0x98 and dev.flash[5] == 0x95
    dev.pc = 0
    assert stub.handle_command("c") == "T05swbreak:;"
    assert dev.pc == 2
    assert stub.handle_command("s") == "S05"
    assert dev.pc == 3
    assert stub.handle_command("z0,4,2") == "OK"
    assert dev.flash[4] == 0x00 and dev.flash[5] == 0x00
    # Hardware program comparator (slot 0 / PSB0).
    assert stub.handle_command("Z1,6,2") == "OK"
    assert dev.hw[0][0] == XPRG_JTAG_BP_MODE_PROGRAM and dev.hw[0][1] == 3
    dev.pc = 0
    assert stub.handle_command("c") == "T05hwbreak:;"
    assert dev.pc == 3
    assert stub.handle_command("z1,6,2") == "OK"
    # Four hardware comparator slots, fifth allocation fails.
    for addr in (2, 4, 6, 8):
        assert stub.handle_command(f"Z1,{addr:x},2") == "OK"
    assert stub.handle_command("Z1,a,2") == "E01"
    for addr in (2, 4, 6, 8):
        assert stub.handle_command(f"z1,{addr:x},2") == "OK"
    # Data watchpoint via PDSB/PDMSB (byte store at data address 0x100).
    dev.set_word(0, 0xE50A)  # ldi r16,0x5A
    dev.set_word(1, 0xE0B1)  # ldi r27,0x01
    dev.set_word(2, 0xE0A0)  # ldi r26,0x00 -> X=0x0100
    dev.set_word(3, 0x930C)  # st X,r16
    dev.set_word(4, 0xCFFF)  # rjmp .
    assert stub.handle_command("Z2,800100,1") == "OK"
    dev.pc = 0
    assert stub.handle_command("c") == "T05hwbreak:;"
    assert dev.pc == 4 and dev.data[0x100] == 0x5A
    assert stub.handle_command("z2,800100,1") == "OK"
    # Memory/register packet round trip.
    assert stub.handle_command("M800100,2:cafe") == "OK"
    assert stub.handle_command("m800100,2") == "cafe"
    assert stub.handle_command("R") == "OK"
    assert dev.pc == 0
    assert stub.handle_command("D") == "OK"
    assert dev.left
    log("JTAG GDB stub self-test OK")


class RspFramer:
    """Incremental GDB RSP packet framer with checksum validation.

    feed() returns ("packet", body) for a valid $body#xx frame,
    ("nack", b"") for a bad-checksum/oversized frame (server replies "-"),
    and ("interrupt", b"") for out-of-band 0x03 ctrl-C.
    """

    def __init__(self, max_packet: int = RSP_MAX_PACKET) -> None:
        self.max_packet = max_packet
        self._buf = bytearray()
        self._in_packet = False
        self._collect_chk = False
        self._chk = bytearray()

    def _reset(self) -> None:
        self._buf.clear()
        self._in_packet = False
        self._collect_chk = False
        self._chk.clear()

    def feed(self, data: bytes) -> list[tuple[str, bytes]]:
        events: list[tuple[str, bytes]] = []
        for b in data:
            if b == 0x03:
                self._reset()
                events.append(("interrupt", b""))
                continue
            if not self._in_packet:
                if b == ord("$"):
                    self._reset()
                    self._in_packet = True
                continue
            if self._collect_chk:
                self._chk.append(b)
                if len(self._chk) < 2:
                    continue
                body = bytes(self._buf)
                try:
                    got = int(self._chk.decode("ascii"), 16)
                except (ValueError, UnicodeDecodeError):
                    got = -1
                self._reset()
                if got == (sum(body) & 0xFF):
                    events.append(("packet", body))
                else:
                    events.append(("nack", b""))
                continue
            if b == ord("#"):
                self._collect_chk = True
                self._chk.clear()
                continue
            if len(self._buf) >= self.max_packet:
                self._reset()
                events.append(("nack", b""))
                continue
            self._buf.append(b)
        return events


def serve_gdb_tcp(stub: JtagGdbStub, listen_port: int,
                  host: str = "127.0.0.1", log=print) -> None:
    """Serve one GDB connection on a TCP port (RSP framing + ctrl-C)."""
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, listen_port))
    srv.listen(1)
    log(f"JTAG GDB stub listening on {host}:{listen_port}")
    try:
        conn, addr = srv.accept()
        log(f"GDB connected from {addr[0]}:{addr[1]}")
        q: queue.Queue[bytes] = queue.Queue()

        def reader() -> None:
            framer = RspFramer()
            while True:
                try:
                    data = conn.recv(4096)
                except OSError:
                    return
                if not data:
                    return
                for kind, payload in framer.feed(data):
                    if kind == "interrupt":
                        stub.interrupt_requested = True
                    elif kind == "nack":
                        try:
                            conn.sendall(b"-")
                        except OSError:
                            return
                    else:
                        q.put(payload)

        t = threading.Thread(target=reader, daemon=True)
        t.start()
        while True:
            try:
                body = q.get(timeout=0.5)
            except queue.Empty:
                if not t.is_alive():
                    break
                continue
            try:
                reply = stub.handle_command(body.decode("ascii", "replace"))
                conn.sendall(b"+" + JtagGdbStub.frame_reply(reply))
            except OSError:
                break
        try:
            conn.close()
        except OSError:
            pass
    finally:
        srv.close()


def _parse_ioreg_list(text: str) -> bytes:
    parts = [int(x, 0) for x in text.split(",")]
    if len(parts) != 4 or any(p < 0 or p > 0x3F for p in parts):
        raise argparse.ArgumentTypeError(
            "must be four comma-separated I/O addresses 0..0x3F")
    return bytes(parts)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="ATmegaProg classic AVR JTAG GDB RSP stub "
                    "(XPROG mode 1 + JTAG OCD vendor extension)")
    parser.add_argument("--self-test", action="store_true",
                        help="run the in-memory fake-target GDB stub test")
    parser.add_argument("--port", help="serial port (COMx / /dev/ttyUSBx)")
    parser.add_argument("--baud", type=int, default=115200,
                        help="serial baud rate: 115200 stock 16U2 (default) "
                             "or 1000000 custom 1 Mbaud 16U2 bridge; serial "
                             "opens keep DTR/RTS deasserted")
    parser.add_argument("--tcp", type=int, default=3333,
                        help="GDB TCP listen port (default 3333)")
    parser.add_argument("--allow-debug", action="store_true",
                        help="required for hardware: enables target control "
                             "and flash breakpoint writes")
    parser.add_argument("--flash-size", type=int, default=32768,
                        help="host GDB flash memory-map size (default 32768; "
                             "ATmega128 = 131072)")
    # Per-device register/page overrides default to None: default main() sends
    # NO SET_PARAM overrides before OCD_ENTER (only the required classic JTAG
    # variant), letting IDCODE auto-detection apply the firmware table.
    parser.add_argument("--flash-page", type=int, default=None,
                        help="override JTAG_PAGESIZE (default: firmware table)")
    parser.add_argument("--ocdr", type=lambda x: int(x, 0), default=None,
                        help="override OCDR I/O address (table: ATmega64/"
                             "ATmega128 0x22, ATmega16/32 0x31)")
    parser.add_argument("--sreg", type=lambda x: int(x, 0), default=None,
                        help="override SREG data-space address (I/O 0x3F + "
                             "0x20; host default 0x5F)")
    parser.add_argument("--spl", type=lambda x: int(x, 0), default=None,
                        help="override SPL data-space address (host default "
                             "0x5D)")
    parser.add_argument("--sph", type=lambda x: int(x, 0), default=None,
                        help="override SPH data-space address (host default "
                             "0x5E)")
    parser.add_argument("--eeprom-regs", type=_parse_ioreg_list,
                        default=None,
                        help="override EEARH,EEARL,EECR,EEDR I/O addresses")
    parser.add_argument("--spmcsr", type=lambda x: int(x, 0), default=None,
                        help="override low-I/O SPMCSR address (do not use for "
                             "ATmega128/64 extended-data SPMCSR 0x68)")
    parser.add_argument("--rampz", type=lambda x: int(x, 0), default=None,
                        help="override JTAG_RAMPZ_ADDR I/O address")
    parser.add_argument("--spm-pc", type=lambda x: int(x, 0), default=None,
                        help="override JTAG_SPM_PC word address")
    parser.add_argument("--spm-delay-ms", type=int, default=None,
                        help="override JTAG_SPM_DELAY_MS")
    parser.add_argument("--eep-delay-ms", type=int, default=None,
                        help="override JTAG_EEPROM_DELAY_MS")
    parser.add_argument("--eep-page-size", type=int, default=None,
                        help="override JTAG_EEPROM_PAGE_SIZE")
    parser.add_argument("--eep-mode", type=int, default=None,
                        help="override JTAG_EEPROM_MODE")
    parser.add_argument("--eep-timeout-ms", type=int, default=None,
                        help="override JTAG_EEPROM_READY_TIMEOUT_MS")
    parser.add_argument("--ocd-revision", type=int, choices=(1, 2, 3, 4),
                        default=None,
                        help="override JTAG_OCD_REVISION 1..4 (required for "
                             "an unknown Atmel IDCODE; default: table)")
    args = parser.parse_args(argv)

    if args.self_test:
        run_self_test()
        return 0
    if not args.port:
        parser.error("--port is required for hardware (or use --self-test)")
    if not args.allow_debug:
        parser.error("--allow-debug is required: the stub controls the target "
                     "and may write BREAK breakpoints into flash")
    try:
        transport = s.SerialTransport(args.port, baudrate=args.baud,
                                      timeout_s=1.0)
    except Exception as exc:  # pyserial/open errors
        print(f"ERROR: cannot open serial port {args.port}: {exc}",
              file=sys.stderr)
        return 2
    try:
        session = XprogJtagOcdSession(transport)
        # Send only explicitly supplied register/page overrides before
        # OCD_ENTER; default path relies on firmware IDCODE table selection.
        overrides: dict[str, object] = {}
        if args.flash_page is not None:
            overrides["flash_page"] = args.flash_page
        if args.ocdr is not None:
            overrides["ocdr"] = args.ocdr
        if args.sreg is not None:
            overrides["sreg"] = args.sreg - 0x20
        if args.spl is not None:
            overrides["spl"] = args.spl - 0x20
        if args.sph is not None:
            overrides["sph"] = args.sph - 0x20
        if args.eeprom_regs is not None:
            overrides["eeprom_regs"] = args.eeprom_regs
        if args.spmcsr is not None:
            overrides["spmcsr"] = args.spmcsr
        if args.rampz is not None:
            overrides["rampz"] = args.rampz
        if args.spm_pc is not None:
            overrides["spm_pc"] = args.spm_pc
        if args.spm_delay_ms is not None:
            overrides["spm_delay_ms"] = args.spm_delay_ms
        if args.eep_delay_ms is not None:
            overrides["eep_delay_ms"] = args.eep_delay_ms
        if args.eep_page_size is not None:
            overrides["eep_page_size"] = args.eep_page_size
        if args.eep_mode is not None:
            overrides["eep_mode"] = args.eep_mode
        if args.eep_timeout_ms is not None:
            overrides["eep_timeout_ms"] = args.eep_timeout_ms
        if args.ocd_revision is not None:
            overrides["ocd_revision"] = args.ocd_revision
        if overrides:
            session.configure(**overrides)
        session.enter()
        try:
            _kind, _idx, dev_name = session.get_device()
            if dev_name:
                print(f"JTAG OCD table device: {dev_name}")
        except JtagOcdSessionError:
            pass
        stub = JtagGdbStub(
            session, flash_size=args.flash_size,
            flash_page=(args.flash_page
                        if args.flash_page is not None else 128),
            sreg_addr=(args.sreg if args.sreg is not None else 0x5F),
            spl_addr=(args.spl if args.spl is not None else 0x5D),
            sph_addr=(args.sph if args.sph is not None else 0x5E))
        try:
            serve_gdb_tcp(stub, args.tcp)
        finally:
            if not stub.leaving:
                try:
                    stub.clear_sw_breakpoints()
                    stub.clear_hw_breakpoints()
                    session.leave()
                except Exception:
                    pass
        return 0
    except Exception as exc:
        print(f"ERROR: JTAG GDB session failed: {exc}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
