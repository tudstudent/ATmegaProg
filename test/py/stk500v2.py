"""stk500v2.py -- dependency-free STK500v2 (AVR068) frame codec + synchronous client.

Python 3.13, standard library only.

Wire format (AVR068 / Atmel STK500v2)
-------------------------------------
    MESSAGE_START (0x1B) | SEQ (1) | SIZE_HI | SIZE_LO | TOKEN (0x0E)
    | BODY (SIZE bytes) | CHECKSUM (1)

* SIZE is the big-endian 16-bit length of BODY (it does NOT include the token).
* CHECKSUM is the XOR of every byte before it: MESSAGE_START ^ SEQ ^ SIZE_HI ^
  SIZE_LO ^ TOKEN ^ BODY[0] ^ ... ^ BODY[SIZE-1].  This is the definition used
  by avrdude, ScratchMonkey (SMoCommand.cpp:159-172) and ATmegaProg
  (stk500v2.h:211-236).
* The programmer echoes the request SEQ in the response.
* Both ATmegaProg (stk500v2.h) and ScratchMonkey (SMoCommand.cpp) use the same
  response-body convention: BODY[0] is the command echo, BODY[1] is the status
  byte, and BODY[2:] is data.  XPROG responses are [0x50, subcmd, status, data].
  Frame.status / Frame.payload below follow that firmware convention; use
  Frame.body for raw access.

This module is intentionally tolerant at the codec layer (it can encode and
decode zero-length bodies and bodies up to 285 bytes, the ATmegaProg buffer
limit) while exposing stricter bounds via constructor parameters so tests can
model both the baseline firmware and hardened behavior.
"""

from __future__ import annotations

import abc
import queue
import threading
import time
from collections import deque
from dataclasses import dataclass
from typing import Callable, Iterable, Optional

# ---------------------------------------------------------------------------
# Protocol constants
# ---------------------------------------------------------------------------

MESSAGE_START = 0x1B
TOKEN = 0x0E
HEADER_SIZE = 5          # MESSAGE_START, SEQ, SIZE_HI, SIZE_LO, TOKEN
CHECKSUM_SIZE = 1
MIN_FRAME_SIZE = HEADER_SIZE + CHECKSUM_SIZE

# AVR068/ScratchMonkey "STK500 hardware limit" body size.
MAX_BODY_AVR068 = 275
# ATmegaProg baseline msgBuffer[285] limit (stk500v2.h:52,1762).
MAX_BODY_FIRMWARE = 285
MAX_BODY = MAX_BODY_FIRMWARE
MAX_SEQ = 0xFF

ANSWER_CKSUM_ERROR = 0xB0

# ---------------------------------------------------------------------------
# Command constants (AVR068 + STK600/XPROG extensions)
# ---------------------------------------------------------------------------

# General commands
CMD_SIGN_ON = 0x01
CMD_SET_PARAMETER = 0x02
CMD_GET_PARAMETER = 0x03
CMD_SET_DEVICE_PARAMETERS = 0x04
CMD_OSCCAL = 0x05
CMD_LOAD_ADDRESS = 0x06
CMD_FIRMWARE_UPGRADE = 0x07
CMD_CHECK_TARGET_CONNECTION = 0x0D
CMD_LOAD_RC_ID_TABLE = 0x0E
CMD_LOAD_EC_ID_TABLE = 0x0F

# ISP commands
CMD_ENTER_PROGMODE_ISP = 0x10
CMD_LEAVE_PROGMODE_ISP = 0x11
CMD_CHIP_ERASE_ISP = 0x12
CMD_PROGRAM_FLASH_ISP = 0x13
CMD_READ_FLASH_ISP = 0x14
CMD_PROGRAM_EEPROM_ISP = 0x15
CMD_READ_EEPROM_ISP = 0x16
CMD_PROGRAM_FUSE_ISP = 0x17
CMD_READ_FUSE_ISP = 0x18
CMD_PROGRAM_LOCK_ISP = 0x19
CMD_READ_LOCK_ISP = 0x1A
CMD_READ_SIGNATURE_ISP = 0x1B
CMD_READ_OSCCAL_ISP = 0x1C
CMD_SPI_MULTI = 0x1D

# Parallel (HVPP) commands
CMD_ENTER_PROGMODE_PP = 0x20
CMD_LEAVE_PROGMODE_PP = 0x21
CMD_CHIP_ERASE_PP = 0x22
CMD_PROGRAM_FLASH_PP = 0x23
CMD_READ_FLASH_PP = 0x24
CMD_PROGRAM_EEPROM_PP = 0x25
CMD_READ_EEPROM_PP = 0x26
CMD_PROGRAM_FUSE_PP = 0x27
CMD_READ_FUSE_PP = 0x28
CMD_PROGRAM_LOCK_PP = 0x29
CMD_READ_LOCK_PP = 0x2A
CMD_READ_SIGNATURE_PP = 0x2B
CMD_READ_OSCCAL_PP = 0x2C
CMD_SET_CONTROL_STACK = 0x2D

# HVSP commands
CMD_ENTER_PROGMODE_HVSP = 0x30
CMD_LEAVE_PROGMODE_HVSP = 0x31
CMD_CHIP_ERASE_HVSP = 0x32
CMD_PROGRAM_FLASH_HVSP = 0x33
CMD_READ_FLASH_HVSP = 0x34
CMD_PROGRAM_EEPROM_HVSP = 0x35
CMD_READ_EEPROM_HVSP = 0x36
CMD_PROGRAM_FUSE_HVSP = 0x37
CMD_READ_FUSE_HVSP = 0x38
CMD_PROGRAM_LOCK_HVSP = 0x39
CMD_READ_LOCK_HVSP = 0x3A
CMD_READ_SIGNATURE_HVSP = 0x3B
CMD_READ_OSCCAL_HVSP = 0x3C
# STK600 bootloader-compatible aliases (ScratchMonkey stk_proto.h:81-84)
CMD_ENTER_PROGMODE_HVSP_STK600 = 0x3D
CMD_LEAVE_PROGMODE_HVSP_STK600 = 0x3E

