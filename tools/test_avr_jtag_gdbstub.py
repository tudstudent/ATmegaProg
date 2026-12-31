"""Unit tests for tools/avr_jtag_gdbstub.py (classic AVR JTAG OCD GDB RSP stub
and XPROG JTAG client).

The XPROG client is tested over in-memory STK500v2 frames against a pseudo
firmware that implements the documented JTAG OCD vendor extension on top of
the fake in-memory target.  The GDB RSP layer is tested directly against the
fake target session (registers, PC/SP/SREG, SRAM/flash, software and hardware
breakpoints, watchpoints, continue/step/halt/reset/detach).
"""

from __future__ import annotations

import subprocess
import sys
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
for p in (str(HERE), str(ROOT / "test" / "py")):
    if p not in sys.path:
        sys.path.insert(0, p)

import avr_jtag_gdbstub as g  # noqa: E402
import stk500v2 as s  # noqa: E402


def _u16be(v: int) -> bytes:
    return bytes(((v >> 8) & 0xFF, v & 0xFF))


def _rec(t) -> bytes:
    state, cause, pc = t
    return bytes((state, cause, (pc >> 8) & 0xFF, pc & 0xFF))


class _PseudoFirmware:
    """Minimal STK500v2/XPROG JTAG mode-1 + OCD responder."""

    def __init__(self) -> None:
        self.mode = 0
        self.active = False
        self.params: dict[int, bytes] = {}
        self.dev = g._SelfTestJtagSession()
        for w in (0, 1, 2):
            self.dev.set_word(w, 0x0000)
        self.dev.set_word(3, 0xCFFF)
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
            if len(body) >= 2 and body[1] == g.XPRG_MODE_JTAG:
                self.mode = body[1]
                return s.Frame.response(seq, cmd, s.STATUS_CMD_OK).encode()
            return s.Frame.response(seq, cmd, s.STATUS_CMD_FAILED).encode()
        if cmd == s.CMD_XPROG:
            return self._xprog(seq, body)
        return s.Frame.response(seq, cmd, s.STATUS_CMD_UNKNOWN).encode()

    def _xprog(self, seq: int, body: bytes) -> bytes:
        sub = body[1] if len(body) >= 2 else 0
        status = 0
        data = b""
        try:
            if sub == g.XPRG_CMD_SET_PARAM and len(body) >= 3:
                self.params[body[2]] = body[3:]
            elif sub == g.XPRG_CMD_JTAG_OCD_ENTER and self.mode == g.XPRG_MODE_JTAG:
                self.active = True
                self.dev.halt()
                data = _rec(self.dev.get_status())
            elif sub in (g.XPRG_CMD_JTAG_OCD_LEAVE, g.XPRG_CMD_LEAVE_PROGMODE):
                if self.active:
                    self.dev.leave()
                self.active = False
            elif sub == g.XPRG_CMD_READ_MEM and len(body) >= 9 and self.active:
                mem_type = body[2]
                addr = int.from_bytes(body[3:7], "big")
                length = int.from_bytes(body[7:9], "big")
                data = self.dev.read_mem(mem_type, addr, length)
            elif sub == g.XPRG_CMD_WRITE_MEM and len(body) >= 10 and self.active:
                mem_type, wm = body[2], body[3]
                addr = int.from_bytes(body[4:8], "big")
                length = int.from_bytes(body[8:10], "big")
                self.dev.write_mem(mem_type, wm, addr,
                                   body[10:10 + length])
            elif sub == g.XPRG_CMD_GET_DEVICE and self.active:
                data = bytes((4, 0, 7)) + b"ATmega128".ljust(20, b"\x00")
            elif sub == g.XPRG_CMD_JTAG_OCD_GET_STATUS and self.active:
                data = _rec(self.dev.get_status())
            elif sub == g.XPRG_CMD_JTAG_OCD_HALT and self.active:
                data = _rec(self.dev.halt())
            elif (sub == g.XPRG_CMD_JTAG_OCD_CONTINUE and self.active and
                  len(body) == 5):
                data = _rec(self.dev.continue_(
                    body[2], int.from_bytes(body[3:5], "big")))
            elif (sub == g.XPRG_CMD_JTAG_OCD_STEP and self.active and
                  len(body) == 3):
                data = _rec(self.dev.step(body[2]))
            elif sub == g.XPRG_CMD_JTAG_OCD_RESET and self.active:
                data = _rec(self.dev.reset())
            elif sub == g.XPRG_CMD_JTAG_OCD_READ_PC and self.active:
                data = _u16be(self.dev.read_pc())
            elif (sub == g.XPRG_CMD_JTAG_OCD_WRITE_PC and self.active and
                  len(body) == 4):
                self.dev.write_pc(int.from_bytes(body[2:4], "big"))
            elif (sub == g.XPRG_CMD_JTAG_OCD_RUN_TO and self.active and
                  len(body) == 7):
                data = _rec(self.dev.run_to(
                    body[2], int.from_bytes(body[3:5], "big"),
                    int.from_bytes(body[5:7], "big")))
            elif (sub == g.XPRG_CMD_JTAG_OCD_SET_HWBP and self.active and
                  len(body) == 8):
                self.dev.set_hwbp(
                    body[2], body[3],
                    int.from_bytes(body[4:6], "big"),
                    int.from_bytes(body[6:8], "big"))
            elif (sub == g.XPRG_CMD_JTAG_OCD_GET_HWBP and self.active and
                  len(body) == 3):
                mode, addr, mask = self.dev.get_hwbp(body[2])
                data = bytes((mode,)) + _u16be(addr) + _u16be(mask)
            elif (sub == g.XPRG_CMD_JTAG_OCD_READ_OCD_REG and self.active and
                  len(body) == 3):
                data = _u16be(self.dev.read_ocd_reg(body[2]))
            elif (sub == g.XPRG_CMD_JTAG_OCD_WRITE_OCD_REG and self.active and
                  len(body) == 5):
                self.dev.write_ocd_reg(body[2],
                                       int.from_bytes(body[3:5], "big"))
            elif (sub == g.XPRG_CMD_JTAG_OCD_EXEC_INSTR and self.active and
                  len(body) == 4):
                data = _rec(self.dev.exec_instr(
                    int.from_bytes(body[2:4], "big")))
            elif (sub == g.XPRG_CMD_JTAG_OCD_WAIT_STOP and self.active and
                  len(body) == 4):
                data = _rec(self.dev.wait_stop(
                    int.from_bytes(body[2:4], "big")))
            else:
                status = 1
        except Exception:
            status, data = 1, b""
        return s.Frame(seq, bytes((s.CMD_XPROG, sub, status)) + data).encode()


