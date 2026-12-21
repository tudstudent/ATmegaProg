#!/usr/bin/env python3
"""Minimal GDB Remote Serial Protocol (RSP) stub/helper for ATmegaProg
debugWIRE XPROG mode 4 (vendor debugWIRE OCD extension v1).

The firmware debugWIRE engine exposes the classic debugWIRE debugger
operations (halt/run/single-step/PC/hardware comparator/offline instruction/
reset) through XPROG vendor subcommands 0x20..0x2B plus the existing
register/SRAM/flash memory commands.  This tool is the host-side GDB stub
that owns software breakpoints (BREAK opcode 0x9598 written into flash via
the existing partial-page read-modify-write path), the one debugWIRE hardware
comparator (D1 run-to), register/memory cache restoration around debugWIRE
memory accesses (which use CPU r0/Z/PC as transfer registers), and packet
translation to GDB RSP.

Wire protocol details and primary references are in docs/protocol-reference.md.
This tool is host-side only; it never accesses firmware internals.  Hardware
use requires an explicit --allow-debug flag because debugging can write flash
(breakpoint opcodes) and control target execution.

Examples:
  python tools/avr_dw_gdbstub.py --self-test
  python tools/avr_dw_gdbstub.py --port COM5 --tcp 3333 --allow-debug \
      --flash-size 32768 --flash-page 128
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
XPRG_MODE_DEBUGWIRE = 4

XPRG_CMD_ENTER_PROGMODE = 0x01
XPRG_CMD_LEAVE_PROGMODE = 0x02
XPRG_CMD_WRITE_MEM = 0x04
XPRG_CMD_READ_MEM = 0x05
XPRG_CMD_SET_PARAM = 0x07
XPRG_CMD_DW_GET_STATUS = 0x20
XPRG_CMD_DW_HALT = 0x21
XPRG_CMD_DW_CONTINUE = 0x22
XPRG_CMD_DW_STEP = 0x23
XPRG_CMD_DW_RESET = 0x24
XPRG_CMD_DW_READ_PC = 0x25
XPRG_CMD_DW_WRITE_PC = 0x26
XPRG_CMD_DW_RUN_TO = 0x27
XPRG_CMD_DW_SET_HWBP = 0x28
XPRG_CMD_DW_GET_HWBP = 0x29
XPRG_CMD_DW_EXEC_INSTR = 0x2A
XPRG_CMD_DW_WAIT_STOP = 0x2B

XPRG_DW_FLAG_TIMERS = 0x01
XPRG_DW_FLAG_HWBP = 0x02
XPRG_DW_STATE_STOPPED = 0
XPRG_DW_STATE_RUNNING = 1
XPRG_DW_CAUSE_STOP = 0
XPRG_DW_CAUSE_HWBP = 2
XPRG_DW_CAUSE_RESET = 3

XPRG_MEM_TYPE_DATA = 0
XPRG_MEM_TYPE_APPL = 1
XPRG_MEM_TYPE_BOOT = 2
XPRG_MEM_TYPE_EEPROM = 3
XPRG_MEM_TYPE_DEBUGWIRE_ID = 9
XPRG_MEM_TYPE_DEBUGWIRE_REGS = 10

XPRG_PARAM_FLPAGESIZE = 0x05
XPRG_PARAM_DW_DWDR_ADDR = 0x10
XPRG_PARAM_DW_SPMCSR_ADDR = 0x11
XPRG_PARAM_DW_EEPROM_REGS = 0x12
XPRG_PARAM_DW_SPM_PC = 0x13
XPRG_PARAM_DW_RAMPZ_ADDR = 0x14
XPRG_PARAM_DW_SPM_DELAY_MS = 0x15
XPRG_PARAM_DW_EEPROM_DELAY_MS = 0x16
XPRG_PARAM_DW_EEPROM_PAGE_SIZE = 0x17
XPRG_PARAM_DW_EEPROM_MODE = 0x1F
XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS = 0xE7

XPRG_ERR_OK = 0
BREAK_OPCODE = 0x9598
DATA_SPACE_BASE = 0x800000

# GDB AVR register-packet layout (dwire-debug target.c): r0..r31, SREG, SPL,
# SPH, PCL, PCH, 0, 0 = 39 bytes; PC is a byte address (word PC * 2).
AVR_REG_BYTES = 39


class DwSessionError(RuntimeError):
    """Raised when an XPROG debugWIRE transport/status error occurs."""


def _u16be(value: int) -> bytes:
    return bytes(((value >> 8) & 0xFF, value & 0xFF))


def _from_u16be(data: bytes) -> int:
    if len(data) < 2:
        raise DwSessionError("short 16-bit XPROG response")
    return (data[0] << 8) | data[1]


class XprogDwSession:
    """STK500v2/XPROG client for debugWIRE mode 4 (firmware debug extension)."""

    def __init__(self, transport: s.Transport, timeout_ms: int = 2000) -> None:
        self.transport = transport
        self.client = s.Stk500v2Client(transport, timeout_ms=max(1, timeout_ms),
                                       check_seq=False)
        self.seq = 0

    def _next_seq(self) -> int:
        value = self.seq
        self.seq = (self.seq + 1) & 0xFF
        return value

    def send(self, command: int, payload: bytes = b"") -> s.Frame:
        seq = self._next_seq()
        self.transport.send_bytes(s.Frame.request(seq, command, payload).encode())
        frame = self.client.receive_frame(timeout_ms=self.client.timeout_ms)
        if frame.seq != seq:
            raise DwSessionError(
                f"STK500v2 sequence mismatch: got 0x{frame.seq:02X}, "
                f"expected 0x{seq:02X}")
        return frame

    def setmode(self) -> None:
        frame = self.send(CMD_XPROG_SETMODE,
                          bytes((XPRG_MODE_DEBUGWIRE,)))
        if frame.body != bytes((CMD_XPROG_SETMODE, s.STATUS_CMD_OK)):
            raise DwSessionError(f"SETMODE debugWIRE failed: {frame.body.hex()}")

    def xprog(self, subcmd: int, payload: bytes = b"") -> tuple[int, bytes]:
        frame = self.send(CMD_XPROG, bytes((subcmd,)) + payload)
        body = frame.body
        if len(body) < 3 or body[0] != CMD_XPROG or body[1] != subcmd:
            raise DwSessionError(
                f"malformed XPROG response 0x{subcmd:02X}: {body.hex()}")
        return body[2], body[3:]

    def xprog_ok(self, subcmd: int, payload: bytes = b"") -> bytes:
        status, data = self.xprog(subcmd, payload)
        if status != XPRG_ERR_OK:
            raise DwSessionError(
                f"XPROG subcmd 0x{subcmd:02X} status {status}")
        return data

    def set_param(self, param: int, value: bytes) -> None:
        self.xprog_ok(XPRG_CMD_SET_PARAM, bytes((param,)) + value)

    def configure(self, *, flash_page: int = 128, dwdr: int = 0x31,
                  spmcsr: int = 0x37, eep_regs: bytes = b"\x22\x21\x1f\x20",
                  spm_pc: int = 0x3F00, rampz: int | None = None,
                  spm_delay_ms: int = 5, eep_delay_ms: int = 5,
                  eep_page_size: int = 1, eep_mode: int = 0,
                  eep_timeout_ms: int = 20) -> None:
        self.set_param(XPRG_PARAM_FLPAGESIZE, _u16be(flash_page))
        self.set_param(XPRG_PARAM_DW_DWDR_ADDR, bytes((dwdr,)))
        self.set_param(XPRG_PARAM_DW_SPMCSR_ADDR, bytes((spmcsr,)))
        self.set_param(XPRG_PARAM_DW_EEPROM_REGS, eep_regs)
        self.set_param(XPRG_PARAM_DW_SPM_PC, _u16be(spm_pc))
        if rampz is not None:
            self.set_param(XPRG_PARAM_DW_RAMPZ_ADDR, bytes((rampz,)))
        self.set_param(XPRG_PARAM_DW_SPM_DELAY_MS, bytes((spm_delay_ms,)))
        self.set_param(XPRG_PARAM_DW_EEPROM_DELAY_MS, bytes((eep_delay_ms,)))
        self.set_param(XPRG_PARAM_DW_EEPROM_PAGE_SIZE,
                       _u16be(eep_page_size))
        self.set_param(XPRG_PARAM_DW_EEPROM_MODE, bytes((eep_mode,)))
        self.set_param(XPRG_PARAM_DW_EEPROM_READY_TIMEOUT_MS,
                       _u16be(eep_timeout_ms))

    def enter(self) -> None:
        self.setmode()
        self.xprog_ok(XPRG_CMD_ENTER_PROGMODE)

    def leave(self) -> None:
        self.xprog_ok(XPRG_CMD_LEAVE_PROGMODE)

    def read_mem(self, mem_type: int, address: int, length: int) -> bytes:
        data = self.xprog_ok(
            XPRG_CMD_READ_MEM,
            bytes((mem_type,)) + address.to_bytes(4, "big") +
            _u16be(length))
        if len(data) != length:
            raise DwSessionError(
                f"READ_MEM returned {len(data)} bytes, expected {length}")
        return data

    def write_mem(self, mem_type: int, write_mode: int, address: int,
                  data: bytes) -> None:
        self.xprog_ok(
            XPRG_CMD_WRITE_MEM,
            bytes((mem_type, write_mode)) +
            address.to_bytes(4, "big") + _u16be(len(data)) + data)

    def _dw(self, subcmd: int, payload: bytes = b"") -> bytes:
        return self.xprog_ok(subcmd, payload)

    @staticmethod
    def _status(data: bytes) -> tuple[int, int, int]:
        if len(data) < 4:
            raise DwSessionError("short debugWIRE status record")
        return data[0], data[1], (data[2] << 8) | data[3]

    def get_status(self) -> tuple[int, int, int]:
        return self._status(self._dw(XPRG_CMD_DW_GET_STATUS))

    def halt(self) -> tuple[int, int, int]:
        return self._status(self._dw(XPRG_CMD_DW_HALT))

    def continue_(self, flags: int = 0,
                  wait_ms: int = 100) -> tuple[int, int, int]:
        return self._status(self._dw(
            XPRG_CMD_DW_CONTINUE, bytes((flags,)) + _u16be(wait_ms)))

    def step(self, flags: int = 0) -> tuple[int, int, int]:
        return self._status(self._dw(XPRG_CMD_DW_STEP, bytes((flags,))))

    def reset(self) -> tuple[int, int, int]:
        return self._status(self._dw(XPRG_CMD_DW_RESET))

    def read_pc(self) -> int:
        return _from_u16be(self._dw(XPRG_CMD_DW_READ_PC))

    def write_pc(self, word_pc: int) -> None:
        self._dw(XPRG_CMD_DW_WRITE_PC, _u16be(word_pc))

    def run_to(self, flags: int, word_addr: int,
               wait_ms: int = 100) -> tuple[int, int, int]:
        return self._status(self._dw(
            XPRG_CMD_DW_RUN_TO,
            bytes((flags,)) + _u16be(word_addr) + _u16be(wait_ms)))

    def set_hwbp(self, word_addr: int) -> None:
        self._dw(XPRG_CMD_DW_SET_HWBP, _u16be(word_addr))

    def get_hwbp(self) -> int:
        return _from_u16be(self._dw(XPRG_CMD_DW_GET_HWBP))

    def exec_instr(self, opcode: int) -> tuple[int, int, int]:
        return self._status(self._dw(XPRG_CMD_DW_EXEC_INSTR, _u16be(opcode)))

    def wait_stop(self, wait_ms: int) -> tuple[int, int, int]:
        return self._status(self._dw(
            XPRG_CMD_DW_WAIT_STOP, _u16be(wait_ms)))


def _two_word_opcode(op: int) -> bool:
    return (((op & ~0x01F0) == 0x9000) or ((op & ~0x01F0) == 0x9200) or
            ((op & 0xFE0E) == 0x940C) or ((op & 0xFE0E) == 0x940E))


class DwGdbStub:
    """GDB Remote Serial Protocol command handler over a debugWIRE session."""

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
        self.hw_bp_word: int | None = None
        self.interrupt_requested = False
        self.leaving = False

    # ---- low-level cached CPU context -----------------------------------
    def _save_cpu(self) -> tuple[bytes, int]:
        regs = self.session.read_mem(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 32)
        pc = self.session.read_pc()
        return regs, pc

    def _restore_cpu(self, regs: bytes, word_pc: int) -> None:
        self.session.write_mem(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 0, regs)
        self.session.write_pc(word_pc)

    def _data_read(self, addr: int, length: int) -> bytes:
        regs, pc = self._save_cpu()
        out = bytearray()
        done = 0
        while done < length:
            n = min(128, length - done)
            out += self.session.read_mem(XPRG_MEM_TYPE_DATA, addr + done, n)
            done += n
        self._restore_cpu(regs, pc)
        return bytes(out)

    def _data_write(self, addr: int, data: bytes) -> None:
        regs, pc = self._save_cpu()
        done = 0
        while done < len(data):
            n = min(128, len(data) - done)
            self.session.write_mem(XPRG_MEM_TYPE_DATA, 0, addr + done,
                                   data[done:done + n])
            done += n
        self._restore_cpu(regs, pc)

    def _flash_read(self, byte_addr: int, length: int) -> bytes:
        regs, pc = self._save_cpu()
        out = bytearray()
        done = 0
        while done < length:
            n = min(64, length - done)
            out += self.session.read_mem(XPRG_MEM_TYPE_APPL,
                                         byte_addr + done, n)
            done += n
        self._restore_cpu(regs, pc)
        return bytes(out)

    def _flash_write(self, byte_addr: int, data: bytes) -> None:
        regs, pc = self._save_cpu()
        done = 0
        while done < len(data):
            addr = byte_addr + done
            off = addr % self.flash_page
            n = min(self.flash_page - off, len(data) - done)
            # Firmware accepts partial/unaligned in-page writes (RMW).
            self.session.write_mem(XPRG_MEM_TYPE_APPL, 0, addr,
                                   data[done:done + n])
            done += n
        self._restore_cpu(regs, pc)

    def refresh_state(self) -> None:
        regs = self.session.read_mem(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 32)
        pc = self.session.read_pc()
        io = self._data_read(self.spl_addr, 3) if self.sph_addr == self.spl_addr + 1 else b"\x00\x00\x00"
        # Standard AVR data map: SPL, SPH, SREG are consecutive on classic
        # ATmega; read SREG separately for parts/options with another map.
        sreg = self._data_read(self.sreg_addr, 1)[0]
        self.regs = bytearray(regs)
        self.pc_word = pc
        self.spl = io[0]
        self.sph = io[1]
        self.sreg = sreg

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
        if byte_addr & 1:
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

    def _step_one(self, over_breakpoint: bool) -> None:
        if over_breakpoint and self._at_sw_breakpoint():
            original = self.sw_breakpoints[self.pc_word]
            # Prefer offline D2 execution for a one-word instruction (no
            # flash rewrite); fall back to remove/step/reinsert for two-word
            # instructions and BREAK, per Atmel Studio/dw-link behavior.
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

    def handle_command(self, cmd: str) -> str:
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
            raw = bytes.fromhex(cmd[1:])
            if len(raw) < 32:
                return "E01"
            self.session.write_mem(XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 0,
                                   raw[:32])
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
            if addr < DATA_SPACE_BASE:
                if addr + length > self.flash_size:
                    return "E01"
                return self._hex(self._flash_read(addr, length))
            data_addr = addr % 0x10000
            if data_addr + length > 0x10000:
                return "E01"
            return self._hex(self._data_read(data_addr, length))
        if c == "M":
            try:
                head, hexdata = cmd[1:].split(":", 1)
                addr_s, len_s = head.split(",")
                addr, length = int(addr_s, 16), int(len_s, 16)
                data = self._unescape_mem(hexdata)
            except ValueError:
                return "E01"
            if len(data) != length:
                return "E01"
            if addr < DATA_SPACE_BASE:
                if addr + length > self.flash_size:
                    return "E01"
                self._flash_write(addr, data)
            else:
                data_addr = addr % 0x10000
                if data_addr + length > 0x10000:
                    return "E01"
                self._data_write(data_addr, data)
            return "OK"
        if c == "Z" or c == "z":
            try:
                parts = cmd[1:].split(",")
                bp_type = int(parts[0])
                addr = int(parts[1], 16)
            except (ValueError, IndexError):
                return "E01"
            if bp_type == 0:  # software breakpoint
                if c == "Z":
                    return "OK" if self.insert_sw_breakpoint(addr) else "E01"
                return "OK" if self.remove_sw_breakpoint(addr) else "E01"
            if bp_type == 1:  # hardware comparator (one available)
                if addr & 1 or addr >= self.flash_size:
                    return "E01"
                word = addr // 2
                if c == "Z":
                    if self.hw_bp_word is not None and self.hw_bp_word != word:
                        return "E01"
                    self.hw_bp_word = word
                    self.session.set_hwbp(word)
                else:
                    if self.hw_bp_word == word:
                        self.hw_bp_word = None
                return "OK"
            return ""
        if c == "s" or c == "S":
            self.refresh_state()
            try:
                self._step_one(True)
            except DwSessionError:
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
                flags = XPRG_DW_FLAG_HWBP if self.hw_bp_word is not None else 0
                if self.hw_bp_word is not None:
                    self.session.set_hwbp(self.hw_bp_word)
                state, cause, pc = self.session.continue_(
                    flags, self.wait_ms)
                self.pc_word = pc
                while state == XPRG_DW_STATE_RUNNING:
                    if self.interrupt_requested:
                        self.interrupt_requested = False
                        self.session.halt()
                        self.refresh_state()
                        return "S02"
                    state, cause, pc = self.session.wait_stop(self.wait_ms)
                    self.pc_word = pc
                self.refresh_state()
            except DwSessionError:
                return "E01"
            if cause == XPRG_DW_CAUSE_HWBP:
                return "T05hwbreak:;"
            if self.pc_word in self.sw_breakpoints and \
                    self._read_flash_word(self.pc_word) == BREAK_OPCODE:
                return "T05swbreak:;"
            return "S05"
        if c == "R":
            try:
                self.session.reset()
                self.refresh_state()
            except DwSessionError:
                return "E01"
            return "OK"
        if c == "D":
            try:
                self.clear_sw_breakpoints()
                self.session.leave()
                self.leaving = True
            except DwSessionError:
                return "E01"
            return "OK"
        if c == "k":
            try:
                self.clear_sw_breakpoints()
                self.session.leave()
            except DwSessionError:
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


class _SelfTestDwSession:
    """In-memory fake firmware session used by --self-test and tools tests."""

    def __init__(self, flash_size: int = 32768, flash_page: int = 128) -> None:
        self.flash = bytearray(b"\xff" * flash_size)
        self.sram = bytearray(0x200)
        self.regs = bytearray(32)
        self.pc = 0
        self.flash_page = flash_page
        self.running = False
        self.hwbp = 0
        self.stop_cause = XPRG_DW_CAUSE_STOP
        self.sw = bytearray()
        self.hw_armed = False
        self.left = False
        self._set_regs = bytearray(32)

    def set_word(self, word_addr: int, opcode: int) -> None:
        self.flash[word_addr * 2] = opcode & 0xFF
        self.flash[word_addr * 2 + 1] = (opcode >> 8) & 0xFF

    def read_mem(self, mem_type: int, address: int, length: int) -> bytes:
        if mem_type == XPRG_MEM_TYPE_DEBUGWIRE_REGS:
            return bytes(self.regs[address:address + length])
        if mem_type == XPRG_MEM_TYPE_DATA:
            # Real debugWIRE DATA reads consume Z/PC; the stub must restore.
            self.regs[30] = 0xEE
            self.regs[31] = 0xEE
            return bytes(self.sram[address:address + length])
        if mem_type in (XPRG_MEM_TYPE_APPL, XPRG_MEM_TYPE_BOOT):
            self.regs[0] = 0xEE
            self.regs[30] = 0xEE
            self.regs[31] = 0xEE
            return bytes(self.flash[address:address + length])
        raise DwSessionError("bad mem type")

    def write_mem(self, mem_type: int, write_mode: int, address: int,
                  data: bytes) -> None:
        del write_mode
        if mem_type == XPRG_MEM_TYPE_DEBUGWIRE_REGS:
            self.regs[address:address + len(data)] = data
            return
        if mem_type == XPRG_MEM_TYPE_DATA:
            # Debug DATA writes clobber Z on real debugWIRE; model that.
            self.sram[address:address + len(data)] = data
            self.regs[30] = 0xEE
            self.regs[31] = 0xEE
            return
        if mem_type in (XPRG_MEM_TYPE_APPL, XPRG_MEM_TYPE_BOOT):
            end = address + len(data)
            if (address // self.flash_page) != ((end - 1) // self.flash_page):
                raise DwSessionError("cross-page flash write")
            # Flash reads/writes also consume Z/r0/PC on real debugWIRE.
            self.regs[0] = 0xEE
            self.regs[30] = 0xEE
            self.regs[31] = 0xEE
            self.flash[address:end] = data
            return
        raise DwSessionError("bad mem type")

    def read_pc(self) -> int:
        return self.pc

    def write_pc(self, word_pc: int) -> None:
        self.pc = word_pc

    def _status(self, state: int, cause: int | None = None) -> tuple[int, int, int]:
        return state, (self.stop_cause if cause is None else cause), self.pc

    def set_hwbp(self, word_addr: int) -> None:
        self.hwbp = word_addr

    def get_hwbp(self) -> int:
        return self.hwbp

    def _exec_op(self, op: int) -> None:
        if op == 0x0000:
            self.pc = (self.pc + 1) & 0xFFFF
        elif (op & 0xF000) == 0xC000:
            k = op & 0x0FFF
            if k & 0x0800:
                k |= 0xF000
            self.pc = (self.pc + 1 + k) & 0xFFFF
        else:
            self.pc = (self.pc + 1) & 0xFFFF

    def _execute_one(self) -> str:
        op = self.flash[self.pc * 2] | (self.flash[self.pc * 2 + 1] << 8)
        if op == BREAK_OPCODE:
            return "break"
        self._exec_op(op)
        return "ok"

    def continue_(self, flags: int = 0, wait_ms: int = 100):
        del wait_ms
        self.running = True
        self.hw_armed = bool(flags & XPRG_DW_FLAG_HWBP)
        for _ in range(10000):
            if self.hw_armed and self.pc == self.hwbp:
                self.running = False
                self.stop_cause = XPRG_DW_CAUSE_HWBP
                return self._status(XPRG_DW_STATE_STOPPED)
            if self._execute_one() == "break":
                self.running = False
                self.stop_cause = XPRG_DW_CAUSE_STOP
                return self._status(XPRG_DW_STATE_STOPPED)
            if (self.flash[self.pc * 2] |
                    (self.flash[self.pc * 2 + 1] << 8)) == BREAK_OPCODE:
                self.running = False
                self.stop_cause = XPRG_DW_CAUSE_STOP
                return self._status(XPRG_DW_STATE_STOPPED)
        return self._status(XPRG_DW_STATE_RUNNING)

    def step(self, flags: int = 0):
        del flags
        self._execute_one()
        return self._status(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP)

    def exec_instr(self, opcode: int):
        if _two_word_opcode(opcode) or opcode == BREAK_OPCODE:
            raise DwSessionError("illegal offline opcode")
        self._exec_op(opcode)
        return self._status(XPRG_DW_STATE_STOPPED, XPRG_DW_CAUSE_STOP)

    def wait_stop(self, wait_ms: int):
        del wait_ms
        return self._status(XPRG_DW_STATE_RUNNING)

    def halt(self):
        if self.running:
            self.running = False
            self.stop_cause = XPRG_DW_CAUSE_STOP
        return self._status(XPRG_DW_STATE_STOPPED)

    def reset(self):
        self.pc = 0
        self.running = False
        self.stop_cause = XPRG_DW_CAUSE_RESET
        return self._status(XPRG_DW_STATE_STOPPED)

    def leave(self) -> None:
        self.left = True


def run_self_test(log=print) -> None:
    dev = _SelfTestDwSession()
    dev.set_word(0, 0x0000)       # nop
    dev.set_word(1, 0x0000)       # nop
    dev.set_word(2, 0x0000)       # nop
    dev.set_word(3, 0xCFFF)       # rjmp .
    stub = DwGdbStub(dev, flash_size=32768, flash_page=128, log=log)
    assert stub.handle_command("?") == "S05"
    assert stub.handle_command("qSupported").startswith("PacketSize=400")
    assert stub.handle_command("g").startswith("00" * 32)
    # Insert a software breakpoint at byte address 4 (word 2) and run.
    assert stub.handle_command("Z0,4,2") == "OK"
    dev.pc = 0
    reply = stub.handle_command("c")
    assert reply in ("T05swbreak:;", "S05"), reply
    assert dev.pc == 2, dev.pc
    # Step over the software breakpoint executes original NOP -> PC 3.
    reply = stub.handle_command("s")
    assert dev.pc == 3, dev.pc
    assert stub.handle_command("z0,4,2") == "OK"
    assert dev.flash[4] == 0x00 and dev.flash[5] == 0x00  # NOP restored
    # Hardware run-to breakpoint at word 3.
    assert stub.handle_command("Z1,6,2") == "OK"
    dev.pc = 0
    reply = stub.handle_command("c")
    assert reply == "T05hwbreak:;", reply
    assert dev.pc == 3, dev.pc
    assert stub.handle_command("z1,6,2") == "OK"
    # Memory/register packet round trip.
    assert stub.handle_command("M800100,2:cafe") == "OK"
    assert stub.handle_command("m800100,2") == "cafe"
    assert stub.handle_command("D") == "OK"
    assert dev.left
    log("debugWIRE GDB stub self-test OK")


def serve_gdb_tcp(stub: DwGdbStub, listen_port: int, host: str = "127.0.0.1",
                  log=print) -> None:
    """Serve one GDB connection on a TCP port (RSP packet framing + ctrl-C)."""
    srv = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    srv.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    srv.bind((host, listen_port))
    srv.listen(1)
    log(f"debugWIRE GDB stub listening on {host}:{listen_port}")
    try:
        conn, addr = srv.accept()
        log(f"GDB connected from {addr[0]}:{addr[1]}")
        q: queue.Queue[bytes] = queue.Queue()

        def reader() -> None:
            buf = bytearray()
            in_packet = False
            while True:
                try:
                    data = conn.recv(4096)
                except OSError:
                    return
                if not data:
                    return
                for b in data:
                    if b == 0x03:
                        stub.interrupt_requested = True
                        continue
                    if not in_packet:
                        if b == ord("$"):
                            in_packet = True
                            buf.clear()
                        continue
                    if b == ord("#"):
                        in_packet = False
                        # next two bytes are checksum; the stream reader below
                        # consumes them through the small state machine
                        q.put(bytes(buf))
                        buf.clear()
                    else:
                        buf.append(b)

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
                conn.sendall(b"+" + DwGdbStub.frame_reply(reply))
            except OSError:
                break
        try:
            conn.close()
        except OSError:
            pass
    finally:
        srv.close()


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="ATmegaProg debugWIRE GDB RSP stub (XPROG mode 4)")
    parser.add_argument("--self-test", action="store_true",
                        help="run the in-memory fake-target GDB stub test")
    parser.add_argument("--port", help="serial port (COMx / /dev/ttyUSBx)")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--tcp", type=int, default=3333,
                        help="GDB TCP listen port (default 3333)")
    parser.add_argument("--allow-debug", action="store_true",
                        help="required for hardware: enables target control "
                             "and flash breakpoint writes")
    parser.add_argument("--flash-size", type=int, default=32768)
    parser.add_argument("--flash-page", type=int, default=128)
    parser.add_argument("--sreg", type=lambda x: int(x, 0), default=0x5F)
    parser.add_argument("--spl", type=lambda x: int(x, 0), default=0x5D)
    parser.add_argument("--sph", type=lambda x: int(x, 0), default=0x5E)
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
        sess = XprogDwSession(transport, timeout_ms=2000)
        sess.configure(flash_page=args.flash_page,
                       eep_page_size=1)
        sess.enter()
        stub = DwGdbStub(sess, flash_size=args.flash_size,
                         flash_page=args.flash_page, sreg_addr=args.sreg,
                         spl_addr=args.spl, sph_addr=args.sph)
        stub.refresh_state()
        serve_gdb_tcp(stub, args.tcp)
    except Exception as exc:  # noqa: BLE001
        print(f"ERROR: debugWIRE GDB stub failed: {exc}", file=sys.stderr)
        return 1
    finally:
        try:
            transport.close()
        except Exception:
            pass
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
