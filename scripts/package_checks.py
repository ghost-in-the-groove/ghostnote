#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Package verification checks for Windows MSI (LAB-8) and Linux containers (LAB-9).

Usage:
    python scripts/package_checks.py windows-msi --out build/package --build build/release
    python scripts/package_checks.py linux-containers --out build/package
"""

from __future__ import annotations

import argparse
import json
import os
import shlex
import shutil
import subprocess
import sys
import tempfile
from collections.abc import Callable, Mapping, Sequence
from dataclasses import dataclass
from pathlib import Path
from typing import Any

import package_identity
import release

ROOT = Path(__file__).resolve().parent.parent
APP_DISPLAY_NAME = "Ghostnote"
SETTINGS_ORG = "Ghost in the Groove"
SETTINGS_APP = "Ghostnote"

# Minimal user-level runtime packages per ADR-0296 (no -dev/-devel, no compilers,
# no Qt packages).
UBUNTU_RUNTIME_PACKAGES: tuple[str, ...] = (
    "ca-certificates",
    "libasound2t64",
    "libdbus-1-3",
    "libegl1",
    "libfontconfig1",
    "libfreetype6",
    "libgl1",
    "libglib2.0-0t64",
    "libglvnd0",
    "libglx0",
    "libgssapi-krb5-2",
    "libice6",
    "libopengl0",
    "libsm6",
    "libssl3t64",
    "libwayland-client0",
    "libwayland-cursor0",
    "libwayland-egl1",
    "libx11-6",
    "libx11-xcb1",
    "libxcb-cursor0",
    "libxcb-glx0",
    "libxcb-icccm4",
    "libxcb-image0",
    "libxcb-keysyms1",
    "libxcb-randr0",
    "libxcb-render-util0",
    "libxcb-shape0",
    "libxcb-shm0",
    "libxcb-sync1",
    "libxcb-xfixes0",
    "libxcb-xinerama0",
    "libxcb1",
    "libxcomposite1",
    "libxcursor1",
    "libxext6",
    "libxinerama1",
    "libxkbcommon-x11-0",
    "libxkbcommon0",
    "libxrandr2",
    "libzstd1",
)

FEDORA_RUNTIME_PACKAGES: tuple[str, ...] = (
    "alsa-lib",
    "ca-certificates",
    "dbus-libs",
    "fontconfig",
    "freetype",
    "glib2",
    "gzip",
    "krb5-libs",
    "libICE",
    "libSM",
    "libX11",
    "libX11-xcb",
    "libXcomposite",
    "libXcursor",
    "libXext",
    "libXinerama",
    "libXrandr",
    "libglvnd-egl",
    "libglvnd-glx",
    "libglvnd-opengl",
    "libstdc++",
    "libwayland-client",
    "libwayland-cursor",
    "libwayland-egl",
    "libxcb",
    "libxkbcommon",
    "libxkbcommon-x11",
    "libzstd",
    "mesa-libEGL",
    "mesa-libGL",
    "openssl-libs",
    "tar",
    "xcb-util",
    "xcb-util-cursor",
    "xcb-util-image",
    "xcb-util-keysyms",
    "xcb-util-renderutil",
    "xcb-util-wm",
)


@dataclass(frozen=True)
class ContainerSpec:
    """Clean container distribution specification for LAB-9."""

    name: str
    image: str
    install_prefix: str
    runtime_packages: tuple[str, ...]


# A mirror can change between the Release file and the package index. Retry
# once, then stop before installing or testing against an incomplete image.
_UBUNTU_UPDATE = "apt-get update -o APT::Update::Error-Mode=any"

LINUX_CONTAINER_SPECS: tuple[ContainerSpec, ...] = (
    ContainerSpec(
        name="ubuntu-24.04",
        image="ubuntu:24.04",
        install_prefix=(
            f"if ! {_UBUNTU_UPDATE}; then\n"
            "  sleep 15\n"
            f"  {_UBUNTU_UPDATE}\n"
            "fi\n"
            "DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends"
        ),
        runtime_packages=UBUNTU_RUNTIME_PACKAGES,
    ),
    ContainerSpec(
        name="fedora-40",
        image="fedora:40",
        install_prefix="dnf install -y --setopt=install_weak_deps=False",
        runtime_packages=FEDORA_RUNTIME_PACKAGES,
    ),
)


def log(message: str) -> None:
    print(f"[package-checks] {message}", flush=True)


# --------------------------------------------------------------------------- shared helpers


def _norm_prefix(path: str | Path, is_windows: bool) -> str:
    raw = str(path).rstrip("/\\")
    return raw.lower() if is_windows else raw


def clean_runtime_env(
    base_env: Mapping[str, str],
    *,
    qt_root: str | None = None,
    vcpkg_root: str | None = None,
    build_root: Path | None = None,
    is_windows: bool | None = None,
) -> dict[str, str]:
    """Returns `base_env` stripped of Qt kit, vcpkg and build-tree entries."""
    windows = (os.name == "nt") if is_windows is None else is_windows
    env = dict(base_env)
    for var in (
        "QT_PLUGIN_PATH",
        "QML_IMPORT_PATH",
        "QML2_IMPORT_PATH",
        "QT_ROOT_DIR",
        "VCPKG_ROOT",
    ):
        env.pop(var, None)
    prefixes = [
        _norm_prefix(p, windows)
        for p in (qt_root, vcpkg_root, build_root)
        if p
    ]
    path_key = "PATH" if "PATH" in env else ("Path" if "Path" in env else "PATH")
    raw_path = env.get(path_key, "")
    if raw_path and prefixes:
        sep = ";" if windows else ":"
        kept: list[str] = []
        for entry in raw_path.split(sep):
            if not entry:
                continue
            norm = _norm_prefix(entry, windows)
            if any(
                norm == prefix or norm.startswith(prefix + ("\\" if windows else "/"))
                for prefix in prefixes
            ):
                continue
            kept.append(entry)
        env[path_key] = sep.join(kept)
    env["QT_QPA_PLATFORM"] = "offscreen"
    return env


def verify_cli_version(stdout: str, expected_version: str | None = None) -> dict[str, Any]:
    """Parses `ghostnote-cli --json version` output and verifies its version field."""
    try:
        payload = json.loads(stdout)
    except json.JSONDecodeError as error:
        raise AssertionError(f"ghostnote-cli did not emit valid JSON: {stdout!r}") from error
    version = payload.get("version") if isinstance(payload, dict) else None
    if not isinstance(version, str) or not version:
        raise AssertionError(f"ghostnote-cli JSON lacks a version string: {payload!r}")
    if expected_version is not None and version != expected_version:
        raise AssertionError(
            f"ghostnote-cli reported version {version!r}, expected {expected_version!r}"
        )
    return payload


def verify_smoke_output(stdout: str) -> None:
    """Verifies `ghostnote --smoke-test` printed `smoke-test: ok`."""
    if "smoke-test: ok" not in stdout:
        raise AssertionError(f"smoke test output missing 'smoke-test: ok': {stdout!r}")


# --------------------------------------------------------------------------- LAB-8 (Windows MSI)


def previous_patch_version(version: str) -> str:
    """Derives a strictly lower `major.minor.patch` version for MSI upgrade testing."""
    major, minor, patch = release.parse_version(version)
    if patch > 0:
        return f"{major}.{minor}.{patch - 1}"
    if minor > 0:
        return f"{major}.{minor - 1}.9"
    if major > 0:
        return f"{major - 1}.9.9"
    raise ValueError("cannot derive an earlier version before 0.0.0")


def build_earlier_msi_command(
    cpack_config: Path,
    earlier_version: str,
    out_dir: Path,
) -> list[str]:
    """Builds the CPack command that packs an earlier MSI with the same UpgradeCode."""
    return [
        "cpack",
        "--config",
        str(cpack_config.resolve()),
        "-G",
        "WIX",
        "-D",
        f"CPACK_PACKAGE_VERSION={earlier_version}",
        "-D",
        f"CPACK_PACKAGE_FILE_NAME=Ghostnote-{earlier_version}-windows-x64",
        "-B",
        str(out_dir.resolve()),
    ]


def msi_install_command(msi_path: Path, log_path: Path) -> list[str]:
    """Builds a silent Windows Installer install/upgrade command."""
    return ["msiexec", "/i", str(msi_path), "/qn", "/norestart", "/l*v", str(log_path)]


def msi_uninstall_command(msi_path: Path, log_path: Path) -> list[str]:
    """Builds a silent Windows Installer uninstall command."""
    return ["msiexec", "/x", str(msi_path), "/qn", "/norestart", "/l*v", str(log_path)]


def default_program_files_dirs(env: Mapping[str, str] | None = None) -> list[Path]:
    source = os.environ if env is None else env
    dirs: list[Path] = []
    for var in ("ProgramFiles", "ProgramW6432", "ProgramFiles(x86)"):
        value = source.get(var)
        if value:
            candidate = Path(value)
            if candidate not in dirs:
                dirs.append(candidate)
    return dirs or [Path(r"C:\Program Files"), Path(r"C:\Program Files (x86)")]


def default_start_menu_dirs(env: Mapping[str, str] | None = None) -> list[Path]:
    source = os.environ if env is None else env
    dirs: list[Path] = []
    program_data = source.get("ProgramData")
    if program_data:
        dirs.append(Path(program_data) / "Microsoft" / "Windows" / "Start Menu" / "Programs")
    appdata = source.get("APPDATA")
    if appdata:
        dirs.append(Path(appdata) / "Microsoft" / "Windows" / "Start Menu" / "Programs")
    return dirs


def find_installed_root(program_files_dirs: Sequence[Path]) -> Path | None:
    """Returns `<Program Files>/Ghostnote` when both installed executables exist."""
    for base in program_files_dirs:
        root = base / APP_DISPLAY_NAME
        if (root / "bin" / "ghostnote.exe").is_file() and (
            root / "bin" / "ghostnote-cli.exe"
        ).is_file():
            return root
    return None


def find_start_menu_shortcut(start_menu_dirs: Sequence[Path]) -> Path | None:
    """Returns `<Start Menu>/Ghostnote/Ghostnote.lnk` when present."""
    for base in start_menu_dirs:
        shortcut = base / APP_DISPLAY_NAME / f"{APP_DISPLAY_NAME}.lnk"
        if shortcut.is_file():
            return shortcut
    return None


def scan_uninstall_hive(
    enum_subkeys: Callable[[str], Sequence[str]],
    read_values: Callable[[str], Mapping[str, Any]],
    root_path: str,
    *,
    display_name: str = APP_DISPLAY_NAME,
) -> list[dict[str, str]]:
    """Collects Windows Uninstall registry entries matching `display_name`."""
    matches: list[dict[str, str]] = []
    for key_name in enum_subkeys(root_path):
        subkey_path = f"{root_path}\\{key_name}"
        values = read_values(subkey_path)
        if values.get("DisplayName") == display_name:
            matches.append(
                {
                    "key": subkey_path,
                    "display_name": str(values.get("DisplayName", "")),
                    "display_version": str(values.get("DisplayVersion", "")),
                    "uninstall_string": str(values.get("UninstallString", "")),
                }
            )
    return matches


def find_uninstall_entries(display_name: str = APP_DISPLAY_NAME) -> list[dict[str, str]]:
    """Queries Windows Uninstall registry hives for `display_name`."""
    import winreg

    hives = (
        ("HKLM", winreg.HKEY_LOCAL_MACHINE, r"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall"),
        (
            "HKLM",
            winreg.HKEY_LOCAL_MACHINE,
            r"SOFTWARE\WOW6432Node\Microsoft\Windows\CurrentVersion\Uninstall",
        ),
        ("HKCU", winreg.HKEY_CURRENT_USER, r"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall"),
    )
    found: list[dict[str, str]] = []
    seen: set[tuple[str, str]] = set()
    for hive_name, hive_handle, uninstall_path in hives:

        def enum_subkeys(path: str, *, _hive: int = hive_handle) -> list[str]:
            try:
                with winreg.OpenKey(_hive, path) as key:
                    count, _, _ = winreg.QueryInfoKey(key)
                    return [winreg.EnumKey(key, index) for index in range(count)]
            except OSError:
                return []

        def read_values(path: str, *, _hive: int = hive_handle) -> dict[str, Any]:
            result: dict[str, Any] = {}
            try:
                with winreg.OpenKey(_hive, path) as key:
                    _, val_count, _ = winreg.QueryInfoKey(key)
                    for index in range(val_count):
                        name, value, _ = winreg.EnumValue(key, index)
                        result[name] = value
            except OSError:
                pass
            return result

        for entry in scan_uninstall_hive(
            enum_subkeys, read_values, uninstall_path, display_name=display_name
        ):
            marker = (hive_name, entry["key"])
            if marker not in seen:
                seen.add(marker)
                entry["hive"] = hive_name
                found.append(entry)
    return found


def _settings_reg_path() -> str:
    return rf"Software\{SETTINGS_ORG}\{SETTINGS_APP}"


def seed_player_settings(score_path: Path) -> None:
    """Seeds player settings and recentScores in Qt's Windows Registry QSettings location."""
    import winreg

    base = _settings_reg_path()
    with winreg.CreateKey(winreg.HKEY_CURRENT_USER, base) as root_key:
        winreg.SetValueEx(root_key, "recentScores", 0, winreg.REG_MULTI_SZ, [str(score_path)])
    for subkey_name, value_name, value in (
        ("tuner", "a4", "442"),
        ("updates", "checkAtStart", "false"),
        ("export", "audioFormat", "flac"),
    ):
        with winreg.CreateKey(winreg.HKEY_CURRENT_USER, rf"{base}\{subkey_name}") as subkey:
            winreg.SetValueEx(subkey, value_name, 0, winreg.REG_SZ, value)


