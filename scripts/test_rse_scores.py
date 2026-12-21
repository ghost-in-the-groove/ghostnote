# SPDX-License-Identifier: AGPL-3.0-or-later
import json
import tempfile
import unittest
import xml.etree.ElementTree as ET
import zipfile
from pathlib import Path

import rse_scores


class ReferenceScores(unittest.TestCase):
    def test_reference_set_is_repeatable_and_keeps_holdouts_separate(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            for name in ("a", "b"):
                rse_scores.write_scores(root / name)
            for path in (root / "a").rglob("*"):
                if path.is_file():
                    self.assertEqual(path.read_bytes(), (root / "b" / path.relative_to(root / "a")).read_bytes())
            manifest = json.loads((root / "a" / "cases.json").read_text())
            for case in manifest["cases"]:
                with zipfile.ZipFile(root / "a" / case["file"]) as archive:
                    score = ET.fromstring(archive.read("Content/score.gpif"))
                self.assertEqual(len(score.findall("Tracks/Track")), case["tracks"])
                self.assertEqual(len(score.findall("MasterBars/MasterBar")), case["measures"])
                for note in score.findall("Notes/Note"):
                    if note.find("Properties/Property[@name='Midi']") is not None:
                        for field in ("ConcertPitch", "TransposedPitch"):
                            self.assertIsNotNone(note.find(f"Properties/Property[@name='{field}']/Pitch"))
            self.assertEqual({c["stage"] for c in manifest["cases"] if c["reserved"]}, {"phrase", "band"})
            with self.assertRaises(FileExistsError):
                rse_scores.write_scores(root / "a")

    def test_same_pitch_on_two_strings(self):
        score = ET.fromstring(rse_scores.guitar("dry"))
        notes = score.findall("Notes/Note")
        self.assertEqual([note.findtext("InstrumentArticulation") for note in notes], ["0"] * 6)
        for field, expected in (("String", ["5", "4"]), ("Fret", ["0", "5"]), ("Midi", ["64", "64"])):
            self.assertEqual([note.findtext(f"Properties/Property[@name='{field}']/*")
                              for note in notes[:2]], expected)