# XPROG (STK600, TPI/PDI/JTAG) commands
CMD_XPROG = 0x50
CMD_XPROG_SETMODE = 0x51

# STK500 test-mode commands (AVR068 / ScratchMonkey stk_proto.h:103-121)
CMD_ENTER_TESTMODE = 0x60
CMD_LEAVE_TESTMODE = 0x61
CMD_CHIP_WRITE = 0x62
CMD_PROGRAM_FLASH_PARTIAL = 0x63
CMD_PROGRAM_EEPROM_PARTIAL = 0x64
CMD_PROGRAM_SIGNATURE_ROW = 0x65
CMD_READ_FLASH_MARGIN = 0x66
CMD_READ_EEPROM_MARGIN = 0x67
CMD_READ_SIGNATURE_ROW_MARGIN = 0x68
CMD_PROGRAM_TEST_FUSE = 0x69
CMD_READ_TEST_FUSE = 0x6A
CMD_PROGRAM_HIDDEN_FUSE_LOW = 0x6B
CMD_READ_HIDDEN_FUSE_LOW = 0x6C
CMD_PROGRAM_HIDDEN_FUSE_HIGH = 0x6D
CMD_READ_HIDDEN_FUSE_HIGH = 0x6E
CMD_PROGRAM_HIDDEN_FUSE_EXT = 0x6F
CMD_READ_HIDDEN_FUSE_EXT = 0x70

# JTAG (unimplemented in both firmwares, constants for completeness)
CMD_JTAG_AVR32 = 0x80
CMD_ENTER_PROGMODE_JTAG_AVR32 = 0x81
CMD_LEAVE_PROGMODE_JTAG_AVR32 = 0x82
CMD_JTAG_AVR = 0x90

# ---------------------------------------------------------------------------
# Status constants
# ---------------------------------------------------------------------------

STATUS_CMD_OK = 0x00
STATUS_CMD_TOUT = 0x80
STATUS_RDY_BSY_TOUT = 0x81
STATUS_SET_PARAM_MISSING = 0x82
STATUS_CMD_FAILED = 0xC0
STATUS_CKSUM_ERROR = 0xC1
STATUS_CMD_UNKNOWN = 0xC9

# ---------------------------------------------------------------------------
# Parameter constants
# ---------------------------------------------------------------------------

PARAM_BUILD_NUMBER_LOW = 0x80
PARAM_BUILD_NUMBER_HIGH = 0x81
PARAM_HW_VER = 0x90
PARAM_SW_MAJOR = 0x91
PARAM_SW_MINOR = 0x92
PARAM_VTARGET = 0x94
PARAM_VADJUST = 0x95
PARAM_OSC_PSCALE = 0x96
PARAM_OSC_CMATCH = 0x97
PARAM_SCK_DURATION = 0x98
PARAM_TOPCARD_DETECT = 0x9A
PARAM_STATUS = 0x9C
PARAM_DATA = 0x9D
PARAM_RESET_POLARITY = 0x9E
PARAM_CONTROLLER_INIT = 0x9F

# STK600 / extended parameters
PARAM_STATUS_TGT_CONN = 0xA1
PARAM_DISCHARGEDELAY = 0xA4
PARAM_SOCKETCARD_ID = 0xA5
PARAM_ROUTINGCARD_ID = 0xA6
PARAM_EXPCARD_ID = 0xA7
PARAM_SW_MAJOR_SLAVE1 = 0xA8
PARAM_SW_MINOR_SLAVE1 = 0xA9
PARAM_SW_MAJOR_SLAVE2 = 0xAA
PARAM_SW_MINOR_SLAVE2 = 0xAB
PARAM_BOARD_ID_STATUS = 0xAD
PARAM_RESET = 0xB4

# 2-byte parameters (id >= 0xC0)
PARAM2_SCK_DURATION = 0xC0
PARAM2_CLOCK_CONF = 0xC1
PARAM2_AREF0 = 0xC2
PARAM2_AREF1 = 0xC3

# ScratchMonkey vendor-specific parameter (avrdude.patch)
PARAM_SCRATCHMONKEY_STATUS_LEDS = 0x2A
# ATmegaProg generic HVPP alternate entry selector (0 normal, 1 alternate)
PARAM_HVPP_ENTRY_ALT = 0x2B
SCRATCHMONKEY_RDY_LED = 1 << 0
SCRATCHMONKEY_PGM_LED = 1 << 1
SCRATCHMONKEY_VFY_LED = 1 << 2
SCRATCHMONKEY_ERR_LED = 1 << 3

# JTAG parameters from stk_proto.h
PARAM_JTAG_ALLOW_FULL_PAGE_STREAM = 0x50
PARAM_JTAG_EEPROM_PAGE_SIZE = 0x52
PARAM_JTAG_DAISY_BITS_BEFORE = 0x53
PARAM_JTAG_DAISY_BITS_AFTER = 0x54
PARAM_JTAG_DAISY_UNITS_BEFORE = 0x55
PARAM_JTAG_DAISY_UNITS_AFTER = 0x56
PARAM2_JTAG_FLASH_SIZE_H = 0xC5
PARAM2_JTAG_FLASH_SIZE_L = 0xC6
PARAM2_JTAG_FLASH_PAGE_SIZE = 0xC7
PARAM2_RC_ID_TABLE_REV = 0xC8
PARAM2_EC_ID_TABLE_REV = 0xC9

# XPROG sub-constants
XPRG_MODE_PDI = 0
XPRG_MODE_JTAG = 1
XPRG_MODE_TPI = 2
XPRG_MODE_UPDI = 3

XPRG_CMD_ENTER_PROGMODE = 0x01
XPRG_CMD_LEAVE_PROGMODE = 0x02
XPRG_CMD_ERASE = 0x03
XPRG_CMD_WRITE_MEM = 0x04
XPRG_CMD_READ_MEM = 0x05
XPRG_CMD_CRC = 0x06
XPRG_CMD_SET_PARAM = 0x07

