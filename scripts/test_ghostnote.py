# SPDX-License-Identifier: AGPL-3.0-or-later
"""Tests of scripts/ghostnote.py, run by `ghostnote.py check`."""

from __future__ import annotations

import argparse
import contextlib
import hashlib
import io
import json
import os
import re
import subprocess
import tempfile
import unittest
import urllib.error
from pathlib import Path
from unittest import mock

import ghostnote
import usage


class TestPackageDownloads(unittest.TestCase):
    def fetch(self, replies: list[object]) -> tuple[Path | None, int, bytes]:
        """What `_fetch` returns for a host that answers `replies` in turn, how
        many times it asked, and the file it kept."""
        with tempfile.TemporaryDirectory() as root, mock.patch("ghostnote.ROOT", Path(root)), \
                mock.patch("ghostnote.time.sleep"), contextlib.redirect_stdout(io.StringIO()), \
                mock.patch("ghostnote.urllib.request.urlopen", side_effect=replies) as asked:
            folder = ghostnote._fetch("sounds", "https://host/",
                                      {"a.sfz": hashlib.sha256(b"sound").hexdigest()})
            kept = folder / "a.sfz" if folder else None
            return folder, asked.call_count, kept.read_bytes() if kept else b""

    def test_a_refused_file_is_asked_for_again(self) -> None:
        refused = urllib.error.HTTPError("https://host/a.sfz", 503, "max_conn reached", None, None)
        folder, asked, kept = self.fetch([refused, refused, io.BytesIO(b"sound")])
        self.assertIsNotNone(folder)
        self.assertEqual((asked, kept), (3, b"sound"))

    def test_a_host_that_never_answers_is_given_up_on(self) -> None:
        folder, asked, _ = self.fetch([OSError("no route")] * 20)
        self.assertEqual((folder, asked), (None, 10))

    def test_a_file_with_another_digest_is_not_asked_for_again(self) -> None:
        folder, asked, _ = self.fetch([io.BytesIO(b"other")] * 20)
        self.assertEqual((folder, asked), (None, 1))


class TestParallelLevel(unittest.TestCase):
    def test_ctest_parallel_level_is_used_when_positive_int(self) -> None:
        self.assertEqual(ghostnote.test_parallel_level({"CTEST_PARALLEL_LEVEL": "4"}), 4)
        self.assertEqual(ghostnote.test_parallel_level({"CTEST_PARALLEL_LEVEL": " 2 "}), 2)

    def test_invalid_or_unset_ctest_parallel_level_falls_back_to_cpu_count(self) -> None:
        expected = os.cpu_count() or 1
        for env in ({}, {"CTEST_PARALLEL_LEVEL": ""}, {"CTEST_PARALLEL_LEVEL": "0"},
                    {"CTEST_PARALLEL_LEVEL": "-3"}, {"CTEST_PARALLEL_LEVEL": "abc"}):
            self.assertEqual(ghostnote.test_parallel_level(env), expected)

    def test_cmd_test_passes_ctest_parallel_level_to_ctest(self) -> None:
        args = argparse.Namespace(preset="sanitize", regex=None, no_build=True)
        with mock.patch.dict(os.environ, {"CTEST_PARALLEL_LEVEL": "4", "GHOSTNOTE_SUITE_SLOT": "0"}, clear=False), \
                mock.patch("ghostnote.run", return_value=0) as run_mock:
            code = ghostnote.cmd_test(args)
        self.assertEqual(code, 0)
        run_mock.assert_called_once_with(["ctest", "--preset", "sanitize", "--parallel", "4"])

    def test_cmd_test_passes_rtsan_and_tsan_presets_with_regex(self) -> None:
        for preset, regex in (("rtsan", "realtime"), ("tsan", None)):
            args = argparse.Namespace(preset=preset, regex=regex, no_build=True)
            with mock.patch.dict(os.environ, {"CTEST_PARALLEL_LEVEL": "4", "GHOSTNOTE_SUITE_SLOT": "0"}, clear=False), \
                    mock.patch("ghostnote.run", return_value=0) as run_mock:
                code = ghostnote.cmd_test(args)
            self.assertEqual(code, 0)
            expected = ["ctest", "--preset", preset, "--parallel", "4"]
            if regex:
                expected += ["-R", regex]
            run_mock.assert_called_once_with(expected)


