# SPDX-License-Identifier: AGPL-3.0-or-later
"""Tests of scripts/verify_vcpkg_overlays.py, run by `ghostnote.py check`."""

from __future__ import annotations

import contextlib
import io
import json
import tempfile
import unittest
from pathlib import Path

import verify_vcpkg_overlays as overlays


def _write_json(path: Path, data: dict) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(data), encoding="utf-8")


def _make_tree(root: Path, overlay_version: str, upstream_version: str,
               overlay_port_version: int = 0, upstream_port_version: int = 0) -> tuple[Path, Path]:
    repo = root / "repo"
    vcpkg = root / "vcpkg"
    _write_json(repo / "vcpkg.json", {
        "name": "ghostnote",
        "version": "0.1.0",
        "dependencies": ["fluidsynth"],
        "vcpkg-configuration": {"overlay-ports": ["cmake/vcpkg-ports"]},
    })
    overlay_manifest: dict = {"name": "fluidsynth", "version": overlay_version}
    if overlay_port_version:
        overlay_manifest["port-version"] = overlay_port_version
    _write_json(repo / "cmake" / "vcpkg-ports" / "fluidsynth" / "vcpkg.json", overlay_manifest)

    upstream_manifest: dict = {"name": "fluidsynth", "version": upstream_version}
    if upstream_port_version:
        upstream_manifest["port-version"] = upstream_port_version
    _write_json(vcpkg / "ports" / "fluidsynth" / "vcpkg.json", upstream_manifest)
    return repo, vcpkg


class VerifyVcpkgOverlaysTest(unittest.TestCase):
    def test_matching_version_passes(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            repo, vcpkg = _make_tree(Path(folder), "2.6.3", "2.6.3")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = overlays.main(repo, vcpkg)
            self.assertEqual(code, 0)
            self.assertIn("2.6.3 matches vcpkg", out.getvalue())

    def test_overlay_behind_upstream_fails(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            repo, vcpkg = _make_tree(Path(folder), "2.6.2", "2.6.3")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = overlays.main(repo, vcpkg)
            self.assertEqual(code, 1)
            self.assertIn("behind vcpkg port 2.6.3", out.getvalue())

    def test_overlay_ahead_of_upstream_passes(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            repo, vcpkg = _make_tree(Path(folder), "2.6.3", "2.6.2")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = overlays.main(repo, vcpkg)
            self.assertEqual(code, 0)
            self.assertIn("ahead of vcpkg 2.6.2", out.getvalue())

    def test_port_version_behind_fails_and_ahead_passes(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            repo, vcpkg = _make_tree(Path(folder), "2.6.3", "2.6.3",
                                     overlay_port_version=0, upstream_port_version=1)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(overlays.main(repo, vcpkg), 1)
        with tempfile.TemporaryDirectory() as folder:
            repo, vcpkg = _make_tree(Path(folder), "2.6.3", "2.6.3",
                                     overlay_port_version=1, upstream_port_version=0)
            with contextlib.redirect_stdout(io.StringIO()):
                self.assertEqual(overlays.main(repo, vcpkg), 0)

    def test_missing_vcpkg_root_skips_cleanly(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            repo, _ = _make_tree(Path(folder), "2.6.3", "2.6.3")
            out = io.StringIO()
            with contextlib.redirect_stdout(out):
                code = overlays.main(repo, Path(folder) / "no-such-vcpkg")
            self.assertEqual(code, 0)
            self.assertIn("skipped", out.getvalue())

    def test_numeric_version_ordering_handles_multi_digit_components(self) -> None:
        v_low = overlays.parse_port_version({"version": "2.6.9"})
        v_high = overlays.parse_port_version({"version": "2.6.10"})
        self.assertLess(v_low.key, v_high.key)


if __name__ == "__main__":
    unittest.main()