def read_player_settings() -> dict[str, Any]:
    """Reads the seeded QSettings values from Qt's Windows Registry location."""
    import winreg

    base = _settings_reg_path()
    data: dict[str, Any] = {}
    with winreg.OpenKey(winreg.HKEY_CURRENT_USER, base) as root_key:
        recent, _ = winreg.QueryValueEx(root_key, "recentScores")
        data["recentScores"] = list(recent)
    for subkey_name, value_name in (
        ("tuner", "a4"),
        ("updates", "checkAtStart"),
        ("export", "audioFormat"),
    ):
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, rf"{base}\{subkey_name}") as subkey:
            val, _ = winreg.QueryValueEx(subkey, value_name)
            data[f"{subkey_name}/{value_name}"] = val
    return data


def cleanup_player_settings() -> None:
    """Deletes the test QSettings registry subtree created by `seed_player_settings`."""
    import winreg

    base = _settings_reg_path()
    for subkey in ("tuner", "updates", "export"):
        try:
            winreg.DeleteKey(winreg.HKEY_CURRENT_USER, rf"{base}\{subkey}")
        except OSError:
            pass
    try:
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, base, 0, winreg.KEY_SET_VALUE) as key:
            winreg.DeleteValue(key, "recentScores")
    except OSError:
        pass
    try:
        winreg.DeleteKey(winreg.HKEY_CURRENT_USER, base)
    except OSError:
        pass


