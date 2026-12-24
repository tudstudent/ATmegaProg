#!/usr/bin/env python3
"""Safe read-only serial smoke test for ATmegaProg (STK500v2).

Connects to a programmer serial port and checks only protocol/general
commands and parser recovery. It NEVER sends ISP/HVPP/HVSP/TPI/PDI/XPROG
entry, erase, fuse/lock or program commands: the safe command whitelist is
SIGN_ON, GET_PARAMETER, SET_PARAMETER (writes back the current harmless
SCK_DURATION value), and LOAD_ADDRESS (0). Malformed-frame checks exercise
bad checksum, zero-length body, bad header timeout and an unknown command.

The serial port is opened with DTR and RTS deasserted before open, so a
normal host session does not reset the Mega 2560 or enter the bootloader.
Stock 16U2 firmware uses 115200 (default); the custom 1 Mbaud full-duplex
16U2 bridge build uses --baud 1000000 (the bridge ignores host line coding
and runs fixed 1,000,000 8N1). Bootloader uploads are separate: PlatformIO
or `avrdude -c wiring -b 115200` (115200 + DTR). 2 Mbaud is not supported.

Examples:
  python tools/serial_smoke.py --list
  python tools/serial_smoke.py --port COM5 --baud 115200
  python tools/serial_smoke.py --port COM5 --baud 1000000
  python tools/serial_smoke.py --self-test
"""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
PY_DIR = ROOT / "test" / "py"
if str(PY_DIR) not in sys.path:
    sys.path.insert(0, str(PY_DIR))

import stk500v2 as s  # noqa: E402

# Strictly non-programming commands. Any attempt to send another command via
# the runner raises UnsafeCommandError.
SAFE_COMMANDS = frozenset({
    s.CMD_SIGN_ON,
    s.CMD_GET_PARAMETER,
    s.CMD_SET_PARAMETER,
    s.CMD_LOAD_ADDRESS,
})

READ_PARAMS = (
    (s.PARAM_BUILD_NUMBER_LOW, "build_low"),
    (s.PARAM_BUILD_NUMBER_HIGH, "build_high"),
    (s.PARAM_HW_VER, "hw_ver"),
    (s.PARAM_SW_MAJOR, "sw_major"),
    (s.PARAM_SW_MINOR, "sw_minor"),
    (s.PARAM_VTARGET, "vtarget"),
    (s.PARAM_SCK_DURATION, "sck_duration"),
    (s.PARAM_RESET_POLARITY, "reset_polarity"),
    (s.PARAM_CONTROLLER_INIT, "controller_init"),
    (s.PARAM_DISCHARGEDELAY, "dischargedelay"),
)

UNKNOWN_PROBE_COMMAND = 0x99


class SmokeError(RuntimeError):
    """Raised when a smoke check fails."""


class UnsafeCommandError(ValueError):
    """Raised when code attempts to send a non-whitelisted command."""


def check_safe_command(command: int) -> None:
    if command not in SAFE_COMMANDS:
        raise UnsafeCommandError(
            f"refusing to send command 0x{command & 0xFF:02X}: not in safe "
            "read-only smoke whitelist"
        )


class _SmokeRunner:
    def __init__(self, transport: s.Transport, timeout_ms: int, log) -> None:
        self.transport = transport
        self.timeout_ms = max(1, int(timeout_ms))
        self.log = log
        self.client = s.Stk500v2Client(transport, timeout_ms=self.timeout_ms,
                                       check_seq=False)
        self.seq = 0

    def next_seq(self) -> int:
        value = self.seq
        self.seq = (self.seq + 1) & 0xFF
        return value

    def send_command(self, command: int, payload: bytes = b"",
                     timeout_ms: int | None = None) -> s.Frame:
        check_safe_command(command)
        seq = self.next_seq()
        self.transport.send_bytes(s.Frame.request(seq, command, payload).encode())
        frame = self.client.receive_frame(
            timeout_ms=self.timeout_ms if timeout_ms is None else timeout_ms)
        if frame.seq != seq:
            raise SmokeError(
                f"sequence mismatch for 0x{command:02X}: got 0x{frame.seq:02X}, "
                f"expected 0x{seq:02X}")
        return frame

    def send_raw(self, raw: bytes, timeout_ms: int | None = None) -> s.Frame:
        self.transport.send_bytes(raw)
        return self.client.receive_frame(
            timeout_ms=self.timeout_ms if timeout_ms is None else timeout_ms)


def _expect_body(frame: s.Frame, expected: bytes, what: str) -> None:
    if frame.body != expected:
        raise SmokeError(
            f"{what}: body {frame.body.hex()} != expected {expected.hex()}")


