"""Unit tests for tools/avr_dw_gdbstub.py (debugWIRE GDB RSP stub + XPROG client).

The XPROG client is tested over in-memory STK500v2 frames against a pseudo
firmware that implements the documented debugWIRE debug extension on top of the
fake in-memory target. The GDB RSP layer is tested directly against the fake
target session (registers, PC/SP/SREG, SRAM/flash, software/hardware
breakpoints, breakpoint hit/step-over, interrupt/halt, reset, detach).
"""

from __future__ import annotations

import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
for p in (str(HERE), str(ROOT / "test" / "py")):
    if p not in sys.path:
        sys.path.insert(0, p)

import avr_dw_gdbstub as g  # noqa: E402
import stk500v2 as s  # noqa: E402


def _u16be(v: int) -> bytes:
    return bytes(((v >> 8) & 0xFF, v & 0xFF))


def _rec(t) -> bytes:
    state, cause, pc = t
    return bytes((state, cause, (pc >> 8) & 0xFF, pc & 0xFF))


class _PseudoFirmware:
    """Minimal STK500v2/XPROG mode-4 responder for XprogDwSession tests."""

    def __init__(self) -> None:
        self.mode = 0
        self.active = False
        self.params: dict[int, bytes] = {}
        self.dev = g._SelfTestDwSession()
        self.dev.set_word(0, 0x0000)
        self.dev.set_word(1, 0x0000)
        self.dev.set_word(2, 0x9598)
        self.commands: list[tuple[int, bytes]] = []

    def handle(self, chunk: bytes) -> bytes | None:
        if len(chunk) < 6 or chunk[0] != s.MESSAGE_START:
            return None
        seq = chunk[1]
        size = (chunk[2] << 8) | chunk[3]
        total = 5 + size + 1
        if len(chunk) < total or chunk[4] != s.TOKEN:
            return None
        body = chunk[5:5 + size]
        if chunk[5 + size] != s.xor_checksum(chunk[:5 + size]):
            return s.Frame(seq, bytes((s.ANSWER_CKSUM_ERROR,
                                       s.ANSWER_CKSUM_ERROR))).encode()
        if size == 0:
            return s.Frame(seq, bytes((0, s.STATUS_CMD_UNKNOWN))).encode()
        cmd = body[0]
        self.commands.append((cmd, body))
        if cmd == s.CMD_XPROG_SETMODE:
            if len(body) >= 2 and body[1] == g.XPRG_MODE_DEBUGWIRE:
                self.mode = body[1]
                return s.Frame.response(seq, cmd, s.STATUS_CMD_OK).encode()
            return s.Frame.response(seq, cmd, s.STATUS_CMD_FAILED).encode()
        if cmd == s.CMD_XPROG:
            return self._xprog(seq, body)
        return s.Frame.response(seq, cmd, s.STATUS_CMD_UNKNOWN).encode()

    def _xprog(self, seq: int, body: bytes) -> bytes:
        sub = body[1] if len(body) >= 2 else 0
        if sub == g.XPRG_CMD_SET_PARAM and len(body) >= 3:
            self.params[body[2]] = body[3:]
            status, data = 0, b""
        elif sub == g.XPRG_CMD_ENTER_PROGMODE:
            self.active = self.mode == g.XPRG_MODE_DEBUGWIRE
            status, data = (0 if self.active else 1), b""
        elif sub == g.XPRG_CMD_LEAVE_PROGMODE:
            self.active = False
            status, data = 0, b""
        elif sub == g.XPRG_CMD_READ_MEM and len(body) >= 9 and self.active:
            mem_type = body[2]
            addr = int.from_bytes(body[3:7], "big")
            length = int.from_bytes(body[7:9], "big")
            data = self.dev.read_mem(mem_type, addr, length)
            status = 0
        elif sub == g.XPRG_CMD_WRITE_MEM and len(body) >= 10 and self.active:
            mem_type, wm = body[2], body[3]
            addr = int.from_bytes(body[4:8], "big")
            length = int.from_bytes(body[8:10], "big")
            self.dev.write_mem(mem_type, wm, addr, body[10:10 + length])
            status, data = 0, b""
        elif sub == g.XPRG_CMD_DW_GET_STATUS and self.active:
            status, data = 0, _rec((0, 0, self.dev.pc))
        elif sub == g.XPRG_CMD_DW_HALT and self.active:
            status, data = 0, _rec(self.dev.halt())
        elif sub == g.XPRG_CMD_DW_CONTINUE and self.active and len(body) == 5:
            status, data = 0, _rec(self.dev.continue_(
                body[2], int.from_bytes(body[3:5], "big")))
        elif sub == g.XPRG_CMD_DW_STEP and self.active and len(body) == 3:
            status, data = 0, _rec(self.dev.step(body[2]))
        elif sub == g.XPRG_CMD_DW_RESET and self.active:
            status, data = 0, _rec(self.dev.reset())
        elif sub == g.XPRG_CMD_DW_READ_PC and self.active:
            status, data = 0, _u16be(self.dev.read_pc())
        elif sub == g.XPRG_CMD_DW_WRITE_PC and self.active and len(body) == 4:
            self.dev.write_pc(int.from_bytes(body[2:4], "big"))
            status, data = 0, b""
        elif sub == g.XPRG_CMD_DW_RUN_TO and self.active and len(body) == 7:
            self.dev.set_hwbp(int.from_bytes(body[3:5], "big"))
            flags = body[2] | g.XPRG_DW_FLAG_HWBP
            status, data = 0, _rec(self.dev.continue_(
                flags, int.from_bytes(body[5:7], "big")))
        elif sub == g.XPRG_CMD_DW_SET_HWBP and self.active and len(body) == 4:
            self.dev.set_hwbp(int.from_bytes(body[2:4], "big"))
            status, data = 0, b""
        elif sub == g.XPRG_CMD_DW_GET_HWBP and self.active:
            status, data = 0, _u16be(self.dev.get_hwbp())
        elif sub == g.XPRG_CMD_DW_EXEC_INSTR and self.active and len(body) == 4:
            status, data = 0, _rec(self.dev.exec_instr(
                int.from_bytes(body[2:4], "big")))
        elif sub == g.XPRG_CMD_DW_WAIT_STOP and self.active and len(body) == 4:
            status, data = 0, _rec(self.dev.wait_stop(
                int.from_bytes(body[2:4], "big")))
        else:
            status, data = 1, b""
        return s.Frame(seq, bytes((s.CMD_XPROG, sub, status)) + data).encode()


