"""Unit tests for the shared SerialTransport DTR/RTS-safety open sequence.

These tests use a fake ``serial`` module (no hardware/pyserial port access) to
verify that:
  * the port is opened with DTR and RTS deasserted *before* ``open()``;
  * the requested baud rate (default 115200 stock, 1000000 custom) reaches
    pyserial unchanged while the read timeout is fixed at open (0 s) and is
    never reassigned after open (regression for the Windows/pyserial
    ``timeout`` setter calling ``SetCommState`` on every receive);
  * per-call ``timeout_ms`` semantics (immediate return with data, wait up to
    the deadline for late data, ``b""`` on timeout, zero-timeout poll,
    ``max_bytes`` cap, repeated calls, stale ``in_waiting`` race);
  * send/recv/close forward to the underlying serial object;
  * a failed open attempts cleanup and propagates the error.

Run from the repository root:
    python -m unittest discover -s tools -p "test_*.py" -v
"""

from __future__ import annotations

import sys
import time
import types
import unittest
from pathlib import Path
from unittest import mock

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
PY_DIR = ROOT / "test" / "py"
if str(PY_DIR) not in sys.path:
    sys.path.insert(0, str(PY_DIR))

import stk500v2 as s  # noqa: E402


def _make_fake_serial(fail_open: bool = False, rx: bytes = b"ABCDE",
                      feed_after_s: float | None = None,
                      feed_data: bytes = b"",
                      stale_waiting_reads: int = 0):
    events = []
    state = {
        "instance": None,
        "rx": bytearray(rx),
        "feed_at": None,
        "feed_data": feed_data,
        "stale_waiting": stale_waiting_reads,
        "in_waiting_calls": 0,
    }
    if feed_after_s is not None:
        state["feed_at"] = time.monotonic() + feed_after_s

    class FakeSerial:
        def __init__(self, port=None, baudrate=9600, timeout=None):
            self._port = port
            self._dtr = True
            self._rts = True
            self._timeout = timeout
            self.baudrate = baudrate
            self.is_open = False
            events.append(("init", port, baudrate, timeout))
            state["instance"] = self

        @property
        def port(self):
            return self._port

        @port.setter
        def port(self, value):
            self._port = value
            events.append(("port", value, self.is_open))

        @property
        def timeout(self):
            return self._timeout

        @timeout.setter
        def timeout(self, value):
            # Mirrors pyserial: setting timeout reconfigures the port.
            self._timeout = value
            events.append(("timeout", value, self.is_open))

        @property
        def dtr(self):
            return self._dtr

        @dtr.setter
        def dtr(self, value):
            self._dtr = value
            events.append(("dtr", value, self.is_open))

        @property
        def rts(self):
            return self._rts

        @rts.setter
        def rts(self, value):
            self._rts = value
            events.append(("rts", value, self.is_open))

        def _maybe_feed(self):
            feed_at = state["feed_at"]
            if feed_at is not None and time.monotonic() >= feed_at:
                state["rx"].extend(state["feed_data"])
                state["feed_at"] = None

        @property
        def in_waiting(self):
            state["in_waiting_calls"] += 1
            self._maybe_feed()
            if state["stale_waiting"] > 0:
                state["stale_waiting"] -= 1
                return 5
            return len(state["rx"])

        def open(self):
            events.append(("open", self._dtr, self._rts))
            if fail_open:
                raise OSError("simulated open failure")
            self.is_open = True
            events.append(("opened", self._dtr, self._rts))

        def close(self):
            events.append(("close", self.is_open))
            self.is_open = False

        def write(self, data):
            events.append(("write", data))
            return len(data)

        def flush(self):
            events.append(("flush",))

        def read(self, size):
            events.append(("read", size, self.timeout))
            self._maybe_feed()
            chunk = bytes(state["rx"][:size])
            del state["rx"][:size]
            return chunk

    module = types.SimpleNamespace(Serial=FakeSerial)
    return module, events, state


def _find(events, name):
    return [i for i, ev in enumerate(events) if ev[0] == name]