def run_smoke(transport: s.Transport, timeout_ms: int = 1500,
              log=print) -> list[tuple[str, str]]:
    """Run the read-only smoke suite; returns [(check_name, detail), ...]."""
    runner = _SmokeRunner(transport, timeout_ms=timeout_ms, log=log)
    checks: list[tuple[str, str]] = []

    def step(name: str, fn) -> None:
        try:
            detail = fn()
        except Exception as exc:  # noqa: BLE001 - report and rethrow as smoke failure
            log(f"[FAIL] {name}: {exc}")
            raise SmokeError(f"{name}: {exc}") from exc
        log(f"[PASS] {name}: {detail}")
        checks.append((name, detail))

    def check_sign_on() -> str:
        frame = runner.send_command(s.CMD_SIGN_ON)
        _expect_body(frame, bytes((s.CMD_SIGN_ON, s.STATUS_CMD_OK, 8)) +
                     b"STK500_2", "SIGN_ON")
        return 'identity "STK500_2"'

    step("sign_on", check_sign_on)

    params: dict[int, int] = {}

    def check_get_parameters() -> str:
        parts = []
        for param, name in READ_PARAMS:
            frame = runner.send_command(s.CMD_GET_PARAMETER, bytes((param,)))
            if frame.status != s.STATUS_CMD_OK or len(frame.body) < 3:
                raise SmokeError(
                    f"GET_PARAMETER 0x{param:02X} failed: {frame.body.hex()}")
            value = frame.body[2]
            params[param] = value
            parts.append(f"{name}=0x{value:02X}")
        return ", ".join(parts)

    step("get_parameters", check_get_parameters)

    def check_set_parameter_benign() -> str:
        value = params[s.PARAM_SCK_DURATION]
        frame = runner.send_command(
            s.CMD_SET_PARAMETER, bytes((s.PARAM_SCK_DURATION, value)))
        _expect_body(frame, bytes((s.CMD_SET_PARAMETER, s.STATUS_CMD_OK)),
                     "SET_PARAMETER")
        readback = runner.send_command(s.CMD_GET_PARAMETER,
                                       bytes((s.PARAM_SCK_DURATION,)))
        if readback.status != s.STATUS_CMD_OK or len(readback.body) < 3:
            raise SmokeError(f"SCK_DURATION readback failed: {readback.body.hex()}")
        if readback.body[2] != value:
            raise SmokeError(
                f"SCK_DURATION changed from 0x{value:02X} to 0x{readback.body[2]:02X}")
        return f"SCK_DURATION kept at 0x{value:02X} (session-only, harmless)"

    step("set_parameter_benign", check_set_parameter_benign)

    def check_load_address() -> str:
        frame = runner.send_command(s.CMD_LOAD_ADDRESS, b"\x00\x00\x00\x00")
        _expect_body(frame, bytes((s.CMD_LOAD_ADDRESS, s.STATUS_CMD_OK)),
                     "LOAD_ADDRESS")
        return "LOAD_ADDRESS 0x00000000 accepted (session-only)"

    step("load_address", check_load_address)

    def check_bad_checksum() -> str:
        seq = runner.next_seq()
        raw = bytearray(s.Frame.request(seq, s.CMD_SIGN_ON).encode())
        raw[-1] ^= 0xFF
        frame = runner.send_raw(bytes(raw))
        if frame.seq != seq:
            raise SmokeError(f"bad-checksum response seq {frame.seq} != {seq}")
        _expect_body(frame, bytes((s.ANSWER_CKSUM_ERROR, s.ANSWER_CKSUM_ERROR)),
                     "bad checksum response")
        if not check_sign_on().startswith('identity'):
            raise SmokeError("parser did not recover after checksum error")
        return "ANSWER_CKSUM_ERROR [B0 B0] echoed and parser recovered"

    step("malformed_bad_checksum", check_bad_checksum)

    def check_zero_length_body() -> str:
        seq = runner.next_seq()
        header = bytes((s.MESSAGE_START, seq, 0x00, 0x00, s.TOKEN))
        frame = runner.send_raw(header + bytes((s.xor_checksum(header),)))
        if frame.seq != seq:
            raise SmokeError(f"zero-length response seq {frame.seq} != {seq}")
        _expect_body(frame, bytes((0x00, s.STATUS_CMD_UNKNOWN)),
                     "zero-length response")
        check_sign_on()
        return "zero-length body -> [00 C9] without dispatch and parser recovered"

    step("malformed_zero_length_body", check_zero_length_body)

    def check_bad_header_timeout() -> str:
        seq = runner.next_seq()
        # MESSAGE_START + wrong TOKEN: parser drops the header, no response.
        bad_header = bytes((s.MESSAGE_START, seq, 0x00, 0x01, 0x55))
        wait_ms = min(runner.timeout_ms, 250)
        runner.transport.send_bytes(bad_header)
        try:
            frame = runner.client.receive_frame(timeout_ms=wait_ms)
        except s.StkTimeoutError:
            pass
        else:
            raise SmokeError(
                f"bad header unexpectedly answered: {frame.body.hex()}")
        check_sign_on()
        return f"no response within {wait_ms} ms and parser recovered"

    step("malformed_bad_header_timeout", check_bad_header_timeout)

    def check_unknown_command() -> str:
        seq = runner.next_seq()
        frame = runner.send_raw(
            s.Frame.request(seq, UNKNOWN_PROBE_COMMAND).encode())
        if frame.seq != seq:
            raise SmokeError(f"unknown-command response seq {frame.seq} != {seq}")
        _expect_body(frame,
                     bytes((UNKNOWN_PROBE_COMMAND, s.STATUS_CMD_UNKNOWN)),
                     "unknown command response")
        check_sign_on()
        return "unknown command 0x99 -> [99 C9] and parser recovered"

    step("unknown_command", check_unknown_command)

    return checks