XPRG_MEM_TYPE_DATA = 0
XPRG_MEM_TYPE_APPL = 1
XPRG_MEM_TYPE_BOOT = 2
XPRG_MEM_TYPE_EEPROM = 3
XPRG_MEM_TYPE_FUSE = 4
XPRG_MEM_TYPE_LOCKBITS = 5
XPRG_MEM_TYPE_USERSIG = 6
XPRG_MEM_TYPE_FACTORY_CALIBRATION = 7
XPRG_MEM_TYPE_SIB = 8

XPRG_ERASE_CHIP = 1
XPRG_ERASE_APP = 2
XPRG_ERASE_BOOT = 3
XPRG_ERASE_EEPROM = 4
XPRG_ERASE_APP_PAGE = 5
XPRG_ERASE_BOOT_PAGE = 6
XPRG_ERASE_EEPROM_PAGE = 7
XPRG_ERASE_USERSIG = 8
XPRG_ERASE_CONFIG = 9

XPRG_MEM_WRITE_ERASE = 0
XPRG_MEM_WRITE_WRITE = 1

XPRG_CRC_APP = 1
XPRG_CRC_BOOT = 2
XPRG_CRC_FLASH = 3

XPRG_ERR_OK = 0
XPRG_ERR_FAILED = 1
XPRG_ERR_COLLISION = 2
XPRG_ERR_TIMEOUT = 3
XPRG_ERR_ILLEGAL_PARAM = 4
XPRG_ERR_LOCKED = 5
XPRG_ERR_CRC = 6

XPRG_PARAM_NVMBASE = 0x01
XPRG_PARAM_EEPPAGESIZE = 0x02
XPRG_PARAM_TPI_3 = 0x03
XPRG_PARAM_TPI_4 = 0x04
XPRG_PARAM_FLPAGESIZE = 0x05
XPRG_PARAM_NVMCMD_ADDRX = 0x06
XPRG_PARAM_12V_UPDI_ACTIVATION = 0x07
XPRG_PARAM_CHIP_ERASE_TO_ENTER = 0x08

# Programmer mode values (ATmegaProg global progMode)
STK_PROGMODE_NONE = 0
STK_PROGMODE_ISP = 1
STK_PROGMODE_HVPP = 2
STK_PROGMODE_HVSP = 3
STK_PROGMODE_JTAG = 4
STK_PROGMODE_UPDI = 5
STK_PROGMODE_TPI = 6

# ---------------------------------------------------------------------------
# Lookup tables
# ---------------------------------------------------------------------------

CMD_NAMES: dict[int, str] = {
    v: k for k, v in list(globals().items())
    if k.startswith("CMD_") and isinstance(v, int) and not isinstance(v, bool)
}
STATUS_NAMES: dict[int, str] = {
    v: k for k, v in list(globals().items())
    if k.startswith("STATUS_") and isinstance(v, int) and not isinstance(v, bool)
}
PARAM_NAMES: dict[int, str] = {
    v: k for k, v in list(globals().items())
    if k.startswith("PARAM") and isinstance(v, int) and not isinstance(v, bool)
}
# Prefer canonical spellings over aliases where duplicates exist
for _alias, _canon in {
    "PARAM2_SCK_DURATION": "PARAM2_SCK_DURATION",
}.items():
    pass


def command_name(code: Optional[int]) -> str:
    if code is None:
        return "None"
    return CMD_NAMES.get(code, f"CMD_0x{code:02X}")


def status_name(code: Optional[int]) -> str:
    if code is None:
        return "None"
    return STATUS_NAMES.get(code, f"STATUS_0x{code:02X}")


def param_name(code: Optional[int]) -> str:
    if code is None:
        return "None"
    return PARAM_NAMES.get(code, f"PARAM_0x{code:02X}")


# ---------------------------------------------------------------------------
# Errors
# ---------------------------------------------------------------------------

class Stk500v2Error(Exception):
    """Base class for all errors raised by this module."""


class FrameError(Stk500v2Error):
    """Malformed or invalid frame at the wire level."""

    def __init__(self, message: str, *, raw: bytes = b"", seq: Optional[int] = None,
                 code: Optional[str] = None):
        super().__init__(message)
        self.raw = bytes(raw)
        self.seq = seq
        self.code = code


class IncompleteFrameError(FrameError):
    def __init__(self, message: str = "incomplete frame", *, raw: bytes = b"",
                 needed: Optional[int] = None, have: Optional[int] = None):
        super().__init__(message, raw=raw, seq=raw[1] if len(raw) > 1 else None,
                         code="INCOMPLETE")
        self.needed = needed
        self.have = have


class BadStartError(FrameError):
    def __init__(self, message: str = "frame does not start with MESSAGE_START", *, raw: bytes = b""):
        super().__init__(message, raw=raw, code="BAD_START")


class BadTokenError(FrameError):
    def __init__(self, message: str = "bad TOKEN", *, raw: bytes = b"", seq: Optional[int] = None,
                 token: Optional[int] = None):
        super().__init__(message, raw=raw, seq=seq, code="BAD_TOKEN")
        self.token = token


class OversizedFrameError(FrameError):
    def __init__(self, message: str = "frame body exceeds limit", *, raw: bytes = b"",
                 seq: Optional[int] = None, size: Optional[int] = None,
                 max_body: Optional[int] = None):
        super().__init__(message, raw=raw, seq=seq, code="OVERSIZED")
        self.size = size
        self.max_body = max_body


class ChecksumError(FrameError):
    def __init__(self, message: str = "bad frame checksum", *, raw: bytes = b"",
                 seq: Optional[int] = None, expected: Optional[int] = None,
                 actual: Optional[int] = None):
        super().__init__(message, raw=raw, seq=seq, code="BAD_CHECKSUM")
        self.expected = expected
        self.actual = actual


class TrailingDataError(FrameError):
    def __init__(self, message: str = "trailing bytes after frame", *, raw: bytes = b"",
                 seq: Optional[int] = None, trailing: int = 0):
        super().__init__(message, raw=raw, seq=seq, code="TRAILING_DATA")
        self.trailing = trailing


class ZeroLengthBodyError(FrameError):
    def __init__(self, message: str = "zero-length body rejected", *, raw: bytes = b"",
                 seq: Optional[int] = None):
        super().__init__(message, raw=raw, seq=seq, code="ZERO_LENGTH")


