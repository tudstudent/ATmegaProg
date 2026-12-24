"""Unit tests for the shared SerialTransport DTR/RTS-safety open sequence.

These tests use a fake ``serial`` module (no hardware/pyserial port access) to
verify that:
  * the port is opened with DTR and RTS deasserted *before* ``open()``;
  * the requested baud rate/timeout (default 115200 stock, 1000000 custom)
    reach pyserial unchanged;
  * send/recv/close forward to the underlying serial object;
  * a failed open attempts cleanup and propagates the error.

Run from the repository root:
    python -m unittest discover -s tools -p "test_*.py" -v
"""

from __future__ import annotations

import sys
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


def _make_fake_serial(fail_open: bool = False):
    events = []
    state = {"instance": None}

    class FakeSerial:
        def __init__(self, port=None, baudrate=9600, timeout=None):
            self._port = port
            self._dtr = True
            self._rts = True
            self.baudrate = baudrate
            self.timeout = timeout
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

        @property
        def in_waiting(self):
            return 5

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
            return b"ABCDE"[:size]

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
        # Stock 16U2 default: 115200 baud, 1.0 s timeout, constructed closed.
        self.assertEqual(events[0], ("init", None, 115200, 1.0))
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
        self.assertEqual(state["instance"].timeout, 1.0)

    def test_custom_one_mbaud_and_timeout_propagate_before_open(self) -> None:
        module, events, state = _make_fake_serial()
        with mock.patch.dict(sys.modules, {"serial": module}):
            transport = s.SerialTransport("/dev/ttyACM0", baudrate=1000000,
                                          timeout_s=2.5)
        self.assertIsNotNone(transport)
        self.assertEqual(events[0], ("init", None, 1000000, 2.5))
        open_i = _find(events, "open")[0]
        self.assertLess(_find(events, "dtr")[0], open_i)
        self.assertLess(_find(events, "rts")[0], open_i)
        self.assertEqual(events[open_i], ("open", False, False))
        self.assertEqual(state["instance"].baudrate, 1000000)
        self.assertEqual(state["instance"].timeout, 2.5)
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
        self.assertEqual(read_evs, [("read", 2, 0.5)])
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


if __name__ == "__main__":
    unittest.main(verbosity=2)
