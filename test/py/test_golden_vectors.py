"""Optional golden STK500v2 vector tests.

The shared test assets produced under analysis/test-assets/ are not part of
this branch's source tree. When `golden_vectors.json` is dropped next to this
file (test/py/golden_vectors.json), these tests validate its shape and verify
that all valid request/response frames re-encode byte-for-byte with the
vendored stk500v2 codec. Without the file the class is skipped with a clear
reason (the simulator integration tests cover the firmware itself).

Vector schema (matches analysis/test-assets/test_stk500v2.py):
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

import json
import sys
import unittest
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import stk500v2 as s  # noqa: E402

GOLDEN = HERE / "golden_vectors.json"
EXPECT_VALUES = {"response", "drop_no_response", "timeout_drop_then_resync",
                 "resync_then_response", "unsafe_baseline_no_assert"}


class GoldenVectorTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        if not GOLDEN.exists():
            raise unittest.SkipTest(
                "test/py/golden_vectors.json not vendored (available from "
                "analysis/test-assets when published)")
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
        # Hardened vectors document the target spec for branch 3+; they are
        # intentionally NOT replayed against the baseline firmware here.
        for v in hardened:
            self.assertTrue(v.get("notes"))
        self.assertEqual(len(baseline) + len(hardened), len(self.vectors))


if __name__ == "__main__":
    unittest.main(verbosity=2)
