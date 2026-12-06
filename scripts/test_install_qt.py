# SPDX-License-Identifier: AGPL-3.0-or-later
"""Tests of scripts/install_qt.py, run by `ghostnote.py check`."""

from __future__ import annotations

import contextlib
import hashlib
import io
import re
import sys
import tempfile
import unittest
import xml.etree.ElementTree as ET
from pathlib import Path
from unittest import mock

import install_qt

SHA256_RE = re.compile(r"^[0-9a-f]{64}$")


def _updates_xml(pkg_name: str, pkg_version: str, archives: list[str]) -> ET.Element:
    return ET.fromstring(
        "<Updates>"
        "<PackageUpdate>"
        f"<Name>{pkg_name}</Name>"
        f"<Version>{pkg_version}</Version>"
        f"<DownloadableArchives>{','.join(archives)}</DownloadableArchives>"
        "</PackageUpdate>"
        "</Updates>"
    )


class PinnedDigestsTest(unittest.TestCase):
    def test_all_three_platforms_have_valid_sha256_digests_for_default_version(self) -> None:
        for host, (_, default_arch, _) in install_qt.HOSTS.items():
            key = ("6.12.1", host, default_arch)
            self.assertIn(key, install_qt.ARCHIVE_SHA256)
            entries = install_qt.ARCHIVE_SHA256[key]
            self.assertTrue(entries, f"no pinned archives for {key}")
            for archive, digest in entries.items():
                self.assertRegex(digest, SHA256_RE, f"invalid SHA-256 for {key}/{archive}")

    def test_all_pinned_entries_have_valid_sha256_format(self) -> None:
        for key, entries in install_qt.ARCHIVE_SHA256.items():
            self.assertTrue(entries, f"empty digest map for {key}")
            for archive, digest in entries.items():
                self.assertRegex(digest, SHA256_RE, f"invalid SHA-256 for {key}/{archive}")

    def test_missing_pinned_digest_fails_with_clear_message(self) -> None:
        with self.assertRaises(SystemExit) as ctx:
            install_qt.pinned_sha256("6.12.1", "windows", "msvc2022_64", "unknown.7z")
        message = str(ctx.exception)
        self.assertIn("6.12.1", message)
        self.assertIn("windows", message)
        self.assertIn("msvc2022_64", message)
        self.assertIn("unknown.7z", message)

        with self.assertRaises(SystemExit) as ctx_ver:
            install_qt.pinned_sha256("6.99.0", "linux", "linux_gcc_64", "qtbase.7z")
        self.assertIn("6.99.0", str(ctx_ver.exception))


