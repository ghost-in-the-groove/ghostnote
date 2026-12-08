# SPDX-License-Identifier: AGPL-3.0-or-later
"""Tests of scripts/ghostnote.py, run by `ghostnote.py check`."""

from __future__ import annotations

import argparse
import os
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import ghostnote
import usage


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
        with mock.patch.dict(os.environ, {"CTEST_PARALLEL_LEVEL": "4"}, clear=False), \
                mock.patch("ghostnote.run", return_value=0) as run_mock:
            code = ghostnote.cmd_test(args)
        self.assertEqual(code, 0)
        run_mock.assert_called_once_with(["ctest", "--preset", "sanitize", "--parallel", "4"])

    def test_cmd_test_passes_rtsan_and_tsan_presets_with_regex(self) -> None:
        for preset, regex in (("rtsan", "realtime"), ("tsan", None)):
            args = argparse.Namespace(preset=preset, regex=regex, no_build=True)
            with mock.patch.dict(os.environ, {"CTEST_PARALLEL_LEVEL": "4"}, clear=False), \
                    mock.patch("ghostnote.run", return_value=0) as run_mock:
                code = ghostnote.cmd_test(args)
            self.assertEqual(code, 0)
            expected = ["ctest", "--preset", preset, "--parallel", "4"]
            if regex:
                expected += ["-R", regex]
            run_mock.assert_called_once_with(expected)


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


if __name__ == "__main__":
    unittest.main()