# ---- in-memory pseudo firmware for --self-test / unit tests -----------------

_SELF_TEST_PARAMS = {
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
    s.PARAM_DISCHARGEDELAY: 0,
}


class _SelfTestDevice:
    """Minimal in-memory STK500v2 responder for --self-test/unit tests."""

    def __init__(self) -> None:
        self.params = dict(_SELF_TEST_PARAMS)

    def handle(self, chunk: bytes) -> bytes | None:
        if len(chunk) < 5 or chunk[0] != s.MESSAGE_START:
            return None
        seq = chunk[1]
        size = (chunk[2] << 8) | chunk[3]
        token = chunk[4]
        if token != s.TOKEN:
            return None  # bad header: drop/no response
        total = 5 + size + 1
        if len(chunk) < total:
            return None
        body = chunk[5:5 + size]
        checksum = chunk[5 + size]
        if checksum != s.xor_checksum(chunk[:5 + size]):
            return s.Frame(
                seq, bytes((s.ANSWER_CKSUM_ERROR, s.ANSWER_CKSUM_ERROR))).encode()
        if size == 0:
            return s.Frame(seq, bytes((0x00, s.STATUS_CMD_UNKNOWN))).encode()
        cmd = body[0]
        if cmd == s.CMD_SIGN_ON:
            return s.Frame.response(seq, cmd, s.STATUS_CMD_OK,
                                    b"\x08STK500_2").encode()
        if cmd == s.CMD_GET_PARAMETER and len(body) >= 2:
            value = self.params.get(body[1])
            if value is None:
                return s.Frame.response(seq, cmd, s.STATUS_CMD_FAILED).encode()
            return s.Frame.response(seq, cmd, s.STATUS_CMD_OK,
                                    bytes((value & 0xFF,))).encode()
        if cmd == s.CMD_SET_PARAMETER and len(body) >= 3:
            self.params[body[1]] = body[2]
            return s.Frame.response(seq, cmd, s.STATUS_CMD_OK).encode()
        if cmd == s.CMD_LOAD_ADDRESS and len(body) == 5:
            return s.Frame.response(seq, cmd, s.STATUS_CMD_OK).encode()
        return s.Frame.response(seq, cmd, s.STATUS_CMD_UNKNOWN).encode()


def make_self_test_transport() -> s.MemoryTransport:
    device = _SelfTestDevice()
    return s.MemoryTransport(on_send=device.handle)


def run_self_test(timeout_ms: int = 30) -> int:
    transport = make_self_test_transport()
    try:
        checks = run_smoke(transport, timeout_ms=timeout_ms)
    except SmokeError as exc:
        print(f"serial smoke self-test FAILED: {exc}", file=sys.stderr)
        return 1
    print(f"serial smoke self-test OK: {len(checks)} checks passed "
          "(in-memory pseudo firmware, no hardware).")
    return 0


def list_serial_ports() -> int:
    try:
        from serial.tools import list_ports  # type: ignore[import-not-found]
    except ImportError:
        print("pyserial is required for --list (pip install pyserial)",
              file=sys.stderr)
        return 2
    ports = list(list_ports.comports())
    if not ports:
        print("No serial ports found.")
        return 0
    for port in ports:
        print(f"{port.device}\t{port.description}")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Safe read-only STK500v2 serial smoke test "
                    "(no programming/entry/erase commands are ever sent).")
    parser.add_argument("--port", help="serial port, e.g. COM5 or /dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=115200,
                        help="serial baud rate: 115200 stock 16U2 (default) "
                             "or 1000000 custom 1 Mbaud 16U2 bridge; "
                             "DTR/RTS are deasserted before open")
    parser.add_argument("--timeout", type=float, default=1.5,
                        help="response timeout in seconds (default 1.5)")
    parser.add_argument("--list", action="store_true",
                        help="list serial ports and exit")
    parser.add_argument("--self-test", action="store_true",
                        help="run smoke suite over in-memory pseudo firmware")
    args = parser.parse_args(argv)

    if args.list:
        return list_serial_ports()
    if args.self_test:
        return run_self_test()
    if not args.port:
        parser.error("--port is required unless --list or --self-test is used")

    timeout_ms = max(1, int(args.timeout * 1000))
    try:
        transport = s.SerialTransport(args.port, baudrate=args.baud,
                                      timeout_s=args.timeout)
    except Exception as exc:  # pyserial/open errors
        print(f"ERROR: cannot open serial port {args.port}: {exc}",
              file=sys.stderr)
        return 2
    try:
        checks = run_smoke(transport, timeout_ms=timeout_ms)
    except SmokeError as exc:
        print(f"Serial smoke FAILED: {exc}", file=sys.stderr)
        return 1
    finally:
        try:
            transport.close()
        except Exception:
            pass
    print(f"Serial smoke OK on {args.port}: {len(checks)} read-only checks "
          "passed; no programming commands were sent.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
