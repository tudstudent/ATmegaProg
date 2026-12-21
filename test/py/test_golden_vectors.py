"""Golden STK500v2 vector tests (vendored from analysis/test-assets).

`golden_vectors.json` (82 vectors: 67 baseline, 15 hardened) is vendored next
to this file. The class validates its shape and byte-for-byte re-encode with
the vendored stk500v2 codec, then replays the deterministic hardened
request/response vectors against the bare host simulator (`sim_main_bare`).
Baseline vectors document the original baseline firmware and are validated
for schema/re-encode only; they are intentionally not replayed against the
hardened firmware.

Vector schema:
  { "vectors": [ { "id", "spec": "baseline"|"hardened", "priority",
                   "ref", "request": {"hex", "valid_frame", ...},
                   "response": {"hex", "valid_frame", ...} | null,
                   "expect": one of {"response", "drop_no_response",
                                     "timeout_drop_then_resync",
                                     "resync_then_response",
                                     "unsafe_baseline_no_assert"},
                   "notes", "open_question"? } ] }
"""

from __future__ import annotations

import contextlib
import json
import os
import subprocess
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import stk500v2 as s  # noqa: E402

GOLDEN = HERE / "golden_vectors.json"
BUILD_DIR = HERE.parent / "build"
EXE_SUFFIX = ".exe" if os.name == "nt" else ""
EXPECT_VALUES = {"response", "drop_no_response", "timeout_drop_then_resync",
                 "resync_then_response", "unsafe_baseline_no_assert"}

# Hardened vectors whose original proposal predates the final hardened
# firmware decision. They are covered by dedicated behavior assertions in
# `test_hardened_vectors_final_firmware_exceptions` instead of raw replay.
HARDENED_FINAL_EXCEPTIONS = {
    "PARSE-ZERO-HARDENED":
        "final hardened parser replies [0x00, STATUS_CMD_UNKNOWN] immediately "
        "instead of dropping (vector proposed drop_no_response)",
    "GEN-XPROG-SETMODE-HARDENED":
        "final bare firmware enables XPROG: SETMODE TPI (0x51 0x02) is "
        "accepted with STATUS_CMD_OK instead of STATUS_CMD_UNKNOWN (0xC9)",
    "GEN-GETPARAM-UNKNOWN-HARDENED":
        "0xAA is now implemented as PARAM_SW_MAJOR_PERIPHERY2 (virtual "
        "STK600 periphery version SWMAJOR=2) so GET returns OK+2; unknown "
        "IDs such as 0xCF still return STATUS_CMD_FAILED",
}


def sim_path(variant: str) -> Path:
    return BUILD_DIR / f"sim_main_{variant}{EXE_SUFFIX}"


@contextlib.contextmanager
def running_bare_sim(*args: str, timeout_ms: int = 1000):
    exe = sim_path("bare")
    if not exe.exists():
        raise RuntimeError(f"simulator binary missing: {exe}; run `make -C test` first")
    proc = subprocess.Popen([str(exe), *args], stdin=subprocess.PIPE,
                            stdout=subprocess.PIPE)
    transport = s.PipeTransport(proc)
    client = s.Stk500v2Client(transport, timeout_ms=timeout_ms, check_seq=False)
    try:
        yield transport, client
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


def send_raw_frame(transport: s.Transport, client: s.Stk500v2Client,
                   raw: bytes, timeout_ms: int = 1000) -> s.Frame:
    transport.send_bytes(raw)
    return client.receive_frame(timeout_ms=timeout_ms)


class GoldenVectorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        # The golden file is vendored in this repository; a missing file is a
        # test failure, never a whole-class skip.
        if not GOLDEN.exists():
            raise AssertionError(f"missing vendored golden file: {GOLDEN}")
        cls.doc = json.loads(GOLDEN.read_text(encoding="utf-8"))
        cls.vectors = cls.doc["vectors"]

    def test_document_shape(self) -> None:
        self.assertIn("vectors", self.doc)
        self.assertGreater(len(self.vectors), 0)
        ids = [v["id"] for v in self.vectors]
        self.assertEqual(len(ids), len(set(ids)), "duplicate vector IDs")
        for v in self.vectors:
            self.assertIn(v["spec"], ("baseline", "hardened"), v["id"])
            self.assertIn(v["priority"], ("P0", "P1", "P2"), v["id"])
            self.assertIn("ref", v, v["id"])
            self.assertIn("request", v, v["id"])
            self.assertIn(v["expect"], EXPECT_VALUES, v["id"])
            self.assertTrue(v.get("notes"), v["id"])

    def test_valid_frames_decode_and_reencode_exactly(self) -> None:
        checked = 0
        for v in self.vectors:
            for side in ("request", "response"):
                part = v.get(side)
                if not part or not part.get("valid_frame"):
                    continue
                raw = bytes.fromhex(part["hex"])
                frame, used = s.decode_frame(raw)
                self.assertEqual(used, len(raw), v["id"])
                self.assertEqual(frame.encode(), raw, v["id"])
                if "seq" in part:
                    self.assertEqual(frame.seq, part["seq"], v["id"])
                if "body_hex" in part:
                    self.assertEqual(frame.body.hex(), part["body_hex"], v["id"])
                if side == "response" and "status" in part:
                    self.assertEqual(frame.status, part["status"], v["id"])
                checked += 1
        self.assertGreater(checked, 0)

    def test_baseline_vectors_are_reported_and_not_silently_skipped(self) -> None:
        baseline = [v for v in self.vectors if v["spec"] == "baseline"]
        hardened = [v for v in self.vectors if v["spec"] == "hardened"]
        self.assertGreater(len(baseline), 0, "no baseline vectors in golden file")
        self.assertGreater(len(hardened), 0, "no hardened vectors in golden file")
        # Baseline vectors document the original baseline firmware behaviour
        # and are re-encode checked above; they are intentionally not replayed
        # against the hardened firmware. Every hardened vector must either be
        # replayed below or listed as a documented final-firmware exception.
        for v in hardened:
            self.assertTrue(v.get("notes"))
            if v["id"] not in HARDENED_FINAL_EXCEPTIONS:
                self.assertEqual(v["expect"], "response",
                                 f"{v['id']} is not a response vector and "
                                 "has no documented exception")
        self.assertEqual(len(baseline) + len(hardened), len(self.vectors))

    def test_hardened_response_vectors_replay_against_bare_simulator(self) -> None:
        # Prepare a bare fixture simulator in an active HVPP session so PP
        # validation/polling vectors (e.g. PP-ERASE-POLL0-HARDENED) execute
        # their handler path instead of an inactive-mode gate.
        with running_bare_sim("--package=10", "--ext=C:0x80:0x80") as (transport, client):
            enter = s.Frame.request(0, s.CMD_ENTER_PROGMODE_PP,
                                    s.payload_enter_progmode_pp(
                                        stab_delay=0, progmode_delay=0,
                                        latch_cycles=6, toggle_vtg=0,
                                        power_off_delay=0, reset_delay_ms=0,
                                        reset_delay_100us=0)).encode()
            enter_resp = send_raw_frame(transport, client, enter)
            self.assertEqual(enter_resp.body, bytes((s.CMD_ENTER_PROGMODE_PP,
                                                     s.STATUS_CMD_OK)))
            replayed = []
            for v in self.vectors:
                if v["spec"] != "hardened":
                    continue
                if v["id"] in HARDENED_FINAL_EXCEPTIONS:
                    continue
                if v.get("target_frontend", "bare") != "bare":
                    continue
                if v["expect"] != "response":
                    self.fail(f"undocumented hardened non-response vector: {v['id']}")
                self.assertIsNotNone(v.get("response"), v["id"])
                req = bytes.fromhex(v["request"]["hex"])
                exp = bytes.fromhex(v["response"]["hex"])
                resp = send_raw_frame(transport, client, req)
                self.assertEqual(resp.encode().hex(), exp.hex(), v["id"])
                replayed.append(v["id"])
            self.assertGreaterEqual(len(replayed), 10)
            # The simulator must still be responsive after malformed frames.
            sign_on = send_raw_frame(
                transport, client,
                s.Frame.request(0x55, s.CMD_SIGN_ON).encode())
            self.assertEqual(sign_on.body, bytes((s.CMD_SIGN_ON,
                                                  s.STATUS_CMD_OK, 8)) + b"STK500_2")

    def test_hardened_vectors_final_firmware_exceptions(self) -> None:
        # PARSE-ZERO-HARDENED: final parser replies immediately with [00 C9]
        # and never wedges; a follow-up frame works.
        with running_bare_sim(timeout_ms=500) as (transport, client):
            zero = bytes.fromhex("1b0000000e15")  # valid zero-length frame seq 0
            resp = send_raw_frame(transport, client, zero, timeout_ms=1000)
            self.assertEqual(resp.seq, 0)
            self.assertEqual(resp.body, bytes((0x00, s.STATUS_CMD_UNKNOWN)))
            follow = send_raw_frame(
                transport, client,
                s.Frame.request(0x01, s.CMD_SIGN_ON).encode())
            self.assertEqual(follow.body, bytes((s.CMD_SIGN_ON,
                                                 s.STATUS_CMD_OK, 8)) + b"STK500_2")

        # GEN-XPROG-SETMODE-HARDENED: final bare firmware now enables XPROG,
        # so SETMODE TPI (0x51 0x02) returns STATUS_CMD_OK (old HVPP-only
        # vector proposed STATUS_CMD_UNKNOWN).
        with running_bare_sim(timeout_ms=500) as (transport, client):
            out = send_raw_frame(
                transport, client,
                s.Frame.request(0, s.CMD_XPROG_SETMODE, b"\x02").encode())
            self.assertEqual(out.body, bytes((s.CMD_XPROG_SETMODE,
                                              s.STATUS_CMD_OK)))
            follow = send_raw_frame(
                transport, client,
                s.Frame.request(0x02, s.CMD_SIGN_ON).encode())
            self.assertEqual(follow.body, bytes((s.CMD_SIGN_ON,
                                                 s.STATUS_CMD_OK, 8)) + b"STK500_2")

        # GEN-GETPARAM-UNKNOWN-HARDENED: parameter 0xAA is now the
        # implemented virtual STK600 periphery-2 major version (SWMAJOR=2);
        # a genuinely unknown ID still returns STATUS_CMD_FAILED.
        with running_bare_sim(timeout_ms=500) as (transport, client):
            out = send_raw_frame(
                transport, client,
                s.Frame.request(0, s.CMD_GET_PARAMETER, b"\xAA").encode())
            self.assertEqual(out.body, bytes((s.CMD_GET_PARAMETER,
                                              s.STATUS_CMD_OK, 2)))
            unknown = send_raw_frame(
                transport, client,
                s.Frame.request(0x01, s.CMD_GET_PARAMETER, b"\xCF").encode())
            self.assertEqual(unknown.body, bytes((s.CMD_GET_PARAMETER,
                                                  s.STATUS_CMD_FAILED)))


if __name__ == "__main__":
    unittest.main(verbosity=2)