class SuiteSlot(unittest.TestCase):
    def test_a_second_suite_waits_until_the_first_is_done(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            path = Path(temp) / "suite.lock"
            with mock.patch.dict(os.environ, {"GHOSTNOTE_SUITE_SLOT": ""}), ghostnote.suite_slot(path):
                self.assertIn("pid", path.with_suffix(".holder").read_text(encoding="utf-8"))
                with open(path, "a+b") as other:
                    self.assertFalse(ghostnote._try_lock(other))
            with open(path, "a+b") as other:
                self.assertTrue(ghostnote._try_lock(other))
                ghostnote._unlock(other)

    def test_whole_suites_and_gates_take_the_slot_narrowed_runs_do_not(self) -> None:
        for regex, suite, takes in ((None, False, True), ("app", False, False), (r"^(app)\.", True, True)):
            args = argparse.Namespace(preset="dev", regex=regex, no_build=True, suite=suite)
            with mock.patch("ghostnote._run_sharded_units", return_value=(0, [])), \
                    mock.patch("ghostnote.run", return_value=0), \
                    mock.patch("ghostnote.suite_slot") as slot:
                self.assertEqual(ghostnote.cmd_test(args), 0)
            self.assertEqual(slot.called, takes, (regex, suite))


class LostHeaderDependencies(unittest.TestCase):
    DEPS = (
        "src/core/CMakeFiles/ghostnote_core.dir/src/song.cpp.obj: #deps 2, deps mtime 1 (VALID)\n"
        "    ../../src/core/include/ghostnote/core/song.hpp\n"
        "    ../../src/core/include/ghostnote/core/measure.hpp\n"
        "\n"
        "src/app/CMakeFiles/ghostnote.dir/src/main.cpp.obj: #deps 0, deps mtime 2 (VALID)\n"
        "\n"
        "tests/CMakeFiles/ghostnote_notation_tests.dir/notation/test_caret.cpp.obj: #deps 0, deps mtime 3 (VALID)\n"
        "\n"
        "src/app/CMakeFiles/ghostnote.dir/.qt/rcc/qrc_fonts.cpp.obj: #deps 0, deps mtime 4 (VALID)\n"
        "src/app/CMakeFiles/ghostnote_icon_files.dir/ghostnote_icon_files_autogen/mocs_compilation.cpp.obj:"
        " #deps 0, deps mtime 5 (VALID)\n"
        "src/audio/CMakeFiles/ghostnote_audio_juce.dir/__/__/_deps/juce-src/modules/juce_core/"
        "juce_core_CompilationTime.cpp.obj: #deps 0, deps mtime 6 (VALID)\n"
        "src/app/CMakeFiles/ghostnote.dir/ghostnote.rc.res: #deps 0, deps mtime 7 (VALID)\n"
        "tests/fuzz/CMakeFiles/ghostnote_fuzz_corpus_tests.dir/__/no_error_dialogs.cpp.obj:"
        " #deps 0, deps mtime 8 (VALID)\n"
    )
    LOST = ["src/app/CMakeFiles/ghostnote.dir/src/main.cpp.obj",
            "tests/CMakeFiles/ghostnote_notation_tests.dir/notation/test_caret.cpp.obj"]

    def test_only_the_projects_own_sources_count_as_lost(self) -> None:
        # Generated sources, resources, fetched code and sources that include
        # only system headers may have no header dependency.
        self.assertEqual(ghostnote.objects_without_dependencies(self.DEPS), self.LOST)
        self.assertEqual(len(ghostnote.objects_without_dependencies(self.DEPS, generated=True)), 7)

    def _tree(self, root: Path, prefix: bytes) -> None:
        (root / "CMakeFiles").mkdir()
        (root / "CMakeFiles" / "rules.ninja").write_bytes(b"msvc_deps_prefix = " + prefix + b"\n")
        for line in self.DEPS.splitlines():
            if ": #deps" in line:
                path = root / line.split(": #deps", 1)[0]
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(b"")

    def test_a_localized_tree_compiles_lost_objects_again(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._tree(root, b"Nota: inclusi\xa2n del archivo: ")
            with mock.patch("ghostnote.IS_WINDOWS", True), \
                    mock.patch("ghostnote.build_dir", return_value=root), \
                    mock.patch("ghostnote._ninja_deps", return_value=self.DEPS):
                self.assertEqual(ghostnote.recompile_objects_without_dependencies("dev"), 2)
            left = {str(p.relative_to(root)).replace(os.sep, "/") for p in root.rglob("*.obj")}
            self.assertFalse(left & set(self.LOST))
            self.assertIn("src/core/CMakeFiles/ghostnote_core.dir/src/song.cpp.obj", left)
            self.assertIn("src/app/CMakeFiles/ghostnote.dir/.qt/rcc/qrc_fonts.cpp.obj", left)

    def test_an_english_tree_is_left_alone(self) -> None:
        # An ASCII prefix reads the same in every code page: nothing is lost.
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            self._tree(root, b"Note: including file: ")
            with mock.patch("ghostnote.IS_WINDOWS", True), \
                    mock.patch("ghostnote.build_dir", return_value=root), \
                    mock.patch("ghostnote._ninja_deps") as deps_mock:
                self.assertEqual(ghostnote.recompile_objects_without_dependencies("dev"), 0)
            deps_mock.assert_not_called()
            self.assertTrue((root / self.LOST[0]).exists())

    def test_every_build_repairs_first(self) -> None:
        calls: list[str] = []
        with mock.patch("ghostnote.recompile_objects_without_dependencies",
                        side_effect=lambda preset: calls.append("repair") or 0), \
                mock.patch("ghostnote.run", side_effect=lambda cmd: calls.append(" ".join(cmd)) or 0):
            self.assertEqual(ghostnote.cmake_build("dev", "ghostnote", "ghostnote-cli"), 0)
            self.assertEqual(ghostnote.cmake_build("release"), 0)
        self.assertEqual(calls, ["repair", "cmake --build --preset dev --target ghostnote ghostnote-cli",
                                 "repair", "cmake --build --preset release"])

    def test_english_messages_are_asked_for_when_installed_and_not_chosen(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            tools = Path(temp)
            (tools / "cl.exe").write_bytes(b"")
            (tools / "cl").write_bytes(b"")
            (tools / "cl").chmod(0o755)
            env = {"PATH": str(tools), "PATHEXT": ".EXE"}
            ghostnote.english_compiler_messages(env)
            self.assertNotIn("VSLANG", env)  # only the localized UI
            (tools / "1033").mkdir()
            (tools / "1033" / "clui.dll").write_bytes(b"")
            ghostnote.english_compiler_messages(env)
            self.assertEqual(env["VSLANG"], "1033")
            chosen = {"PATH": str(tools), "PATHEXT": ".EXE", "VSLANG": "3082"}
            ghostnote.english_compiler_messages(chosen)
            self.assertEqual(chosen["VSLANG"], "3082")

    @staticmethod
    def _tools(folder: Path, *names: str) -> dict[str, str]:
        for name in names:
            for file in (folder / name, folder / f"{name}.exe"):
                file.write_bytes(b"")
                file.chmod(0o755)
        return {"PATH": str(folder), "PATHEXT": ".EXE"}

    def test_the_compiler_cache_is_sccache_with_english_messages_on_windows(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            env = self._tools(Path(temp), "sccache")
            with mock.patch("ghostnote.IS_WINDOWS", True):
                self.assertIsNone(ghostnote.compiler_cache_launcher(env))  # localized messages
                launcher = ghostnote.compiler_cache_launcher({**env, "VSLANG": "1033"})
                self.assertEqual([Path(arg).stem.lower() for arg in launcher], ["sccache"])
                for chosen in ({"CMAKE_CXX_COMPILER_LAUNCHER": "ccache"}, {"GHOSTNOTE_COMPILER_CACHE": "0"}):
                    self.assertIsNone(ghostnote.compiler_cache_launcher({**env, "VSLANG": "1033", **chosen}))
            with mock.patch("ghostnote.IS_WINDOWS", False):
                self.assertEqual(Path(ghostnote.compiler_cache_launcher(env)[0]).stem.lower(), "sccache")
            self.assertIsNone(ghostnote.compiler_cache_launcher({"PATH": str(Path(temp) / "none")}))

    def test_a_new_tree_gets_the_cache_and_a_fresh_configure_keeps_it(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            launcher = ["C:\\Program Files\\sccache\\sccache.exe"]
            joined = "C:/Program Files/sccache/sccache.exe"
            with mock.patch("ghostnote.build_dir", return_value=root), \
                    mock.patch("ghostnote.build_env", return_value={}), \
                    mock.patch("ghostnote.compiler_cache_launcher", return_value=launcher), \
                    mock.patch("ghostnote.fast_linker", return_value=None), \
                    mock.patch("ghostnote.run", return_value=0) as run, \
                    contextlib.redirect_stdout(io.StringIO()):
                ghostnote.configure("dev")
                self.assertEqual(run.call_args.args[0], [
                    "cmake", "--preset", "dev",
                    f"-DCMAKE_C_COMPILER_LAUNCHER={joined}", f"-DCMAKE_CXX_COMPILER_LAUNCHER={joined}"])
                (root / "CMakeCache.txt").write_text(f"CMAKE_CXX_COMPILER_LAUNCHER:STRING={joined}\n", encoding="utf-8")
                ghostnote.configure("dev")
                self.assertEqual(run.call_args.args[0], ["cmake", "--preset", "dev"])
                ghostnote.configure("dev", fresh=True)
                self.assertEqual(run.call_args.args[0][3:], [
                    "--fresh", f"-DCMAKE_C_COMPILER_LAUNCHER={joined}", f"-DCMAKE_CXX_COMPILER_LAUNCHER={joined}"])

    def test_fast_linker_uses_lld_link_on_windows_and_preserves_it_on_fresh(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            env = self._tools(Path(temp), "lld-link")
            with mock.patch("ghostnote.IS_WINDOWS", True):
                self.assertEqual(Path(ghostnote.fast_linker(env)).stem.lower(), "lld-link")
                for chosen in ({"GHOSTNOTE_LINKER": "msvc"}, {"CMAKE_LINKER": "link.exe"}):
                    self.assertIsNone(ghostnote.fast_linker({**env, **chosen}))
            with mock.patch("ghostnote.IS_WINDOWS", False):
                self.assertIsNone(ghostnote.fast_linker(env))
            root = Path(temp) / "build"
            root.mkdir()
            lld = "C:/Program Files/LLVM/bin/lld-link.exe"
            with mock.patch("ghostnote.build_dir", return_value=root), \
                    mock.patch("ghostnote.build_env", return_value={}), \
                    mock.patch("ghostnote.compiler_cache_launcher", return_value=None), \
                    mock.patch("ghostnote.fast_linker", return_value=lld.replace("/", "\\")), \
                    mock.patch("ghostnote.run", return_value=0) as run, \
                    contextlib.redirect_stdout(io.StringIO()):
                ghostnote.configure("dev")
                self.assertEqual(run.call_args.args[0], ["cmake", "--preset", "dev", f"-DCMAKE_LINKER={lld}"])
                (root / "CMakeCache.txt").write_text(f"CMAKE_LINKER:FILEPATH={lld}\n", encoding="utf-8")
                ghostnote.configure("dev", fresh=True)
                self.assertEqual(run.call_args.args[0], ["cmake", "--preset", "dev", "--fresh", f"-DCMAKE_LINKER={lld}"])
                (root / "CMakeCache.txt").write_text("CMAKE_LINKER:FILEPATH=C:/VC/link.exe\n", encoding="utf-8")
                ghostnote.configure("dev", fresh=True)
                self.assertEqual(run.call_args.args[0], ["cmake", "--preset", "dev", "--fresh"])

    def test_sharded_unit_modules_and_cmd_test_routing(self) -> None:
        self.assertEqual(ghostnote.sharded_unit_modules(None),
                         ["audio", "notation", "io", "core", "cli", "update", "chat", "files"])
        self.assertEqual(ghostnote.sharded_unit_modules(r"^(app|audio|core)\."), ["audio", "core"])
        self.assertEqual(ghostnote.sharded_unit_modules(r"^(app|fuzz)\."), [])
        self.assertIsNone(ghostnote.sharded_unit_modules("realtime"))
        self.assertIsNone(ghostnote.sharded_unit_modules("Add track dialog"))

        args = argparse.Namespace(preset="dev", regex=r"^(app|core)\.", no_build=True, suite=True)
        with mock.patch.dict(os.environ, {"CTEST_PARALLEL_LEVEL": "4", "GHOSTNOTE_SUITE_SLOT": "0"}, clear=False), \
                mock.patch("ghostnote._run_sharded_units", return_value=(0, ["core"])) as shard_mock, \
                mock.patch("ghostnote.run", return_value=0) as run_mock:
            self.assertEqual(ghostnote.cmd_test(args), 0)
        shard_mock.assert_called_once_with("dev", ["core"], 4)
        run_mock.assert_called_once_with([
            "ctest", "--preset", "dev", "--parallel", "4",
            "-R", r"^(app|core)\.", "-LE", "^(unit_core)$", "--no-tests=ignore",
        ])

        with mock.patch.dict(os.environ, {"CTEST_PARALLEL_LEVEL": "4", "GHOSTNOTE_SUITE_SLOT": "0",
                                          "GHOSTNOTE_SHARD_TESTS": "0"}, clear=False), \
                mock.patch("ghostnote._run_sharded_units") as shard_mock, \
                mock.patch("ghostnote.run", return_value=0) as run_mock:
            self.assertEqual(ghostnote.cmd_test(args), 0)
        shard_mock.assert_not_called()
        run_mock.assert_called_once_with([
            "ctest", "--preset", "dev", "--parallel", "4", "-R", r"^(app|core)\.",
        ])

    def test_a_localized_tree_is_configured_afresh_for_english_messages(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp)
            (root / "CMakeFiles").mkdir()
            (root / "CMakeCache.txt").write_bytes(b"")
            for prefix, regenerates in ((b"Nota: inclusi\xa2n del archivo: ", True),
                                        (b"Note: including file: ", False)):
                (root / "CMakeFiles" / "rules.ninja").write_bytes(b"msvc_deps_prefix = " + prefix + b"\n")
                with mock.patch("ghostnote.IS_WINDOWS", True), \
                        mock.patch("ghostnote.build_dir", return_value=root), \
                        mock.patch("ghostnote.build_env", return_value={"VSLANG": "1033"}), \
                        mock.patch("ghostnote._forget_objects_without_dependencies"), \
                        mock.patch("ghostnote.configure", return_value=0) as configure, \
                        contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(ghostnote.ensure_configured("dev"), 0)
                if regenerates:
                    configure.assert_called_once_with("dev", fresh=True)
                else:
                    configure.assert_not_called()


class ChangedTests(unittest.TestCase):
    RUNS = {"usage.py": {"cli"}, "top.py": None}

    def reached(self, *paths: str) -> set[str] | None:
        return ghostnote.tests_for_changes(paths, self.RUNS)

    def test_a_module_reaches_its_tests_and_those_of_the_modules_that_use_it(self) -> None:
        self.assertEqual(self.reached("src/app/qml/Main.qml"), {"app"})
        # The app's tests run ghostnote-cli (app.make_long_song).
        self.assertEqual(self.reached("src/cli/README.md"), {"cli", "app"})
        # The io tests link the audio module (tests/CMakeLists.txt).
        self.assertEqual(self.reached("src/audio/src/synth.cpp"), {"audio", "io", "cli", "app", "fuzz"})
        self.assertEqual(self.reached("src/notation/src/layout.cpp"), {"notation", "cli", "app", "chat", "fuzz"})
        self.assertEqual(self.reached("src/io/src/gp.cpp", "src/update/src/check.cpp"),
                         {"io", "notation", "update", "chat", "cli", "app", "fuzz"})

    def test_core_and_anything_unknown_reach_every_test(self) -> None:
        # Every test but the file names', whose module is below core (ADR-0391).
        self.assertEqual(self.reached("src/core/src/song.cpp"),
                         {"core", "audio", "io", "notation", "update", "chat", "cli", "app", "fuzz"})
        for path in ("CMakeLists.txt", "vcpkg.json", "cmake/x.cmake",
                     "tests/CMakeLists.txt", "tests/corpus/a.gp", "tools/nam-bench/main.cpp", "scripts/top.py"):
            self.assertIsNone(self.reached("src/app/main.cpp", path), path)

    def test_tests_folders_reach_their_own_tests(self) -> None:
        self.assertEqual(self.reached("tests/core/test_song.cpp", "tests/fuzz/x.cpp"), {"core", "fuzz"})
        self.assertEqual(self.reached("tests/snapshots/import/a.json", "scripts/usage.py"), {"cli"})

    def test_docs_ci_and_the_runner_reach_no_test(self) -> None:
        self.assertEqual(self.reached("docs/adr/README.md", "CHANGELOG.md", "LICENSE", ".github/workflows/ci.yml",
                                      "scripts/ghostnote.py", "tests/bench/bench_core.cpp"), set())

    def test_scripts_are_found_where_tests_run_them_outside_comments(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            tests = Path(temp)
            (tests / "cli").mkdir()
            (tests / "cli" / "CMakeLists.txt").write_text(
                '# python scripts/ghostnote.py test\nCOMMAND "${PROJECT_SOURCE_DIR}/scripts/usage.py"\n'
                '# "${PROJECT_SOURCE_DIR}/scripts/commented.py"\n', encoding="utf-8")
            (tests / "CMakeLists.txt").write_text('COMMAND "${PROJECT_SOURCE_DIR}/scripts/top.py"\n', encoding="utf-8")
            self.assertEqual(ghostnote.scripts_tests_run(tests), {"usage.py": {"cli"}, "top.py": None})

    def test_the_window_reaches_the_test_that_reads_its_commands(self) -> None:
        name = "cli.app_commands_match_the_window"
        self.assertIn(f"name = '{name.removeprefix('cli.')}'",
                      (ghostnote.ROOT / "tests/cli/cases/app_commands.toml").read_text(encoding="utf-8"))
        for path, runs in (("src/app/qml/Main.qml", True), ("tests/core/test_song.cpp", False)):
            with mock.patch("ghostnote.changed_paths", return_value=[path]), \
                    contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(bool(re.search(ghostnote.changed_tests_regex(), name)), runs, path)

    def check(self, regex: str | None) -> mock.MagicMock:
        steps = ("cmd_format", "cmd_guard", "cmd_overlays", "cmd_scripts", "cmd_build", "cmd_clang",
                 "build_benchmarks")
        with contextlib.ExitStack() as stack:
            for step in steps:
                stack.enter_context(mock.patch(f"ghostnote.{step}", return_value=0))
            stack.enter_context(mock.patch("ghostnote.changed_tests_regex", return_value=regex))
            test = stack.enter_context(mock.patch("ghostnote.cmd_test", return_value=0))
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(ghostnote.cmd_check(argparse.Namespace(preset="dev", changed=True)), 0)
        return test

    def test_check_changed_runs_the_reached_tests_or_none(self) -> None:
        self.assertEqual(self.check(r"^(app)\.").call_args.args[0].regex, r"^(app)\.")
        self.assertIsNone(self.check(None).call_args.args[0].regex)
        self.check("").assert_not_called()


class SharedPackageLookup(unittest.TestCase):
    def test_cmd_usage_finds_macos_bundle_stage_without_bin_dir(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            stage = root / "build" / "package" / "stage"
            macos = stage / "ghostnote.app" / "Contents" / "MacOS"
            macos.mkdir(parents=True)
            (macos / "ghostnote").write_bytes(b"app")
            (macos / "ghostnote-cli").write_bytes(b"cli")
            args = argparse.Namespace(no_package=True, args=["--", "--only", "version"])
            with mock.patch.object(ghostnote, "ROOT", root), \
                    mock.patch("usage.platform.system", return_value="Darwin"), \
                    mock.patch("ghostnote.build_env", return_value={}), \
                    mock.patch("ghostnote.subprocess.run",
                               return_value=mock.Mock(returncode=0)) as sub_run:
                code = ghostnote.cmd_usage(args)
            self.assertEqual(code, 0)
            called_cmd = sub_run.call_args[0][0]
            self.assertEqual(called_cmd[2:6], ["--bin", str(macos), "--stage", str(stage)])

    def test_included_assets_use_shared_package_locations(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            stage = Path(folder)
            mac_sf = stage / "ghostnote.app" / "Contents" / "Resources" / "soundfonts"
            mac_sfz = stage / "ghostnote.app" / "Contents" / "Resources" / "sfz" / "guitar"
            mac_sf.mkdir(parents=True)
            mac_sfz.mkdir(parents=True)
            (mac_sf / "MuseScore_General.sf3").write_bytes(b"sf3")
            (mac_sfz / "FreePats Clean Guitar.sfz").write_bytes(b"sfz")
            with mock.patch("usage.platform.system", return_value="Darwin"):
                self.assertEqual(ghostnote._included_soundfont(stage),
                                 mac_sf / "MuseScore_General.sf3")
                self.assertEqual(ghostnote._included_guitar_sfz(stage),
                                 mac_sfz / "FreePats Clean Guitar.sfz")


class OverlaysCommandTest(unittest.TestCase):
    def test_cmd_overlays_invokes_verify_vcpkg_overlays(self) -> None:
        with mock.patch("ghostnote.run", return_value=0) as run_mock:
            code = ghostnote.cmd_overlays(argparse.Namespace())
        self.assertEqual(code, 0)
        cmd = run_mock.call_args[0][0]
        self.assertEqual(Path(cmd[1]).name, "verify_vcpkg_overlays.py")


class RecordPackageIdentityTest(unittest.TestCase):
    def test_record_package_identity_writes_json_for_artifacts(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            (root / "CMakeLists.txt").write_text("project(ghostnote VERSION 0.1.0)\n", encoding="utf-8")
            (root / "vcpkg.json").write_text('{"version": "0.1.0"}\n', encoding="utf-8")
            out = root / "build" / "package"
            out.mkdir(parents=True)
            (out / "Ghostnote-0.1.0-windows-x64.zip").write_bytes(b"zip-data")
            with mock.patch.object(ghostnote, "ROOT", root):
                written = ghostnote._record_package_identity(
                    out,
                    checks=[{"name": "stage-smoke-test", "status": "passed", "details": "ok"}],
                )
            self.assertTrue(written.is_file())
            self.assertIn("Ghostnote-0.1.0-windows-x64.zip", written.read_text(encoding="utf-8"))


class AdrList(unittest.TestCase):
    def test_each_adr_is_read_from_its_heading_and_status(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            folder = Path(temp)
            (folder / "0002-later.md").write_text(
                "# 0002. Later\n\n- Status: Accepted; narrowed by 0005\n- Date: 2026-12-08\n", encoding="utf-8")
            (folder / "0001-first.md").write_text("# 0001. First\n\n- Status: Superseded by 0002\n",
                                                  encoding="utf-8")
            (folder / "0003-bare.md").write_text("# 0004. Wrong number\n\nDate: 2026-12-08\n", encoding="utf-8")
            (folder / "README.md").write_text("# Architecture Decision Records\n", encoding="utf-8")
            self.assertEqual(ghostnote.adr_records(folder), [
                ("0001", "Superseded by 0002", "First", "0001-first.md"),
                ("0002", "Accepted", "Later", "0002-later.md"),
                ("", "", "Wrong number", "0003-bare.md"),
            ])

    def test_every_adr_in_the_repository_has_its_number_a_title_and_a_status(self) -> None:
        records = ghostnote.adr_records(ghostnote.ROOT / "docs" / "adr")
        self.assertGreater(len(records), 0)
        for number, status, title, name in records:
            self.assertTrue(number and status and title, f"{name}: needs '# NNNN. Title' and '- Status:'")


class ClangFormatChoice(unittest.TestCase):
    def _fake_tools(self, temp: str, versions: dict[str, str]) -> str:
        folders = []
        for name in versions:
            folder = Path(temp) / name
            folder.mkdir()
            (folder / f"clang-format{ghostnote.EXE}").write_text("", encoding="utf-8")
            (folder / f"clang-format{ghostnote.EXE}").chmod(0o755)
            folders.append(str(folder))
        return os.pathsep.join(folders)

    def _choose(self, versions: dict[str, str]) -> tuple[str, str] | None:
        with tempfile.TemporaryDirectory() as temp:
            path = self._fake_tools(temp, versions)
            by_folder = {str(Path(temp) / name): v for name, v in versions.items()}
            probe = lambda tool: by_folder[str(Path(tool).parent)]  # noqa: E731
            with mock.patch.object(ghostnote, "build_env", return_value={"PATH": path}),                     mock.patch.object(ghostnote, "clang_format_version", side_effect=probe):
                found = ghostnote.find_clang_format()
            return (Path(found[0]).parent.name, found[1]) if found else None

    def test_an_older_clang_format_ahead_on_the_path_is_skipped(self) -> None:
        self.assertEqual(self._choose({"vs": "20.1.8", "pip": "23.1.5", "later": "23.1.6"}),
                         ("pip", "23.1.5"))

    def test_none_of_the_right_major_version_is_none(self) -> None:
        self.assertIsNone(self._choose({"vs": "20.1.8", "next": "24.0.0"}))

    def test_the_version_probe_runs_once_per_path(self) -> None:
        ghostnote.clang_format_version.cache_clear()
        done = mock.Mock(stdout="clang-format version 23.1.5\n")
        with mock.patch("ghostnote.subprocess.run", return_value=done) as run:
            self.assertEqual(ghostnote.clang_format_version("cf"), "23.1.5")
            self.assertEqual(ghostnote.clang_format_version("cf"), "23.1.5")
        run.assert_called_once()
        ghostnote.clang_format_version.cache_clear()


class Utf8Files(unittest.TestCase):
    def _repository(self, temp: str, files: dict[str, bytes]) -> Path:
        root = Path(temp)
        for name, content in files.items():
            (root / name).write_bytes(content)
        subprocess.run(["git", "init", "-q"], cwd=root, check=True, capture_output=True)
        subprocess.run(["git", "add", "."], cwd=root, check=True, capture_output=True)
        return root

    def test_a_file_with_a_stray_byte_is_found_and_the_others_are_not(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = self._repository(temp, {
                "good.md": "64 \u00b5s, caf\u00e9\n".encode("utf-8"),
                "bad.md": b"64 \xb5s\n",
                "bad.cpp": b"// \xe9\n",
                "image.bin": b"\xb5\xff",
                "notes.txt": b"\xb5",
            })
            self.assertEqual(sorted(ghostnote.not_utf8_files(root)), ["bad.cpp", "bad.md"])

    def test_the_checkout_holds_only_utf8(self) -> None:
        self.assertEqual(ghostnote.not_utf8_files(), [])

    def test_the_format_check_refuses_one_that_is_not(self) -> None:
        with mock.patch.object(ghostnote, "find_clang_format", return_value=("clang-format", "23.1.6")), \
                mock.patch.object(ghostnote, "not_utf8_files", return_value=["docs/x.md"]), \
                mock.patch.object(ghostnote.subprocess, "run") as run, \
                contextlib.redirect_stdout(io.StringIO()), contextlib.redirect_stderr(io.StringIO()):
            self.assertEqual(ghostnote.cmd_format(argparse.Namespace(check=True)), 1)
        run.assert_not_called()


class ClangStep(unittest.TestCase):
    def test_the_warnings_are_those_gcc_and_clang_build_with(self) -> None:
        text = (ghostnote.ROOT / "cmake" / "GhostnoteWarnings.cmake").read_text(encoding="utf-8")
        flags = ghostnote.gcc_warning_flags(text)
        for flag in ("-Wall", "-Wextra", "-Wshadow", "-Wconversion", "-Wsign-conversion", "-Wdouble-promotion"):
            self.assertIn(flag, flags)
        self.assertFalse([flag for flag in flags if flag.startswith("-Wno-")])
        self.assertEqual(ghostnote.gcc_warning_flags("set(flags /W4 /permissive-)"), [])

    def test_a_command_is_split_as_the_c_runtime_splits_it(self) -> None:
        self.assertEqual(ghostnote.split_windows_command(r'cl.exe  /nologo -DV=\"0.1\" "C:\a b\x.cpp" -IC:\q\\'),
                         ["cl.exe", "/nologo", '-DV="0.1"', r"C:\a b\x.cpp", "-IC:\\q\\\\"])
        self.assertEqual(ghostnote.split_windows_command(r'a\\"b c"'), [r"a\b c"])

    def test_clang_cl_keeps_macros_includes_and_conformance_and_drops_the_rest(self) -> None:
        entry = {"directory": "C:/w/build/dev", "file": "C:/w/src/core/src/song.cpp",
                 "command": r"cl.exe  /nologo /TP -DQT_CORE_LIB -DV=\"0.1\" -IC:\w\src\core\include "
                            r"-external:IC:\Qt\include -external:W0 /DWIN32 /EHsc /Ob0 /Od /RTC1 "
                            r"-std:c++latest -MDd -Z7 /utf-8 -Zc:__cplusplus -permissive- /W4 /w14265 /WX "
                            r"/Fosrc\x.obj /Fdsrc\x.pdb /FS -c C:\w\src\core\src\song.cpp"}
        self.assertEqual(ghostnote.clang_cl_command("clang-cl", entry, ["-Wall", "-Wshadow"]), [
            "clang-cl", "/nologo", "/Zs", "/std:c++latest", "/clang:-Werror", "/clang:-Wall", "/clang:-Wshadow",
            "/TP", "-DQT_CORE_LIB", '-DV="0.1"', r"-IC:\w\src\core\include", r"-external:IC:\Qt\include",
            "/DWIN32", "/EHsc", "-MDd", "/utf-8", "-Zc:__cplusplus", "-permissive-", "-DNDEBUG",
            "C:/w/src/core/src/song.cpp"])

    def test_the_changed_sources_and_the_includers_of_a_changed_header_are_read(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            root = Path(temp).resolve()
            files = {
                "src/core/src/song.cpp": '#include "ghostnote/core/song.hpp"\n',
                "src/core/src/measure.cpp": "#include <ghostnote/core/measure.hpp>\n",
                "src/core/include/ghostnote/core/song.hpp": "#pragma once\n",
                "src/core/include/ghostnote/core/measure.hpp": "#pragma once\n",
                "src/cli/src/main.cpp": "#include <ghostnote/core/song.hpp>\n",
                "tests/core/test_song.cpp": '// #include "song.hpp" is in a comment, not at a line start\n',
                "build/dev/gen/moc_song.cpp": '#include "song.hpp"\n',
            }
            for name, text in files.items():
                (root / name).parent.mkdir(parents=True, exist_ok=True)
                (root / name).write_text(text, encoding="utf-8")
            database = [{"directory": str(root / "build" / "dev"), "file": str(root / name), "command": "cl"}
                        for name in files if name.endswith(".cpp")]

            def read(*paths: str) -> tuple[list[str], int]:
                entries, left_out = ghostnote.clang_entries(paths, database, root)
                return [Path(entry["file"]).relative_to(root).as_posix() for entry in entries], left_out

            self.assertEqual(read("src/core/src/measure.cpp", "docs/x.md", "src/app/qml/Main.qml"),
                             (["src/core/src/measure.cpp"], 0))
            # The header's own source, then what includes it; never a generated file.
            self.assertEqual(read("src/core/include/ghostnote/core/song.hpp"),
                             (["src/cli/src/main.cpp", "src/core/src/song.cpp"], 0))
            with mock.patch.object(ghostnote, "CLANG_HEADER_INCLUDERS", 1):
                self.assertEqual(read("src/core/include/ghostnote/core/song.hpp"), (["src/core/src/song.cpp"], 1))

    def test_away_from_windows_the_step_reads_nothing(self) -> None:
        with mock.patch.object(ghostnote, "IS_WINDOWS", False), \
             mock.patch.object(ghostnote, "find_clang_cl") as find, \
             contextlib.redirect_stdout(io.StringIO()):
            self.assertEqual(ghostnote.cmd_clang(argparse.Namespace(preset="dev")), 0)
        find.assert_not_called()

    def test_a_file_clang_cl_rejects_fails_the_step(self) -> None:
        with tempfile.TemporaryDirectory() as temp:
            build = Path(temp) / "dev"
            build.mkdir()
            (build / "compile_commands.json").write_text(json.dumps(
                [{"directory": str(build), "file": str(ghostnote.ROOT / "src" / "core" / "src" / "x.cpp"),
                  "command": "cl -c x.cpp"}]), encoding="utf-8")
            for code in (0, 1):
                done = mock.Mock(returncode=code, stdout="x.cpp(1,1): error: e [-Werror,-Wshadow]\n" if code else "",
                                 stderr="")
                with mock.patch.object(ghostnote, "IS_WINDOWS", True), \
                     mock.patch.object(ghostnote, "find_clang_cl", return_value=("clang-cl", "23.1.6")), \
                     mock.patch.object(ghostnote, "build_dir", return_value=build), \
                     mock.patch.object(ghostnote, "changed_paths", return_value=["src/core/src/x.cpp"]), \
                     mock.patch.object(ghostnote, "clang_entries",
                                       side_effect=lambda paths, database: (database, 0)), \
                     mock.patch("ghostnote.subprocess.run", return_value=done) as run, \
                     contextlib.redirect_stdout(io.StringIO()):
                    self.assertEqual(ghostnote.cmd_clang(argparse.Namespace(preset="dev")), code)
                self.assertIn("/Zs", run.call_args.args[0])


if __name__ == "__main__":
    unittest.main()
