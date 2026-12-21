# SPDX-License-Identifier: AGPL-3.0-or-later
import math
import unittest

import rse_pedals


class PedalFit(unittest.TestCase):
    def test_tremolo_rate_and_depth_ignore_playing_level_and_phase(self):
        samples = [(i + j / 100, 0.6 + 0.3 * math.sin(math.tau * 5.34 * (i + j / 100) + 1.4))
                   for i in range(6) for j in range(5, 45)]
        result = rse_pedals.modulation(samples)
        self.assertAlmostEqual(result["rate"], 5.34, delta=0.03)
        self.assertAlmostEqual(result["depth"], 66.67, delta=2)
        with self.assertRaises(ValueError):
            rse_pedals.modulation([(time, 1) for time, _ in samples])

    def test_tail_only_contributes_for_an_amp_with_reverb(self):
        report = self.report([0]*6, 0)
        report["notes"][0]["delta"]["tailDb"] = 6
        self.assertEqual(rse_pedals.cost(report, 0), 0)
        self.assertGreater(rse_pedals.cost(report, 0, reverb=True), 0)

    def test_require_the_original_stroke_order(self):
        notes = [dict(track=0, key=64, string=1 + i % 2, velocity=v, start=i, end=i + 0.5)
                 for i, v in enumerate([48, 48, 80, 80, 96, 96])]
        rse_pedals.check_notes(notes)
        for field in ("track", "key", "string", "velocity", "start", "end"):
            with self.subTest(field=field), self.assertRaises(ValueError):
                rse_pedals.check_notes([{**notes[0], field: 9}, *notes[1:]])
        with self.assertRaises(ValueError):
            rse_pedals.check_notes(notes[:-1])

    def test_reject_unchanged_reference_or_bypassed_pedal(self):
        with self.assertRaisesRegex(ValueError, "reference"):
            rse_pedals.check_response([dict(reference={"gainDb": 0.0}, candidate={"gainDb": 1.0})])
        with self.assertRaisesRegex(ValueError, "candidate"):
            rse_pedals.check_response([dict(reference={"gainDb": -1.0}, candidate={"gainDb": 0.0})])

    @staticmethod
    def report(gain, brightness):
        return {"notes": [{"delta": {"gainDb": g, "brightnessDb": brightness, "tailDb": 0}} for g in gain]}

    def test_correct_common_gain_without_following_one_outlier(self):
        report = self.report([5, 6, 6, 6, 7, 28], 2)
        self.assertEqual(rse_pedals.correction(report, 0), -6)
        self.assertEqual(rse_pedals.correction(report, -22), -2)
        self.assertEqual(rse_pedals.correction(self.report([-20]*6, 0), 0), 12)

    def test_skip_clipped_gain_and_keep_selected_gain_while_adjusting_reverb(self):
        blocks = [{"kind": "amp", "values": {"master": 1, "gain": 50}},
                  {"kind": "cabinet"}, {"kind": "reverb", "values": {"mix": 25}}]

        def render(_, settings):
            gain = settings.get("gain", 50)
            if gain == 100:
                return None
            report = self.report([3]*6, (gain - 100) / 10)
            for n in report["notes"]:
                n["delta"]["tailDb"] = settings.get("mix", 25) - 15
            return report

        self.assertEqual(rse_pedals.fit_tone(blocks, render, render("", {})),
                         {"master": -2, "gain": 75, "mix": 15})

    def test_prefer_consistent_dynamics_and_similar_brightness(self):
        best = self.report([7]*6, 1)
        uneven = self.report([2, 2, 2, -2, -2, -2], 1)
        bright = self.report([0]*6, 5)
        self.assertLess(rse_pedals.cost(best, -7), rse_pedals.cost(uneven, 0))
        self.assertLess(rse_pedals.cost(best, -7), rse_pedals.cost(bright, 0))
        with self.assertRaises(ValueError):
            rse_pedals.correction(self.report([1], 0), 0)
