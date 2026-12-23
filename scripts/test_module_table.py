# SPDX-License-Identifier: AGPL-3.0-or-later
"""Tests of the module table (module_table.py): it agrees with CMake and with the
files built from it, and what the guard and `check --changed` derive from it."""

from __future__ import annotations

import contextlib
import io
import shutil
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import module_table as table
import verify_architecture


def copy_of_the_repository(target: Path) -> Path:
    """The files the table is checked against, copied to `target`, to break them there."""
    for source in [*table.ROOT.glob("src/*/CMakeLists.txt"), *table.ROOT.glob("tests/**/CMakeLists.txt"),
                   table.ROOT / "CONTRIBUTING.md", *table.ROOT.glob(".github/workflows/*.yml")]:
        destination = target / source.relative_to(table.ROOT)
        destination.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, destination)
    for module in table.MODULES.values():
        (target / "src" / module.path).mkdir(parents=True, exist_ok=True)
    return target


class TheTableAgreesWithTheRepository(unittest.TestCase):
    def test_cmake_links_and_the_files_built_from_the_table_say_what_it_says(self) -> None:
        self.assertEqual(table.problems(), [])

    def test_the_guard_passes_and_reports_a_difference(self) -> None:
        with contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(verify_architecture.main(), 0)
        with contextlib.redirect_stdout(io.StringIO()) as out,                 mock.patch.object(table, "problems", return_value=["module_table: x"]):
            self.assertEqual(verify_architecture.main(), 1)
        self.assertIn("module_table: x", out.getvalue())