class SequenceMismatchError(Stk500v2Error):
    def __init__(self, expected: int, actual: int, frame: Optional["Frame"] = None):
        super().__init__(f"sequence mismatch: expected {expected:#04x}, got {actual:#04x}")
        self.expected = expected & 0xFF
        self.actual = actual & 0xFF
        self.frame = frame


class StkTimeoutError(Stk500v2Error, TimeoutError):
    def __init__(self, message: str = "timed out waiting for STK500v2 response",
                 *, buffered: bytes = b""):
        super().__init__(message)
        self.buffered = bytes(buffered)


class ProtocolError(Stk500v2Error):
    """Frame decoded but its body is too short / semantically unusable."""


class CommandFailedError(Stk500v2Error):
    """Programmer returned a non-OK status byte."""

    def __init__(self, frame: "Frame", status: Optional[int] = None,
                 expected: Optional[int] = STATUS_CMD_OK):
        self.frame = frame
        self.command = frame.command
        self.status = frame.status if status is None else status
        self.expected = expected
        super().__init__(
            f"command {command_name(self.command)} failed: "
            f"{status_name(self.status)} (0x{(self.status or 0):02X})"
        )


# ---------------------------------------------------------------------------
# Frame codec
# ---------------------------------------------------------------------------

def xor_checksum(data: Iterable[int]) -> int:
    """XOR of all bytes in data."""
    checksum = 0
    for b in data:
        checksum ^= b & 0xFF
    return checksum


def frame_checksum(seq: int, body: bytes) -> int:
    """Checksum for a frame with the given seq/body (covers START, seq, size, TOKEN, body)."""
    body = bytes(body)
    size = len(body)
    header = bytes((MESSAGE_START, seq & 0xFF, (size >> 8) & 0xFF, size & 0xFF, TOKEN))
    return xor_checksum(header) ^ xor_checksum(body)


@dataclass(frozen=True)
class Frame:
    """One STK500v2 frame (seq + body). checksum is optional metadata."""

    seq: int
    body: bytes = b""
    checksum: Optional[int] = None

    def __post_init__(self) -> None:
        if not (0 <= self.seq <= 0xFF):
            raise ValueError(f"seq out of range: {self.seq}")
        if not isinstance(self.body, (bytes, bytearray, memoryview)):
            raise TypeError("body must be bytes-like")
        object.__setattr__(self, "body", bytes(self.body))
        if len(self.body) > 0xFFFF:
            raise ValueError(f"body too large for 16-bit size field: {len(self.body)}")
        if self.checksum is not None and not (0 <= self.checksum <= 0xFF):
            raise ValueError(f"checksum out of range: {self.checksum}")

    # -- construction helpers -------------------------------------------------

    @classmethod
    def request(cls, seq: int, command: int, payload: bytes = b"") -> "Frame":
        """Build a request frame body = [command] + payload."""
        return cls(seq, bytes((command & 0xFF,)) + bytes(payload))

    @classmethod
    def response(cls, seq: int, command: int, status: int, data: bytes = b"") -> "Frame":
        """Build a response in ATmegaProg/ScratchMonkey convention: [cmd, status, data...]."""
        return cls(seq, bytes((command & 0xFF, status & 0xFF)) + bytes(data))

    # -- encoding -------------------------------------------------------------

    def encode(self) -> bytes:
        size = len(self.body)
        header = bytes((MESSAGE_START, self.seq, (size >> 8) & 0xFF, size & 0xFF, TOKEN))
        payload = header + self.body
        return payload + bytes((xor_checksum(payload),))

    def to_hex(self) -> str:
        return self.encode().hex()

    # -- decoding helpers -----------------------------------------------------

    @property
    def raw(self) -> bytes:
        return self.encode()

    @property
    def command(self) -> Optional[int]:
        """First body byte (request command, or command echo in these firmwares)."""
        return self.body[0] if len(self.body) >= 1 else None

    @property
    def status(self) -> Optional[int]:
        """Second body byte (firmware response convention: [cmd, status, data...])."""
        return self.body[1] if len(self.body) >= 2 else None

    @property
    def payload(self) -> bytes:
        """Response data after [cmd, status]."""
        return self.body[2:] if len(self.body) >= 2 else b""

    @property
    def command_name(self) -> str:
        return command_name(self.command)

    @property
    def status_name(self) -> str:
        return status_name(self.status)

    def is_ok(self) -> bool:
        return self.status == STATUS_CMD_OK


def build_request(seq: int, command: int, payload: bytes = b"") -> bytes:
    """Encode a request frame to bytes."""
    return Frame.request(seq, command, payload).encode()


def build_response(seq: int, command: int, status: int, data: bytes = b"") -> bytes:
    """Encode a response frame using the ATmegaProg/ScratchMonkey body convention."""
    return Frame.response(seq, command, status, data).encode()