class SerialTransportTests(unittest.TestCase):
    def test_default_open_uses_stock_baud_and_deasserts_dtr_rts_before_open(self) -> None:
        module, events, state = _make_fake_serial()
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("COM7")
        self.assertIsNotNone(transport)
        # Stock 16U2 default: 115200 baud, fixed non-blocking open timeout,
        # constructed closed.
        self.assertEqual(events[0], ("init", None, 115200, 0))
        dtr_i = _find(events, "dtr")[0]
        rts_i = _find(events, "rts")[0]
        port_i = _find(events, "port")[0]
        open_i = _find(events, "open")[0]
        self.assertLess(dtr_i, open_i)
        self.assertLess(rts_i, open_i)
        self.assertLess(port_i, open_i)
        self.assertEqual(events[dtr_i][1], False)
        self.assertEqual(events[rts_i][1], False)
        self.assertEqual(events[port_i][1], "COM7")
        # open() saw DTR/RTS deasserted (not pyserial's True defaults).
        self.assertEqual(events[open_i], ("open", False, False))
        self.assertTrue(state["instance"].is_open)
        self.assertEqual(state["instance"].baudrate, 115200)
        self.assertEqual(state["instance"].timeout, 0)
        self.assertEqual(transport.timeout_s, 1.0)

    def test_custom_one_mbaud_and_timeout_api_with_fixed_open_timeout(self) -> None:
        module, events, state = _make_fake_serial()
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("/dev/ttyACM0", baudrate=1000000,
                                          timeout_s=2.5)
        self.assertIsNotNone(transport)
        # timeout_s stays in the constructor API, but the port timeout is
        # fixed at open (0 s non-blocking) so recv_bytes never reconfigures it.
        self.assertEqual(events[0], ("init", None, 1000000, 0))
        open_i = _find(events, "open")[0]
        self.assertLess(_find(events, "dtr")[0], open_i)
        self.assertLess(_find(events, "rts")[0], open_i)
        self.assertEqual(events[open_i], ("open", False, False))
        self.assertEqual(state["instance"].baudrate, 1000000)
        self.assertEqual(state["instance"].timeout, 0)
        self.assertEqual(transport.timeout_s, 2.5)
        self.assertEqual(state["instance"].port, "/dev/ttyACM0")

    def test_optional_dtr_rts_control_is_latched_before_open(self) -> None:
        module, events, _state = _make_fake_serial()
        with mock.patch.dict(sys.modules, {"serial": module}):
            s.SerialTransport("COM3", dtr=True, rts=True)
        events_before_open = events[:_find(events, "open")[0]]
        self.assertIn(("dtr", True, False), events_before_open)
        self.assertIn(("rts", True, False), events_before_open)
        self.assertEqual(events[_find(events, "open")[0]], ("open", True, True))

    def test_send_recv_close_forward_to_serial(self) -> None:
        module, events, state = _make_fake_serial()
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("COM4", baudrate=115200)
            transport.send_bytes(b"\x1b\x00\x01")
            data = transport.recv_bytes(max_bytes=2, timeout_ms=500)
            transport.close()
        self.assertEqual(data, b"AB")
        self.assertIn(("write", b"\x1b\x00\x01"), events)
        self.assertIn(("flush",), events)
        read_evs = [ev for ev in events if ev[0] == "read"]
        self.assertEqual(read_evs, [("read", 2, 0)])
        self.assertFalse(state["instance"].is_open)
        closes = [ev for ev in events if ev[0] == "close"]
        self.assertEqual(closes, [("close", True)])

    def test_failed_open_attempts_cleanup_and_propagates(self) -> None:
        module, events, state = _make_fake_serial(fail_open=True)
        with mock.patch.dict(sys.modules, {"serial": module}):
            with self.assertRaises(OSError):
                s.SerialTransport("COM_NOPE")
        open_i = _find(events, "open")[0]
        close_i = _find(events, "close")[0]
        self.assertLess(open_i, close_i)
        self.assertEqual(events[close_i], ("close", False))
        self.assertFalse(state["instance"].is_open)

    def test_recv_never_writes_timeout_after_open(self) -> None:
        # Regression: the old recv_bytes assigned self._serial.timeout on every
        # call, which on Windows/pyserial calls SetCommState while reply bytes
        # are arriving and corrupts/truncates frames.
        module, events, state = _make_fake_serial(rx=b"ABC")
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("COM5", timeout_s=0.75)
            self.assertEqual(transport.recv_bytes(max_bytes=8, timeout_ms=500), b"ABC")
            # Timeout path must not write timeout either.
            self.assertEqual(transport.recv_bytes(max_bytes=8, timeout_ms=20), b"")
            self.assertEqual(transport.recv_bytes(max_bytes=8, timeout_ms=0), b"")
            transport.send_bytes(b"x")
            transport.close()
        timeout_sets = [ev for ev in events if ev[0] == "timeout"]
        self.assertEqual(timeout_sets, [])
        self.assertEqual(state["instance"].timeout, 0)
        open_i = _find(events, "open")[0]
        self.assertFalse([i for i in _find(events, "timeout") if i > open_i])

    def test_recv_returns_immediately_when_data_available(self) -> None:
        module, _events, _state = _make_fake_serial(rx=b"HI")
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("COM6")
            t0 = time.monotonic()
            data = transport.recv_bytes(max_bytes=16, timeout_ms=500)
            elapsed = time.monotonic() - t0
            # timeout_ms=0 still polls once and returns available data.
            module2, _events2, _state2 = _make_fake_serial(rx=b"Z")
            with mock.patch.dict(sys.modules, {"serial": module2}):
                transport2 = s.SerialTransport("COM6")
                t1 = time.monotonic()
                data2 = transport2.recv_bytes(max_bytes=16, timeout_ms=0)
                elapsed2 = time.monotonic() - t1
        self.assertEqual(data, b"HI")
        self.assertLess(elapsed, 0.2)
        self.assertEqual(data2, b"Z")
        self.assertLess(elapsed2, 0.2)

    def test_recv_waits_for_per_call_timeout_and_zero_timeout(self) -> None:
        module, _events, _state = _make_fake_serial(rx=b"")
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("COM8")
            t0 = time.monotonic()
            data = transport.recv_bytes(max_bytes=16, timeout_ms=60)
            elapsed = time.monotonic() - t0
            t1 = time.monotonic()
            data_zero = transport.recv_bytes(max_bytes=16, timeout_ms=0)
            elapsed_zero = time.monotonic() - t1
        self.assertEqual(data, b"")
        self.assertGreaterEqual(elapsed, 0.045)
        self.assertLess(elapsed, 0.4)
        self.assertEqual(data_zero, b"")
        self.assertLess(elapsed_zero, 0.05)

    def test_recv_returns_data_arriving_mid_wait(self) -> None:
        module, _events, _state = _make_fake_serial(
            rx=b"", feed_after_s=0.02, feed_data=b"LATE")
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("COM9")
            t0 = time.monotonic()
            data = transport.recv_bytes(max_bytes=16, timeout_ms=400)
            elapsed = time.monotonic() - t0
        self.assertEqual(data, b"LATE")
        # Returned when the bytes arrived, not after the full 400 ms deadline.
        self.assertGreaterEqual(elapsed, 0.01)
        self.assertLess(elapsed, 0.25)

    def test_recv_respects_max_bytes_and_repeated_calls(self) -> None:
        module, _events, _state = _make_fake_serial(rx=b"ABCDEFG")
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("COM10")
            # max_bytes=0 returns immediately without consuming buffered bytes.
            self.assertEqual(transport.recv_bytes(max_bytes=0, timeout_ms=200), b"")
            self.assertEqual(transport.recv_bytes(max_bytes=3, timeout_ms=50), b"ABC")
            self.assertEqual(transport.recv_bytes(max_bytes=2, timeout_ms=50), b"DE")
            self.assertEqual(transport.recv_bytes(max_bytes=100, timeout_ms=50), b"FG")
            t0 = time.monotonic()
            self.assertEqual(transport.recv_bytes(max_bytes=10, timeout_ms=20), b"")
            elapsed = time.monotonic() - t0
        self.assertGreaterEqual(elapsed, 0.012)
        self.assertLess(elapsed, 0.3)

    def test_recv_stale_in_waiting_race_waits_for_deadline(self) -> None:
        # in_waiting claims 5 bytes but read returns b"" (race/EOF-like):
        # recv must keep polling until the deadline rather than spinning hot
        # or returning early.
        module, events, state = _make_fake_serial(rx=b"", stale_waiting_reads=1)
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("COM11")
            t0 = time.monotonic()
            data = transport.recv_bytes(max_bytes=16, timeout_ms=30)
            elapsed = time.monotonic() - t0
            self.assertEqual(transport.recv_bytes(
                max_bytes=16, timeout_ms=0), b"")
        self.assertEqual(data, b"")
        self.assertGreaterEqual(elapsed, 0.02)
        self.assertLess(elapsed, 0.4)
        read_evs = [ev for ev in events if ev[0] == "read"]
        self.assertIn(("read", 5, 0), read_evs)
        # Bounded polling (1 ms slices), not a hot spin.
        self.assertLess(state["in_waiting_calls"], 200)


if __name__ == "__main__":
    unittest.main(verbosity=2)