def _read_msi_log_tail(log_path: Path, lines: int = 60) -> str:
    if not log_path.is_file():
        return "(no msiexec log written)"
    raw = log_path.read_bytes()
    for encoding in ("utf-16-le", "utf-8"):
        try:
            text = raw.decode(encoding)
            if "\x00" not in text:
                return "\n".join(text.splitlines()[-lines:])
        except UnicodeDecodeError:
            continue
    return "\n".join(raw.decode("utf-8", errors="replace").splitlines()[-lines:])


def _run_checked(
    cmd: Sequence[str],
    *,
    env: Mapping[str, str] | None = None,
    cwd: Path | None = None,
    timeout: int = 300,
    msi_log: Path | None = None,
) -> subprocess.CompletedProcess[str]:
    log("$ " + " ".join(cmd))
    result = subprocess.run(
        list(cmd),
        env=dict(env) if env is not None else None,
        cwd=cwd,
        capture_output=True,
        text=True,
        encoding="utf-8",
        errors="replace",
        timeout=timeout,
        check=False,
    )
    if result.returncode != 0:
        if result.stdout:
            sys.stdout.write(result.stdout)
        if result.stderr:
            sys.stderr.write(result.stderr)
        if msi_log is not None:
            sys.stderr.write(f"--- tail of {msi_log} ---\n{_read_msi_log_tail(msi_log)}\n")
        raise RuntimeError(f"command failed with exit code {result.returncode}: {' '.join(cmd)}")
    return result