def decode_frame(data: bytes, *, max_body: int = MAX_BODY,
                 allow_zero_length: bool = True) -> tuple[Frame, int]:
    """Parse one frame at offset 0 and return (frame, bytes_consumed).

    Raises BadStartError, IncompleteFrameError, BadTokenError,
    OversizedFrameError, ZeroLengthBodyError or ChecksumError.
    Raises ValueError for negative max_body.
    """
    if max_body < 0:
        raise ValueError("max_body must be >= 0")
    buf = bytes(data)
    if len(buf) == 0:
        raise IncompleteFrameError("empty input", raw=buf, needed=MIN_FRAME_SIZE, have=0)
    if buf[0] != MESSAGE_START:
        raise BadStartError(raw=buf[:1])
    if len(buf) < HEADER_SIZE:
        raise IncompleteFrameError(
            f"incomplete header: have {len(buf)}, need {HEADER_SIZE}",
            raw=buf, needed=HEADER_SIZE, have=len(buf),
        )
    seq = buf[1]
    size = (buf[2] << 8) | buf[3]
    token = buf[4]
    if token != TOKEN:
        raise BadTokenError(
            f"bad token 0x{token:02X} (expected 0x{TOKEN:02X})",
            raw=buf[:HEADER_SIZE], seq=seq, token=token,
        )
    if size > max_body:
        raise OversizedFrameError(
            f"body size {size} exceeds max_body {max_body}",
            raw=buf[:HEADER_SIZE], seq=seq, size=size, max_body=max_body,
        )
    if size == 0 and not allow_zero_length:
        raise ZeroLengthBodyError(raw=buf[:HEADER_SIZE], seq=seq)
    total = HEADER_SIZE + size + CHECKSUM_SIZE
    if len(buf) < total:
        raise IncompleteFrameError(
            f"incomplete frame: have {len(buf)}, need {total}",
            raw=buf, needed=total, have=len(buf),
        )
    expected = xor_checksum(buf[:HEADER_SIZE + size])
    actual = buf[HEADER_SIZE + size]
    if actual != expected:
        raise ChecksumError(
            f"checksum mismatch: expected 0x{expected:02X}, got 0x{actual:02X}",
            raw=buf[:total], seq=seq, expected=expected, actual=actual,
        )
    body = buf[HEADER_SIZE:HEADER_SIZE + size]
    return Frame(seq, body, actual), total


def decode_exact_frame(data: bytes, *, max_body: int = MAX_BODY,
                       allow_zero_length: bool = True) -> Frame:
    """Decode exactly one frame (no leading/trailing bytes allowed)."""
    frame, used = decode_frame(data, max_body=max_body,
                               allow_zero_length=allow_zero_length)
    if used != len(data):
        raise TrailingDataError(
            f"{len(data) - used} trailing byte(s) after frame",
            raw=bytes(data), seq=frame.seq, trailing=len(data) - used,
        )
    return frame


def encode_frames(frames: Iterable[Frame]) -> bytes:
    return b"".join(f.encode() for f in frames)


class FrameDecoder:
    """Streaming STK500v2 frame decoder.

    Feed arbitrary chunks (partial frames, concatenated frames, garbage). Valid
    frames are returned by feed(); malformed candidates are dropped and recorded
    in ``errors``. Resynchronisation scans for the next MESSAGE_START (0x1B).
    """

    def __init__(self, max_body: int = MAX_BODY, *, allow_zero_length: bool = True,
                 keep_all_errors: bool = True):
        if max_body < 0:
            raise ValueError("max_body must be >= 0")
        self.max_body = max_body
        self.allow_zero_length = allow_zero_length
        self.keep_all_errors = keep_all_errors
        self._buf = bytearray()
        self.errors: list[FrameError] = []
        self.frames_decoded = 0
        self.frames_dropped = 0
        self.bytes_discarded = 0
        self.resyncs = 0

    @property
    def buffered(self) -> bytes:
        return bytes(self._buf)

    def reset(self) -> None:
        self._buf.clear()

    def pop_errors(self) -> list[FrameError]:
        errors, self.errors = self.errors, []
        return errors

    def _record(self, err: FrameError) -> None:
        self.frames_dropped += 1
        if self.keep_all_errors or not self.errors:
            self.errors.append(err)

    def _discard(self, n: int, *, resync: bool = False) -> None:
        if n <= 0:
            return
        del self._buf[:n]
        self.bytes_discarded += n
        if resync:
            self.resyncs += 1

    def feed(self, data: bytes) -> list[Frame]:
        """Consume bytes, return newly completed valid frames (possibly empty)."""
        if data:
            self._buf.extend(data)
        frames: list[Frame] = []
        while True:
            if not self._buf:
                break
            # Drop leading garbage up to the first MESSAGE_START.
            if self._buf[0] != MESSAGE_START:
                idx = self._buf.find(MESSAGE_START)
                if idx < 0:
                    self._discard(len(self._buf), resync=True)
                    break
                self._discard(idx, resync=True)

            if len(self._buf) < HEADER_SIZE:
                break

            seq = self._buf[1]
            size = (self._buf[2] << 8) | self._buf[3]
            token = self._buf[4]

            if token != TOKEN:
                # False 0x1B (or corrupted header): drop just this byte and rescan.
                self._record(BadTokenError(
                    f"bad token 0x{token:02X} (expected 0x{TOKEN:02X})",
                    raw=bytes(self._buf[:HEADER_SIZE]), seq=seq, token=token,
                ))
                self._discard(1, resync=True)
                continue

            if size > self.max_body:
                self._record(OversizedFrameError(
                    f"body size {size} exceeds max_body {self.max_body}",
                    raw=bytes(self._buf[:HEADER_SIZE]), seq=seq, size=size,
                    max_body=self.max_body,
                ))
                self._discard(1, resync=True)
                continue

            if size == 0 and not self.allow_zero_length:
                self._record(ZeroLengthBodyError(
                    raw=bytes(self._buf[:HEADER_SIZE]), seq=seq))
                self._discard(1, resync=True)
                continue

            total = HEADER_SIZE + size + CHECKSUM_SIZE
            if len(self._buf) < total:
                break

            candidate = bytes(self._buf[:total])
            expected = xor_checksum(candidate[:HEADER_SIZE + size])
            actual = candidate[HEADER_SIZE + size]
            if actual != expected:
                self._record(ChecksumError(
                    f"checksum mismatch: expected 0x{expected:02X}, got 0x{actual:02X}",
                    raw=candidate, seq=seq, expected=expected, actual=actual,
                ))
                # Consume the whole bad candidate so we do not resync into its body.
                self._discard(total, resync=True)
                continue

            body = candidate[HEADER_SIZE:HEADER_SIZE + size]
            frames.append(Frame(seq, body, actual))
            self.frames_decoded += 1
            del self._buf[:total]
            # Continue to check for concatenated frames in the buffer.
        return frames


# ---------------------------------------------------------------------------
# Sequence tracking
# ---------------------------------------------------------------------------

