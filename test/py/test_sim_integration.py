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
            s.PARAM_TOPCARD_DETECT: 0,
            s.PARAM_STATUS: 0,
            s.PARAM_DATA: 0,
            s.PARAM_STATUS_TGT_CONN: 0,
            s.PARAM_DISCHARGEDELAY: 0,
            s.PARAM_SCRATCHMONKEY_STATUS_LEDS: 0,
            s.PARAM_HVPP_ENTRY_ALT: 0,
        }
        with running_sim("bare") as (_t, client, _p):
            for param, value in expected.items():
                with self.subTest(param=hex(param)):
                    self.assertEqual(client.get_parameter(param), value)
            frame = client.transact(s.CMD_GET_PARAMETER, bytes([s.PARAM2_SCK_DURATION]))
            self.assertEqual(frame.payload, b"\x00\x04")
            self.assertEqual(len(frame.body), 4)
            ok = client.set_parameter(s.PARAM_VTARGET, 45)
            self.assertTrue(ok.is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_VTARGET), 45)
            # Oscillator params are stored/read back raw and control clock-out.
            self.assertTrue(client.set_parameter(s.PARAM_OSC_PSCALE, 3).is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_OSC_PSCALE), 3)
            self.assertTrue(client.set_parameter(s.PARAM_OSC_CMATCH, 200).is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_OSC_CMATCH), 200)
            self.assertTrue(client.set_parameter(s.PARAM_OSC_PSCALE, 0x0B).is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_OSC_PSCALE), 11)
            self.assertTrue(client.set_parameter(s.PARAM_OSC_PSCALE, 0).is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_OSC_PSCALE), 0)
            # Unknown GET/SET parameters -> STATUS_CMD_FAILED (0xC0).
            client.transact(s.CMD_GET_PARAMETER, bytes([0x77]),
                            expect_status=s.STATUS_CMD_FAILED)
            frame = client.transact(s.CMD_SET_PARAMETER, bytes([0x77, 0x12]),
                                    expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(frame.command, s.CMD_SET_PARAMETER)

    def test_sck_duration_one_and_two_byte_parameters(self) -> None:
        with running_sim("bare") as (_t, client, _p):
            self.assertTrue(client.set_parameter(s.PARAM_SCK_DURATION, 7).is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_SCK_DURATION), 7)
            frame = client.transact(s.CMD_GET_PARAMETER, bytes([s.PARAM2_SCK_DURATION]))
            self.assertEqual(frame.payload, b"\x00\x07")
            self.assertTrue(client.set_parameter(s.PARAM2_SCK_DURATION, 0x0ABC).is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_SCK_DURATION), 0xBC)
            frame = client.transact(s.CMD_GET_PARAMETER, bytes([s.PARAM2_SCK_DURATION]))
            self.assertEqual(frame.payload, b"\x0a\xbc")
            self.assertEqual(len(frame.body), 4)
            # AVR079 STK600 max duration is 4095 (>=4096 rejected).
            client.transact(s.CMD_SET_PARAMETER,
                            bytes([s.PARAM2_SCK_DURATION, 0x10, 0x00]),
                            expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(client.get_parameter(s.PARAM_SCK_DURATION), 0xBC)
            # AVR068 1-byte max is 254 (255 rejected).
            client.transact(s.CMD_SET_PARAMETER,
                            bytes([s.PARAM_SCK_DURATION, 0xFF]),
                            expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(client.get_parameter(s.PARAM_SCK_DURATION), 0xBC)
            self.assertTrue(client.set_parameter(s.PARAM_SCK_DURATION, 3).is_ok())
            frame = client.transact(s.CMD_GET_PARAMETER, bytes([s.PARAM2_SCK_DURATION]))
            self.assertEqual(frame.payload, b"\x00\x03")

    def test_malformed_parameter_and_load_address_validation(self) -> None:
        with running_sim("bare") as (_t, client, _p):
            self.assertEqual(client.get_parameter(s.PARAM_VTARGET), 50)
            self.assertTrue(client.load_address(0x12345678).is_ok())
            for payload in (b"", bytes([s.PARAM_VTARGET]),
                            bytes([s.PARAM2_SCK_DURATION, 0x12])):
                client.transact(s.CMD_SET_PARAMETER, payload,
                                expect_status=s.STATUS_CMD_FAILED)
            for payload in (b"", bytes([0x77])):
                client.transact(s.CMD_GET_PARAMETER, payload,
                                expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_SET_PARAMETER, bytes([0xCF, 0x12, 0x34]),
                            expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(client.get_parameter(s.PARAM_VTARGET), 50)
            self.assertEqual(client.get_parameter(s.PARAM_SCK_DURATION), 4)
            for payload in (b"", b"\x01", b"\x01\x02", b"\x01\x02\x03",
                            b"\x01\x02\x03\x04\x05"):
                client.transact(s.CMD_LOAD_ADDRESS, payload,
                                expect_status=s.STATUS_CMD_FAILED)
            self.assertTrue(client.load_address(0xDEADBEEF).is_ok())

    def test_load_address_control_stack_and_generic_unknown(self) -> None:
        with running_sim("bare") as (_t, client, _p):
            self.assertTrue(client.load_address(0x12345678).is_ok())
            stack = bytes((0 if i == 0 else 0xFF if i == 1 else (i * 7 + 3) & 0xFF)
                          for i in range(32))
            self.assertTrue(client.transact(s.CMD_SET_CONTROL_STACK, stack).is_ok())
            client.transact(s.CMD_SET_CONTROL_STACK, stack[:31],
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_SET_CONTROL_STACK, stack + b"\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            # Known AVR068 general commands: malformed bodies fail with
            # STATUS_CMD_FAILED; a valid 20-byte SET_DEVICE_PARAMETERS body is
            # accepted; a valid FIRMWARE_UPGRADE magic honestly fails because
            # this application has no upgrade/bootloader handoff mode.
            client.transact(s.CMD_OSCCAL, b"\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            self.assertTrue(client.transact(s.CMD_SET_DEVICE_PARAMETERS,
                                            bytes(20)).is_ok())
            client.transact(s.CMD_SET_DEVICE_PARAMETERS, bytes(19),
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_FIRMWARE_UPGRADE, b"\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_FIRMWARE_UPGRADE, b"fwupgrade\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            frame = client.transact(0x5A, b"\x11\x22", expect_status=s.STATUS_CMD_UNKNOWN)
            self.assertEqual(frame.command, 0x5A)
            self.assertEqual(frame.payload, b"")

    def test_xprog_setmode_and_status_led_parameter(self) -> None:
        with running_sim("bare") as (_t, client, _p):
            # Bare enables XPROG: SETMODE accepts PDI (0), JTAG (1), TPI (2),
            # UPDI (3) and DEBUGWIRE (4); unknown/missing mode rejected.
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x02").is_ok())
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x00").is_ok())
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x03").is_ok())
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x01").is_ok())
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x04").is_ok())
            client.transact(s.CMD_XPROG_SETMODE, b"\x05\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_XPROG_SETMODE, b"\xff\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_XPROG_SETMODE, b"",
                            expect_status=s.STATUS_CMD_FAILED)
            # UPDI SET_PARAM: two-byte FLPAGESIZE/NVMCMD_ADDRX accepted;
            # 12 V UPDI activation is a 0/1 one-shot flag (HV pulse path);
            # pulse width parameter 0x1E is 100..1000 us (2-byte BE).
            frame = client.transact(0x50, b"\x07\x06\x20\x00", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x07, 0x00]))
            frame = client.transact(0x50, b"\x07\x05\x00\x40", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x07, 0x00]))
            frame = client.transact(0x50, b"\x07\x07\x01", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x07, 0x00]))
            frame = client.transact(0x50, b"\x07\x07\x00", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x07, 0x00]))
            frame = client.transact(0x50, b"\x07\x07\x02", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x07, 0x04]))
            frame = client.transact(0x50, b"\x07\x1e\x01\xf4", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x07, 0x00]))
            frame = client.transact(0x50, b"\x07\x1e\x00\x63", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x07, 0x04]))
            # Return to PDI mode for the gating check below.
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x00").is_ok())
            # Unknown XPROG subcmd -> [0x50, 0x7f, XPRG_ERR_FAILED=1].
            frame = client.transact(0x50, b"\x7f", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x7f, 0x01]))
            # PDI mode selected above: data commands before ENTER are gated.
            frame = client.transact(0x50, b"\x02", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x02, 0x01]))
            ok = client.transact(s.CMD_SET_PARAMETER,
                                 bytes([s.PARAM_SCRATCHMONKEY_STATUS_LEDS, 0x0F]))
            self.assertTrue(ok.is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_SCRATCHMONKEY_STATUS_LEDS), 0x0F)

    def test_xprog_jtag_extension_gating_and_no_target_enter(self) -> None:
        for variant in ("bare", "shield"):
            with self.subTest(variant=variant), running_sim(variant) as (_t, client, _p):
                self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x01").is_ok())
                # Vendor SET_PARAM: variant 1=classic, 2=XMEGA(default);
                # classic page size must be a power of two <= 256.
                frame = client.transact(0x50, b"\x07\x09\x01", expect_status=None)
                self.assertEqual(frame.body, bytes([0x50, 0x07, 0x00]))
                frame = client.transact(0x50, b"\x07\x09\x03", expect_status=None)
                self.assertEqual(frame.body, bytes([0x50, 0x07, 0x04]))
                frame = client.transact(0x50, b"\x07\x09\x02", expect_status=None)
                self.assertEqual(frame.body, bytes([0x50, 0x07, 0x00]))
                frame = client.transact(0x50, b"\x07\x0a\x00\x40", expect_status=None)
                self.assertEqual(frame.body, bytes([0x50, 0x07, 0x00]))
                frame = client.transact(0x50, b"\x07\x0a\x00\x03", expect_status=None)
                self.assertEqual(frame.body, bytes([0x50, 0x07, 0x04]))
                # Data commands and GET_IDCODE are gated before ENTER.
                for subcmd in (b"\x02", b"\x03\x01\x00\x00\x00\x00\x00\x00",
                               b"\x05\x01\x00\x00\x00\x00\x00\x01", b"\x06\x01",
                               b"\x10"):
                    frame = client.transact(0x50, subcmd, expect_status=None)
                    self.assertEqual(frame.body[0:3], bytes([0x50, subcmd[0], 0x01]))
                # No target attached: default IDCODE reads 0 -> ENTER fails cleanly.
                frame = client.transact(0x50, b"\x01", expect_status=None)
                self.assertEqual(frame.body, bytes([0x50, 0x01, 0x01]))
                self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x00").is_ok())

    def test_bare_isp_and_hvsp_enter_leave(self) -> None:
        isp_enter = bytes([200, 0, 0, 1, 0, 0x53, 3, 0xAC, 0x53, 0, 0])
        hvsp_enter = bytes([10, 0, 6, 1, 0, 0, 0, 7])
        with running_sim("bare", "--package=0", "--spi-rx=0x53") as (_t, client, _p):
            # Select AVR068 duration 0 -> hardware-capable 1 MHz divider so the
            # simulated hardware SPI response 0x53 is visible (duration 4 =
            # 63,558 Hz uses the default low-speed GPIO software path).
            self.assertTrue(client.set_parameter(s.PARAM_SCK_DURATION, 0).is_ok())
            # Bare ISP always uses the direct D50-D53 IDC06-style path.
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_ISP, isp_enter).is_ok())
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_ISP, b"\x00\x00").is_ok())
            # HVSP auto-selects bare profile 12/13; external VCC (no switching).
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_HVSP, hvsp_enter).is_ok())
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_HVSP, b"").is_ok())
            # Data command outside active mode still gated.
            client.transact(s.CMD_CHIP_ERASE_HVSP, bytes([0, 5]),
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_FLASH_ISP, bytes([0, 2, 0x20]),
                            expect_status=s.STATUS_CMD_FAILED)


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

    def test_hvpp_uploaded_control_stack(self) -> None:
        args = ("--package=10", "--ext=C:0x80:0x80", "--ext=A:0xFF:0x5A")
        default_stack = bytes([
            0x0e, 0x1e, 0x0f, 0x1f, 0x2e, 0x3e, 0x2f, 0x3f,
            0x4e, 0x5e, 0x4f, 0x5f, 0x6e, 0x7e, 0x6f, 0x7f,
            0x66, 0x76, 0x67, 0x77, 0x6a, 0x7a, 0x6b, 0x7b,
            0xbe, 0xfd, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
        ])
        with running_sim("bare", *args) as (_t, client, _p):
            enter = s.payload_enter_progmode_pp(stab_delay=10, progmode_delay=0,
                                                latch_cycles=6, toggle_vtg=0,
                                                power_off_delay=0, reset_delay_ms=0,
                                                reset_delay_100us=0)
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_PP, enter).is_ok())
            self.assertTrue(client.transact(
                s.CMD_SET_CONTROL_STACK, default_stack).is_ok())
            self.assertTrue(client.load_address(0x00000100).is_ok())
            page = s.payload_program_flash_pp_paged(b"\x11\x22\x33\x44", commit=True,
                                                    last_page=False, poll_timeout_ms=5)
            self.assertTrue(client.transact(s.CMD_PROGRAM_FLASH_PP, page).is_ok())
            self.assertEqual(client.transact(
                s.CMD_READ_SIGNATURE_PP, s.payload_read_signature_pp(0)).payload,
                b"\x5a")
            self.assertEqual(client.transact(
                s.CMD_READ_FUSE_PP, s.payload_read_fuse_pp(1)).payload, b"\x5a")
            self.assertTrue(client.transact(s.CMD_CHIP_ERASE_PP,
                                            s.payload_chip_erase_pp(0, 5)).is_ok())
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_PP, b"").is_ok())

    def test_hvpp_enter_without_package_behavior(self) -> None:
        enter = s.payload_enter_progmode_pp(stab_delay=10, progmode_delay=0,
                                            latch_cycles=6, toggle_vtg=0,
                                            power_off_delay=0, reset_delay_ms=0,
                                            reset_delay_100us=0)
        # Shield no-package ENTER returns STATUS_CMD_FAILED (AVR068 5.3.1 /
        # AVR079 5.1 allow only OK/FAILED for ENTER_PROGMODE_PP).
        with running_sim("shield", "--package=0") as (_t, client, _p):
            frame = client.transact(s.CMD_ENTER_PROGMODE_PP, enter,
                                    expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(frame.status, s.STATUS_CMD_FAILED)
            client.transact(s.CMD_LEAVE_PROGMODE_PP, b"",
                            expect_status=s.STATUS_CMD_FAILED)
        # Bare always uses the target-independent fixed-signal HVPP fixture
        # (profile 10 routing), so a fresh session with package 0 still enters
        # HVPP (RDY high here) without assuming a target package.
        with running_sim("bare", "--package=0", "--ext=C:0x80:0x80") as (_t, client, _p):
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_PP, enter).is_ok())
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_PP, b"").is_ok())

    def test_hvpp_mode_gating_validation_and_poll_semantics(self) -> None:
        enter = s.payload_enter_progmode_pp(stab_delay=10, progmode_delay=0,
                                            latch_cycles=6, toggle_vtg=0,
                                            power_off_delay=0, reset_delay_ms=0,
                                            reset_delay_100us=0)
        # No --ext: RDY/BSY stays low, so ENTER fails with STATUS_CMD_FAILED
        # (only OK/FAILED are valid ENTER_PP statuses per AVR068 5.3.1) and
        # leaves no active HVPP session.
        with running_sim("bare", "--package=10") as (_t, client, _p):
            # Outside HVPP mode every data/control command including LEAVE fails.
            client.transact(s.CMD_CHIP_ERASE_PP, bytes([0, 5]),
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_SIGNATURE_PP, b"\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_LEAVE_PROGMODE_PP, b"",
                            expect_status=s.STATUS_CMD_FAILED)
            # Malformed ENTER body (len < 8) is rejected before pins.
            client.transact(s.CMD_ENTER_PROGMODE_PP, b"\x0a\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            frame = client.transact(s.CMD_ENTER_PROGMODE_PP, enter,
                                    expect_status=s.STATUS_CMD_FAILED)
            self.assertEqual(frame.status, s.STATUS_CMD_FAILED)
            # Failed entry did not leave an active HVPP session.
            client.transact(s.CMD_CHIP_ERASE_PP, bytes([0, 0]),
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_SIGNATURE_PP, b"\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_LEAVE_PROGMODE_PP, b"",
                            expect_status=s.STATUS_CMD_FAILED)
        # RDY high: successful entry plus validation/poll semantics.
        with running_sim("bare", "--package=10", "--ext=C:0x80:0x80") as (_t, client, _p):
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_PP,
                                            enter).is_ok())
            # pollTimeout == 0 with RDY high -> OK immediately.
            self.assertTrue(client.transact(s.CMD_CHIP_ERASE_PP,
                                            bytes([0, 0])).is_ok())
            self.assertTrue(client.transact(s.CMD_CHIP_ERASE_PP,
                                            bytes([0, 5])).is_ok())
            # Word/byte mode (mode bit0=0) is accepted; truncated data and
            # odd or oversized reads / out-of-range fuse index rejected.
            self.assertTrue(client.transact(
                s.CMD_PROGRAM_FLASH_PP,
                bytes([0, 2, 0x00, 5, 0xAA, 0x55])).is_ok())
            client.transact(s.CMD_PROGRAM_FLASH_PP,
                            bytes([0, 4, 0x81, 5, 0xAA, 0x55]),
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_FLASH_PP, bytes([0, 1]),
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_FLASH_PP, bytes([0x01, 0x12]),
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_EEPROM_PP, bytes([0x01, 0x11]),
                            expect_status=s.STATUS_CMD_FAILED)
            # Fuse address 3 (ext2) is valid; index 4 is out of range.
            client.transact(s.CMD_PROGRAM_FUSE_PP,
                            bytes([4, 0xE2, 0, 5]),
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_FUSE_PP, b"\x04",
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_PROGRAM_EEPROM_PP,
                            bytes([0, 1, 0x00, 5, 0xAA]),
                            expect_status=s.STATUS_CMD_FAILED)
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_PP, b"").is_ok())

    def test_hvpp_alt_entry_capability_ext_address_and_stk600_params(self) -> None:
        args = ("--package=10", "--ext=C:0x80:0x80", "--ext=A:0xFF:0x5A")
        enter = s.payload_enter_progmode_pp(stab_delay=0, progmode_delay=0,
                                            latch_cycles=6, toggle_vtg=0,
                                            power_off_delay=0, reset_delay_ms=0,
                                            reset_delay_100us=0)
        with running_sim("bare", *args) as (_t, client, _p):
            # Bare default has no VCC switch: alternate HVPP entry is
            # rejected cleanly with STATUS_CMD_FAILED and no active session.
            self.assertTrue(client.set_parameter(s.PARAM_HVPP_ENTRY_ALT, 1).is_ok())
            self.assertEqual(client.get_parameter(s.PARAM_HVPP_ENTRY_ALT), 1)
            client.transact(s.CMD_ENTER_PROGMODE_PP, enter,
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_SIGNATURE_PP, b"\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            self.assertTrue(client.set_parameter(s.PARAM_HVPP_ENTRY_ALT, 0).is_ok())
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_PP, enter).is_ok())
            # >64 KiB extended address: LOAD_ADDRESS bit31 + ext byte 0x01.
            self.assertTrue(client.load_address(0x80010000).is_ok())
            frame = client.transact(s.CMD_READ_FLASH_PP, bytes([0x00, 0x04]))
            self.assertEqual(frame.payload, b"\x5a" * 4 + b"\x00")
            # STK600 serial dialect: general commands/parameters and identical
            # PP command bytes/responses (AVR079 chapter 5 == AVR068 chapter 5).
            frame = client.transact(s.CMD_CHECK_TARGET_CONNECTION,
                                    expect_status=None)
            self.assertEqual(len(frame.body), 3)
            self.assertEqual(frame.body[0], s.CMD_CHECK_TARGET_CONNECTION)
            self.assertTrue(client.transact(
                s.CMD_LOAD_RC_ID_TABLE,
                bytes([0x00, 0x05, 0x00, 0x02, 0x0D, 0xF1, 0x37])).is_ok())
            self.assertTrue(client.transact(
                s.CMD_LOAD_EC_ID_TABLE,
                bytes([0x00, 0x04, 0x00, 0x03, 0xF1, 0x37])).is_ok())
            self.assertTrue(client.transact(
                s.CMD_SET_PARAMETER, bytes([s.PARAM2_AREF0, 0x01, 0xF4])).is_ok())
            frame = client.transact(s.CMD_GET_PARAMETER,
                                    bytes([s.PARAM2_AREF0]), expect_status=None)
            self.assertEqual(frame.payload, b"\x01\xf4")
            frame = client.transact(s.CMD_READ_SIGNATURE_PP,
                                    s.payload_read_signature_pp(0))
            self.assertEqual(frame.payload, b"\x5a")
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_PP, b"").is_ok())

    def test_hvpp_fuse_lock_signature_with_rdy_high(self) -> None:
        args = ("--package=10", "--ext=C:0x80:0x80", "--ext=A:0xFF:0x5A")
        with running_sim("bare", *args) as (_t, client, _p):
            enter = s.payload_enter_progmode_pp(stab_delay=10, progmode_delay=0,
                                                latch_cycles=6, toggle_vtg=0,
                                                power_off_delay=0, reset_delay_ms=0,
                                                reset_delay_100us=0)
            self.assertTrue(client.transact(s.CMD_ENTER_PROGMODE_PP, enter).is_ok())
            for fuse in (0, 1, 2, 3):
                self.assertTrue(client.transact(
                    s.CMD_PROGRAM_FUSE_PP,
                    s.payload_program_fuse_pp(fuse, 0xA5, 0, 5)).is_ok())
                if fuse <= 2:
                    frame = client.transact(s.CMD_READ_FUSE_PP,
                                            s.payload_read_fuse_pp(fuse))
                    self.assertEqual(frame.payload, b"\x5a")
                else:
                    # Classic HVPP has no documented ext2 fuse-read selector:
                    # read index 3 is rejected instead of aliasing lock bits.
                    client.transact(s.CMD_READ_FUSE_PP,
                                    s.payload_read_fuse_pp(3),
                                    expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_READ_FUSE_PP, s.payload_read_fuse_pp(4),
                            expect_status=s.STATUS_CMD_FAILED)
            self.assertTrue(client.transact(
                s.CMD_PROGRAM_LOCK_PP,
                s.payload_program_lock_pp(0xFC, 0, 5)).is_ok())
            self.assertEqual(client.transact(
                s.CMD_READ_LOCK_PP, s.payload_read_lock_pp()).payload, b"\x5a")
            self.assertEqual(client.transact(
                s.CMD_READ_SIGNATURE_PP, s.payload_read_signature_pp(0)).payload,
                b"\x5a")
            self.assertEqual(client.transact(
                s.CMD_READ_OSCCAL_PP, s.payload_read_osccal_pp()).payload, b"\x5a")
            # 272-byte flash read is the max accepted response body (275 bytes).
            frame = client.transact(s.CMD_READ_FLASH_PP,
                                    s.payload_read_mem_pp(272))
            self.assertEqual(len(frame.body), 275)
            self.assertEqual(frame.status, s.STATUS_CMD_OK)
            self.assertTrue(client.transact(s.CMD_LEAVE_PROGMODE_PP, b"").is_ok())