class XprogJtagSessionTests(unittest.TestCase):
    def test_configure_enter_debug_and_debug_commands(self) -> None:
        fw = _PseudoFirmware()
        transport = s.MemoryTransport(on_send=fw.handle)
        sess = g.XprogJtagOcdSession(transport, timeout_ms=20)
        # Default configure()/enter() sends only the required classic variant
        # and NO per-device register/page overrides.
        sess.configure()
        self.assertEqual(fw.params,
                         {g.XPRG_PARAM_JTAG_VARIANT:
                          bytes((g.XPRG_JTAG_VARIANT_CLASSIC,))})
        sess.enter()
        sess.configure(flash_page=128, ocdr=0x22, rampz=0x3B,
                       eeprom_regs=b"\x1F\x1E\x1C\x1D")
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_VARIANT],
                         bytes((g.XPRG_JTAG_VARIANT_CLASSIC,)))
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_PAGESIZE], _u16be(128))
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_OCDR_ADDR], b"\x22")
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_RAMPZ_ADDR], b"\x3b")
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_EEPROM_REGS],
                         b"\x1f\x1e\x1c\x1d")
        self.assertNotIn(g.XPRG_PARAM_JTAG_SPMCSR_ADDR, fw.params)
        self.assertNotIn(g.XPRG_PARAM_JTAG_SPM_PC, fw.params)
        sess.enter()
        self.assertTrue(fw.active)
        setmode = [b for c, b in fw.commands if c == s.CMD_XPROG_SETMODE][0]
        self.assertEqual(setmode, bytes((s.CMD_XPROG_SETMODE,
                                         g.XPRG_MODE_JTAG)))
        self.assertEqual(sess.get_status()[0], g.XPRG_JTAG_STATE_STOPPED)
        sess.write_pc(1)
        self.assertEqual(sess.read_pc(), 1)
        # Hardware comparator read/write (all four slots).
        sess.set_hwbp(0, g.XPRG_JTAG_BP_MODE_PROGRAM, 3)
        self.assertEqual(sess.get_hwbp(0), (g.XPRG_JTAG_BP_MODE_PROGRAM, 3, 0))
        sess.set_hwbp(3, g.XPRG_JTAG_BP_MODE_DATA_WRITE, 0x100)
        self.assertEqual(sess.get_hwbp(3),
                         (g.XPRG_JTAG_BP_MODE_DATA_WRITE, 0x100, 0))
        sess.set_hwbp(3, g.XPRG_JTAG_BP_MODE_OFF)
        sess.set_hwbp(0, g.XPRG_JTAG_BP_MODE_OFF)
        # Raw OCD register and EXEC_INSTR.
        sess.write_ocd_reg(0, 0x1234)
        self.assertEqual(sess.read_ocd_reg(0), 0x1234)
        # Soft break via BREAK opcode at word 2 stops with PC=2.
        fw.dev.set_word(2, 0x9598)
        sess.write_pc(0)
        state, cause, pc = sess.continue_(0, 100)
        self.assertEqual((state, pc), (g.XPRG_JTAG_STATE_STOPPED, 2))
        self.assertEqual(cause, g.XPRG_JTAG_CAUSE_SW_BREAK)
        # EXEC_INSTR executes original NOP without removing the BREAK slot.
        state, cause, pc = sess.exec_instr(0x0000)
        self.assertEqual((state, pc), (g.XPRG_JTAG_STATE_STOPPED, 3))
        sess.write_pc(1)
        state, cause, pc = sess.step(0)
        self.assertEqual((state, pc), (g.XPRG_JTAG_STATE_STOPPED, 2))
        # RUN_TO uses a free comparator.
        fw.dev.set_word(2, 0x0000)
        sess.write_pc(0)
        state, cause, pc = sess.run_to(0, 3, 100)
        self.assertEqual(state, g.XPRG_JTAG_STATE_STOPPED)
        self.assertEqual(pc, 3)
        self.assertEqual(cause, g.XPRG_JTAG_CAUSE_HWBP)
        # Memory access: data, flash, CPU registers.
        sess.write_mem(g.XPRG_MEM_TYPE_DATA, 0, 0x100, b"\x11\x22")
        self.assertEqual(sess.read_mem(g.XPRG_MEM_TYPE_DATA, 0x100, 2),
                         b"\x11\x22")
        sess.write_mem(g.XPRG_MEM_TYPE_APPL, 0, 0x40, b"\xAA\xBB")
        self.assertEqual(sess.read_mem(g.XPRG_MEM_TYPE_APPL, 0x40, 2),
                         b"\xaa\xbb")
        sess.write_mem(g.XPRG_MEM_TYPE_JTAG_REGS, 0, 4, b"\x44\x55")
        self.assertEqual(sess.read_mem(g.XPRG_MEM_TYPE_JTAG_REGS, 4, 2),
                         b"\x44\x55")
        self.assertEqual(sess.get_device(), (4, 7, "ATmega128"))
        # Reset, wait_stop, leave.
        self.assertEqual(sess.reset()[1], g.XPRG_JTAG_CAUSE_RESET)
        self.assertEqual(sess.read_pc(), 0)
        self.assertEqual(sess.halt()[0], g.XPRG_JTAG_STATE_STOPPED)
        self.assertEqual(sess.wait_stop(10)[0], g.XPRG_JTAG_STATE_RUNNING)
        sess.leave()
        self.assertFalse(fw.active)

    def test_error_status_raises(self) -> None:
        fw = _PseudoFirmware()
        transport = s.MemoryTransport(on_send=fw.handle)
        sess = g.XprogJtagOcdSession(transport, timeout_ms=20)
        with self.assertRaises(g.JtagOcdSessionError):
            sess.get_status()  # not entered
        sess.enter()  # SETMODE + OCD_ENTER succeeds
        with self.assertRaises(g.JtagOcdSessionError):
            sess.read_mem(0x7F, 0, 1)  # bad memory type -> status FAILED
        sess.leave()