class SequenceTracker:
    """Client-side outgoing sequence counter (0..255, wrapping)."""

    def __init__(self, initial: int = 0):
        self._next = initial & 0xFF
        self.last_sent: Optional[int] = None

    @property
    def next_value(self) -> int:
        return self._next

    def next(self) -> int:
        value = self._next
        self._next = (self._next + 1) & 0xFF
        self.last_sent = value
        return value

    def reset(self, value: int = 0) -> None:
        self._next = value & 0xFF
        self.last_sent = None

    @staticmethod
    def check(expected: int, actual: int) -> None:
        if (expected & 0xFF) != (actual & 0xFF):
            raise SequenceMismatchError(expected, actual)


# ---------------------------------------------------------------------------
# Transports
# ---------------------------------------------------------------------------

class Transport(abc.ABC):
    """Byte-stream transport used by Stk500v2Client."""

    @abc.abstractmethod
    def send_bytes(self, data: bytes) -> None:
        """Send raw bytes to the device."""

    @abc.abstractmethod
    def recv_bytes(self, max_bytes: int = 4096, timeout_ms: int = 1000) -> bytes:
        """Return available bytes, waiting up to timeout_ms. b"" means timeout/EOF."""

    def close(self) -> None:  # pragma: no cover - trivial
        pass


class MemoryTransport(Transport):
    """In-memory duplex transport for unit tests and in-process simulators.

    * send_bytes() records outbound bytes and, if on_send is set, calls it
      with the chunk; any bytes it returns are fed back as inbound.
    * feed_bytes() injects device->host bytes manually.
    * recv_bytes() never blocks: it returns b"" when no inbound bytes exist
      (the client treats that as timeout).
    """

    def __init__(self, on_send: Optional[Callable[[bytes], Optional[bytes]]] = None):
        self.on_send = on_send
        self._inbox = bytearray()
        self._outbox = bytearray()
        self._sent_chunks: list[bytes] = []
        self.closed = False

    def send_bytes(self, data: bytes) -> None:
        data = bytes(data)
        self._sent_chunks.append(data)
        self._outbox.extend(data)
        if self.on_send is not None:
            response = self.on_send(data)
            if response:
                self.feed_bytes(response)

    def feed_bytes(self, data: bytes) -> None:
        self._inbox.extend(bytes(data))

    def recv_bytes(self, max_bytes: int = 4096, timeout_ms: int = 1000) -> bytes:
        if not self._inbox:
            return b""
        chunk = bytes(self._inbox[:max_bytes])
        del self._inbox[:max_bytes]
        return chunk

    @property
    def sent_bytes(self) -> bytes:
        return bytes(self._outbox)

    def take_sent(self) -> bytes:
        data = bytes(self._outbox)
        self._outbox.clear()
        return data

    @property
    def pending_inbound(self) -> int:
        return len(self._inbox)

    def close(self) -> None:
        self.closed = True


class PipeTransport(Transport):
    """Transport over a subprocess's stdin/stdout (e.g. future host simulator)."""

    def __init__(self, process) -> None:
        self.process = process
        self._queue: queue.Queue[Optional[bytes]] = queue.Queue()
        self._pending = bytearray()
        self._eof = False
        self._thread = threading.Thread(target=self._reader, name="PipeTransport-reader",
                                        daemon=True)
        self._thread.start()

    def _reader(self) -> None:
        stdout = self.process.stdout
        try:
            while True:
                read1 = getattr(stdout, "read1", None)
                chunk = read1(4096) if read1 is not None else stdout.read(1)
                if not chunk:
                    break
                self._queue.put(bytes(chunk))
        finally:
            self._queue.put(None)

    def send_bytes(self, data: bytes) -> None:
        self.process.stdin.write(data)
        self.process.stdin.flush()

    def recv_bytes(self, max_bytes: int = 4096, timeout_ms: int = 1000) -> bytes:
        deadline = time.monotonic() + max(0, timeout_ms) / 1000.0
        while not self._pending and not self._eof:
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return b""
            try:
                item = self._queue.get(timeout=remaining)
            except queue.Empty:
                return b""
            if item is None:
                self._eof = True
                break
            self._pending.extend(item)
        if not self._pending:
            return b""
        chunk = bytes(self._pending[:max_bytes])
        del self._pending[:max_bytes]
        return chunk

    def close(self) -> None:
        try:
            if self.process.stdin:
                self.process.stdin.close()
        except OSError:
            pass
        try:
            self.process.terminate()
        except OSError:
            pass