class XprogDwSessionTests(unittest.TestCase):
    def test_configure_enter_debug_and_memory_frames(self) -> None:
        fw = _PseudoFirmware()
        transport = s.MemoryTransport(on_send=fw.handle)
        sess = g.XprogDwSession(transport, timeout_ms=20)
        sess.configure(flash_page=128, rampz=0x3B)
        self.assertEqual(fw.params[g.XPRG_PARAM_FLPAGESIZE], _u16be(128))
        self.assertEqual(fw.params[g.XPRG_PARAM_DW_DWDR_ADDR], b"\x31")
        self.assertEqual(fw.params[g.XPRG_PARAM_DW_RAMPZ_ADDR], b"\x3b")
        self.assertEqual(fw.params[g.XPRG_PARAM_DW_EEPROM_PAGE_SIZE],
                         _u16be(1))
        sess.enter()
        self.assertTrue(fw.active)
        self.assertEqual(sess.get_status(),
                         (g.XPRG_DW_STATE_STOPPED, g.XPRG_DW_CAUSE_STOP, 0))
        sess.write_pc(1)
        self.assertEqual(sess.read_pc(), 1)
        sess.set_hwbp(2)
        self.assertEqual(sess.get_hwbp(), 2)
        state, cause, pc = sess.step(0)
        self.assertEqual((state, pc), (g.XPRG_DW_STATE_STOPPED, 2))
        # PC=2 is the BREAK opcode; continuing stops there.
        state, cause, pc = sess.continue_(0, 100)
        self.assertEqual(state, g.XPRG_DW_STATE_STOPPED)
        self.assertEqual(pc, 2)
        # Register/SRAM/flash access and write.
        sess.write_mem(g.XPRG_MEM_TYPE_DEBUGWIRE_REGS, 0, 4, b"\x11\x22")
        self.assertEqual(
            sess.read_mem(g.XPRG_MEM_TYPE_DEBUGWIRE_REGS, 4, 2), b"\x11\x22")
        sess.write_mem(g.XPRG_MEM_TYPE_DATA, 0, 0x100, b"\x5a")
        self.assertEqual(sess.read_mem(g.XPRG_MEM_TYPE_DATA, 0x100, 1),
                         b"\x5a")
        self.assertEqual(sess.read_mem(g.XPRG_MEM_TYPE_APPL, 0, 2),
                         b"\x00\x00")
        sess.write_mem(g.XPRG_MEM_TYPE_APPL, 0, 0x20, b"\xaa\xbb")
        self.assertEqual(sess.read_mem(g.XPRG_MEM_TYPE_APPL, 0x20, 2),
                         b"\xaa\xbb")
        # Halt/reset/leave.
        self.assertEqual(sess.halt()[0], g.XPRG_DW_STATE_STOPPED)
        self.assertEqual(sess.reset()[1], g.XPRG_DW_CAUSE_RESET)
        sess.leave()
        self.assertFalse(fw.active)
        # First XPROG frame selected debugWIRE mode 4.
        setmode = [b for c, b in fw.commands if c == s.CMD_XPROG_SETMODE][0]
        self.assertEqual(setmode, bytes((s.CMD_XPROG_SETMODE,
                                         g.XPRG_MODE_DEBUGWIRE)))