class JtagGdbStubTests(unittest.TestCase):
    def make_stub(self, dev=None):
        dev = dev or g._SelfTestJtagSession()
        stub = g.JtagGdbStub(dev, flash_size=32768, flash_page=128,
                             log=lambda _s: None)
        return dev, stub

    def test_register_g_packet_pc_sp_sreg(self) -> None:
        dev, stub = self.make_stub()
        regs = bytearray(32)
        regs[3] = 0x77
        regs[30] = 0x34
        regs[31] = 0x12
        pc_bytes = 0x0042
        gpacket = bytes(regs) + bytes((0x80, 0x00, 0x08,
                                       pc_bytes & 0xFF, pc_bytes >> 8, 0, 0))
        self.assertEqual(stub.handle_command("G" + gpacket.hex()), "OK")
        self.assertEqual(dev.pc, 0x21)
        self.assertEqual(dev.data[0x5D], 0x00)
        self.assertEqual(dev.data[0x5E], 0x08)
        self.assertEqual(dev.data[0x5F], 0x80)
        self.assertEqual(dev.regs[3], 0x77)
        self.assertEqual(dev.regs[30], 0x34)
        reply = stub.handle_command("g")
        raw = bytes.fromhex(reply)
        self.assertEqual(raw[3], 0x77)
        self.assertEqual(raw[30], 0x34)
        self.assertEqual(raw[31], 0x12)
        self.assertEqual(raw[32], 0x80)
        self.assertEqual(raw[33], 0x00)
        self.assertEqual(raw[34], 0x08)
        self.assertEqual(raw[35] | (raw[36] << 8), 0x0042)
        # Data and flash memory read/write.
        self.assertEqual(stub.handle_command("M800100,2:cafe"), "OK")
        self.assertEqual(dev.data[0x100:0x102], bytearray(b"\xca\xfe"))
        self.assertEqual(stub.handle_command("m800100,2"), "cafe")
        self.assertEqual(stub.handle_command("m42,2"), "ffff")
        self.assertEqual(stub.handle_command("M42,2:3412"), "OK")
        # Flash write crossing 128-byte page boundary is split by stub.
        self.assertEqual(stub.handle_command("M7e,4:01020304"), "OK")
        self.assertEqual(dev.flash[0x7E:0x82], bytearray(b"\x01\x02\x03\x04"))

    def test_software_breakpoint_run_step_over_remove(self) -> None:
        dev, stub = self.make_stub()
        for w in range(5):
            dev.set_word(w, 0x0000)
        self.assertEqual(stub.handle_command("Z0,4,2"), "OK")
        self.assertEqual(dev.flash[4:6], bytearray(b"\x98\x95"))
        self.assertEqual(stub.handle_command("c"), "T05swbreak:;")
        self.assertEqual(dev.pc, 2)
        # Step over breakpoint via EXEC_INSTR without removing BREAK slot.
        self.assertEqual(stub.handle_command("s"), "S05")
        self.assertEqual(dev.pc, 3)
        self.assertEqual(dev.flash[4:6], bytearray(b"\x98\x95"))
        self.assertEqual(stub.handle_command("z0,4,2"), "OK")
        self.assertEqual(dev.flash[4:6], bytearray(b"\x00\x00"))
        self.assertEqual(stub.handle_command("Z0,5,2"), "E01")  # odd address
        # Continue from a breakpoint steps over the original instruction and
        # stops at the next software breakpoint.
        self.assertEqual(stub.handle_command("Z0,6,2"), "OK")  # word 3
        self.assertEqual(stub.handle_command("Z0,8,2"), "OK")  # word 4
        self.assertEqual(stub.handle_command("c"), "T05swbreak:;")
        self.assertEqual(dev.pc, 4)
        self.assertEqual(stub.handle_command("z0,6,2"), "OK")
        self.assertEqual(stub.handle_command("z0,8,2"), "OK")
        # Infinite loop interrupted by ctrl-C -> HALT -> SIGINT.
        dev.set_word(4, 0xCFFF)  # rjmp .
        stub.interrupt_requested = True
        self.assertEqual(stub.handle_command("c"), "S02")
        self.assertFalse(dev.running)

    def test_hardware_breakpoint_slots_and_two_word_step_over(self) -> None:
        dev, stub = self.make_stub()
        for w in range(5):
            dev.set_word(w, 0x0000)
        # Four hardware program comparators (PSB0/PSB1/PDMSB/PDSB).
        for addr in (2, 4, 6, 8):
            self.assertEqual(stub.handle_command(f"Z1,{addr:x},2"), "OK")
        self.assertEqual(len(stub.hw_slots), 4)
        self.assertEqual(stub.handle_command("Z1,a,2"), "E01")
        for addr in (2, 4, 6, 8):
            self.assertEqual(stub.handle_command(f"z1,{addr:x},2"), "OK")
        self.assertFalse(stub.hw_slots)
        # Single hardware comparator hit reports hwbreak.
        self.assertEqual(stub.handle_command("Z1,6,2"), "OK")  # word 3
        self.assertEqual(dev.hw[0][0], g.XPRG_JTAG_BP_MODE_PROGRAM)
        self.assertEqual(dev.hw[0][1], 3)
        dev.pc = 0
        self.assertEqual(stub.handle_command("c"), "T05hwbreak:;")
        self.assertEqual(dev.pc, 3)
        self.assertEqual(stub.handle_command("z1,6,2"), "OK")
        # Two-word instruction breakpoint step-over uses remove/step/reinsert.
        dev.pc = 1
        dev.set_word(1, 0x940C)  # JMP first word
        dev.set_word(2, 0x0004)  # JMP target word 4
        self.assertEqual(stub.handle_command("Z0,2,2"), "OK")
        stub.refresh_state()
        self.assertEqual(stub.handle_command("s"), "S05")
        self.assertEqual(dev.flash[2:4], bytearray(b"\x98\x95"))
        self.assertNotEqual(dev.pc, 1)

    def test_eeprom_memory_space_and_rejections(self) -> None:
        dev, stub = self.make_stub()
        self.assertEqual(stub.handle_command("M810020,4:a1b2c3d4"), "OK")
        self.assertEqual(dev.eeprom[0x20:0x24],
                         bytearray(b"\xa1\xb2\xc3\xd4"))
        self.assertEqual(stub.handle_command("m810020,4"), "a1b2c3d4")
        # 0x80xxxx remains SRAM/data.
        self.assertEqual(stub.handle_command("M800100,2:cafe"), "OK")
        self.assertEqual(dev.data[0x100:0x102], bytearray(b"\xca\xfe"))
        self.assertEqual(stub.handle_command("m800100,2"), "cafe")
        # 0x82xxxx reserved, window overflow, negative/huge addresses.
        self.assertEqual(stub.handle_command("M820000,1:aa"), "E01")
        self.assertEqual(stub.handle_command("m820000,1"), "E01")
        self.assertEqual(stub.handle_command("m810000,10001"), "E01")
        self.assertEqual(stub.handle_command("M80ffff,2:aabb"), "E01")
        self.assertEqual(stub.handle_command("m-1,1"), "E01")
        self.assertEqual(stub.handle_command("M-1,1:aa"), "E01")
        self.assertEqual(stub.handle_command("m100000000,1"), "E01")

    def test_malformed_rsp_inputs_return_errors(self) -> None:
        dev, stub = self.make_stub()
        for cmd in ("Gzz", "G00", "M800100,2:0", "M800100,2:zz",
                    "M800100", "m800100", "mzz,1", "m800100,zz",
                    "Z1,-2", "z0,-2", "Z0,-1", "Z1,zz", "Z0", "Z2,-2,1",
                    "z2,-2,1"):
            self.assertEqual(stub.handle_command(cmd), "E01", cmd)
        self.assertEqual(stub.handle_command("?"), "S05")

    def test_checksum_framing_and_nack(self) -> None:
        framer = g.RspFramer()
        good = b"qSupported"
        chk = sum(good) & 0xFF
        events = framer.feed(b"$" + good + f"#{chk:02x}".encode() +
                             b"$bad#00")
        self.assertEqual(events[0], ("packet", good))
        self.assertEqual(events[1], ("nack", b""))
        self.assertEqual(framer.feed(b"$qSupported#zz"), [("nack", b"")])
        big = b"$" + b"A" * (g.RSP_MAX_PACKET + 10) + b"#00"
        self.assertEqual(framer.feed(big), [("nack", b"")])
        self.assertEqual(framer.feed(b"$!#21"), [("packet", b"!")])
        framer2 = g.RspFramer()
        self.assertEqual(framer2.feed(b"$qSup"), [])
        port = sum(b"qSupported") & 0xFF
        self.assertEqual(framer2.feed(b"ported#" + f"{port:02x}".encode()),
                         [("packet", b"qSupported")])
        self.assertEqual(framer2.feed(b"\x03"), [("interrupt", b"")])

    def test_watchpoints_and_reset_detach_framing(self) -> None:
        dev, stub = self.make_stub()
        # ldi r16,0x5A ; ldi r27,0x01 ; ldi r26,0x00 ; st X,r16 ; nop ; rjmp .
        dev.set_word(0, 0xE50A)
        dev.set_word(1, 0xE0B1)
        dev.set_word(2, 0xE0A0)
        dev.set_word(3, 0x930C)
        dev.set_word(4, 0x0000)
        dev.set_word(5, 0xCFFF)
        # Write watchpoint (GDB Z2) uses x/y comparator slots 2 or 3.
        self.assertEqual(stub.handle_command("Z2,800100,1"), "OK")
        dev.pc = 0
        self.assertEqual(stub.handle_command("c"), "T05hwbreak:;")
        self.assertEqual(dev.pc, 4)
        self.assertEqual(dev.data[0x100], 0x5A)
        self.assertEqual(stub.handle_command("z2,800100,1"), "OK")
        # Byte-only watchpoints: kind != 1 rejected.
        self.assertEqual(stub.handle_command("Z2,800100,2"), "E01")
        # Read watchpoint with LD r16,X.
        dev.set_word(0, 0xE0B1)
        dev.set_word(1, 0xE0A0)
        dev.set_word(2, 0x910C)
        dev.set_word(3, 0xCFFF)
        dev.data[0x100] = 0x6B
        self.assertEqual(stub.handle_command("Z3,800100,1"), "OK")
        dev.pc = 0
        self.assertEqual(stub.handle_command("c"), "T05hwbreak:;")
        self.assertEqual(dev.pc, 3)
        self.assertEqual(dev.regs[16], 0x6B)
        self.assertEqual(stub.handle_command("z3,800100,1"), "OK")
        # Reset, detach and packet framing/ctrl-C.
        dev.pc = 0x1234
        self.assertEqual(stub.handle_command("R"), "OK")
        self.assertEqual(dev.pc, 0)
        self.assertEqual(stub.handle_command("Z0,4,2"), "OK")
        self.assertEqual(stub.handle_command("D"), "OK")
        self.assertFalse(any(v == 0x9598 for v in
                             (dev.flash[4] | (dev.flash[5] << 8),)))
        self.assertTrue(dev.left)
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
            [sys.executable, str(HERE / "avr_jtag_gdbstub.py"), "--self-test"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertIn("self-test OK", proc.stdout)

    def test_hardware_requires_allow_debug(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "avr_jtag_gdbstub.py"),
             "--port", "COM_DOES_NOT_EXIST"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 2)
        self.assertIn("--allow-debug", proc.stderr)

    def test_help_exits_zero(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "avr_jtag_gdbstub.py"), "--help"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertIn("JTAG GDB", proc.stdout)
        self.assertIn("115200", proc.stdout)
        self.assertIn("1000000", proc.stdout)

    def _run_main_with_fake_fw(self, extra_args):
        fw = _PseudoFirmware()
        transport = s.MemoryTransport(on_send=fw.handle)
        with mock.patch.object(g.s, "SerialTransport",
                               return_value=transport), \
                mock.patch.object(g, "serve_gdb_tcp", lambda *a, **k: None):
            rc = g.main(["--port", "COM_TEST", "--allow-debug"] + extra_args)
        self.assertEqual(rc, 0)
        return fw

    def test_main_default_sends_no_register_page_overrides(self) -> None:
        fw = self._run_main_with_fake_fw([])
        self.assertEqual(
            fw.params,
            {g.XPRG_PARAM_JTAG_VARIANT:
             bytes((g.XPRG_JTAG_VARIANT_CLASSIC,))})
        enter_idx = next(i for i, (c, b) in enumerate(fw.commands)
                         if c == s.CMD_XPROG and len(b) > 1 and
                         b[1] == g.XPRG_CMD_JTAG_OCD_ENTER)
        for c, b in fw.commands[:enter_idx]:
            if c == s.CMD_XPROG and len(b) > 1 and \
                    b[1] == g.XPRG_CMD_SET_PARAM:
                self.assertEqual(b[2], g.XPRG_PARAM_JTAG_VARIANT)

    def test_main_explicit_overrides_sent_before_enter(self) -> None:
        fw = self._run_main_with_fake_fw(
            ["--flash-page", "256", "--ocdr", "0x22",
             "--eeprom-regs", "0x1F,0x1E,0x1C,0x1D",
             "--ocd-revision", "3"])
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_PAGESIZE], _u16be(256))
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_OCDR_ADDR], b"\x22")
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_EEPROM_REGS],
                         b"\x1f\x1e\x1c\x1d")
        self.assertEqual(fw.params[g.XPRG_PARAM_JTAG_OCD_REVISION], b"\x03")
        self.assertNotIn(g.XPRG_PARAM_JTAG_SPMCSR_ADDR, fw.params)
        enter_idx = next(i for i, (c, b) in enumerate(fw.commands)
                         if c == s.CMD_XPROG and len(b) > 1 and
                         b[1] == g.XPRG_CMD_JTAG_OCD_ENTER)
        page_idx = next(i for i, (c, b) in enumerate(fw.commands)
                        if c == s.CMD_XPROG and len(b) > 3 and
                        b[1] == g.XPRG_CMD_SET_PARAM and
                        b[2] == g.XPRG_PARAM_JTAG_PAGESIZE)
        self.assertLess(page_idx, enter_idx)


if __name__ == "__main__":
    unittest.main(verbosity=2)
