# SPDX-License-Identifier: AGPL-3.0-or-later
"""Offline unit tests for scripts/package_identity.py and scripts/package_checks.py."""

from __future__ import annotations

import hashlib
import json
import os
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path
from unittest import mock

import package_checks
import package_identity


class PackageIdentityTest(unittest.TestCase):
    def test_collect_and_write_package_identity(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            tarball = out / "Ghostnote-0.1.0-linux-x86_64.tar.gz"
            appimage = out / "Ghostnote-0.1.0-linux-x86_64.AppImage"
            tarball.write_bytes(b"tarball-bytes")
            appimage.write_bytes(b"appimage-bytes")
            tar_sha = hashlib.sha256(b"tarball-bytes").hexdigest()
            app_sha = hashlib.sha256(b"appimage-bytes").hexdigest()
            (out / (tarball.name + ".sha256")).write_text(
                f"{tar_sha}  {tarball.name}\n", encoding="utf-8"
            )
            (out / "msi.log").write_text("ignored log\n", encoding="utf-8")

            written = package_identity.write_package_identity(
                out,
                version="0.1.0",
                system="Linux-6.8.0-x86_64",
                processor="x86_64",
                checks=[{"name": "stage-smoke-test", "status": "passed", "details": "ok"}],
            )
            data = json.loads(written.read_text(encoding="utf-8"))
            self.assertEqual(data["version"], "0.1.0")
            self.assertEqual(data["system"], "Linux-6.8.0-x86_64")
            self.assertEqual(data["processor"], "x86_64")
            self.assertEqual(len(data["artifacts"]), 2)
            self.assertEqual(
                data["artifacts"][0],
                {
                    "version": "0.1.0",
                    "system": "Linux-6.8.0-x86_64",
                    "processor": "x86_64",
                    "artifact": "Ghostnote-0.1.0-linux-x86_64.AppImage",
                    "size_bytes": len(b"appimage-bytes"),
                    "sha256": app_sha,
                },
            )
            self.assertEqual(
                data["artifacts"][1],
                {
                    "version": "0.1.0",
                    "system": "Linux-6.8.0-x86_64",
                    "processor": "x86_64",
                    "artifact": "Ghostnote-0.1.0-linux-x86_64.tar.gz",
                    "size_bytes": len(b"tarball-bytes"),
                    "sha256": tar_sha,
                },
            )
            self.assertEqual(
                data["checks"],
                [{"name": "stage-smoke-test", "status": "passed", "details": "ok"}],
            )

    def test_sidecar_sha256_mismatch_raises(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            msi = out / "Ghostnote-0.1.0-windows-x64.msi"
            msi.write_bytes(b"msi-payload")
            (out / (msi.name + ".sha256")).write_text(
                "0" * 64 + f"  {msi.name}\n", encoding="utf-8"
            )
            with self.assertRaises(ValueError):
                package_identity.collect_package_identities(out, version="0.1.0")

    def test_record_check_result_updates_existing_entry(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            dmg = out / "Ghostnote-0.1.0-macos-x86_64.dmg"
            dmg.write_bytes(b"dmg-payload")
            identity_path = package_identity.write_package_identity(
                out,
                version="0.1.0",
                system="macOS-15",
                processor="x86_64",
                checks=[{"name": "stage-smoke-test", "status": "passed", "details": "first"}],
            )
            package_identity.record_check_result(
                identity_path,
                {"name": "stage-smoke-test", "status": "passed", "details": "updated"},
            )
            updated = package_identity.record_check_result(
                identity_path,
                {"name": "dmg-check", "status": "passed", "details": "ok"},
            )
            self.assertEqual(
                [c["name"] for c in updated["checks"]],
                ["stage-smoke-test", "dmg-check"],
            )
            self.assertEqual(updated["checks"][0]["details"], "updated")
            summary = package_identity.format_markdown_summary(updated)
            self.assertIn("Ghostnote-0.1.0-macos-x86_64.dmg", summary)
            self.assertIn("dmg-check", summary)


class WindowsMsiHelpersTest(unittest.TestCase):
    def test_previous_patch_version(self) -> None:
        self.assertEqual(package_checks.previous_patch_version("0.1.2"), "0.1.1")
        self.assertEqual(package_checks.previous_patch_version("0.1.0"), "0.0.9")
        self.assertEqual(package_checks.previous_patch_version("1.0.0"), "0.9.9")
        with self.assertRaises(ValueError):
            package_checks.previous_patch_version("0.0.0")

    def test_msi_and_cpack_commands(self) -> None:
        msi = Path("C:/pkg/Ghostnote-0.1.0-windows-x64.msi")
        log_path = Path("C:/pkg/install.log")
        self.assertEqual(
            package_checks.msi_install_command(msi, log_path),
            ["msiexec", "/i", str(msi), "/qn", "/norestart", "/l*v", str(log_path)],
        )
        self.assertEqual(
            package_checks.msi_uninstall_command(msi, log_path),
            ["msiexec", "/x", str(msi), "/qn", "/norestart", "/l*v", str(log_path)],
        )
        cpack = package_checks.build_earlier_msi_command(
            Path("build/release/CPackConfig.cmake"),
            "0.0.9",
            Path("tmp/earlier"),
        )
        self.assertIn("CPACK_PACKAGE_VERSION=0.0.9", cpack)
        self.assertIn("CPACK_PACKAGE_FILE_NAME=Ghostnote-0.0.9-windows-x64", cpack)
        self.assertEqual(cpack[:2], ["cpack", "--config"])
        self.assertTrue(Path(cpack[2]).is_absolute())
        self.assertTrue(Path(cpack[-1]).is_absolute())

    def test_clean_runtime_env_strips_qt_vcpkg_and_build_paths(self) -> None:
        base = {
            "PATH": (
                r"C:\Qt\6.12.1\msvc2022_64\bin;C:\vcpkg\installed\x64-windows\bin;"
                r"C:\repo\build\release\bin;C:\Windows\System32"
            ),
            "QT_PLUGIN_PATH": r"C:\Qt\6.12.1\msvc2022_64\plugins",
            "QML_IMPORT_PATH": r"C:\Qt\6.12.1\msvc2022_64\qml",
            "QML2_IMPORT_PATH": r"C:\Qt\6.12.1\msvc2022_64\qml",
            "QT_ROOT_DIR": r"C:\Qt\6.12.1\msvc2022_64",
            "VCPKG_ROOT": r"C:\vcpkg",
        }
        cleaned = package_checks.clean_runtime_env(
            base,
            qt_root=r"C:\Qt\6.12.1\msvc2022_64",
            vcpkg_root=r"C:\vcpkg",
            build_root=Path(r"C:\repo\build"),
            is_windows=True,
        )
        self.assertEqual(cleaned["PATH"], r"C:\Windows\System32")
        self.assertEqual(cleaned["QT_QPA_PLATFORM"], "offscreen")
        for var in ("QT_PLUGIN_PATH", "QML_IMPORT_PATH", "QML2_IMPORT_PATH", "QT_ROOT_DIR", "VCPKG_ROOT"):
            self.assertNotIn(var, cleaned)

    def test_find_installed_root_and_start_menu_shortcut(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            pf = root / "Program Files"
            bin_dir = pf / "Ghostnote" / "bin"
            bin_dir.mkdir(parents=True)
            (bin_dir / "ghostnote.exe").write_bytes(b"exe")
            (bin_dir / "ghostnote-cli.exe").write_bytes(b"cli")
            sm = root / "StartMenu" / "Programs"
            (sm / "Ghostnote").mkdir(parents=True)
            shortcut = sm / "Ghostnote" / "Ghostnote.lnk"
            shortcut.write_bytes(b"lnk")

            self.assertEqual(package_checks.find_installed_root([pf]), pf / "Ghostnote")
            self.assertEqual(package_checks.find_start_menu_shortcut([sm]), shortcut)
            (bin_dir / "ghostnote.exe").unlink()
            self.assertIsNone(package_checks.find_installed_root([pf]))

    def test_scan_uninstall_hive_filters_and_detects_duplicates(self) -> None:
        fake_hive = {
            r"ROOT\{111}": {"DisplayName": "Other App", "DisplayVersion": "2.0.0"},
            r"ROOT\{222}": {
                "DisplayName": "Ghostnote",
                "DisplayVersion": "0.1.0",
                "UninstallString": "MsiExec.exe /X{222}",
            },
            r"ROOT\{333}": {
                "DisplayName": "Ghostnote",
                "DisplayVersion": "0.0.9",
                "UninstallString": "MsiExec.exe /X{333}",
            },
        }
        entries = package_checks.scan_uninstall_hive(
            lambda _: ["{111}", "{222}", "{333}"],
            lambda path: fake_hive[path],
            "ROOT",
        )
        self.assertEqual(len(entries), 2)
        self.assertEqual([e["display_version"] for e in entries], ["0.1.0", "0.0.9"])


class LinuxContainerChecksTest(unittest.TestCase):
    def test_ubuntu_retries_a_bad_index_once_and_stops_before_install_if_it_stays_bad(self) -> None:
        # On Windows the system bash.exe launches WSL, which may have no
        # distribution installed. Use Git Bash directly, as the runner does.
        if os.name == "nt":
            git_bin = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Git" / "bin"
            bash = shutil.which("bash", path=str(git_bin))
        else:
            bash = shutil.which("bash")
        if not bash:
            self.skipTest("requires Bash")
        script = package_checks.container_inner_script(
            package_checks.LINUX_CONTAINER_SPECS[0], "test.tar.gz", "test.AppImage", "0.1.0"
        )
        setup, marker, _ = script.partition("export PATH=")
        self.assertTrue(marker)
        # Exercise the generated shell's errexit behaviour without the network.
        stubs = """
attempt=0
sleep() { :; }
apt-get() {
    echo "$1"
    if [[ $1 == update ]]; then
        attempt=$((attempt + 1))
        if (( attempt <= failures )); then return 100; fi
    fi
}
"""
        for failures, status, calls in (
            (0, 0, ["update", "install"]),
            (1, 0, ["update", "update", "install"]),
            (2, 100, ["update", "update"]),
        ):
            with self.subTest(failures=failures):
                result = subprocess.run(
                    [bash, "-c", f"failures={failures}" + stubs + setup],
                    capture_output=True, text=True, check=False,
                )
                self.assertEqual(result.returncode, status, result.stderr)
                self.assertEqual(result.stdout.splitlines(), calls)

    def test_container_specs_match_adr_0296_and_exclude_dev_and_qt_packages(self) -> None:
        images = [spec.image for spec in package_checks.LINUX_CONTAINER_SPECS]
        self.assertEqual(images[0], "ubuntu:24.04")
        self.assertEqual(len(images), 2)
        self.assertNotEqual(images[1], "ubuntu:24.04")
        self.assertIn("libopengl0", package_checks.LINUX_CONTAINER_SPECS[0].runtime_packages)
        self.assertIn("libgssapi-krb5-2", package_checks.LINUX_CONTAINER_SPECS[0].runtime_packages)
        self.assertIn("libglvnd-opengl", package_checks.LINUX_CONTAINER_SPECS[1].runtime_packages)
        self.assertIn("krb5-libs", package_checks.LINUX_CONTAINER_SPECS[1].runtime_packages)
        for spec in package_checks.LINUX_CONTAINER_SPECS:
            for pkg in spec.runtime_packages:
                lower = pkg.lower()
                self.assertFalse(lower.endswith("-dev"), f"unexpected -dev package: {pkg}")
                self.assertFalse(lower.endswith("-devel"), f"unexpected -devel package: {pkg}")
                self.assertNotIn("qt", lower, f"unexpected Qt package: {pkg}")
                self.assertNotIn("g++", lower, f"unexpected compiler package: {pkg}")
                self.assertNotIn("gcc", lower, f"unexpected compiler package: {pkg}")

    def test_container_script_checks_tarball_and_appimage_with_extract_and_run(self) -> None:
        spec = package_checks.LINUX_CONTAINER_SPECS[0]
        script = package_checks.container_inner_script(
            spec,
            "Ghostnote-0.1.0-linux-x86_64.tar.gz",
            "Ghostnote-0.1.0-linux-x86_64.AppImage",
            "0.1.0",
        )
        self.assertIn("QT_QPA_PLATFORM=offscreen", script)
        self.assertIn("unset QT_ROOT_DIR", script)
        self.assertIn("ghostnote-cli --json version", script)
        self.assertIn("--appimage-extract-and-run --smoke-test", script)
        self.assertIn("--appimage-extract", script)
        self.assertIn("smoke-test: ok", script)
        self.assertIn('ldd /tmp/tarball/bin/ghostnote | grep "not found" || true', script)

    def test_docker_run_command_and_run_linux_container_checks(self) -> None:
        with tempfile.TemporaryDirectory() as folder:
            out = Path(folder)
            tarball = out / "Ghostnote-0.1.0-linux-x86_64.tar.gz"
            appimage = out / "Ghostnote-0.1.0-linux-x86_64.AppImage"
            tarball.write_bytes(b"tar")
            appimage.write_bytes(b"app")

            fake_proc = mock.Mock(returncode=0, stdout='{"version":"0.1.0"}\nsmoke-test: ok\n', stderr="")
            with mock.patch("package_checks.subprocess.run", return_value=fake_proc) as run_mock:
                results = package_checks.run_linux_container_checks(out, "0.1.0")

            self.assertEqual(len(results), 2)
            self.assertEqual(run_mock.call_count, 2)
            first_cmd = run_mock.call_args_list[0][0][0]
            self.assertEqual(first_cmd[:3], ["docker", "run", "--rm"])
            self.assertIn("ubuntu:24.04", first_cmd)
            second_cmd = run_mock.call_args_list[1][0][0]
            self.assertIn("fedora:40", second_cmd)

            identity_file = out / package_identity.DEFAULT_IDENTITY_FILE
            data = json.loads(identity_file.read_text(encoding="utf-8"))
            self.assertEqual(
                [c["name"] for c in data["checks"]],
                ["linux-container-ubuntu-24.04", "linux-container-fedora-40"],
            )

    def test_verify_helpers_reject_bad_outputs(self) -> None:
        self.assertEqual(
            package_checks.verify_cli_version('{"version": "0.1.0"}', expected_version="0.1.0"),
            {"version": "0.1.0"},
        )
        with self.assertRaises(AssertionError):
            package_checks.verify_cli_version('{"version": "0.0.9"}', expected_version="0.1.0")
        with self.assertRaises(AssertionError):
            package_checks.verify_smoke_output("smoke-test: FAILED")
        package_checks.verify_smoke_output("smoke-test: ok\n")


if __name__ == "__main__":
    unittest.main()