class PropertiesReadForNothing(unittest.TestCase):
    def test_a_read_on_a_line_of_its_own_is_found(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "A.qml"
            path.write_text("model: {\n    comp.top;\n    void a.b.c; // again\n    comp.reset();\n"
                            "    return comp.top;\n}\n", encoding="utf-8")
            found = verify_architecture.bare_reads(Path(temp))
        self.assertEqual([line.split(": ", 1)[0] for line in found], ["src/A.qml:2", "src/A.qml:3"])


class LabelsCutWithNoTip(unittest.TestCase):
    def test_a_bare_label_that_elides_is_found(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "A.qml"
            path.write_text('Item {\n'
                            '    Label { text: "{"; elide: Text.ElideRight }\n'
                            '    PlainLabel { elide: Text.ElideRight }\n'
                            '    Label {\n'
                            '        textFormat: Text.StyledText\n'
                            '        elide: Text.ElideRight\n'
                            '    }\n'
                            '    Label { Text { elide: Text.ElideRight } } // elide: no\n'
                            '    component Caption: Label {}\n'
                            '    Caption {\n'
                            '        elide: Text.ElideMiddle\n'
                            '    }\n'
                            '}\n', encoding="utf-8")
            found = verify_architecture.cut_labels(Path(temp))
        self.assertEqual([line.split(": ", 1)[0] for line in found], ["src/A.qml:2", "src/A.qml:10"])


class DifferencesAreFound(unittest.TestCase):
    def setUp(self) -> None:
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = copy_of_the_repository(Path(temp.name))

    def edit(self, relative: str, old: str, new: str) -> None:
        path = self.root / relative
        text = path.read_text(encoding="utf-8")
        self.assertIn(old, text)
        path.write_text(text.replace(old, new, 1), encoding="utf-8")

    def test_a_copy_of_the_repository_has_no_problem(self) -> None:
        self.assertEqual(table.problems(self.root), [])

    def test_a_module_that_links_one_more_is_found(self) -> None:
        self.edit("src/io/CMakeLists.txt", "PUBLIC ghostnote::core", "PUBLIC ghostnote::core ghostnote::notation")
        self.assertEqual(table.cmake_problems(self.root),
                         ["module_table: io uses core, files, CMake links core, files, notation "
                          "(src/io/CMakeLists.txt)"])

    def test_a_test_folder_that_links_one_less_is_found(self) -> None:
        self.edit("tests/CMakeLists.txt", "LIBRARIES ghostnote::io ghostnote::audio ", "LIBRARIES ghostnote::io ")
        self.assertEqual(table.cmake_problems(self.root),
                         ["module_table: tests/io links audio, core, files, io, CMake links core, files, io"])

    def test_a_test_folder_that_stops_running_the_cli_is_found(self) -> None:
        self.edit("tests/CMakeLists.txt", "add_test(NAME app.make_long_song\n    COMMAND ghostnote-cli",
                  "add_test(NAME app.make_long_song\n    COMMAND something-else")
        self.assertEqual(table.cmake_problems(self.root),
                         ["module_table: tests/app runs_cli is True, CMake has no test that runs ghostnote-cli"])

    def test_a_directory_without_a_row_is_found(self) -> None:
        (self.root / "src" / "dsp").mkdir()
        self.assertEqual(table.cmake_problems(self.root), ["module_table: src/dsp has no row in MODULES"])

    def test_a_stale_table_in_contributing_and_a_stale_path_list_are_found_and_written_back(self) -> None:
        self.edit("CONTRIBUTING.md", "   | `src/audio/backend_sndfile`", "   | `src/audio/backend_gone`")
        self.edit(".github/workflows/sanitize.yml", "      - src/update/**\n", "")
        self.edit(".github/workflows/callgrind.yml", "      - src/notation/**\n", "")
        stale = {path.relative_to(self.root).as_posix() for path in table.expected_files(self.root)}
        self.assertEqual(stale, {"CONTRIBUTING.md", ".github/workflows/sanitize.yml", ".github/workflows/callgrind.yml"})
        for path, text in table.expected_files(self.root).items():
            path.write_text(text, encoding="utf-8")
        self.assertEqual(table.problems(self.root), [])


class WhatTheTableDerives(unittest.TestCase):
    def test_the_guard_may_include_what_a_module_links_through_others(self) -> None:
        self.assertEqual(table.allowed_includes("core"), set())
        self.assertEqual(table.allowed_includes("audio_juce"), {"core", "files", "audio"})
        self.assertEqual(table.allowed_includes("steps"), {"core", "files", "io", "notation"})
        self.assertEqual(table.allowed_includes("cli"), {"core", "files", "audio", "io", "notation", "update", "steps", "chat"})
        self.assertEqual(table.allowed_includes("app"), {"core", "files", "audio", "io", "notation", "update", "steps", "chat"})

    def test_the_guard_checks_a_backend_before_its_parent(self) -> None:
        prefixes = [rule[0] for rule in verify_architecture.RULES]
        self.assertLess(prefixes.index("audio/backend_sndfile/"), prefixes.index("audio/"))
        self.assertLess(prefixes.index("audio/backend_nam/"), prefixes.index("audio/"))
        self.assertEqual({label for label, _ in verify_architecture.RULES[prefixes.index("audio/")][2]},
                         {"Qt", "JUCE", "FluidSynth", "libsndfile", "NeuralAmpModelerCore", "Eigen",
                          "nlohmann-json", "r8brain"})

    def test_a_directory_reaches_the_tests_that_link_it_or_run_the_cli(self) -> None:
        self.assertEqual(table.tests_reached_by("audio"), {"audio", "io", "cli", "app", "fuzz"})
        self.assertEqual(table.tests_reached_by("io"), {"io", "notation", "chat", "cli", "app", "fuzz"})
        self.assertEqual(table.tests_reached_by("cli"), {"cli", "app"})
        self.assertEqual(table.tests_reached_by("app"), {"app"})
        self.assertEqual(table.tests_reached_by("core"), set(table.TEST_FOLDERS) - {"files"})
        self.assertEqual(table.tests_reached_by("files"), set(table.TEST_FOLDERS) - {"core", "update"})

    def test_the_workflows_build_what_their_tests_reach(self) -> None:
        files = {path.name: path.read_text(encoding="utf-8")
                 for path in (table.ROOT / ".github/workflows").glob("*.yml")}
        self.assertNotIn("src/app/**", files["sanitize.yml"])
        self.assertNotIn("src/app/**", files["callgrind.yml"])
        self.assertIn("      - src/update/**\n", files["sanitize.yml"])
        self.assertIn("      - src/notation/**\n", files["callgrind.yml"])

    def test_a_new_module_is_one_row(self) -> None:
        row = table.Module("dsp", uses=("core",), never=("Qt", "JUCE"))
        with mock.patch.dict(table.MODULES, {"dsp": row}):
            self.assertEqual(table.allowed_includes("dsp"), {"core"})
            self.assertEqual(table._contributing_row("dsp"), "   | `src/dsp` | std, core | Qt, JUCE |")
            self.assertEqual(table.directories(table.MODULES)[-1], "dsp")


if __name__ == "__main__":
    unittest.main()
