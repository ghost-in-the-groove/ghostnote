#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Install a prebuilt Qt kit from the official Qt online repository.

Why this exists: aqtinstall 3.3.0 does not understand the per-kit repository
layout that Qt uses since 6.12 (qt6_6121/qt6_6121_msvc2022_64/Updates.xml), and
the Qt MaintenanceTool needs an interactive Qt account. The repository itself
is public, so this script reads its Updates.xml, downloads the archives of the
base package plus the requested add-ons, verifies their SHA-256 against the
digests pinned in this script and extracts them.

Example:
    python scripts/install_qt.py --version 6.12.1 --outdir C:/Qt
    python scripts/install_qt.py --version 6.12.1 --modules qtshadertools,qtmultimedia

Prints the kit directory (the folder that contains lib/cmake/Qt6) on success.
Extraction uses py7zr when available, otherwise the 7z command.

The macOS kit is universal: its binaries hold an x86_64 and an arm64 build.
--thin x86_64 (or arm64) keeps only that one in each, about half the kit, for
a machine that builds for one architecture; CI caches the thinned kit.
"""

from __future__ import annotations

import argparse
import hashlib
import os
import platform
import shutil
import struct
import subprocess
import sys
import tempfile
import urllib.error
import urllib.request
import xml.etree.ElementTree as ET
from pathlib import Path

REPO = "https://download.qt.io/online/qtsdkrepository"

# host -> (repository host dir, default kit arch, package arch prefix)
HOSTS = {
    "windows": ("windows_x86", "msvc2022_64", "win64_"),
    "linux": ("linux_x64", "linux_gcc_64", ""),
    "mac": ("mac_x64", "clang_64", ""),
}

# Archives in the base package that a build never needs.
SKIP_ARCHIVE_PREFIXES = ("qtdoc-",)

# Pinned SHA-256 digests for the official Qt archives, keyed by
# (version, host, arch) -> {archive_filename: sha256_hex} (SEC-17).
ARCHIVE_SHA256: dict[tuple[str, str, str], dict[str, str]] = {
    ("6.12.1", "windows", "msvc2022_64"): {
        "qtbase-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z":
            "7e96dac9569f350c4e328be9f4a53ed18175ebfeec3e997cdd16832582ceb71e",
        "qtsvg-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z":
            "a45551f4e5876ad1b2cd8d969967f78f5040f3c31cf9991892a3da130b8ee739",
        "qtdeclarative-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z":
            "00e0c3b59893fdb19379a50d695a795ba0264c5038c99b6f291f5b42752ebbe1",
        "qttools-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z":
            "38870d9905d612d6801d2b2e0d2a1e48dc84a641f0674ee7106df3a80f820215",
        "qttranslations-Windows-Windows_11_24H2-MSVC2022-Windows-Windows_11_24H2-X86_64.7z":
            "716a4c98a0a9db9f1ef043be44eac7a711e165f19e7b882625ba311617298a3e",
        "opengl32sw-64-mesa_11_2_2-signed_sha256.7z":
            "0a3913ba2b7472043a5eb7cbb5d081cf8753ae76fea92856545e9b54c8a8b9ea",
    },
    ("6.12.1", "linux", "linux_gcc_64"): {
        "qtbase-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z":
            "4d788ab11c38af56f0d6fead23cf6e133e5fb9c8c31ffe41bfc1df2a21c1dc39",
        "qtsvg-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z":
            "7f1be015cf4adb403e671410931605da3ec4d446cd18407fdac16199dab2e75e",
        "qtdeclarative-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z":
            "f1099a9debf5c610ea4d59504dda85b62536febc62e68f47e47cb65c870f08d5",
        "qttools-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z":
            "a1933d2e769cb6492fb175f12bbf4541b7adcd205366108e1d1c37614c58bd98",
        "qttranslations-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z":
            "08a80343d60079d763e92d12a8be58240a35677ccdcfc1beabe41164fef69546",
        "qtwayland-Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z":
            "df935afbc94287e2f916ce24d27758cbc63c3368eb194ba815c434ee8fc56565",
        "icu-linux-Rhel8.6-x86_64.7z":
            "5e2f2e0016e4c3264a2eb38073e65f4a39b7aea8d48424e205551b3ac44c5937",
    },
    ("6.12.1", "mac", "clang_64"): {
        "qtbase-MacOS-MacOS_26-Clang-MacOS-MacOS_26-X86_64-ARM64.7z":
            "e62976c77ce878b1aa04eac204a5e77eafe08cba7aae7fbf545f00b7df12978c",
        "qtdeclarative-MacOS-MacOS_26-Clang-MacOS-MacOS_26-X86_64-ARM64.7z":
            "08f53c1a370e2f86f9bc5f7c6b4987b385069f1573fc20555208b54040415106",
        "qtsvg-MacOS-MacOS_26-Clang-MacOS-MacOS_26-X86_64-ARM64.7z":
            "ea786535052c13deea2a54124572df363a5c29d4de0908995f13ce2130df3860",
        "qttools-MacOS-MacOS_26-Clang-MacOS-MacOS_26-X86_64-ARM64.7z":
            "779177796274ab02f296dfed1b79bb1cb78ef6e678ba156c04b6bf48673f4bec",
        "qttranslations-MacOS-MacOS_26-Clang-MacOS-MacOS_26-X86_64-ARM64.7z":
            "9a7ad0eafc1d81580d1bf13cbc722560a850f3fb266bee04dcafb4dea9219bd9",
    },
}


def detect_host() -> str:
    system = platform.system()
    if system == "Windows":
        return "windows"
    if system == "Darwin":
        return "mac"
    return "linux"


def fetch(url: str) -> bytes:
    req = urllib.request.Request(url, headers={"User-Agent": "ghostnote-install-qt"})
    with urllib.request.urlopen(req, timeout=120) as resp:
        return resp.read()


def find_updates_xml(host_dir: str, vnum: str, arch: str) -> tuple[str, ET.Element]:
    """Return (kit base URL, parsed Updates.xml), trying new then old layout."""
    candidates = [
        f"{REPO}/{host_dir}/desktop/qt6_{vnum}/qt6_{vnum}_{arch}",
        f"{REPO}/{host_dir}/desktop/qt6_{vnum}/qt6_{vnum}",
        f"{REPO}/{host_dir}/desktop/qt6_{vnum}",
    ]
    errors = []
    for base in candidates:
        try:
            return base, ET.fromstring(fetch(f"{base}/Updates.xml"))
        except urllib.error.HTTPError as exc:
            errors.append(f"{base}: HTTP {exc.code}")
    raise SystemExit("Could not find Updates.xml:\n  " + "\n  ".join(errors))


def select_packages(root: ET.Element, vnum: str, pkg_arch: str, modules: list[str]):
    wanted = {f"qt.qt6.{vnum}.{pkg_arch}"}
    wanted |= {f"qt.qt6.{vnum}.addons.{m}.{pkg_arch}" for m in modules}
    found = {}
    for pkg in root.iter("PackageUpdate"):
        name = pkg.findtext("Name", "")
        if name in wanted:
            archives = [
                a.strip()
                for a in (pkg.findtext("DownloadableArchives") or "").split(",")
                if a.strip() and not a.strip().startswith(SKIP_ARCHIVE_PREFIXES)
            ]
            found[name] = (pkg.findtext("Version", ""), archives)
    missing = sorted(wanted - found.keys())
    if missing:
        raise SystemExit("Packages not found in repository: " + ", ".join(missing))
    return found


def pinned_sha256(version: str, host: str, arch: str, archive: str) -> str:
    """Return the pinned SHA-256 hex digest for an archive, or fail."""
    digest = ARCHIVE_SHA256.get((version, host, arch), {}).get(archive)
    if not digest:
        raise SystemExit(
            f"No pinned SHA-256 digest for Qt {version} ({host}/{arch}) archive {archive}"
        )
    return digest.strip().lower()


def download(url: str, dest: Path, expected_sha256: str | None) -> None:
    if not expected_sha256 or not expected_sha256.strip():
        raise SystemExit(f"No pinned SHA-256 digest for {url}")
    expected = expected_sha256.strip().lower()
    data = fetch(url)
    actual = hashlib.sha256(data).hexdigest()
    if actual != expected:
        raise SystemExit(
            f"SHA-256 mismatch for {url}: expected {expected}, got {actual}"
        )
    dest.write_bytes(data)


def print_digests(version: str, host: str, arch: str, modules: list[str]) -> None:
    host_dir, _, pkg_prefix = HOSTS[host]
    vnum = version.replace(".", "")
    base, root = find_updates_xml(host_dir, vnum, arch)
    packages = select_packages(root, vnum, pkg_prefix + arch, modules)
    print(f'("{version}", "{host}", "{arch}"): {{')
    for name, (pkg_version, archives) in sorted(packages.items()):
        for archive in archives:
            data = fetch(f"{base}/{name}/{pkg_version}{archive}")
            print(f'    "{archive}":')
            print(f'        "{hashlib.sha256(data).hexdigest()}",')
    print("},")


def extract_raw(archive: Path, dest: Path) -> None:
    try:
        import py7zr  # type: ignore[import-not-found]
    except ImportError:
        py7zr = None
    if py7zr is not None:
        with py7zr.SevenZipFile(archive, mode="r") as z:
            z.extractall(path=dest)
        return
    seven = shutil.which("7z") or shutil.which("7za")
    if not seven:
        raise SystemExit("Install py7zr (pip install py7zr) or 7-Zip to extract .7z archives.")
    subprocess.run([seven, "x", "-y", f"-o{dest}", str(archive)], check=True,
                   stdout=subprocess.DEVNULL)


def extract(archive: Path, outdir: Path, version: str, arch: str) -> None:
    """Extract into <outdir>/<version>/<arch>.

    Older archives carry the "<version>/<arch>/" prefix themselves; the 6.12
    per-kit archives do not, so stage first and place the content explicitly.
    """
    with tempfile.TemporaryDirectory(prefix="ghostnote-qt-stage-", dir=outdir) as stage:
        staged = Path(stage)
        extract_raw(archive, staged)
        if (staged / version).is_dir():
            source, target = staged / version, outdir / version
        elif archive.name.startswith("icu-"):
            # The Linux ICU archive holds bare libicu*.so files, while Qt's tools
            # look for them through RPATH $ORIGIN/../lib.
            source, target = staged, outdir / version / arch / "lib"
        else:
            source, target = staged, outdir / version / arch
        target.mkdir(parents=True, exist_ok=True)
        shutil.copytree(source, target, dirs_exist_ok=True)


# Mach-O universal ("fat") files: a big-endian header, then one entry per
# architecture giving where its complete Mach-O image lies in the file.
FAT_MAGIC, FAT_MAGIC_64 = 0xCAFEBABE, 0xCAFEBABF
CPU_TYPES = {"x86_64": 0x01000007, "arm64": 0x0100000C}


def thin_file(path: Path, cpu_type: int) -> int:
    """Replace a universal Mach-O file by its slice for `cpu_type`, as
    `lipo -thin` does: the slice is a whole Mach-O file, its code signature
    included. Returns the bytes saved; other files are left alone."""
    with path.open("rb") as f:
        head = f.read(8)
        if len(head) < 8:
            return 0
        magic, count = struct.unpack(">II", head)
        # Java class files share FAT_MAGIC; their next word is a version, not
        # a handful of architectures.
        if magic not in (FAT_MAGIC, FAT_MAGIC_64) or not 0 < count < 16:
            return 0
        entry = ">iiQQII" if magic == FAT_MAGIC_64 else ">iiIII"
        size = struct.calcsize(entry)
        slices = [struct.unpack(entry, f.read(size))[:4] for _ in range(count)]
        match = [(offset, length) for cpu, _, offset, length in slices if cpu == cpu_type]
        if not match:
            raise SystemExit(f"{path}: no slice for the requested architecture")
        offset, length = match[0]
        f.seek(offset)
        data = f.read(length)
    before = path.stat().st_size
    mode = path.stat().st_mode
    staged = path.with_name(path.name + ".thin")
    staged.write_bytes(data)
    os.chmod(staged, mode)
    staged.replace(path)
    return before - length


def thin_kit(kit: Path, arch: str) -> None:
    saved = sum(thin_file(p, CPU_TYPES[arch]) for p in kit.rglob("*")
                if p.is_file() and not p.is_symlink())
    print(f"thinned to {arch}: {saved / 2**20:.0f} MB less", file=sys.stderr)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--version", default="6.12.1")
    parser.add_argument("--host", choices=sorted(HOSTS), default=detect_host())
    parser.add_argument("--arch", help="kit directory name, e.g. msvc2022_64")
    parser.add_argument("--modules", default="", help="comma-separated add-ons")
    parser.add_argument("--outdir", default="C:/Qt" if detect_host() == "windows" else str(Path.home() / "Qt"))
    parser.add_argument("--force", action="store_true", help="download even if the kit exists")
    parser.add_argument("--thin", choices=sorted(CPU_TYPES),
                        help="keep only this architecture in the macOS kit's universal binaries")
    parser.add_argument("--print-digests", action="store_true",
                        help="download archives and print SHA-256 entries instead of installing")
    args = parser.parse_args()

    host_dir, default_arch, pkg_prefix = HOSTS[args.host]
    arch = args.arch or default_arch
    vnum = args.version.replace(".", "")
    modules = [m.strip() for m in args.modules.split(",") if m.strip()]
    if args.print_digests:
        print_digests(args.version, args.host, arch, modules)
        return 0
    outdir = Path(args.outdir)

    existing = [p.parent.parent.parent for p in (outdir / args.version).glob("*/lib/cmake/Qt6")]
    if existing and not modules and not args.force:
        print(f"kit already installed (use --force to reinstall)", file=sys.stderr)
        print(existing[0].resolve())
        return 0

    base, root = find_updates_xml(host_dir, vnum, arch)
    packages = select_packages(root, vnum, pkg_prefix + arch, modules)

    planned = [
        (name, version, archive, pinned_sha256(args.version, args.host, arch, archive))
        for name, (version, archives) in sorted(packages.items())
        for archive in archives
    ]

    outdir.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="ghostnote-qt-") as tmp:
        for name, version, archive, expected_sha256 in planned:
            url = f"{base}/{name}/{version}{archive}"
            local = Path(tmp) / archive
            print(f"download {archive}", file=sys.stderr, flush=True)
            download(url, local, expected_sha256)
            extract(local, outdir, args.version, arch)
            local.unlink()

    kits = [p.parent.parent.parent for p in (outdir / args.version).glob("*/lib/cmake/Qt6")]
    if not kits:
        raise SystemExit(f"No kit with lib/cmake/Qt6 found under {outdir / args.version}")
    if args.thin:
        thin_kit(kits[0], args.thin)
    print(kits[0].resolve())
    return 0


if __name__ == "__main__":
    sys.exit(main())
