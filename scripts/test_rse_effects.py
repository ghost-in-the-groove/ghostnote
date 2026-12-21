# SPDX-License-Identifier: AGPL-3.0-or-later
import math
import unittest

import rse_effects


class EffectResponse(unittest.TestCase):
    def tone(self, gain, *, pitch=330, tail=0):
        samples = [gain * math.sin(math.tau * pitch * i / 8000) * (1 if i < 4000 else tail)
                   for i in range(8000)]
        return rse_effects.measure([samples], 8000)

    def test_change_relative_to_bypass_is_independent_of_instrument_level(self):
        a = rse_effects.change(self.tone(0.1), self.tone(0.2))
        b = rse_effects.change(self.tone(0.3), self.tone(0.6))
        self.assertAlmostEqual(a["gainDb"], 6.0206, places=4)
        self.assertAlmostEqual(a["gainDb"], b["gainDb"])
        self.assertAlmostEqual(a["brightnessDb"], 0)

    def test_distinguishes_tail_and_tone_changes_from_gain(self):
        change = rse_effects.change(self.tone(0.1), self.tone(0.1, pitch=990, tail=0.25))
        self.assertAlmostEqual(change["gainDb"], 0)
        self.assertGreater(change["brightnessDb"], 5)
        self.assertGreater(change["tailDb"], 10)
        with self.assertRaises(ValueError):
            self.tone(0)
