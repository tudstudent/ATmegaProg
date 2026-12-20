"""Protocol integration tests driving the host firmware simulator (sim_main)
over stdin/stdout pipes using the vendored STK500v2 client/codec.

Build the simulators first:  make -C test all
Run:                        python -m unittest discover -s test/py -p "test_*.py" -v
"""

from __future__ import annotations

import contextlib
import os
import subprocess
import sys
import time
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import stk500v2 as s  # noqa: E402

BUILD_DIR = HERE.parent / "build"
EXE_SUFFIX = ".exe" if os.name == "nt" else ""


def sim_path(variant: str) -> Path:
    return BUILD_DIR / f"sim_main_{variant}{EXE_SUFFIX}"


@contextlib.contextmanager
def running_sim(variant: str, *args: str, timeout_ms: int = 2000):
    """Start sim_main_<variant> and yield (transport, client, process)."""
    exe = sim_path(variant)
    if not exe.exists():
        raise RuntimeError(f"simulator binary missing: {exe}; run `make -C test` first")
    proc = subprocess.Popen([str(exe), *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
    transport = s.PipeTransport(proc)
    client = s.Stk500v2Client(transport, timeout_ms=timeout_ms)
    try:
        yield transport, client, proc
    finally:
        try:
            transport.close()
        except Exception:
            pass
        try:
            proc.wait(timeout=2)
        except Exception:
            proc.kill()
            proc.wait(timeout=2)
        for stream in (proc.stdin, proc.stdout):
            try:
                if stream is not None:
                    stream.close()
            except Exception:
                pass


class GeneralCommandSimTests(unittest.TestCase):
    """Both variants implement the general STK500v2 commands identically."""

    def test_sign_on_golden_payload_and_sequence_echo(self) -> None:
        for variant in ("bare", "shield"):
            with self.subTest(variant=variant), running_sim(variant) as (_t, client, _p):
                frame = client.sign_on()
                self.assertEqual(frame.command, s.CMD_SIGN_ON)
                self.assertEqual(frame.status, s.STATUS_CMD_OK)
                self.assertEqual(frame.payload, b"\x08STK500_2")
                self.assertEqual(frame.seq, 0)
                self.assertEqual(frame.encode(), bytes.fromhex(
                    "1B00000B0E01000853544B3530305F3203"))

                f2 = client.transact(s.CMD_SIGN_ON, seq=0x22)
                self.assertEqual(f2.seq, 0x22)
                self.assertEqual(f2.payload, b"\x08STK500_2")
                f3 = client.transact(s.CMD_SIGN_ON, seq=0xFF)
                self.assertEqual(f3.seq, 0xFF)

    def test_parameter_defaults_set_get_and_unknown(self) -> None:
        expected = {
            s.PARAM_BUILD_NUMBER_LOW: 16,
            s.PARAM_BUILD_NUMBER_HIGH: 1,
            s.PARAM_HW_VER: 2,
            s.PARAM_SW_MAJOR: 2,
            s.PARAM_SW_MINOR: 10,
            s.PARAM_VTARGET: 50,
            s.PARAM_VADJUST: 50,
            s.PARAM_OSC_PSCALE: 1,
            s.PARAM_OSC_CMATCH: 80,
            s.PARAM_SCK_DURATION: 4,
            s.PARAM_RESET_POLARITY: 1,
            s.PARAM_CONTROLLER_INIT: 0,
            # Baseline: unknown GET parameter returns OK with value 0.
            s.PARAM_TOPCARD_DETECT: 0,
        }
        with running_sim("bare") as (_t, client, _p):
            for param, value in expected.items():
                with self.subTest(param=hex(param)):
                    self.assertEqual(client.get_parameter(param), value)
            ok = client.set_parameter(s.PARAM_VTARGET, 45)
            self.assertTrue(ok.is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_VTARGET), 45)
            # Baseline: unknown SET parameter -> STATUS_SET_PARAM_MISSING (0x82).
            frame = client.transact(s.CMD_SET_PARAMETER, bytes([0x77, 0x12]),
                                    expect_status=0x82)
            self.assertEqual(frame.command, s.CMD_SET_PARAMETER)

    def test_load_address_control_stack_and_generic_unknown(self) -> None:
        with running_sim("bare") as (_t, client, _p):
            self.assertTrue(client.load_address(0x12345678).is_ok())
            stack = bytes((i * 7 + 3) & 0xFF for i in range(32))
            self.assertTrue(client.transact(s.CMD_SET_CONTROL_STACK, stack).is_ok())
            self.assertEqual(client.transact(s.CMD_OSCCAL, b"\x00",
                                             expect_status=s.STATUS_CMD_UNKNOWN).status,
                             s.STATUS_CMD_UNKNOWN)
            self.assertEqual(client.transact(s.CMD_SET_DEVICE_PARAMETERS, bytes(20),
                                             expect_status=s.STATUS_CMD_UNKNOWN).status,
                             s.STATUS_CMD_UNKNOWN)
            self.assertEqual(client.transact(s.CMD_FIRMWARE_UPGRADE, b"\x00",
                                             expect_status=s.STATUS_CMD_UNKNOWN).status,
                             s.STATUS_CMD_UNKNOWN)
            frame = client.transact(0x5A, b"\x11\x22", expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(frame.command, 0x5A)

    def test_bare_rejects_isp_and_hvsp_enter(self) -> None:
        isp_enter = bytes([200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0])
        hvsp_enter = bytes([10, 0, 6, 1, 0, 0, 0, 7])
        with running_sim("bare") as (_t, client, _p):
            f1 = client.transact(s.CMD_ENTER_PROGMODE_ISP, isp_enter,
                                 expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(f1.command, s.CMD_ENTER_PROGMODE_ISP)
            f2 = client.transact(s.CMD_ENTER_PROGMODE_HVSP, hvsp_enter,
                                 expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(f2.command, s.CMD_ENTER_PROGMODE_HVSP)


class HvppSimTests(unittest.TestCase):
    def test_hvpp_enter_read_signature_program_page_leave(self) -> None:
        args = ("--package=10", "--ext=C:0x80:0x80", "--ext=A:0xFF:0x5A")
        with running_sim("bare", *args) as (_t, client, _p):
            enter = s.payload_enter_progmode_pp(stab_delay=10, progmode_delay=0,
                                                latch_cycles=5, toggle_vtg=0,
                                                power_off_delay=0, reset_delay_ms=1,
                                                reset_delay_100us=5)
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_PP, enter).is_ok())
            self.assertTrue(client.load_address(0x00000100).is_ok())

            sig = client.transact(s.CMD_READ_SIGNATURE_PP,
                                  s.payload_read_signature_pp(0))
            self.assertEqual(sig.payload, b"\x5A")
            sig2 = client.transact(s.CMD_READ_SIGNATURE_PP,
                                   s.payload_read_signature_pp(1))
            self.assertEqual(sig2.payload, b"\x5A")

            page = s.payload_program_flash_pp_paged(b"\x11\x22\x33\x44", commit=True,
                                                    last_page=False, poll_timeout_ms=5)
            self.assertTrue(client.transact(s.CMD_PROGRAM_FLASH_PP, page).is_ok())
            erase = client.transact(s.CMD_CHIP_ERASE_PP,
                                    s.payload_chip_erase_pp(pulse_width=0, poll_timeout_ms=5))
            self.assertTrue(erase.is_ok())
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_PP, b"").is_ok())

    def test_hvpp_enter_without_package_times_out(self) -> None:
        enter = s.payload_enter_progmode_pp(stab_delay=10, progmode_delay=0,
                                            latch_cycles=6, toggle_vtg=0,
                                            power_off_delay=0, reset_delay_ms=0,
                                            reset_delay_100us=0)
        with running_sim("bare", "--package=0") as (_t, client, _p):
            frame = client.transact(s.CMD_ENTER_PROGMODE_PP, enter,
                                    expect_status=s.STATUS_CMD_TOUT)
            self.assertEqual(frame.status, s.STATUS_CMD_TOUT)
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_PP, b"").is_ok())


