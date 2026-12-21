# SPDX-License-Identifier: AGPL-3.0-or-later
import contextlib
import io
import tempfile
import unittest
from pathlib import Path

import library_sweep


def report(regions, whole, not_played, sample_bytes=1000, idle=()):
    return {
        "regions": regions,
        "sampleBytes": sample_bytes,
        "missingSamples": [],
        "asWritten": {
            "regions": regions,
            "playedWhole": whole,
            "notPlayed": [{"opcode": name, "regions": n} for name, n in not_played],
            "idle": [{"opcode": name, "regions": n} for name, n in idle],
            "ignored": [],
        },
    }


class Sweep(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.root = Path(directory.name)
        for name in ["piano/Piano.SFZ", "piano/maps/notes.txt", "kit/kit.sfz", "readme.sfz.txt"]:
            path = self.root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text("", encoding="utf-8")
        self.reports = {
            "Piano.SFZ": report(10, 4, [("pan", 6), ("cutoff", 2)], sample_bytes=3_000_000,
                                idle=[("lfoN_pitch_onccN", 8)]),
            "kit.sfz": {"error": "no region left"},
        }

    def run_saved(self, path):
        return self.reports[path.name]

    def test_finds_instruments_by_extension_in_any_case(self):
        found = library_sweep.find_instruments([self.root, self.root / "kit" / "kit.sfz"])
        self.assertEqual([p.name for p in found], ["kit.sfz", "Piano.SFZ"])

    def test_files_another_includes_are_parts_of_it(self):
        (self.root / "piano" / "maps" / "keys.sfz").write_text("<region> sample=a.wav\n",
                                                               encoding="utf-8")
        (self.root / "piano" / "Piano.SFZ").write_text('#include "maps/keys.sfz"\n',
                                                        encoding="utf-8")
        found = library_sweep.find_instruments([self.root])
        self.assertEqual([p.name for p in found], ["kit.sfz", "Piano.SFZ"])

    def test_rows_and_totals(self):
        result = library_sweep.sweep([self.root], self.run_saved, top=1)
        rows = {row["file"]: row for row in result["instruments"]}
        self.assertEqual(rows["kit/kit.sfz"], {"file": "kit/kit.sfz", "error": "no region left"})
        piano = rows["piano/Piano.SFZ"]
        self.assertEqual((piano["regions"], piano["playedWhole"]), (10, 4))
        self.assertEqual(piano["notPlayed"], [{"opcode": "pan", "regions": 6}])
        totals = result["totals"]
        self.assertEqual((totals["instruments"], totals["failed"]), (2, 1))
        self.assertEqual((totals["regions"], totals["playedWhole"], totals["percent"]), (10, 4, 40.0))

    def test_totals_add_opcodes_across_instruments_most_first(self):
        totals = library_sweep.totals([report(4, 0, [("pan", 4), ("cutoff", 1)],
                                              idle=[("lfoN_freq", 2)]),
                                       report(5, 2, [("cutoff", 3), ("width", 3)],
                                              idle=[("lfoN_freq", 1), ("egN_pitch", 5)])], top=5)
        self.assertEqual(totals["notPlayed"], [{"opcode": "cutoff", "regions": 4},
                                               {"opcode": "pan", "regions": 4},
                                               {"opcode": "width", "regions": 3}])
        self.assertEqual(totals["idle"], [{"opcode": "egN_pitch", "regions": 5},
                                          {"opcode": "lfoN_freq", "regions": 3}])
        self.assertEqual(totals["percent"], 22.2)
        self.assertIsNone(library_sweep.totals([], top=5)["percent"])

    def test_text_names_failures_and_totals(self):
        out = library_sweep.text(library_sweep.sweep([self.root], self.run_saved))
        self.assertIn("kit/kit.sfz: failed: no region left", out)
        self.assertIn("piano/Piano.SFZ: 4 of 10 regions played whole (40 %), 3.0 MB", out)
        self.assertIn("  not played: pan (6), cutoff (2)", out)
        self.assertIn("  idle: lfoN_pitch_onccN (8)", out)
        self.assertIn("Total: 2 instruments (1 failed), 4 of 10 regions played whole (40.0 %)", out)

    def test_main_refuses_a_missing_cli_or_folder(self):
        errors = io.StringIO()
        cli = self.root / "readme.sfz.txt"  # any file stands in for the program here
        with contextlib.redirect_stderr(errors):
            self.assertEqual(library_sweep.main([str(self.root), "--cli", str(self.root / "nope")]),
                             2)
            self.assertEqual(library_sweep.main([str(self.root / "absent"), "--cli", str(cli)]), 2)
        self.assertIn("no ghostnote-cli at", errors.getvalue())
        self.assertIn("not found:", errors.getvalue())


if __name__ == "__main__":
    unittest.main()
