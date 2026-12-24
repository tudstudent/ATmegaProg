"""Unit tests for tools/xprog_pdi_smoke.py (in-memory pseudo PDI firmware)."""

from __future__ import annotations

import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import xprog_pdi_smoke as x  # noqa: E402
import stk500v2 as s  # noqa: E402


class XprogPdiSmokeTests(unittest.TestCase):
    def test_read_only_smoke_passes_and_returns_expected_bytes(self) -> None:
        transport = x.make_self_test_transport()
        data = x.run_pdi_read_smoke(transport, timeout_ms=20, length=16,
                                    log=lambda _line: None)
        self.assertEqual(data, bytes((0xA0 + i) & 0xFF for i in range(16)))

    def test_smoke_sends_only_read_only_whitelisted_commands(self) -> None:
        transport = x.make_self_test_transport()
        x.run_pdi_read_smoke(transport, timeout_ms=20, length=8,
                             address=0x00800010, log=lambda _line: None)
        decoder = s.FrameDecoder()
        frames = decoder.feed(transport.sent_bytes)
        self.assertTrue(all(f is not None for f in frames))
        self.assertEqual([f.command for f in frames], [
            s.CMD_SIGN_ON,
            s.CMD_XPROG_SETMODE,
            s.CMD_XPROG,
            s.CMD_XPROG,
            s.CMD_XPROG,
        ])
        self.assertEqual(frames[1].body, bytes((s.CMD_XPROG_SETMODE, 0)))
        self.assertEqual(frames[2].body, bytes((s.CMD_XPROG, 0x01)))
        # READ_MEM: APPL, address 0x00800010 BE, length 8 BE.
        self.assertEqual(frames[3].body,
                         bytes((s.CMD_XPROG, 0x05, 1,
                                0x00, 0x80, 0x00, 0x10,
                                0x00, 0x08)))
        self.assertEqual(frames[4].body, bytes((s.CMD_XPROG, 0x02)))
        # No write/erase/CRC/other command bytes anywhere in the stream.
        for frame in frames:
            if frame.command == s.CMD_XPROG:
                self.assertIn(frame.body[1], x.SAFE_XPROG_SUBCMDS)
            self.assertNotIn(frame.command, (
                s.CMD_ENTER_PROGMODE_ISP, s.CMD_ENTER_PROGMODE_PP,
                s.CMD_ENTER_PROGMODE_HVSP, s.CMD_LEAVE_PROGMODE_ISP,
                s.CMD_CHIP_ERASE_ISP, s.CMD_CHIP_ERASE_PP,
                s.CMD_CHIP_ERASE_HVSP, s.CMD_PROGRAM_FLASH_ISP,
                s.CMD_PROGRAM_FLASH_PP, s.CMD_PROGRAM_FLASH_HVSP))

    def test_whitelist_rejects_erase_write_crc(self) -> None:
        for subcmd in (0x03, 0x04, 0x06, 0x7F):
            with self.assertRaises(x.UnsafePdiCommandError):
                x._check_xprog_subcmd(subcmd)
        for valid in x.SAFE_XPROG_SUBCMDS:
            x._check_xprog_subcmd(valid)

    def test_argument_validation(self) -> None:
        with self.assertRaises(ValueError):
            x._check_pdi_args(0x00800000, 0)
        with self.assertRaises(ValueError):
            x._check_pdi_args(0x00800000, 257)
        with self.assertRaises(ValueError):
            x._check_pdi_args(-1, 16)
        transport = s.MemoryTransport()
        with self.assertRaises(ValueError):
            x.run_pdi_read_smoke(transport, length=0)
        self.assertEqual(transport.sent_bytes, b"")

    def test_read_failure_is_reported_and_leave_is_attempted(self) -> None:
        device = x._SelfTestXprogDevice()
        device.fail_read = True
        transport = s.MemoryTransport(on_send=device.handle)
        lines = []
        with self.assertRaises(x.PdiReadSmokeError):
            x.run_pdi_read_smoke(transport, timeout_ms=20,
                                 log=lines.append)
        self.assertTrue(any("[FAIL] read_mem" in line for line in lines))
        self.assertFalse(device.pdi_session)  # LEAVE cleared session

    def test_timeout_is_reported(self) -> None:
        transport = s.MemoryTransport(on_send=lambda _chunk: None)
        with self.assertRaises(x.PdiReadSmokeError):
            x.run_pdi_read_smoke(transport, timeout_ms=10,
                                 log=lambda _line: None)

    def test_cli_requires_allow_flag_before_opening_port(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "xprog_pdi_smoke.py"),
             "--port", "COM_DOES_NOT_EXIST"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 2)
        self.assertIn("--allow-pdi-read", proc.stderr)

    def test_self_test_exits_zero_without_hardware(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "xprog_pdi_smoke.py"), "--self-test"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertIn("self-test OK", proc.stdout)

    def test_help_exits_zero(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "xprog_pdi_smoke.py"), "--help"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertIn("Read-only XPROG/PDI smoke", proc.stdout)
        self.assertIn("115200", proc.stdout)
        self.assertIn("1000000", proc.stdout)
        self.assertIn("DTR/RTS", proc.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