class ShieldSimTests(unittest.TestCase):
    def test_shield_isp_enter_leave_idc06(self) -> None:
        enter = bytes([200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0])
        with running_sim("shield", "--package=0", "--spi-rx=0x53") as (_t, client, _p):
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_ISP, enter).is_ok())
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_ISP, b"\x00\x00").is_ok())

    def test_shield_hvsp_enter_leave(self) -> None:
        # stabDelay, cmdexeDelay, synchCycles, latchCycles, toggleVtg,
        # powerOffDelay, resetDelayMs, resetDelayUs(x10us); pkg 4 = ATtiny84.
        enter = bytes([10, 0, 6, 1, 0, 0, 0, 7])
        with running_sim("shield", "--package=4", "--ext=H:0xFF:0xFF") as (_t, client, _p):
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_HVSP, enter).is_ok())
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_HVSP, b"").is_ok())

    def test_shield_hvpp_fault_sense_reports_failed(self) -> None:
        enter = s.payload_enter_progmode_pp(stab_delay=10, progmode_delay=0,
                                            latch_cycles=6, toggle_vtg=0,
                                            power_off_delay=0, reset_delay_ms=0,
                                            reset_delay_100us=0)
        with running_sim("shield", "--package=1", "--pin=2:1") as (_t, client, _p):
            client.transact(s.CMD_ENTER_PROGMODE_PP, enter,
                            expect_status=s.STATUS_CMD_FAILED)