class DownloadVerificationTest(unittest.TestCase):
    def test_valid_archive_matching_sha256_writes_file(self) -> None:
        payload = b"qt-archive-payload"
        expected = hashlib.sha256(payload).hexdigest()
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder) / "qtbase.7z"
            with mock.patch.object(install_qt, "fetch", return_value=payload) as fetch_mock:
                install_qt.download("https://download.qt.io/example/qtbase.7z", dest, expected)
            fetch_mock.assert_called_once_with("https://download.qt.io/example/qtbase.7z")
            self.assertEqual(dest.read_bytes(), payload)

    def test_mismatched_sha256_fails_and_does_not_write_file(self) -> None:
        payload = b"tampered-payload"
        expected = "0" * 64
        actual = hashlib.sha256(payload).hexdigest()
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder) / "qtbase.7z"
            with mock.patch.object(install_qt, "fetch", return_value=payload):
                with self.assertRaises(SystemExit) as ctx:
                    install_qt.download("https://download.qt.io/example/qtbase.7z", dest, expected)
            self.assertFalse(dest.exists())
            message = str(ctx.exception)
            self.assertIn(expected, message)
            self.assertIn(actual, message)

    def test_missing_digest_in_download_fails_without_fetching_or_writing(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            dest = Path(folder) / "qtbase.7z"
            for missing in (None, "", "   "):
                with mock.patch.object(install_qt, "fetch") as fetch_mock:
                    with self.assertRaises(SystemExit):
                        install_qt.download("https://download.qt.io/example/qtbase.7z", dest, missing)
                fetch_mock.assert_not_called()
                self.assertFalse(dest.exists())


class MainFlowTest(unittest.TestCase):
    def test_main_fails_when_archive_has_no_pinned_digest(self) -> None:
        xml = _updates_xml("qt.qt6.6121.linux_gcc_64", "6.12.1-0-test", ["unpinned.7z"])
        with tempfile.TemporaryDirectory() as folder:
            with (
                mock.patch.object(install_qt, "find_updates_xml", return_value=("https://example.invalid", xml)),
                mock.patch.object(install_qt, "fetch") as fetch_mock,
                mock.patch.object(install_qt, "extract") as extract_mock,
                mock.patch.object(sys, "argv", ["install_qt.py", "--version", "6.12.1", "--host", "linux", "--outdir", folder]),
                contextlib.redirect_stderr(io.StringIO()),
            ):
                with self.assertRaises(SystemExit) as ctx:
                    install_qt.main()
            self.assertIn("unpinned.7z", str(ctx.exception))
            fetch_mock.assert_not_called()
            extract_mock.assert_not_called()

    def test_main_fails_before_extract_on_sha256_mismatch(self) -> None:
        archive = next(iter(install_qt.ARCHIVE_SHA256[("6.12.1", "linux", "linux_gcc_64")]))
        xml = _updates_xml("qt.qt6.6121.linux_gcc_64", "6.12.1-0-test", [archive])
        with tempfile.TemporaryDirectory() as folder:
            with (
                mock.patch.object(install_qt, "find_updates_xml", return_value=("https://example.invalid", xml)),
                mock.patch.object(install_qt, "fetch", return_value=b"corrupted"),
                mock.patch.object(install_qt, "extract") as extract_mock,
                mock.patch.object(sys, "argv", ["install_qt.py", "--version", "6.12.1", "--host", "linux", "--outdir", folder]),
                contextlib.redirect_stderr(io.StringIO()),
            ):
                with self.assertRaises(SystemExit) as ctx:
                    install_qt.main()
            self.assertIn("SHA-256 mismatch", str(ctx.exception))
            extract_mock.assert_not_called()

    def test_main_extracts_verified_archive(self) -> None:
        archive = "fake-qtbase.7z"
        payload = b"valid-qtbase"
        digest = hashlib.sha256(payload).hexdigest()
        xml = _updates_xml("qt.qt6.6121.linux_gcc_64", "6.12.1-0-test", [archive])

        def fake_extract(local: Path, outdir: Path, version: str, arch: str) -> None:
            self.assertEqual(local.read_bytes(), payload)
            cmake_dir = outdir / version / arch / "lib" / "cmake" / "Qt6"
            cmake_dir.mkdir(parents=True, exist_ok=True)

        stdout = io.StringIO()
        with tempfile.TemporaryDirectory() as folder:
            with (
                mock.patch.dict(install_qt.ARCHIVE_SHA256, {("6.12.1", "linux", "linux_gcc_64"): {archive: digest}}, clear=False),
                mock.patch.object(install_qt, "find_updates_xml", return_value=("https://example.invalid", xml)),
                mock.patch.object(install_qt, "fetch", return_value=payload),
                mock.patch.object(install_qt, "extract", side_effect=fake_extract) as extract_mock,
                mock.patch.object(sys, "argv", ["install_qt.py", "--version", "6.12.1", "--host", "linux", "--outdir", folder]),
                contextlib.redirect_stdout(stdout),
                contextlib.redirect_stderr(io.StringIO()),
            ):
                self.assertEqual(install_qt.main(), 0)
            extract_mock.assert_called_once()
            self.assertIn(arch_marker := str((Path(folder) / "6.12.1" / "linux_gcc_64").resolve()), stdout.getvalue())
            self.assertTrue(arch_marker)

    def test_print_digests_outputs_sha256_entries(self) -> None:
        payload = b"qt-payload"
        digest = hashlib.sha256(payload).hexdigest()
        xml = _updates_xml("qt.qt6.6121.linux_gcc_64", "6.12.1-0-test", ["qtbase.7z"])
        stdout = io.StringIO()
        with (
            mock.patch.object(install_qt, "find_updates_xml", return_value=("https://example.invalid", xml)),
            mock.patch.object(install_qt, "fetch", return_value=payload),
            mock.patch.object(sys, "argv", ["install_qt.py", "--version", "6.12.1", "--host", "linux", "--print-digests"]),
            contextlib.redirect_stdout(stdout),
        ):
            self.assertEqual(install_qt.main(), 0)
        self.assertIn('"qtbase.7z":', stdout.getvalue())
        self.assertIn(f'"{digest}"', stdout.getvalue())


if __name__ == "__main__":
    unittest.main()
