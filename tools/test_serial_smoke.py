"""Unit tests for tools/serial_smoke.py using in-memory pseudo transport.

Run from the repository root:
    python -m unittest discover -s tools -p "test_*.py" -v
or:
    python tools/test_serial_smoke.py
"""

from __future__ import annotations

import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
if str(HERE) not in sys.path:
    sys.path.insert(0, str(HERE))

import serial_smoke  # noqa: E402
import stk500v2 as s  # noqa: E402

FORBIDDEN_CMDS = [
    s.CMD_ENTER_PROGMODE_ISP, s.CMD_CHIP_ERASE_ISP, s.CMD_PROGRAM_FLASH_ISP,
    s.CMD_ENTER_PROGMODE_PP, s.CMD_CHIP_ERASE_PP, s.CMD_PROGRAM_FLASH_PP,
    s.CMD_ENTER_PROGMODE_HVSP, s.CMD_CHIP_ERASE_HVSP,
    s.CMD_PROGRAM_FLASH_HVSP, s.CMD_ENTER_PROGMODE_HVSP_STK600,
    s.CMD_LEAVE_PROGMODE_HVSP_STK600,
    s.CMD_XPROG, s.CMD_XPROG_SETMODE,
]


class SerialSmokeTests(unittest.TestCase):
    def test_smoke_passes_with_pseudo_device_and_returns_checks(self) -> None:
        transport = serial_smoke.make_self_test_transport()
        checks = serial_smoke.run_smoke(transport, timeout_ms=20,
                                        log=lambda _line: None)
        names = [name for name, _detail in checks]
        self.assertEqual(names, [
            "sign_on",
            "get_parameters",
            "set_parameter_benign",
            "load_address",
            "malformed_bad_checksum",
            "malformed_zero_length_body",
            "malformed_bad_header_timeout",
            "unknown_command",
        ])

    def test_smoke_never_sends_programming_commands(self) -> None:
        transport = serial_smoke.make_self_test_transport()
        serial_smoke.run_smoke(transport, timeout_ms=20,
                               log=lambda _line: None)
        sent = transport.sent_bytes
        decoder = s.FrameDecoder(allow_zero_length=True)
        frames = decoder.feed(sent)
        commands = [f.command for f in frames
                    if f is not None and f.command is not None]
        allowed = set(serial_smoke.SAFE_COMMANDS) | {
            serial_smoke.UNKNOWN_PROBE_COMMAND}
        for cmd in commands:
            self.assertIn(cmd, allowed)
        for forbidden in FORBIDDEN_CMDS:
            self.assertNotIn(forbidden, commands)
        # Malformed raw frames were also sent, so not every byte decodes.
        self.assertGreaterEqual(len(sent), 32)

    def test_safe_whitelist_disjoint_from_programming_commands(self) -> None:
        for forbidden in FORBIDDEN_CMDS:
            self.assertNotIn(forbidden, serial_smoke.SAFE_COMMANDS)
            with self.assertRaises(serial_smoke.UnsafeCommandError):
                serial_smoke.check_safe_command(forbidden)

    def test_runner_rejects_unsafe_command_before_sending(self) -> None:
        transport = s.MemoryTransport()
        runner = serial_smoke._SmokeRunner(transport, timeout_ms=20,
                                           log=lambda _line: None)
        with self.assertRaises(serial_smoke.UnsafeCommandError):
            runner.send_command(s.CMD_ENTER_PROGMODE_PP, b"\x00" * 7)
        self.assertEqual(transport.sent_bytes, b"")

    def test_pseudo_device_malformed_responses(self) -> None:
        device = serial_smoke._SelfTestDevice()
        # Bad checksum -> [B0 B0] echoing seq.
        bad = bytearray(s.Frame.request(7, s.CMD_SIGN_ON).encode())
        bad[-1] ^= 0xFF
        frame, used = s.decode_frame(device.handle(bytes(bad)))
        self.assertEqual(used, len(device.handle(bytes(bad))))
        self.assertEqual(frame.seq, 7)
        self.assertEqual(frame.body, bytes((s.ANSWER_CKSUM_ERROR,
                                            s.ANSWER_CKSUM_ERROR)))
        # Bad token -> dropped without response.
        self.assertIsNone(device.handle(bytes((s.MESSAGE_START, 1, 0, 1, 0x55))))
        # Zero-length valid frame -> [00 C9].
        zero = bytes((s.MESSAGE_START, 3, 0, 0, s.TOKEN))
        zero += bytes((s.xor_checksum(zero),))
        frame, _ = s.decode_frame(device.handle(zero))
        self.assertEqual(frame.body, bytes((0x00, s.STATUS_CMD_UNKNOWN)))
        # Unknown command -> [cmd C9].
        out = device.handle(s.Frame.request(4, 0x99).encode())
        frame, _ = s.decode_frame(out)
        self.assertEqual(frame.body, bytes((0x99, s.STATUS_CMD_UNKNOWN)))

    def test_smoke_timeout_failure_is_reported(self) -> None:
        transport = s.MemoryTransport(on_send=lambda _chunk: None)
        with self.assertRaises(serial_smoke.SmokeError):
            serial_smoke.run_smoke(transport, timeout_ms=10,
                                   log=lambda _line: None)

    def test_self_test_exits_zero_without_hardware(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "serial_smoke.py"), "--self-test"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertIn("self-test OK", proc.stdout)

    def test_help_exits_zero(self) -> None:
        proc = subprocess.run(
            [sys.executable, str(HERE / "serial_smoke.py"), "--help"],
            cwd=str(ROOT), capture_output=True, text=True, timeout=15)
        self.assertEqual(proc.returncode, 0, proc.stderr + proc.stdout)
        self.assertIn("Safe read-only STK500v2 serial smoke test", proc.stdout)
        # Stock default 115200 and custom 1 Mbaud usage are documented in help.
        self.assertIn("115200", proc.stdout)
        self.assertIn("1000000", proc.stdout)
        self.assertIn("DTR/RTS", proc.stdout)


if __name__ == "__main__":
    unittest.main(verbosity=2)