class MalformedStreamSimTests(unittest.TestCase):
    """Raw byte-stream behavior of the baseline parser via the simulator."""

    def test_garbage_before_frame_ignored(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            raw = b"\x00\xFF\x55" + s.Frame.request(7, s.CMD_SIGN_ON).encode()
            transport.send_bytes(raw)
            frame = client.receive_frame(timeout_ms=1000)
            self.assertEqual(frame.seq, 7)
            self.assertEqual(frame.command, s.CMD_SIGN_ON)
            self.assertEqual(frame.payload, b"\x08STK500_2")

    def test_bad_checksum_silently_dropped_then_valid_frame_works(self) -> None:
        with running_sim("bare", timeout_ms=250) as (transport, client, _p):
            bad = bytearray(s.Frame.request(1, s.CMD_SIGN_ON).encode())
            bad[-1] ^= 0xFF
            transport.send_bytes(bytes(bad))
            with self.assertRaises(s.StkTimeoutError):
                client.receive_frame(timeout_ms=250)
            transport.send_bytes(s.Frame.request(2, s.CMD_SIGN_ON).encode())
            frame = client.receive_frame(timeout_ms=1000)
            self.assertEqual(frame.seq, 2)
            self.assertEqual(frame.command, s.CMD_SIGN_ON)

    def test_oversize_header_dropped_then_valid_frame_works(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            oversize = bytes([0x1B, 0x00, 0x01, 0x1E, 0x0E]) + bytes(12)
            transport.send_bytes(oversize)
            self.assertEqual(transport.recv_bytes(timeout_ms=80), b"")
            transport.send_bytes(s.Frame.request(3, s.CMD_SIGN_ON).encode())
            frame = client.receive_frame(timeout_ms=1000)
            self.assertEqual(frame.seq, 3)

    def test_truncated_frame_abandoned_after_100ms_inter_byte_timeout(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            frame = s.Frame.request(4, s.CMD_SIGN_ON).encode()
            transport.send_bytes(frame[:3])
            self.assertEqual(transport.recv_bytes(timeout_ms=50), b"")
            time.sleep(0.15)  # > 100 ms inter-byte timeout in the firmware
            transport.send_bytes(s.Frame.request(5, s.CMD_SIGN_ON).encode())
            resp = client.receive_frame(timeout_ms=1000)
            self.assertEqual(resp.seq, 5)
            self.assertEqual(resp.command, s.CMD_SIGN_ON)

    def test_zero_length_body_wedges_until_timeout_BASELINE(self) -> None:
        # Baseline quirk: a zero-length body frame is stored as data with
        # msgLength == 0, so the parser only recovers via the 100 ms timeout.
        zero_body = bytes([0x1B, 0x05, 0x00, 0x00, 0x0E, 0x1B ^ 0x05 ^ 0x0E])
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            transport.send_bytes(zero_body)
            self.assertEqual(transport.recv_bytes(timeout_ms=80), b"")
            time.sleep(0.15)
            transport.send_bytes(s.Frame.request(6, s.CMD_SIGN_ON).encode())
            resp = client.receive_frame(timeout_ms=1000)
            self.assertEqual(resp.seq, 6)
            self.assertEqual(resp.command, s.CMD_SIGN_ON)

    def test_concatenated_frames_in_one_write(self) -> None:
        req = (s.Frame.request(10, s.CMD_SIGN_ON).encode() +
               s.Frame.request(11, s.CMD_GET_PARAMETER, bytes([s.PARAM_SW_MINOR])).encode())
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            transport.send_bytes(req)
            r1 = client.receive_frame(timeout_ms=1000)
            r2 = client.receive_frame(timeout_ms=1000)
            self.assertEqual((r1.seq, r1.command), (10, s.CMD_SIGN_ON))
            self.assertEqual((r2.seq, r2.command), (11, s.CMD_GET_PARAMETER))
            self.assertEqual(r2.payload, bytes([10]))


if __name__ == "__main__":
    unittest.main(verbosity=2)
