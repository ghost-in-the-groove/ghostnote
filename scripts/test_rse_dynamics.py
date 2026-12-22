# SPDX-License-Identifier: AGPL-3.0-or-later
import hashlib
import math
import tempfile
import unittest
from pathlib import Path
from unittest.mock import patch

import rse_dynamics as dynamics


class Dynamics(unittest.TestCase):
    def test_creates_a_separate_bank_and_rejects_modified_sources(self):
        source = b"<global>\n<region> sample=*sine\n"
        name = "FreePats Clean Guitar.sfz"
        manifest = {name: hashlib.sha256(source).hexdigest()}
        with tempfile.TemporaryDirectory() as temp, patch.object(dynamics.ghostnote, "GUITAR_SFZ_FILES", manifest):
            root = Path(temp)
            (root / name).write_bytes(source)
            output = dynamics.write_instrument(root, root / "new", {48: 0.1}, 0)
            self.assertIn("amp_velcurve_48=0.10000000", output.read_text())
            self.assertEqual((root / name).read_bytes(), source)
            with self.assertRaises(FileExistsError):
                dynamics.write_instrument(root, output.parent, {48: 0.1}, 0)
            (root / name).write_bytes(source + b"\n")
            with self.assertRaises(ValueError):
                dynamics.write_instrument(root, root / "bad", {48: 0.1}, 0)
            self.assertFalse((root / "bad").exists())

    def setUp(self):
        self.notes = [dict(key=64, start=i, end=i + 0.5, track=0, string=1 + i % 2, velocity=v)
                      for i, v in enumerate([48, 48, 80, 80, 96, 96])]
        self.report = dict(references=3, notes=[dict(delta={"level": delta}, referenceSpread={"level": 0})
                                               for delta in [6, 6, 3, 3, 0, 0]])

    def test_scales_the_instruments_existing_square_curve(self):
        curve, volume = dynamics.fit(self.notes, self.report)
        self.assertEqual(list(curve), [48, 80, 96])
        for velocity, db in [(48, -6), (80, -3), (96, 0)]:
            self.assertAlmostEqual(volume + 20 * math.log10(curve[velocity] / (velocity / 127)**2), db)
        self.assertEqual(volume, 0)

    def test_limits_boost_and_keeps_headroom(self):
        for note in self.report["notes"]:
            note["delta"]["level"] -= 22
        curve, volume = dynamics.fit(self.notes, self.report)
        self.assertLessEqual(volume, 12)
        self.assertLessEqual(max(curve.values()), 1)
        self.assertLess(curve[48], curve[80])

    def test_rejects_wrong_score_missing_strokes_or_unstable_levels(self):
        for field, value in [("velocity", 50), ("string", 2), ("key", 62), ("start", 0.3)]:
            with self.subTest(field=field), self.assertRaises(ValueError):
                dynamics.fit([self.notes[0] | {field: value}, *self.notes[1:]], self.report)
        for change in [{"delta": {}}, {"referenceSpread": {"level": 5}}, {"delta": {"level": -20}}]:
            with self.subTest(change=change), self.assertRaises(ValueError):
                dynamics.fit(self.notes, self.report | {"notes": [self.report["notes"][0] | change,
                                                                    *self.report["notes"][1:]]})