class SerialTransport(Transport):
    """pyserial-backed transport for real hardware (pyserial imported lazily).

    Normal ATmegaProg host sessions open the port with DTR and RTS deasserted
    *before* the device is opened, so neither the stock 16U2 auto-reset
    circuit nor the custom 1 Mbaud bridge resets the Mega 2560 or leaves it
    in the bootloader. Bootloader uploads do not use this class: they stay
    with PlatformIO / ``avrdude -c wiring -b 115200`` (115200 + DTR). The
    default 115200 baud targets stock 16U2 firmware; pass ``baudrate=1000000``
    for the custom 1 Mbaud full-duplex 16U2 bridge.

    The serial port is opened with a fixed non-blocking read timeout (0 s)
    and ``recv_bytes()`` never assigns ``timeout`` (or any other port state)
    after ``open()``. pyserial's timeout setter calls ``_reconfigure_port()``
    (``SetCommState`` on Windows), and doing that on every receive while a
    reply frame is arriving can corrupt or truncate bytes (bad tokens /
    spurious timeout frames), especially at 115200 baud on stock 16U2
    firmware. Per-call ``timeout_ms`` is therefore implemented in
    ``recv_bytes()`` with a monotonic deadline polling ``in_waiting`` and
    non-blocking reads. ``timeout_s`` is retained in the constructor for
    API compatibility but no longer controls the per-read port timeout.
    """

    # Polling slice while waiting for bytes; short enough for low latency at
    # 1 Mbaud, long enough to avoid a busy spin during a 1 s timeout.
    _POLL_INTERVAL_S = 0.001

    def __init__(self, port: str, baudrate: int = 115200, timeout_s: float = 1.0,
                 dtr: bool = False, rts: bool = False) -> None:
        try:
            import serial  # type: ignore[import-not-found]
        except ImportError as exc:  # pragma: no cover - depends on environment
            raise ImportError(
                "SerialTransport requires pyserial (pip install pyserial); "
                "tests should use MemoryTransport or PipeTransport"
            ) from exc
        self.timeout_s = timeout_s
        # Construct closed (port=None) so DTR/RTS state is latched before
        # open(): pyserial applies the requested control-line state during
        # the initial port configuration instead of asserting DTR/RTS on open.
        # timeout=0 fixes non-blocking reads at open time; recv_bytes() must
        # never touch ser.timeout afterwards (see class docstring).
        ser = serial.Serial(port=None, baudrate=baudrate, timeout=0)
        try:
            ser.dtr = bool(dtr)
            ser.rts = bool(rts)
            ser.port = port
            ser.open()
        except Exception:
            try:
                ser.close()
            except Exception:  # pragma: no cover - best-effort cleanup
                pass
            raise
        self._serial = ser

    def send_bytes(self, data: bytes) -> None:
        self._serial.write(data)
        self._serial.flush()

    def recv_bytes(self, max_bytes: int = 4096, timeout_ms: int = 1000) -> bytes:
        if max_bytes <= 0:
            return b""
        ser = self._serial
        deadline = time.monotonic() + max(0, timeout_ms) / 1000.0
        while True:
            # in_waiting may race with data arriving/being consumed and is not
            # guaranteed to be present on simple fakes; treat missing/bad
            # values as "nothing known yet" and keep polling until deadline.
            try:
                waiting = int(getattr(ser, "in_waiting", 0) or 0)
            except (TypeError, ValueError):
                waiting = 0
            if waiting > 0:
                chunk = ser.read(min(max_bytes, waiting))
                if chunk:
                    return chunk
                # Stale in_waiting report (or EOF-like empty read): fall
                # through to the deadline check / poll sleep below.
            remaining = deadline - time.monotonic()
            if remaining <= 0:
                return b""
            time.sleep(min(self._POLL_INTERVAL_S, remaining))

    def close(self) -> None:
        try:
            self._serial.close()
        except Exception:  # pragma: no cover
            pass


# ---------------------------------------------------------------------------
# Synchronous client
# ---------------------------------------------------------------------------

class Stk500v2Client:
    """Tiny synchronous STK500v2 client over a Transport."""

    def __init__(self, transport: Transport, *, max_body: int = MAX_BODY,
                 timeout_ms: int = 1000, sequence: Optional[SequenceTracker] = None,
                 check_seq: bool = True, raise_on_decode_error: bool = True,
                 allow_zero_length: bool = True):
        self.transport = transport
        self.timeout_ms = timeout_ms
        self.sequence = sequence if sequence is not None else SequenceTracker()
        self.check_seq = check_seq
        self.raise_on_decode_error = raise_on_decode_error
        self.decoder = FrameDecoder(max_body=max_body, allow_zero_length=allow_zero_length)
        self._rx_frames: deque[Frame] = deque()
        self.last_request: Optional[bytes] = None

    def send_request(self, command: int, payload: bytes = b"",
                     seq: Optional[int] = None) -> tuple[int, bytes]:
        """Send a request frame; returns (seq_used, raw_bytes). Does not wait."""
        if seq is None:
            seq = self.sequence.next()
        else:
            seq &= 0xFF
        frame = Frame.request(seq, command, payload)
        raw = frame.encode()
        self.last_request = raw
        self.transport.send_bytes(raw)
        return seq, raw

    def _drain_decoder(self) -> None:
        frames = self.decoder.feed(b"")
        for f in frames:
            self._rx_frames.append(f)

    def receive_frame(self, timeout_ms: Optional[int] = None) -> Frame:
        """Wait for one valid response frame; raises StkTimeoutError or FrameError."""
        if self._rx_frames:
            return self._rx_frames.popleft()
        timeout = self.timeout_ms if timeout_ms is None else timeout_ms
        deadline = time.monotonic() + max(0, timeout) / 1000.0
        while True:
            remaining_ms = max(0, int((deadline - time.monotonic()) * 1000))
            chunk = self.transport.recv_bytes(max_bytes=4096, timeout_ms=remaining_ms)
            if chunk:
                frames = self.decoder.feed(chunk)
                self._rx_frames.extend(frames)
                errors = self.decoder.pop_errors()
                if self._rx_frames:
                    # Return valid frames; if an error was recorded alongside,
                    # keep it for the caller only when no valid frame exists.
                    return self._rx_frames.popleft()
                if errors and self.raise_on_decode_error:
                    raise errors[0]
            elif time.monotonic() < deadline:
                # Non-blocking transports (MemoryTransport) return b"" at once;
                # avoid a hot spin while waiting out the deadline.
                time.sleep(min(0.001, max(0.0, deadline - time.monotonic())))
            if time.monotonic() >= deadline:
                raise StkTimeoutError(
                    f"timed out after {timeout} ms waiting for frame "
                    f"(buffered={self.decoder.buffered.hex()})",
                    buffered=self.decoder.buffered,
                )

    def transact(self, command: int, payload: bytes = b"", *,
                 seq: Optional[int] = None, timeout_ms: Optional[int] = None,
                 expect_status: Optional[int] = STATUS_CMD_OK) -> Frame:
        """Send one request, receive one response, optionally require a status."""
        sent_seq, _ = self.send_request(command, payload, seq=seq)
        frame = self.receive_frame(timeout_ms=timeout_ms)
        if self.check_seq:
            self.sequence.check(sent_seq, frame.seq)
        if expect_status is not None:
            expect_status_byte(frame, expect_status)
        return frame

    # Convenience wrappers used by tests / host simulator drivers ------------

    def sign_on(self, *, timeout_ms: Optional[int] = None) -> Frame:
        return self.transact(CMD_SIGN_ON, b"", timeout_ms=timeout_ms)

    def get_parameter(self, param: int, **kwargs) -> int:
        frame = self.transact(CMD_GET_PARAMETER, bytes((param & 0xFF,)), **kwargs)
        if len(frame.payload) < 1:
            raise ProtocolError("GET_PARAMETER response has no value byte")
        return frame.payload[0]

    def set_parameter(self, param: int, value: int, **kwargs) -> Frame:
        data = bytes((value & 0xFF,)) if param < 0xC0 else bytes(((value >> 8) & 0xFF, value & 0xFF))
        return self.transact(CMD_SET_PARAMETER, bytes((param & 0xFF,)) + data, **kwargs)

    def load_address(self, address: int, **kwargs) -> Frame:
        addr = address & 0xFFFFFFFF
        payload = bytes(((addr >> 24) & 0xFF, (addr >> 16) & 0xFF,
                         (addr >> 8) & 0xFF, addr & 0xFF))
        return self.transact(CMD_LOAD_ADDRESS, payload, **kwargs)

    def close(self) -> None:
        self.transport.close()