class ShieldSimTests(unittest.TestCase):
    def test_shield_xprog_setmode_and_framing(self) -> None:
        with running_sim("shield", "--package=0") as (_t, client, _p):
            # Bare enables XPROG: SETMODE accepts PDI (0), JTAG (1), TPI (2),
            # UPDI (3) and DEBUGWIRE (4); unknown/missing mode rejected.
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x02").is_ok())
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x00").is_ok())
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x03").is_ok())
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x01").is_ok())
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x04").is_ok())
            client.transact(s.CMD_XPROG_SETMODE, b"\x05\x00",
                            expect_status=s.STATUS_CMD_FAILED)
            client.transact(s.CMD_XPROG_SETMODE, b"",
                            expect_status=s.STATUS_CMD_FAILED)
            self.assertTrue(client.transact(s.CMD_XPROG_SETMODE, b"\x00").is_ok())
            # Unknown XPROG subcmd -> [0x50, 0x7F, XPRG_ERR_FAILED=1].
            frame = client.transact(0x50, b"\x7f", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x7f, 0x01]))
            # PDI mode (selected above): commands before ENTER are gated.
            frame = client.transact(0x50, b"\x02", expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x02, 0x01]))
            frame = client.transact(0x50, b"\x05\x01\x00\x00\x00\x00\x00\x01",
                                    expect_status=None)
            self.assertEqual(frame.body, bytes([0x50, 0x05, 0x01]))

    def test_shield_isp_enter_leave_idc06(self) -> None:
        enter = bytes([200, 100, 25, 32, 0, 0x53, 3, 0xAC, 0x53, 0, 0])
        with running_sim("shield", "--package=0", "--spi-rx=0x53") as (_t, client, _p):
            self.assertTrue(client.set_parameter(s.PARAM_SCK_DURATION, 0).is_ok())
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
    """Raw byte-stream behavior of the hardened parser via the simulator."""

    def test_garbage_before_frame_ignored(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            raw = b"\x00\xFF\x55" + s.Frame.request(7, s.CMD_SIGN_ON).encode()
            transport.send_bytes(raw)
            frame = client.receive_frame(timeout_ms=1000)
            self.assertEqual(frame.seq, 7)
            self.assertEqual(frame.command, s.CMD_SIGN_ON)
            self.assertEqual(frame.payload, b"\x08STK500_2")

    def test_bad_checksum_returns_ack_error_and_skips_command(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            req = bytearray(s.Frame.request(
                1, s.CMD_SET_PARAMETER, bytes([s.PARAM_VTARGET, 45])).encode())
            req[-1] ^= 0xFF
            transport.send_bytes(bytes(req))
            resp = client.receive_frame(timeout_ms=1000)
            expected = s.Frame.response(1, s.ANSWER_CKSUM_ERROR,
                                        s.ANSWER_CKSUM_ERROR).encode()
            self.assertEqual(resp.encode(), expected)
            self.assertEqual(resp.seq, 1)
            self.assertEqual(resp.body, bytes([s.ANSWER_CKSUM_ERROR,
                                               s.ANSWER_CKSUM_ERROR]))
            # Handler did not run...
            self.assertEqual(client.get_parameter(s.PARAM_VTARGET), 50)
            # ...and the next valid frame works immediately.
            self.assertEqual(client.sign_on().payload, b"\x08STK500_2")

    def test_oversize_header_dropped_then_valid_frame_works(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            # 276-byte header (0x0114) exceeds the 275-byte AVR068 limit.
            oversize = bytes([0x1B, 0x00, 0x01, 0x14, 0x0E]) + bytes(12)
            transport.send_bytes(oversize)
            self.assertEqual(transport.recv_bytes(timeout_ms=80), b"")
            transport.send_bytes(s.Frame.request(3, s.CMD_SIGN_ON).encode())
            frame = client.receive_frame(timeout_ms=1000)
            self.assertEqual(frame.seq, 3)

    def test_max_body_275_accepted_276_dropped(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            # Body = command + 275 payload bytes = 276 -> dropped silently.
            oversize = s.Frame.request(2, s.CMD_SIGN_ON, bytes(275)).encode()
            self.assertEqual((oversize[2] << 8) | oversize[3], 276)
            transport.send_bytes(oversize)
            self.assertEqual(transport.recv_bytes(timeout_ms=80), b"")
            # Body = command + 274 payload bytes = 275 -> accepted.
            req = s.Frame.request(3, s.CMD_SIGN_ON, bytes(274)).encode()
            self.assertEqual((req[2] << 8) | req[3], 275)
            transport.send_bytes(req)
            resp = client.receive_frame(timeout_ms=1000)
            self.assertEqual(resp.seq, 3)
            self.assertEqual(resp.command, s.CMD_SIGN_ON)
            self.assertEqual(resp.payload, b"\x08STK500_2")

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

    def test_zero_length_body_returns_unknown_without_dispatch(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            # Prime the session/msgBuffer with a real command first.
            self.assertEqual(client.get_parameter(s.PARAM_VTARGET), 50)
            # Zero-length body: token is still present, checksum B5 for seq 5.
            zero_body = bytes([0x1B, 0x05, 0x00, 0x00, 0x0E, 0x1B ^ 0x05 ^ 0x0E])
            transport.send_bytes(zero_body)
            resp = client.receive_frame(timeout_ms=1000)
            expected = s.Frame.response(5, 0x00, s.STATUS_CMD_UNKNOWN).encode()
            self.assertEqual(resp.encode(), expected)
            self.assertEqual(resp.seq, 5)
            self.assertEqual(resp.body, bytes([0x00, s.STATUS_CMD_UNKNOWN]))
            # No timeout needed: next valid frame works immediately.
            self.assertEqual(client.sign_on().payload, b"\x08STK500_2")

    def test_header_resync_on_message_start(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            # 1B 22 00 01 expects TOKEN; 0x1B restarts header parsing and the
            # remaining bytes are a complete SIGN_ON frame for seq 0x33.
            stream = (bytes([0x1B, 0x22, 0x00, 0x01]) +
                      s.Frame.request(0x33, s.CMD_SIGN_ON).encode())
            transport.send_bytes(stream)
            resp = client.receive_frame(timeout_ms=1000)
            self.assertEqual((resp.seq, resp.command), (0x33, s.CMD_SIGN_ON))
            self.assertEqual(resp.payload, b"\x08STK500_2")

    def test_sequence_0x1b_and_size_low_0x1b_are_valid(self) -> None:
        with running_sim("bare", timeout_ms=500) as (transport, client, _p):
            # Body length 27 (0x001B) and seq 0x1B in one valid frame.
            req = s.Frame.request(0x1B, s.CMD_SIGN_ON, bytes(26)).encode()
            self.assertEqual(req[1], 0x1B)
            self.assertEqual(req[3], 0x1B)
            transport.send_bytes(req)
            resp = client.receive_frame(timeout_ms=1000)
            self.assertEqual((resp.seq, resp.command), (0x1B, s.CMD_SIGN_ON))
            self.assertEqual(resp.payload, b"\x08STK500_2")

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