def _verify_installed_apps(
    install_root: Path,
    *,
    expected_version: str | None,
    work_dir: Path,
    clean_env: Mapping[str, str],
) -> None:
    app_exe = install_root / "bin" / "ghostnote.exe"
    cli_exe = install_root / "bin" / "ghostnote-cli.exe"
    if not app_exe.is_file() or not cli_exe.is_file():
        raise AssertionError(f"expected Ghostnote binaries under {install_root / 'bin'}")

    cli_res = _run_checked([str(cli_exe), "--json", "version"], env=clean_env, cwd=work_dir)
    verify_cli_version(cli_res.stdout, expected_version=expected_version)

    smoke_res = _run_checked([str(app_exe), "--smoke-test"], env=clean_env, cwd=work_dir)
    verify_smoke_output(smoke_res.stdout)


def run_windows_msi_check(out_dir: Path, build_dir: Path, version: str) -> dict[str, Any]:
    """Runs the full LAB-8 MSI install, start, upgrade, and uninstall check on Windows."""
    if os.name != "nt":
        raise RuntimeError("windows-msi check can only run on Windows")
    out_dir = out_dir.resolve()
    build_dir = build_dir.resolve()
    msi_candidates = sorted(out_dir.glob(f"Ghostnote-{version}-*.msi"))
    if not msi_candidates:
        raise FileNotFoundError(f"no MSI found for version {version} in {out_dir}")
    new_msi = msi_candidates[-1]
    cpack_config = build_dir / "CPackConfig.cmake"
    if not cpack_config.is_file():
        raise FileNotFoundError(f"CPackConfig.cmake not found in {build_dir}")

    if find_installed_root(default_program_files_dirs()) is not None:
        raise RuntimeError("Ghostnote is already installed before LAB-8 check")
    if find_uninstall_entries():
        raise RuntimeError("Ghostnote already has an Uninstall registry entry before LAB-8 check")

    earlier_version = previous_patch_version(version)
    log_dir = out_dir / "msi-logs"
    log_dir.mkdir(parents=True, exist_ok=True)
    clean_env = clean_runtime_env(
        os.environ,
        qt_root=os.environ.get("QT_ROOT_DIR"),
        vcpkg_root=os.environ.get("VCPKG_ROOT"),
        build_root=ROOT / "build",
        is_windows=True,
    )

    installed_msi_for_cleanup: Path | None = None
    with tempfile.TemporaryDirectory(prefix="ghostnote-lab8-") as tmp:
        tmp_path = Path(tmp)
        earlier_out = tmp_path / "earlier-msi"
        earlier_out.mkdir()
        work_dir = tmp_path / "work"
        work_dir.mkdir()
        user_scores_dir = tmp_path / "user-scores"
        user_scores_dir.mkdir()
        recent_score = user_scores_dir / "recent-song.ghost"

        try:
            log(f"building earlier MSI ({earlier_version}) for upgrade check")
            _run_checked(
                build_earlier_msi_command(cpack_config, earlier_version, earlier_out),
                cwd=tmp_path,
            )
            earlier_msis = sorted(earlier_out.glob(f"Ghostnote-{earlier_version}-*.msi"))
            if not earlier_msis:
                raise FileNotFoundError(
                    f"CPack did not emit Ghostnote-{earlier_version}-*.msi in {earlier_out}"
                )
            old_msi = earlier_msis[-1]

            log(f"installing earlier MSI {old_msi.name}")
            old_install_log = log_dir / "install-earlier.log"
            installed_msi_for_cleanup = old_msi
            _run_checked(msi_install_command(old_msi, old_install_log), msi_log=old_install_log)

            install_root = find_installed_root(default_program_files_dirs())
            if install_root is None:
                raise AssertionError("Ghostnote did not install under Program Files\\Ghostnote")
            shortcut = find_start_menu_shortcut(default_start_menu_dirs())
            if shortcut is None:
                raise AssertionError("Start Menu shortcut Ghostnote.lnk was not created")
            entries = find_uninstall_entries()
            if len(entries) != 1 or entries[0]["display_version"] != earlier_version:
                raise AssertionError(f"unexpected Uninstall entries after {earlier_version}: {entries}")

            log(f"running installed {earlier_version} from {install_root}")
            _verify_installed_apps(
                install_root,
                expected_version=None,
                work_dir=work_dir,
                clean_env=clean_env,
            )
            _run_checked(
                [
                    str(install_root / "bin" / "ghostnote-cli.exe"),
                    "edit",
                    "--out",
                    str(recent_score),
                    "add-track electric-guitar",
                    "append-measures 1",
                    "note 0 0 6 3 1",
                ],
                env=clean_env,
                cwd=work_dir,
            )
            if not recent_score.is_file() or recent_score.stat().st_size == 0:
                raise AssertionError("failed to create test recent score file")

            log("seeding player settings and recent scores before upgrade")
            seed_player_settings(recent_score)
            expected_settings = {
                "recentScores": [str(recent_score)],
                "tuner/a4": "442",
                "updates/checkAtStart": "false",
                "export/audioFormat": "flac",
            }

            log(f"upgrading to {new_msi.name}")
            upgrade_log = log_dir / "upgrade.log"
            installed_msi_for_cleanup = new_msi
            _run_checked(msi_install_command(new_msi, upgrade_log), msi_log=upgrade_log)

            upgraded_root = find_installed_root(default_program_files_dirs())
            if upgraded_root is None:
                raise AssertionError("Ghostnote missing under Program Files after upgrade")
            if find_start_menu_shortcut(default_start_menu_dirs()) is None:
                raise AssertionError("Start Menu shortcut missing after upgrade")

            entries_after = find_uninstall_entries()
            if len(entries_after) != 1 or entries_after[0]["display_version"] != version:
                raise AssertionError(
                    f"expected 1 Uninstall entry at version {version}, got: {entries_after}"
                )

            preserved = read_player_settings()
            if preserved != expected_settings:
                raise AssertionError(
                    f"settings/recentScores changed across upgrade: {preserved!r} != {expected_settings!r}"
                )
            if not recent_score.is_file() or recent_score.stat().st_size == 0:
                raise AssertionError("recent score file disappeared during upgrade")

            log(f"running upgraded {version} from {upgraded_root}")
            _verify_installed_apps(
                upgraded_root,
                expected_version=version,
                work_dir=work_dir,
                clean_env=clean_env,
            )

            log(f"uninstalling {new_msi.name}")
            uninstall_log = log_dir / "uninstall.log"
            _run_checked(msi_uninstall_command(new_msi, uninstall_log), msi_log=uninstall_log)
            installed_msi_for_cleanup = None

            if find_installed_root(default_program_files_dirs()) is not None:
                raise AssertionError("Ghostnote binaries remained after MSI uninstall")
            if (upgraded_root).exists():
                raise AssertionError(f"install directory still exists after uninstall: {upgraded_root}")
            if find_start_menu_shortcut(default_start_menu_dirs()) is not None:
                raise AssertionError("Start Menu shortcut remained after MSI uninstall")
            remaining_entries = find_uninstall_entries()
            if remaining_entries:
                raise AssertionError(f"Uninstall entries remained after uninstall: {remaining_entries}")
        finally:
            if installed_msi_for_cleanup is not None:
                cleanup_log = log_dir / "cleanup-uninstall.log"
                subprocess.run(
                    msi_uninstall_command(installed_msi_for_cleanup, cleanup_log),
                    check=False,
                )
            cleanup_player_settings()

    check = {
        "name": "windows-msi-lifecycle",
        "status": "passed",
        "details": (
            f"installed {earlier_version}, started app/CLI, upgraded to {version} "
            "keeping QSettings and recentScores with 1 Uninstall entry, and uninstalled cleanly"
        ),
    }
    identity_path = out_dir / package_identity.DEFAULT_IDENTITY_FILE
    package_identity.record_check_result(identity_path, check, out_dir=out_dir, version=version)
    return check


