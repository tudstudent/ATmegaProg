#!/usr/bin/env python3
"""Read-only XPROG/PDI serial smoke for ATmegaProg (XMEGA validation).

Stock avrdude cannot use XPROG over this firmware's STK500v2 serial link:
avrdude only enables XPROG for programmer types STK600 / AVRISP mkII /
JTAG ICE mkII (stk500v2_use_xprog()), while the serial STK500_2 identity is
handled as PGMTYPE_STK500 and those USB programmer types use a different raw
USB transport. This script speaks the read-only XPROG subset directly over
the same STK500v2 serial framing, using test/py/stk500v2.py.

Safety:
  * Hardware operation requires an explicit --allow-pdi-read flag.
  * Only SIGN_ON, XPROG_SETMODE(PDI), XPROG ENTER_PROGMODE, read-only
    XPROG READ_MEM (application flash by default) and XPROG LEAVE_PROGMODE
    are ever sent. No ERASE, WRITE_MEM, fuse/lock, CRC or ISP/HVPP/HVSP/TPI
    commands exist in this tool.
  * XMEGA VCC must come from an external 3.3 V target supply and PDI_CLK/PDI_DATA
    must go through a level-safe adapter (see docs/hardware/bare_all_protocols_wiring.md).
  * Use a spare target only; run tools/serial_smoke.py first.

Serial port opens keep DTR and RTS deasserted before open (no accidental
Mega 2560 reset/bootloader entry). Stock 16U2 firmware uses 115200
(default); the custom 1 Mbaud full-duplex 16U2 bridge build uses
--baud 1000000 (fixed 1,000,000 8N1; host line coding ignored). Bootloader
uploads stay at 115200 + DTR via PlatformIO or avrdude -c wiring. 2 Mbaud
is not supported.

Examples:
  python tools/xprog_pdi_smoke.py --self-test
  python tools/xprog_pdi_smoke.py --port COM5 --allow-pdi-read
  python tools/xprog_pdi_smoke.py --port COM5 --baud 1000000 --allow-pdi-read
  python tools/xprog_pdi_smoke.py --port COM5 --allow-pdi-read \
      --address 0x00800000 --length 16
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

XPRG_MODE_PDI = 0
XPRG_CMD_ENTER_PROGMODE = 0x01
XPRG_CMD_LEAVE_PROGMODE = 0x02
XPRG_CMD_READ_MEM = 0x05
XPRG_MEM_TYPE_APPL = 1
XPRG_ERR_OK = 0
XPRG_ERR_FAILED = 1
XPRG_ERR_TIMEOUT = 3
MAX_READ = 256
DEFAULT_PDI_APP_ADDRESS = 0x00800000  # XMEGA application flash (data-space mapping)


class PdiReadSmokeError(RuntimeError):
    """Raised when the read-only PDI smoke check fails."""


class UnsafePdiCommandError(ValueError):
    """Raised if this tool attempts a non-read-only command."""


# Only these XPROG subcommands are permitted by this tool (read-only subset).
SAFE_XPROG_SUBCMDS = frozenset({
    XPRG_CMD_ENTER_PROGMODE,
    XPRG_CMD_LEAVE_PROGMODE,
    XPRG_CMD_READ_MEM,
})


def _check_pdi_args(address: int, length: int) -> None:
    if address < 0 or address > 0xFFFFFFFF:
        raise ValueError("address must fit in 32 bits")
    if length < 1 or length > MAX_READ:
        raise ValueError(f"length must be 1..{MAX_READ}")


def _check_xprog_subcmd(subcmd: int) -> None:
    if subcmd not in SAFE_XPROG_SUBCMDS:
        raise UnsafePdiCommandError(
            f"refusing XPROG subcmd 0x{subcmd:02X}: not in read-only whitelist")


class _PdiRunner:
    def __init__(self, transport: s.Transport, timeout_ms: int) -> None:
        self.transport = transport
        self.client = s.Stk500v2Client(transport, timeout_ms=max(1, timeout_ms),
                                       check_seq=False)
        self.seq = 0

    def next_seq(self) -> int:
        value = self.seq
        self.seq = (self.seq + 1) & 0xFF
        return value

    def send(self, command: int, payload: bytes = b"") -> s.Frame:
        seq = self.next_seq()
        self.transport.send_bytes(
            s.Frame.request(seq, command, payload).encode())
        frame = self.client.receive_frame(timeout_ms=self.client.timeout_ms)
        if frame.seq != seq:
            raise PdiReadSmokeError(
                f"sequence mismatch for 0x{command:02X}: got 0x{frame.seq:02X}, "
                f"expected 0x{seq:02X}")
        return frame

    def send_xprog(self, subcmd: int, payload: bytes = b"") -> bytes:
        _check_xprog_subcmd(subcmd)
        frame = self.send(s.CMD_XPROG, bytes((subcmd,)) + payload)
        body = frame.body
        if len(body) < 3 or body[0] != s.CMD_XPROG or body[1] != subcmd:
            raise PdiReadSmokeError(
                f"malformed XPROG response for subcmd 0x{subcmd:02X}: {body.hex()}")
        if body[2] != XPRG_ERR_OK:
            raise PdiReadSmokeError(
                f"XPROG subcmd 0x{subcmd:02X} failed with status 0x{body[2]:02X}")
        return body[3:]


def run_pdi_read_smoke(transport: s.Transport, timeout_ms: int = 2000,
                       address: int = DEFAULT_PDI_APP_ADDRESS,
                       length: int = 16, log=print) -> bytes:
    """Run the explicit read-only PDI smoke; returns the read bytes."""
    _check_pdi_args(address, length)
    runner = _PdiRunner(transport, timeout_ms)

    def step(name: str, fn):
        try:
            detail = fn()
        except Exception as exc:  # noqa: BLE001
            log(f"[FAIL] {name}: {exc}")
            if isinstance(exc, PdiReadSmokeError):
                raise
            raise PdiReadSmokeError(f"{name}: {exc}") from exc
        if detail:
            log(f"[PASS] {name}: {detail}")
        return detail

    step("sign_on", lambda: _expect_sign_on(runner))
    step("setmode_pdi", lambda: _expect_setmode_pdi(runner))

    entered = False
    try:
        step("enter_pdi", lambda: _enter_pdi(runner))
        entered = True
        data = step("read_mem", lambda: _read_mem(runner, address, length))
    finally:
        # Leave is itself read-only/safe and releases the PDI reset key; send
        # it whenever ENTER may have succeeded.
        if entered:
            try:
                subcmd = XPRG_CMD_LEAVE_PROGMODE
                _check_xprog_subcmd(subcmd)
                frame = runner.send(s.CMD_XPROG, bytes((subcmd,)))
                body = frame.body
                if (len(body) < 3 or body[0] != s.CMD_XPROG or
                        body[1] != subcmd or body[2] != XPRG_ERR_OK):
                    raise PdiReadSmokeError(
                        f"XPROG LEAVE failed: {body.hex()}")
                log("[PASS] leave_pdi: programming mode released")
            except Exception as exc:  # noqa: BLE001
                log(f"[WARN] leave_pdi failed: {exc}")
    log("Read-only PDI smoke passed (no erase/write/program commands sent).")
    return data


def _expect_sign_on(runner: _PdiRunner) -> str:
    frame = runner.send(s.CMD_SIGN_ON)
    expected = bytes((s.CMD_SIGN_ON, s.STATUS_CMD_OK, 8)) + b"STK500_2"
    if frame.body != expected:
        raise PdiReadSmokeError(
            f"unexpected SIGN_ON response: {frame.body.hex()}")
    return 'identity "STK500_2"'


def _expect_setmode_pdi(runner: _PdiRunner) -> str:
    frame = runner.send(s.CMD_XPROG_SETMODE, bytes((XPRG_MODE_PDI,)))
    if frame.body != bytes((s.CMD_XPROG_SETMODE, s.STATUS_CMD_OK)):
        raise PdiReadSmokeError(
            f"SETMODE PDI failed: {frame.body.hex()}")
    return "XPRG_MODE_PDI selected"


def _enter_pdi(runner: _PdiRunner) -> str:
    runner.send_xprog(XPRG_CMD_ENTER_PROGMODE)
    return "entered PDI programming mode"


def _read_mem(runner: _PdiRunner, address: int, length: int) -> bytes:
    payload = bytes((XPRG_MEM_TYPE_APPL,
                     (address >> 24) & 0xFF, (address >> 16) & 0xFF,
                     (address >> 8) & 0xFF, address & 0xFF,
                     (length >> 8) & 0xFF, length & 0xFF))
    data = runner.send_xprog(XPRG_CMD_READ_MEM, payload)
    if len(data) != length:
        raise PdiReadSmokeError(
            f"READ_MEM returned {len(data)} bytes, expected {length}")
    return data


# ---- in-memory pseudo firmware for --self-test / unit tests -----------------

class _SelfTestXprogDevice:
    """Minimal read-only STK500v2 + XPROG/PDI responder for tests."""

    def __init__(self) -> None:
        self.pdi_mode = False
        self.pdi_session = False
        self.mem = {0x00800000 + i: (0xA0 + i) & 0xFF for i in range(256)}
        self.fail_read = False

    def handle(self, chunk: bytes) -> bytes | None:
        if len(chunk) < 4 or chunk[0] != s.MESSAGE_START:
            return None
        seq = chunk[1]
        size = (chunk[2] << 8) | chunk[3]
        if len(chunk) < 4:
            return None
        # Full frame: start+seq+size2+token+body+checksum
        if len(chunk) < 5:
            return None
        token = chunk[4]
        if token != s.TOKEN:
            return None
        total = 5 + size + 1
        if len(chunk) < total:
            return None
        body = chunk[5:5 + size]
        checksum = chunk[5 + size]
        if checksum != s.xor_checksum(chunk[:5 + size]):
            return s.Frame(seq, bytes((s.ANSWER_CKSUM_ERROR,
                                       s.ANSWER_CKSUM_ERROR))).encode()
        if size == 0:
            return s.Frame(seq, bytes((0x00, s.STATUS_CMD_UNKNOWN))).encode()
        cmd = body[0]
        if cmd == s.CMD_SIGN_ON:
            return s.Frame.response(seq, cmd, s.STATUS_CMD_OK,
                                    b"\x08STK500_2").encode()
        if cmd == s.CMD_XPROG_SETMODE:
            if len(body) >= 2 and body[1] == XPRG_MODE_PDI:
                self.pdi_mode = True
                return s.Frame.response(seq, cmd, s.STATUS_CMD_OK).encode()
            return s.Frame.response(seq, cmd, s.STATUS_CMD_FAILED).encode()
        if cmd == s.CMD_XPROG:
            return self._handle_xprog(seq, body)
        return s.Frame.response(seq, cmd, s.STATUS_CMD_UNKNOWN).encode()

    def _handle_xprog(self, seq: int, body: bytes) -> bytes:
        if len(body) < 2:
            return s.Frame(seq, bytes((s.CMD_XPROG, 0x00,
                                       XPRG_ERR_FAILED))).encode()
        subcmd = body[1]
        if subcmd == XPRG_CMD_ENTER_PROGMODE:
            if not self.pdi_mode:
                return s.Frame(seq, bytes((s.CMD_XPROG, subcmd,
                                           XPRG_ERR_FAILED))).encode()
            self.pdi_session = True
            return s.Frame(seq, bytes((s.CMD_XPROG, subcmd,
                                       XPRG_ERR_OK))).encode()
        if subcmd == XPRG_CMD_LEAVE_PROGMODE:
            self.pdi_session = False
            return s.Frame(seq, bytes((s.CMD_XPROG, subcmd,
                                       XPRG_ERR_OK))).encode()
        if subcmd == XPRG_CMD_READ_MEM:
            if not self.pdi_mode or not self.pdi_session or len(body) < 9:
                return s.Frame(seq, bytes((s.CMD_XPROG, subcmd,
                                           XPRG_ERR_FAILED))).encode()
            if self.fail_read:
                return s.Frame(seq, bytes((s.CMD_XPROG, subcmd,
                                           XPRG_ERR_FAILED))).encode()
            addr = int.from_bytes(body[3:7], "big")
            length = int.from_bytes(body[7:9], "big")
            data = bytes(self.mem.get((addr + i) & 0xFFFFFF, 0xFF)
                         for i in range(length))
            return s.Frame(seq, bytes((s.CMD_XPROG, subcmd, XPRG_ERR_OK)) +
                           data).encode()
        return s.Frame(seq, bytes((s.CMD_XPROG, subcmd,
                                   XPRG_ERR_FAILED))).encode()


def make_self_test_transport(
        device: _SelfTestXprogDevice | None = None) -> s.MemoryTransport:
    dev = device if device is not None else _SelfTestXprogDevice()
    return s.MemoryTransport(on_send=dev.handle)


def run_self_test(timeout_ms: int = 30) -> int:
    transport = make_self_test_transport()
    try:
        data = run_pdi_read_smoke(transport, timeout_ms=timeout_ms, log=lambda _l: None)
    except PdiReadSmokeError as exc:
        print(f"XPROG/PDI read-only self-test FAILED: {exc}", file=sys.stderr)
        return 1
    expected = bytes((0xA0 + i) & 0xFF for i in range(16))
    if data != expected:
        print("XPROG/PDI read-only self-test FAILED: unexpected read data",
              file=sys.stderr)
        return 1
    print("XPROG/PDI read-only self-test OK: 16 bytes read from in-memory "
          "pseudo firmware, no hardware and no writes.")
    return 0


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(
        description="Read-only XPROG/PDI smoke for XMEGA (explicit "
                    "--allow-pdi-read required for hardware; no erase/write).")
    parser.add_argument("--port", help="serial port, e.g. COM5 or /dev/ttyACM0")
    parser.add_argument("--baud", type=int, default=115200,
                        help="serial baud rate: 115200 stock 16U2 (default) "
                             "or 1000000 custom 1 Mbaud 16U2 bridge; "
                             "DTR/RTS are deasserted before open")
    parser.add_argument("--timeout", type=float, default=2.0,
                        help="response timeout in seconds (default 2.0)")
    parser.add_argument("--address", default="0x00800000",
                        help="PDI byte address to read (default 0x00800000)")
    parser.add_argument("--length", type=int, default=16,
                        help="number of bytes to read (1..256, default 16)")
    parser.add_argument("--allow-pdi-read", action="store_true",
                        help="required opt-in for read-only PDI ENTER/READ/LEAVE")
    parser.add_argument("--self-test", action="store_true",
                        help="run against in-memory pseudo firmware (no hardware)")
    args = parser.parse_args(argv)

    if args.self_test:
        return run_self_test()
    if not args.port:
        parser.error("--port is required unless --self-test is used")
    try:
        address = int(args.address, 0)
        _check_pdi_args(address, args.length)
    except ValueError as exc:
        parser.error(str(exc))
    if not args.allow_pdi_read:
        print("Refusing to touch PDI hardware without --allow-pdi-read. "
              "This tool only performs read-only PDI ENTER/READ_MEM/LEAVE; "
              "see docs/hardware/bringup_checklist.md.", file=sys.stderr)
        return 2

    timeout_ms = max(1, int(args.timeout * 1000))
    try:
        transport = s.SerialTransport(args.port, baudrate=args.baud,
                                      timeout_s=args.timeout)
    except Exception as exc:  # pyserial/open errors
        print(f"ERROR: cannot open serial port {args.port}: {exc}",
              file=sys.stderr)
        return 2
    try:
        data = run_pdi_read_smoke(transport, timeout_ms=timeout_ms,
                                  address=address, length=args.length)
    except PdiReadSmokeError as exc:
        print(f"XPROG/PDI read-only smoke FAILED: {exc}", file=sys.stderr)
        return 1
    finally:
        try:
            transport.close()
        except Exception:
            pass
    print(f"Read {len(data)} bytes at 0x{address:08X}: {data.hex()}")
    print("XPROG/PDI read-only smoke OK; no erase/write commands were sent.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