def expect_status_byte(frame: Frame, expected: int = STATUS_CMD_OK) -> Frame:
    """Raise ProtocolError/CommandFailedError unless frame.status == expected."""
    if frame.status is None:
        raise ProtocolError(
            f"response for {frame.command_name} has no status byte (body={frame.body.hex()})"
        )
    if frame.status != expected:
        raise CommandFailedError(frame, frame.status, expected)
    return frame


# Convenience payload builders (documentation / golden-vector helpers) ------

def payload_set_parameter(param: int, value: int) -> bytes:
    """SET_PARAMETER payload: [param, value] or [param, hi, lo] for 2-byte params."""
    if param >= 0xC0:
        return bytes((param & 0xFF, (value >> 8) & 0xFF, value & 0xFF))
    return bytes((param & 0xFF, value & 0xFF))


def payload_get_parameter(param: int) -> bytes:
    return bytes((param & 0xFF,))


def payload_load_address(address: int) -> bytes:
    addr = address & 0xFFFFFFFF
    return bytes(((addr >> 24) & 0xFF, (addr >> 16) & 0xFF, (addr >> 8) & 0xFF, addr & 0xFF))


def payload_enter_progmode_pp(stab_delay: int = 100, progmode_delay: int = 0,
                              latch_cycles: int = 6, toggle_vtg: int = 0,
                              power_off_delay: int = 10, reset_delay_ms: int = 1,
                              reset_delay_100us: int = 0) -> bytes:
    """ENTER_PROGMODE_PP payload: 7 bytes after command (AVR068 field order)."""
    return bytes((stab_delay & 0xFF, progmode_delay & 0xFF, latch_cycles & 0xFF,
                  toggle_vtg & 0xFF, power_off_delay & 0xFF, reset_delay_ms & 0xFF,
                  reset_delay_100us & 0xFF))


def payload_leave_progmode_pp(pre_delay: int = 0, post_delay: int = 0) -> bytes:
    return bytes((pre_delay & 0xFF, post_delay & 0xFF))


def payload_chip_erase_pp(pulse_width: int = 0, poll_timeout_ms: int = 10) -> bytes:
    return bytes((pulse_width & 0xFF, poll_timeout_ms & 0xFF))


def payload_program_flash_pp_paged(data: bytes, *, commit: bool = True, last_page: bool = False,
                                   poll_timeout_ms: int = 10, page_bits: int = 0) -> bytes:
    """PROGRAM_FLASH_PP payload for page mode (mode bit0=page, bit7=commit, bit6=last)."""
    mode = 0x01 | (page_bits & 0x38)
    if commit:
        mode |= 0x80
    if last_page:
        mode |= 0x40
    size = len(data)
    if size > 0xFFFF:
        raise ValueError("data too long")
    return bytes(((size >> 8) & 0xFF, size & 0xFF, mode, poll_timeout_ms & 0xFF)) + bytes(data)


def payload_read_mem_pp(size: int) -> bytes:
    if not (0 <= size <= 0xFFFF):
        raise ValueError("size out of range")
    return bytes(((size >> 8) & 0xFF, size & 0xFF))


def payload_program_eeprom_pp_paged(data: bytes, *, commit: bool = True, last_page: bool = False,
                                    poll_timeout_ms: int = 10, mode: int = 0xC1) -> bytes:
    m = mode
    if commit:
        m |= 0x80
    if last_page:
        m |= 0x40
    size = len(data)
    return bytes(((size >> 8) & 0xFF, size & 0xFF, m & 0xFF, poll_timeout_ms & 0xFF)) + bytes(data)


def payload_program_fuse_pp(fuse_index: int, value: int, pulse_width: int = 0,
                            poll_timeout_ms: int = 5) -> bytes:
    return bytes((fuse_index & 0xFF, value & 0xFF, pulse_width & 0xFF, poll_timeout_ms & 0xFF))


def payload_read_fuse_pp(fuse_index: int) -> bytes:
    return bytes((fuse_index & 0xFF,))


def payload_program_lock_pp(data: int, pulse_width: int = 0, poll_timeout_ms: int = 5,
                            address: int = 0) -> bytes:
    return bytes((address & 0xFF, data & 0xFF, pulse_width & 0xFF, poll_timeout_ms & 0xFF))


def payload_read_lock_pp(address: int = 0) -> bytes:
    return bytes((address & 0xFF,))


def payload_read_signature_pp(index: int) -> bytes:
    return bytes((index & 0xFF,))


def payload_read_osccal_pp(address: int = 0) -> bytes:
    return bytes((address & 0xFF,))


def payload_set_control_stack(stack: bytes) -> bytes:
    if len(stack) != 32:
        raise ValueError("control stack must be exactly 32 bytes")
    return bytes(stack)


def make_loopback_server(handler: Callable[[Frame], Optional[Frame]]) -> Callable[[bytes], bytes]:
    """Wrap a Frame->Frame|None handler into a MemoryTransport on_send callback.

    The handler receives each decoded request frame and returns a response
    Frame or None. Malformed input bytes are silently ignored.
    """
    def _on_send(data: bytes) -> bytes:
        decoder = FrameDecoder()
        frames = decoder.feed(data)
        out = bytearray()
        for frame in frames:
            response = handler(frame)
            if response is not None:
                out.extend(response.encode())
        return bytes(out)
    return _on_send


__all__ = [name for name in dir() if not name.startswith("_")]
