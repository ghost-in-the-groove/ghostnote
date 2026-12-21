# SPDX-License-Identifier: AGPL-3.0-or-later
import math
import struct
import tempfile
import unittest
import wave
from pathlib import Path

import rse_compare


class Comparison(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        self.reference = self.tone("reference", channels=2)

    def tone(self, name, *, offset=100, gain=8000, pitch=330, channels=1, rate=8000):
        path = self.root / (name + ".wav")
        with wave.open(str(path), "wb") as file:
            file.setparams((channels, 2, rate, 0, "NONE", "NONE"))
            values = [round(gain * math.sin(math.tau * i * pitch / rate)) if offset <= i < 3800
                      else 0 for i in range(rate)]
            file.writeframes(b"".join(struct.pack("<h", v) * channels for v in values))
        return path

    def test_isolated_strokes(self):
        for name, changes, errors in [
                ("control", {}, []), ("late", {"offset": 500}, ["onset"]),
                ("quiet", {"gain": 4000}, ["level"]), ("sharp", {"pitch": 360}, ["pitch"]),
                ("missing", {"gain": 0}, ["missing"])]:
            with self.subTest(name=name):
                result = rse_compare.compare([self.reference], self.tone(name, **changes), count=1)
                self.assertEqual(result["notes"][0]["issues"], errors)

    def test_reference_spread_and_invalid_inputs(self):
        refs = [self.reference, self.tone("quiet", gain=4000)]
        result = rse_compare.compare(refs, self.reference, count=1)
        self.assertIn("level", result["notes"][0]["referenceSpread"])
        with self.assertRaises(ValueError):
            rse_compare.compare([self.reference], self.tone("other", rate=16000), count=1)
        with self.assertRaises(ValueError):
            rse_compare.compare([self.tone("empty", gain=0)], self.reference, count=1)
        with self.assertRaises(ValueError):
            rse_compare.compare([self.reference], self.reference, count=6)