class DwGdbStubTests(unittest.TestCase):
    def make_stub(self, dev=None):
        dev = dev or g._SelfTestDwSession()
        stub = g.DwGdbStub(dev, flash_size=32768, flash_page=128,
                           log=lambda _s: None)
        return dev, stub

    def test_register_g_packet_and_context_preservation(self) -> None:
        dev, stub = self.make_stub()
        # Set r3/r30/PC/SREG/SP via G (ASCII hex of 39 bytes).
        regs = bytearray(32)
        regs[3] = 0x77
        regs[30] = 0x34
        regs[31] = 0x12
        pc_bytes = 0x0042
        gpacket = bytes(regs) + bytes((0x80, 0x00, 0x08,
                                       pc_bytes & 0xFF, pc_bytes >> 8, 0, 0))
        self.assertEqual(stub.handle_command("G" + gpacket.hex()), "OK")
        self.assertEqual(dev.pc, 0x21)
        self.assertEqual(dev.sram[0x5D], 0x00)
        self.assertEqual(dev.sram[0x5E], 0x08)
        self.assertEqual(dev.sram[0x5F], 0x80)
        self.assertEqual(dev.regs[3], 0x77)
        self.assertEqual(dev.regs[30], 0x34)
        # Data and flash memory reads/writes restore r0/Z (fake clobbers).
        self.assertEqual(stub.handle_command("M800100,2:cafe"), "OK")
        self.assertEqual(dev.sram[0x100:0x102], bytearray(b"\xca\xfe"))
        self.assertEqual(stub.handle_command("m800100,2"), "cafe")
        self.assertEqual(stub.handle_command("m42,2"), "ffff")
        self.assertEqual(stub.handle_command("M42,2:3412"), "OK")
        # Flash write crossing the 128-byte page boundary is split by stub.
        self.assertEqual(stub.handle_command("M7e,4:01020304"), "OK")
        self.assertEqual(dev.flash[0x7E:0x82], bytearray(b"\x01\x02\x03\x04"))
        # Registers/PC are preserved after all memory operations.
        reply = stub.handle_command("g")
        raw = bytes.fromhex(reply)
        self.assertEqual(raw[3], 0x77)
        self.assertEqual(raw[30], 0x34)
        self.assertEqual(raw[31], 0x12)
        self.assertEqual(raw[32], 0x80)
        self.assertEqual(raw[33], 0x00)
        self.assertEqual(raw[34], 0x08)
        self.assertEqual(raw[35] | (raw[36] << 8), 0x0042)

    def test_software_breakpoint_run_step_over_remove(self) -> None:
        dev, stub = self.make_stub()
        dev.regs[30] = 0x5A  # must survive breakpoint flash RMW
        for w in range(5):
            dev.set_word(w, 0x0000)
        self.assertEqual(stub.handle_command("Z0,4,2"), "OK")  # byte addr 4
        self.assertEqual(dev.flash[4:6], bytearray(b"\x98\x95"))
        self.assertEqual(stub.handle_command("c"), "T05swbreak:;")
        self.assertEqual(dev.pc, 2)
        # Stepping over the breakpoint executes the original NOP at word 2
        # via D2 offline execution without removing the BREAK slot.
        self.assertEqual(stub.handle_command("s"), "S05")
        self.assertEqual(dev.pc, 3)
        self.assertEqual(dev.flash[4:6], bytearray(b"\x98\x95"))
        self.assertEqual(dev.regs[30], 0x5A)
        # Continue from the next instruction, then remove the breakpoint.
        self.assertEqual(stub.handle_command("z0,4,2"), "OK")
        self.assertEqual(dev.flash[4:6], bytearray(b"\x00\x00"))
        self.assertEqual(stub.handle_command("Z0,6,2"), "OK")  # word 3
        self.assertEqual(stub.handle_command("Z0,8,2"), "OK")  # word 4
        self.assertEqual(stub.handle_command("Z0,5,2"), "E01")  # odd address
        # Continue from a breakpoint: steps over word 3's original NOP and
        # stops at the next software breakpoint (word 4).
        self.assertEqual(stub.handle_command("c"), "T05swbreak:;")
        self.assertEqual(dev.pc, 4)
        self.assertEqual(stub.handle_command("z0,6,2"), "OK")
        self.assertEqual(stub.handle_command("z0,8,2"), "OK")
        # GDB continues after a breakpoint: it steps over the original NOP
        # and an infinite loop runs until interrupted -> HALT -> SIGINT.
        dev.set_word(4, 0xCFFF)  # rjmp .
        stub.interrupt_requested = True
        self.assertEqual(stub.handle_command("c"), "S02")
        self.assertFalse(dev.running)

    def test_hardware_breakpoint_and_two_word_step_over(self) -> None:
        dev, stub = self.make_stub()
        dev.set_word(0, 0x0000)
        dev.set_word(1, 0x0000)
        dev.set_word(2, 0x0000)
        dev.set_word(3, 0x0000)
        self.assertEqual(stub.handle_command("Z1,6,2"), "OK")  # word 3
        self.assertEqual(dev.hwbp, 3)
        self.assertEqual(stub.handle_command("c"), "T05hwbreak:;")
        self.assertEqual(dev.pc, 3)
        self.assertEqual(stub.handle_command("z1,6,2"), "OK")
        # One hardware comparator only.
        self.assertEqual(stub.handle_command("Z1,2,2"), "OK")
        self.assertEqual(stub.handle_command("Z1,4,2"), "E01")
        # Two-word instruction breakpoint step-over uses remove/step/reinsert.
        dev.pc = 1
        dev.set_word(1, 0x940C)  # JMP first word (two-word)
        self.assertEqual(stub.handle_command("Z0,2,2"), "OK")
        stub.refresh_state()
        self.assertEqual(stub.handle_command("s"), "S05")
        self.assertEqual(dev.flash[2:4], bytearray(b"\x98\x95"))
        self.assertNotEqual(dev.pc, 1)

    def test_reset_detach_and_packet_framing(self) -> None:
        dev, stub = self.make_stub()
        dev.pc = 0x1234
        self.assertEqual(stub.handle_command("R"), "OK")
        self.assertEqual(dev.pc, 0)
        self.assertEqual(stub.handle_command("Z0,4,2"), "OK")
        self.assertEqual(stub.handle_command("D"), "OK")
        self.assertFalse(any(v == 0x9598 for v in
                             (dev.flash[4] | (dev.flash[5] << 8),)))
        self.assertTrue(dev.left)
        # RSP packet framing + checksum and ctrl-C interrupt marker.
        dev2, stub2 = self.make_stub()
        out = stub2.handle_packet(b"qSupported")
        self.assertTrue(out.startswith(b"+$PacketSize=400"))
        self.assertIn(b"#", out)
        body = out[2:out.index(b"#")]
        chk = int(out[out.index(b"#") + 1:out.index(b"#") + 3], 16)
        self.assertEqual(chk, sum(body) & 0xFF)
        self.assertEqual(stub2.handle_packet(b"\x03"), b"")
        self.assertTrue(stub2.interrupt_requested)


class CliTests(unittest.TestCase):
    def test_self_test_exits_zero(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "avr_dw_gdbstub.py"), "--self-test"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertIn("self-test OK", proc.stdout)

    def test_hardware_requires_allow_debug(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "avr_dw_gdbstub.py"),
             "--port", "COM_DOES_NOT_EXIST"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 2)
        self.assertIn("--allow-debug", proc.stderr)

    def test_help_exits_zero(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "avr_dw_gdbstub.py"), "--help"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertIn("debugWIRE GDB", proc.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