# --------------------------------------------------------------------------- LAB-9 (Linux containers)


def container_inner_script(
    spec: ContainerSpec,
    tarball_name: str,
    appimage_name: str,
    expected_version: str,
) -> str:
    """Builds the container bash script checking tarball and AppImage without dev/Qt kits."""
    pkgs = " ".join(shlex.quote(pkg) for pkg in spec.runtime_packages)
    tar_q = shlex.quote(tarball_name)
    app_q = shlex.quote(appimage_name)
    ver_q = shlex.quote(expected_version)
    return f"""set -euo pipefail
{spec.install_prefix} {pkgs}
export PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin
unset QT_ROOT_DIR QT_PLUGIN_PATH QML_IMPORT_PATH QML2_IMPORT_PATH
export QT_QPA_PLATFORM=offscreen

mkdir -p /tmp/tarball /tmp/appimage /tmp/work
cd /tmp/work

tar -xzf "/pkg/"{tar_q} -C /tmp/tarball --strip-components=1
cli_out=$(/tmp/tarball/bin/ghostnote-cli --json version)
printf '%s\\n' "$cli_out"
grep -q {ver_q} <<< "$cli_out"

if command -v ldd >/dev/null 2>&1; then
  ldd /tmp/tarball/bin/ghostnote | grep "not found" || true
fi
tar_smoke=$(/tmp/tarball/bin/ghostnote --smoke-test)
printf '%s\\n' "$tar_smoke"
grep -q "smoke-test: ok" <<< "$tar_smoke"

cp "/pkg/"{app_q} /tmp/Ghostnote.AppImage
chmod +x /tmp/Ghostnote.AppImage

app_smoke=$(/tmp/Ghostnote.AppImage --appimage-extract-and-run --smoke-test)
printf '%s\\n' "$app_smoke"
grep -q "smoke-test: ok" <<< "$app_smoke"

(cd /tmp/appimage && /tmp/Ghostnote.AppImage --appimage-extract >/dev/null)
app_cli=$(/tmp/appimage/squashfs-root/usr/bin/ghostnote-cli --json version)
printf '%s\\n' "$app_cli"
grep -q {ver_q} <<< "$app_cli"

app_unpacked_smoke=$(/tmp/appimage/squashfs-root/AppRun --smoke-test)
printf '%s\\n' "$app_unpacked_smoke"
grep -q "smoke-test: ok" <<< "$app_unpacked_smoke"
"""


def docker_run_command(spec: ContainerSpec, package_dir: Path, script: str) -> list[str]:
    """Builds the `docker run` invocation for `spec`."""
    return [
        "docker",
        "run",
        "--rm",
        "-v",
        f"{package_dir.resolve()}:/pkg:ro",
        spec.image,
        "bash",
        "-c",
        script,
    ]


def run_linux_container_checks(
    out_dir: Path,
    version: str,
    *,
    specs: Sequence[ContainerSpec] = LINUX_CONTAINER_SPECS,
) -> list[dict[str, Any]]:
    """Runs tarball and AppImage checks in clean Linux containers per ADR-0296."""
    out_dir = out_dir.resolve()
    tarballs = sorted(out_dir.glob(f"Ghostnote-{version}-*.tar.gz"))
    appimages = sorted(out_dir.glob(f"Ghostnote-{version}-*.AppImage"))
    if not tarballs:
        raise FileNotFoundError(f"no tarball found for version {version} in {out_dir}")
    if not appimages:
        raise FileNotFoundError(f"no AppImage found for version {version} in {out_dir}")
    tarball_name = tarballs[-1].name
    appimage_name = appimages[-1].name

    results: list[dict[str, Any]] = []
    identity_path = out_dir / package_identity.DEFAULT_IDENTITY_FILE
    for spec in specs:
        log(f"checking {tarball_name} and {appimage_name} in {spec.image}")
        script = container_inner_script(spec, tarball_name, appimage_name, version)
        cmd = docker_run_command(spec, out_dir, script)
        completed = _run_checked(cmd, timeout=600)
        verify_smoke_output(completed.stdout)
        check = {
            "name": f"linux-container-{spec.name}",
            "status": "passed",
            "image": spec.image,
            "details": (
                f"{spec.image}: tarball and AppImage passed ghostnote-cli --json version "
                "and QT_QPA_PLATFORM=offscreen ghostnote --smoke-test"
            ),
        }
        package_identity.record_check_result(
            identity_path,
            check,
            out_dir=out_dir,
            version=version,
        )
        results.append(check)
    return results


def main(argv: Sequence[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    win = sub.add_parser("windows-msi", help="Run LAB-8 MSI install, upgrade, and uninstall check")
    win.add_argument("--out", type=Path, default=ROOT / "build" / "package")
    win.add_argument("--build", type=Path, default=ROOT / "build" / "release")
    win.add_argument("--version", default=None)

    lin = sub.add_parser("linux-containers", help="Run LAB-9 clean container checks")
    lin.add_argument("--out", type=Path, default=ROOT / "build" / "package")
    lin.add_argument("--version", default=None)

    args = parser.parse_args(argv)
    version = args.version or release.sources_version(ROOT)

    if args.command == "windows-msi":
        run_windows_msi_check(args.out.resolve(), args.build.resolve(), version)
    elif args.command == "linux-containers":
        run_linux_container_checks(args.out.resolve(), version)
    return 0


if __name__ == "__main__":
    sys.exit(main())
